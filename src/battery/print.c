#define DT_DRV_COMPAT zmk_behavior_battery_print

#include <drivers/behavior.h>
#include <zmk/events/endpoint_changed.h>
#include <zmk/events/keycode_state_changed.h>
#include <zmk/events/position_state_changed.h>
#include <zmk/hid.h>
#include "battery.h"

static char text[BATTERY_TEXT_SIZE];
static size_t cursor;
static K_MUTEX_DEFINE(print_lock);
static void print_step(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(print_work, print_step);

static uint32_t key_for(char ch) {
    switch (ch) {
    case ' ':
        return SPACE;
    case '-':
        return MINUS;
    case '%':
        return PERCENT;
    case '0':
        return N0;
    default:
        return N1 + (ch - '1');
    }
}

static bool keyboard_busy(void) {
    const struct zmk_hid_keyboard_report_body *kb = &zmk_hid_get_keyboard_report()->body;
    return memcmp(kb, &(struct zmk_hid_keyboard_report_body){0}, sizeof(*kb)) != 0;
}

static void print_step(struct k_work *work) {
    k_mutex_lock(&print_lock, K_FOREVER);
    if (text[cursor] && !keyboard_busy()) {
        // Keep press and release together so cancellation never leaves a key down.
        uint32_t key = key_for(text[cursor++]);
        raise_zmk_keycode_state_changed_from_encoded(key, true, k_uptime_get());
        raise_zmk_keycode_state_changed_from_encoded(key, false, k_uptime_get());
        if (text[cursor]) {
            k_work_reschedule(&print_work, K_MSEC(15));
        }
    }
    k_mutex_unlock(&print_lock);
}

static int cancel_print(const zmk_event_t *eh) {
    const struct zmk_position_state_changed *pos = as_zmk_position_state_changed(eh);
    if (!pos || pos->state) {
        k_mutex_lock(&print_lock, K_FOREVER);
        text[cursor] = '\0';
        k_work_cancel_delayable(&print_work);
        k_mutex_unlock(&print_lock);
    }
    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(battery_print, cancel_print);
ZMK_SUBSCRIPTION(battery_print, zmk_position_state_changed);
ZMK_SUBSCRIPTION(battery_print, zmk_endpoint_changed);

static int pressed(struct zmk_behavior_binding *binding, struct zmk_behavior_binding_event event) {
    k_mutex_lock(&print_lock, K_FOREVER);
    if (!keyboard_busy()) {
        battery_text(text, battery_snapshot());
        cursor = 0;
        k_work_reschedule(&print_work, K_NO_WAIT);
    }
    k_mutex_unlock(&print_lock);
    return ZMK_BEHAVIOR_OPAQUE;
}

static int released(struct zmk_behavior_binding *binding, struct zmk_behavior_binding_event event) {
    return ZMK_BEHAVIOR_OPAQUE;
}

static const struct behavior_driver_api api = {
    .binding_pressed = pressed,
    .binding_released = released,
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
    .get_parameter_metadata = zmk_behavior_get_empty_param_metadata,
#endif
};

BEHAVIOR_DT_INST_DEFINE(0, NULL, NULL, NULL, NULL, POST_KERNEL,
                        CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &api);
