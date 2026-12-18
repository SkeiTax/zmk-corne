#define DT_DRV_COMPAT zmk_behavior_dynamic_macro

#include <zephyr/drivers/gpio.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>
#include <drivers/behavior.h>
#include <dt-bindings/zmk/dynamic_macro.h>
#include <zmk/events/endpoint_changed.h>
#include <zmk/events/keycode_state_changed.h>
#include <zmk/events/position_state_changed.h>
#include <zmk/hid.h>
#include "sequence.h"
#include "slot_tap.h"

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

#define DM_INTERVAL_MS DT_INST_PROP(0, interval_ms)
#define DM_REPEAT_DELAY_MS DT_INST_PROP(0, repeat_delay_ms)
#define DM_TAPPING_TERM_MS DT_INST_PROP(0, tapping_term_ms)

BUILD_ASSERT(DM_INTERVAL_MS <= UINT16_MAX, "interval-ms must fit in 16 bits");
BUILD_ASSERT(DM_REPEAT_DELAY_MS <= UINT16_MAX, "repeat-delay-ms must fit in 16 bits");
BUILD_ASSERT(DM_TAPPING_TERM_MS > 0 && DM_TAPPING_TERM_MS <= UINT16_MAX,
             "tapping-term-ms must be between 1 and 65535");

static struct dm_sequence slots[DM_SLOTS];
static uint8_t active;
static struct dm_slot_tap slot_tap;
static struct dm_recorder draft;
static bool recording;
static struct dm_held playing_keys;
static uint16_t cursor;
static uint8_t repetitions;
static K_MUTEX_DEFINE(state_lock);
static void play_step(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(play_work, play_step);

static const struct gpio_dt_spec led = GPIO_DT_SPEC_GET(DT_NODELABEL(blue_led), gpios);

static int init(const struct device *dev) {
    if (gpio_is_ready_dt(&led)) {
        gpio_pin_configure_dt(&led, GPIO_OUTPUT_INACTIVE);
    }
    return 0;
}

static void set_recording(bool enabled) {
    recording = enabled;
    if (gpio_is_ready_dt(&led)) {
        gpio_pin_set_dt(&led, enabled);
    }
}

static int load_slot(const char *name, size_t len, settings_read_cb read_cb, void *arg) {
    if (!name || name[0] < '0' || name[0] >= '0' + DM_SLOTS || name[1]) {
        return -ENOENT;
    }
    struct dm_sequence *slot = &slots[name[0] - '0'];
    if (len > sizeof(*slot) || read_cb(arg, slot, len) != (ssize_t)len ||
        !dm_validate_and_upgrade(slot, len)) {
        memset(slot, 0, sizeof(*slot));
        LOG_WRN("Invalid macro slot %s", name);
    }
    return 0;
}

SETTINGS_STATIC_HANDLER_DEFINE(dm, "dm", NULL, load_slot, NULL, NULL);

static void save_draft(void) {
    struct dm_sequence *seq = &draft.sequence;
    char name[] = "dm/0";
    name[3] += active;
    seq->version = DM_VERSION;
    size_t size = dm_size(seq);
    int err = settings_save_one(name, seq, size);
    if (err) {
        LOG_ERR("Cannot save macro %u: %d", active, err);
        return;
    }
    slots[active] = *seq;
}

// Enter the v0.3 event chain at HID. Re-running hold-tap or Caps Word
// would change already resolved keycodes and re-trigger the interrupt.
extern const struct zmk_listener zmk_listener_hid_listener;

static void emit(struct dm_event event) {
    uint32_t page = (event.flags & DM_CONSUMER) ? HID_USAGE_CONSUMER : HID_USAGE_KEY;
    uint32_t encoded = ZMK_HID_USAGE(page, event.usage) | ((uint32_t)event.mods << 24);
    struct zmk_keycode_state_changed_event ev = {
        .header = {.event = &zmk_event_zmk_keycode_state_changed},
        .data = zmk_keycode_state_changed_from_encoded(encoded, event.flags & DM_DOWN,
                                                       k_uptime_get()),
    };
    ZMK_EVENT_RAISE_AT(ev, hid_listener);
}

static void stop_playback(void) {
    repetitions = 0;
    k_work_cancel_delayable(&play_work);
    while (playing_keys.count) {
        emit(dm_release_last(&playing_keys, &slots[active]));
    }
}

static int interrupt_listener(const zmk_event_t *eh) {
    const struct zmk_position_state_changed *pos = as_zmk_position_state_changed(eh);
    if (pos && !pos->state) {
        return ZMK_EV_EVENT_BUBBLE;
    }
    bool endpoint_changed = as_zmk_endpoint_changed(eh) != NULL;
    k_mutex_lock(&state_lock, K_FOREVER);
    // Any other key (even &none) or layer change breaks a double tap.
    // Releasing the layer keys after starting a macro must not stop it.
    if (!pos || pos->position != slot_tap.position) {
        dm_tap_cancel(&slot_tap);
    }
    if (repetitions && (endpoint_changed || as_zmk_keycode_state_changed(eh))) {
        stop_playback();
    }
    if (endpoint_changed && recording) {
        set_recording(false);
    }
    k_mutex_unlock(&state_lock);
    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(dm_interrupt, interrupt_listener);

static void play_step(struct k_work *work) {
    k_mutex_lock(&state_lock, K_FOREVER);
    if (repetitions) {
        const struct dm_sequence *seq = &slots[active];
        dm_track(&playing_keys, seq, cursor);
        emit(seq->events[cursor++]);
        if (cursor == seq->count) {
            cursor = 0;
            repetitions--;
        }
        if (repetitions) {
            uint16_t wait = dm_next_delay(seq, cursor, DM_INTERVAL_MS, DM_REPEAT_DELAY_MS);
            k_work_reschedule(&play_work, K_MSEC(wait));
        }
    }
    k_mutex_unlock(&state_lock);
}

static int record_listener(const zmk_event_t *eh) {
    const struct zmk_keycode_state_changed *ev = as_zmk_keycode_state_changed(eh);
    if (ev->usage_page != HID_USAGE_KEY && ev->usage_page != HID_USAGE_CONSUMER) {
        return ZMK_EV_EVENT_BUBBLE;
    }
    k_mutex_lock(&state_lock, K_FOREVER);
    if (recording) {
        struct dm_event event = {
            .usage = ev->keycode,
            .mods = ev->implicit_modifiers | ev->explicit_modifiers,
            .flags = (ev->state ? DM_DOWN : 0) |
                     (ev->usage_page == HID_USAGE_CONSUMER ? DM_CONSUMER : 0),
        };
        dm_record(&draft, event, k_uptime_get());
    }
    k_mutex_unlock(&state_lock);
    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(dm_record, record_listener);
ZMK_SUBSCRIPTION(dm_record, zmk_keycode_state_changed);

static bool keys_held(void) {
    const struct zmk_hid_keyboard_report_body *kb = &zmk_hid_get_keyboard_report()->body;
    const struct zmk_hid_consumer_report_body *cc = &zmk_hid_get_consumer_report()->body;
    return memcmp(kb, &(struct zmk_hid_keyboard_report_body){0}, sizeof(*kb)) ||
           memcmp(cc, &(struct zmk_hid_consumer_report_body){0}, sizeof(*cc));
}

static void command(uint32_t cmd, struct zmk_behavior_binding_event event) {
    if (cmd < DM_SLOTS) {
        if (recording || repetitions) {
            return;
        }
        active = cmd;
        if (!dm_tap_press(&slot_tap, active, event.position, event.timestamp, DM_TAPPING_TERM_MS)) {
            return;
        }
        cmd = DM_PLAY(1);
    } else {
        dm_tap_cancel(&slot_tap);
    }

    bool rec = cmd == DM_REC || cmd == DM_RAW_REC;
    bool play = cmd >= DM_PLAY(1) && cmd <= DM_PLAY(255);
    if (repetitions) {
        if (play || cmd == DM_CANCEL) {
            stop_playback();
        }
        return;
    }
    if (recording) {
        if (cmd == DM_CANCEL) {
            set_recording(false);
        } else if (rec) {
            set_recording(false);
            dm_finish(&draft, k_uptime_get());
            if (draft.sequence.count) {
                save_draft();
            }
        }
        return;
    }

    const struct dm_sequence *slot = &slots[active];
    bool locked = (slot->flags & DM_SLOT_LOCKED) != 0;
    if (rec && !locked && !keys_held()) {
        memset(&draft, 0, sizeof(draft));
        draft.sequence.flags = cmd == DM_RAW_REC ? DM_SLOT_RAW : 0;
        set_recording(true);
    } else if (play && slot->count && !keys_held()) {
        cursor = 0;
        repetitions = cmd - DM_PLAY(0);
        k_work_reschedule(&play_work, K_NO_WAIT);
    } else if ((cmd == DM_LOCK || cmd == DM_UNLOCK) && locked != (cmd == DM_LOCK)) {
        draft.sequence = *slot;
        draft.sequence.flags ^= DM_SLOT_LOCKED;
        save_draft();
    } else if (cmd == DM_CLEAR && !locked && slot->count) {
        memset(&draft.sequence, 0, sizeof(draft.sequence));
        save_draft();
    }
}

static int pressed(struct zmk_behavior_binding *binding, struct zmk_behavior_binding_event event) {
    k_mutex_lock(&state_lock, K_FOREVER);
    command(binding->param1, event);
    k_mutex_unlock(&state_lock);
    return ZMK_BEHAVIOR_OPAQUE;
}

static int released(struct zmk_behavior_binding *binding, struct zmk_behavior_binding_event event) {
    if (binding->param1 < DM_SLOTS) {
        k_mutex_lock(&state_lock, K_FOREVER);
        dm_tap_release(&slot_tap, binding->param1, event.position);
        k_mutex_unlock(&state_lock);
    }
    return ZMK_BEHAVIOR_OPAQUE;
}

#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
#define DM_OPTION(cmd, title)                                                                       \
    {.display_name = title, .type = BEHAVIOR_PARAMETER_VALUE_TYPE_VALUE, .value = cmd}
static const struct behavior_parameter_value_metadata options[] = {
    DM_OPTION(DM_M0, "Select 0"), DM_OPTION(DM_M1, "Select 1"),
    DM_OPTION(DM_M2, "Select 2"), DM_OPTION(DM_M3, "Select 3"),
    DM_OPTION(DM_M4, "Select 4"), DM_OPTION(DM_M5, "Select 5"),
    DM_OPTION(DM_M6, "Select 6"), DM_OPTION(DM_M7, "Select 7"),
    DM_OPTION(DM_REC, "Record"), DM_OPTION(DM_RAW_REC, "Record with timing"),
    DM_OPTION(DM_CANCEL, "Cancel"), DM_OPTION(DM_LOCK, "Lock"),
    DM_OPTION(DM_UNLOCK, "Unlock"), DM_OPTION(DM_CLEAR, "Clear"),
    DM_OPTION(DM_PLAY(1), "Play"), DM_OPTION(DM_PLAY(2), "Play twice"),
    DM_OPTION(DM_PLAY(5), "Play 5 times"), DM_OPTION(DM_PLAY(10), "Play 10 times"),
};
static const struct behavior_parameter_metadata_set params = {
    .param1_values = options, .param1_values_len = ARRAY_SIZE(options),
};
static const struct behavior_parameter_metadata metadata = {.sets = &params, .sets_len = 1};
#endif

static const struct behavior_driver_api api = {
    .binding_pressed = pressed,
    .binding_released = released,
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
    .parameter_metadata = &metadata,
#endif
};

BEHAVIOR_DT_INST_DEFINE(0, init, NULL, NULL, NULL, POST_KERNEL,
                        CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &api);
