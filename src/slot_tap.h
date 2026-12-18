#pragma once

#include <stdbool.h>
#include <stdint.h>

// Selection is immediate. Only the second press needs to check the time window.
struct dm_slot_tap {
    int64_t pressed_at;
    uint32_t position;
    uint8_t slot;
    enum { DM_TAP_IDLE, DM_TAP_PRESSED, DM_TAP_RELEASED } state;
};

static inline void dm_tap_cancel(struct dm_slot_tap *tap) {
    tap->state = DM_TAP_IDLE;
}

static inline bool dm_tap_press(struct dm_slot_tap *tap, uint8_t slot, uint32_t position,
                                int64_t now, uint16_t term_ms) {
    if (tap->state == DM_TAP_RELEASED && tap->slot == slot && tap->position == position &&
        now >= tap->pressed_at && now - tap->pressed_at <= term_ms) {
        dm_tap_cancel(tap);
        return true;
    }
    *tap = (struct dm_slot_tap){
        .pressed_at = now, .position = position, .slot = slot, .state = DM_TAP_PRESSED};
    return false;
}

static inline void dm_tap_release(struct dm_slot_tap *tap, uint8_t slot, uint32_t position) {
    if (tap->state == DM_TAP_PRESSED && tap->slot == slot && tap->position == position) {
        tap->state = DM_TAP_RELEASED;
    }
}
