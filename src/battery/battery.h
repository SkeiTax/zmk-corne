#pragma once

#include <stdint.h>

enum battery_mode {
    BATTERY_LEFT_ONLY,
    BATTERY_RIGHT_ONLY,
    BATTERY_BOTH,
    BATTERY_MINIMUM,
};

enum {
    BATTERY_LEFT_ID = 5,
    BATTERY_RIGHT_ID = 6,
    BATTERY_UNKNOWN = UINT8_MAX,
    BATTERY_TEXT_SIZE = sizeof("100% 100%"),
};

struct battery_levels {
    uint8_t left;
    uint8_t right;
};

struct battery_levels battery_snapshot(void);

static inline uint8_t battery_minimum(struct battery_levels levels) {
    // Unknown sorts after every valid percentage, including a real 0%.
    return levels.right < levels.left ? levels.right : levels.left;
}

static inline uint8_t battery_value(enum battery_mode mode, struct battery_levels levels,
                                    uint8_t id) {
    if (id == BATTERY_RIGHT_ID && (mode == BATTERY_RIGHT_ONLY || mode == BATTERY_BOTH)) {
        return levels.right;
    }
    if (id == BATTERY_LEFT_ID && mode != BATTERY_RIGHT_ONLY) {
        return mode == BATTERY_MINIMUM ? battery_minimum(levels) : levels.left;
    }
    return BATTERY_UNKNOWN;
}

static inline char *battery_field(char *out, uint8_t level) {
    if (level > 100) {
        *out++ = '-';
        *out++ = '-';
        return out;
    }
    if (level == 100) {
        *out++ = '1';
    }
    if (level >= 10) {
        *out++ = '0' + level / 10 % 10;
    }
    *out++ = '0' + level % 10;
    *out++ = '%';
    return out;
}

static inline void battery_text(char out[BATTERY_TEXT_SIZE], struct battery_levels levels) {
    char *next = battery_field(out, levels.left);
    *next++ = ' ';
    *battery_field(next, levels.right) = '\0';
}
