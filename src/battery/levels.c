#define DT_DRV_COMPAT zmk_behavior_battery_print

#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/services/bas.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/atomic.h>
#include <zmk/split/transport/central.h>
#include <zmk/workqueue.h>
#include "battery.h"

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

BUILD_ASSERT(CONFIG_ZMK_SPLIT_BLE_CENTRAL_PERIPHERALS == 1, "Expected one right half");
BUILD_ASSERT(IS_ENABLED(CONFIG_ZMK_SPLIT_BLE_CENTRAL_BATTERY_LEVEL_FETCHING));
BUILD_ASSERT(IS_ENABLED(CONFIG_ZMK_BATTERY_REPORTING) && IS_ENABLED(CONFIG_BT_BAS));

static atomic_t left = ATOMIC_INIT(BATTERY_UNKNOWN);
static atomic_t right = ATOMIC_INIT(BATTERY_UNKNOWN);

struct battery_levels battery_snapshot(void) {
    return (struct battery_levels){.left = atomic_get(&left), .right = atomic_get(&right)};
}

uint8_t __real_bt_bas_get_battery_level(void);
int __real_bt_bas_set_battery_level(uint8_t level);

static void publish_ble(struct k_work *work) {
    struct battery_levels levels = battery_snapshot();
    uint8_t level = DT_INST_ENUM_HAS_VALUE(0, ble_mode, MINIMUM) ? battery_minimum(levels)
                                                               : levels.left;
    if (level == BATTERY_UNKNOWN || level == __real_bt_bas_get_battery_level()) {
        return;
    }
    int err = __real_bt_bas_set_battery_level(level);
    if (err) {
        LOG_WRN("Battery notification failed: %d", err);
    }
}

static K_WORK_DEFINE(ble_work, publish_ble);

static void update_level(atomic_t *side, uint8_t value) {
    if (atomic_set(side, value) != value) {
        // Serialize both halves' notifications outside the Bluetooth callbacks.
        k_work_submit_to_queue(zmk_workqueue_lowprio_work_q(), &ble_work);
    }
}

// ZMK v0.3 compares each local sample with the BAS getter before calling the
// setter. Comparing with the minimum would miss a local change to that value.
// The initial sentinel also forces a first sample of 0 or 100 to be recorded.
uint8_t __wrap_bt_bas_get_battery_level(void) { return atomic_get(&left); }

int __wrap_bt_bas_set_battery_level(uint8_t level) {
    if (level > 100) {
        return -EINVAL;
    }
    update_level(&left, level);
    return 0;
}

// Invalidate even if ZMK's peripheral event queue was full on disconnect.
static void disconnected(struct bt_conn *conn, uint8_t reason) {
    struct bt_conn_info info;
    if (!bt_conn_get_info(conn, &info) && info.role == BT_CONN_ROLE_CENTRAL) {
        update_level(&right, BATTERY_UNKNOWN);
    }
}

BT_CONN_CB_DEFINE(battery_connection) = {.disconnected = disconnected};

int __real_zmk_split_transport_central_peripheral_event_handler(
    const struct zmk_split_transport_central *transport, uint8_t source,
    struct zmk_split_transport_peripheral_event event);

int __wrap_zmk_split_transport_central_peripheral_event_handler(
    const struct zmk_split_transport_central *transport, uint8_t source,
    struct zmk_split_transport_peripheral_event event) {
    if (event.type == ZMK_SPLIT_TRANSPORT_PERIPHERAL_EVENT_TYPE_BATTERY_EVENT) {
        // v0.3 also queues a zero on host disconnect with an invalid slot.
        // Filter it before ZMK indexes peripheral_battery_levels[source].
        if (source != 0) {
            return -EINVAL;
        }
        uint8_t level = event.data.battery_event.level;
        bool connected = transport->api->get_status().connections ==
                         ZMK_SPLIT_TRANSPORT_CONNECTIONS_STATUS_ALL_CONNECTED;
        update_level(&right, connected && level <= 100 ? level : BATTERY_UNKNOWN);
    }
    return __real_zmk_split_transport_central_peripheral_event_handler(transport, source, event);
}
