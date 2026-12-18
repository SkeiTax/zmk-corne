#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "battery/battery.h"

static void check_levels(uint8_t left, uint8_t right, uint8_t minimum, const char *expected) {
    struct battery_levels levels = {left, right};
    char text[BATTERY_TEXT_SIZE];
    battery_text(text, levels);
    assert(strcmp(text, expected) == 0);
    assert(battery_minimum(levels) == minimum);

    assert(battery_value(BATTERY_BOTH, levels, 5) == left);
    assert(battery_value(BATTERY_BOTH, levels, 6) == right);
    assert(battery_value(BATTERY_LEFT_ONLY, levels, 5) == left);
    assert(battery_value(BATTERY_LEFT_ONLY, levels, 6) == BATTERY_UNKNOWN);
    assert(battery_value(BATTERY_RIGHT_ONLY, levels, 5) == BATTERY_UNKNOWN);
    assert(battery_value(BATTERY_RIGHT_ONLY, levels, 6) == right);
    assert(battery_value(BATTERY_MINIMUM, levels, 5) == minimum);
    assert(battery_value(BATTERY_MINIMUM, levels, 6) == BATTERY_UNKNOWN);
    assert(battery_value(BATTERY_BOTH, levels, 1) == BATTERY_UNKNOWN);
}

int main(void) {
    check_levels(100, 9, 9, "100% 9%");
    check_levels(9, 9, 9, "9% 9%");
    check_levels(9, 80, 9, "9% 80%");
    check_levels(100, 64, 64, "100% 64%");
    check_levels(100, 100, 100, "100% 100%");
    check_levels(5, 10, 5, "5% 10%");
    check_levels(0, 99, 0, "0% 99%");
    check_levels(19, 0, 0, "19% 0%");
    check_levels(100, BATTERY_UNKNOWN, 100, "100% --");
    check_levels(BATTERY_UNKNOWN, 8, 8, "-- 8%");
    check_levels(BATTERY_UNKNOWN, BATTERY_UNKNOWN, BATTERY_UNKNOWN, "-- --");
    puts("Battery fields and all four HID modes passed");
    return 0;
}
