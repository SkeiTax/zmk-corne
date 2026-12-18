#define DT_DRV_COMPAT zmk_behavior_battery_print

#include <zephyr/logging/log.h>
#include <zmk/hid.h>
#include "battery.h"

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

#define MODE UTIL_CAT(BATTERY_, DT_INST_STRING_TOKEN(0, hid_mode))
#define FEATURE_TYPE 0x03

// Extend the existing keyboard application only on USB. A standalone battery
// interface with no input keys is discarded by older Linux HID drivers.
static const uint8_t keyboard_start[] = {
    HID_USAGE_PAGE(HID_USAGE_GEN_DESKTOP),
    HID_USAGE(HID_USAGE_GD_KEYBOARD),
    HID_COLLECTION(HID_COLLECTION_APPLICATION),
};

#define BATTERY_FEATURE(id)                                                                        \
    HID_REPORT_ID(id), HID_USAGE(HID_USAGE_GDV_BATTERY_STRENGTH),                                  \
        HID_FEATURE(ZMK_HID_MAIN_VAL_VAR | ZMK_HID_MAIN_VAL_VOL)

static const uint8_t features[] = {
    HID_PUSH,
    HID_USAGE_PAGE(HID_USAGE_GDV),
    HID_LOGICAL_MIN8(0),
    HID_LOGICAL_MAX8(100),
    HID_REPORT_SIZE(8),
    HID_REPORT_COUNT(1),
    // Older Linux kernels use the first battery they find. Prefer the wireless half.
#if DT_INST_ENUM_HAS_VALUE(0, hid_mode, BOTH) || DT_INST_ENUM_HAS_VALUE(0, hid_mode, RIGHT_ONLY)
    BATTERY_FEATURE(BATTERY_RIGHT_ID),
#endif
#if !DT_INST_ENUM_HAS_VALUE(0, hid_mode, RIGHT_ONLY)
    BATTERY_FEATURE(BATTERY_LEFT_ID),
#endif
    HID_POP,
};

static hid_cb_t original_get_report;

static int get_report(const struct device *dev, struct usb_setup_packet *setup, int32_t *len,
                      uint8_t **data) {
    uint8_t id = setup->wValue & 0xff;
    if ((setup->wValue >> 8) != FEATURE_TYPE || (id != BATTERY_LEFT_ID && id != BATTERY_RIGHT_ID)) {
        return original_get_report(dev, setup, len, data);
    }

    uint8_t level = battery_value(MODE, battery_snapshot(), id);
    if (level == BATTERY_UNKNOWN) {
        return -ENODATA;
    }
    // EP0 requests are serialized. Keep the reply alive after the callback returns.
    static uint8_t reply[2];
    reply[0] = id;
    reply[1] = level;
    *data = reply;
    *len = MIN(setup->wLength, sizeof(reply));
    return 0;
}

void __real_usb_hid_register_device(const struct device *dev, const uint8_t *desc, size_t size,
                                    const struct hid_ops *ops);

void __wrap_usb_hid_register_device(const struct device *dev, const uint8_t *desc, size_t size,
                                    const struct hid_ops *ops) {
    static uint8_t extended[sizeof(zmk_hid_report_desc) + sizeof(features)];
    static struct hid_ops extended_ops;
    const size_t start = sizeof(keyboard_start);
    if (size != sizeof(zmk_hid_report_desc) || memcmp(desc, keyboard_start, start) ||
        !ops || !ops->get_report || original_get_report) {
        LOG_WRN("Skipping battery features for unexpected HID descriptor");
        __real_usb_hid_register_device(dev, desc, size, ops);
        return;
    }

    memcpy(extended, desc, start);
    memcpy(extended + start, features, sizeof(features));
    memcpy(extended + start + sizeof(features), desc + start, size - start);
    original_get_report = ops->get_report;
    extended_ops = *ops;
    extended_ops.get_report = get_report;
    __real_usb_hid_register_device(dev, extended, sizeof(extended), &extended_ops);
}
