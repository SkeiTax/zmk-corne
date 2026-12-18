#include "sequence.h"
#include "slot_tap.h"
#include <assert.h>
#include <stdio.h>

enum { A_KEY = 4, ONE = 30, ENTER_KEY = 40, UP_ARROW = 82, SHIFT = 225, GUI = 227 };

static void key(struct dm_recorder *rec, uint16_t usage, uint8_t flags, int64_t time) {
    dm_record(rec, (struct dm_event){.usage = usage, .flags = flags}, time);
}

static void test_fixed_chord(void) {
    struct dm_recorder rec = {.sequence.version = DM_VERSION};
    key(&rec, SHIFT, DM_DOWN, 0);
    key(&rec, ONE, DM_DOWN, 49);
    key(&rec, ONE, 0, 60);
    key(&rec, SHIFT, 0, 120);
    dm_finish(&rec, 200);
    struct dm_sequence *seq = &rec.sequence;
    assert(seq->count == 4 && dm_validate_and_upgrade(seq, dm_size(seq)));
    const uint16_t expected[] = {SHIFT, ONE, ONE, SHIFT};
    for (int i = 0; i < 4; i++) {
        assert(seq->events[i].usage == expected[i]);
        assert(seq->events[i].flags == (i < 2 ? DM_DOWN : 0));
        assert(seq->events[i].delay_ms == 0);
        if (i > 0) {
            assert(dm_next_delay(seq, i, 5, 23) == 5);
            assert(dm_next_delay(seq, i, 10, 23) == 10);
            assert(dm_next_delay(seq, i, 50, 23) == 50);
        }
    }
    assert(dm_next_delay(seq, 0, 10, 23) == 23);
    assert(dm_next_delay(seq, 0, 10, 0) == 0);

    // Interrupt replay while both Shift and 1 are down.
    struct dm_held held = {0};
    assert(dm_track(&held, seq, 0));
    assert(dm_track(&held, seq, 1));
    struct dm_event up = dm_release_last(&held, seq);
    assert(up.usage == ONE && !up.flags);
    up = dm_release_last(&held, seq);
    assert(up.usage == SHIFT && !up.flags && !held.count);
}

static void test_raw_taps(void) {
    struct dm_recorder rec = {.sequence = {.version = DM_VERSION, .flags = DM_SLOT_RAW}};
    key(&rec, GUI, 0, 200);
    key(&rec, GUI, DM_DOWN, 280);
    key(&rec, GUI, 0, 320);
    key(&rec, UP_ARROW, DM_DOWN, 490);
    key(&rec, UP_ARROW, 0, 490);
    key(&rec, ENTER_KEY, DM_DOWN, 80000);
    dm_finish(&rec, 80070);
    const uint16_t gaps[] = {0, 40, 170, 0, UINT16_MAX, 70};
    const uint16_t usages[] = {GUI, GUI, UP_ARROW, UP_ARROW, ENTER_KEY, ENTER_KEY};
    assert(rec.sequence.count == 6 && dm_validate_and_upgrade(&rec.sequence, dm_size(&rec.sequence)));
    for (int i = 0; i < 6; i++) {
        assert(rec.sequence.events[i].usage == usages[i]);
        assert(rec.sequence.events[i].delay_ms == gaps[i]);
        assert(rec.sequence.events[i].flags == (i % 2 ? 0 : DM_DOWN));
        assert(dm_next_delay(&rec.sequence, i, 50, 17) == (i ? gaps[i] : 17));
    }
}

static void test_overlap_and_storage(void) {
    struct dm_recorder rec = {.sequence.version = DM_VERSION};
    struct dm_sequence *seq = &rec.sequence;
    dm_record(&rec, (struct dm_event){.usage = A_KEY, .mods = 2, .flags = DM_DOWN}, 1);
    key(&rec, A_KEY, DM_DOWN | DM_CONSUMER, 2);
    key(&rec, SHIFT, DM_DOWN, 3);
    key(&rec, A_KEY, 0, 4);
    dm_finish(&rec, 5);
    assert(seq->count == 6 && seq->events[3].mods == 2);
    assert(seq->events[4].usage == SHIFT && !seq->events[4].flags);
    assert(seq->events[5].flags == DM_CONSUMER);
    seq->flags = DM_SLOT_LOCKED;
    assert(dm_validate_and_upgrade(seq, dm_size(seq)));
    assert(!dm_validate_and_upgrade(seq, dm_size(seq) - 1));
    seq->events[3].mods = 1;
    assert(!dm_validate_and_upgrade(seq, dm_size(seq)));
    seq->events[3].mods = 2;
    seq->count--;
    assert(!dm_validate_and_upgrade(seq, dm_size(seq)));
    seq->count = UINT16_MAX;
    assert(!dm_validate_and_upgrade(seq, dm_size(seq)));
}

static void test_capacity(void) {
    for (int held = 0; held <= 128; held++) {
        struct dm_recorder rec = {.sequence.version = DM_VERSION};
        for (int i = 0; i < 128; i++) {
            key(&rec, i + 1, DM_DOWN, 10);
            if (i >= held) {
                key(&rec, i + 1, 0, 15);
            }
        }
        key(&rec, GUI, DM_DOWN, 20);
        key(&rec, GUI, 0, 21);
        dm_finish(&rec, 22);
        assert(rec.sequence.count == 256 && !rec.held.count);
        assert(dm_validate_and_upgrade(&rec.sequence, dm_size(&rec.sequence)));
        assert(rec.sequence.events[255].usage == (held ? 1 : 128));
    }
}

static void test_repeated_modifier(void) {
    struct dm_recorder rec = {.sequence.version = DM_VERSION};
    struct dm_event chord = {.usage = SHIFT, .flags = DM_DOWN, .mods = 1};
    dm_record(&rec, chord, 10);
    key(&rec, SHIFT, DM_DOWN, 20);
    chord.flags = 0;
    dm_record(&rec, chord, 30);
    dm_finish(&rec, 40);
    assert(rec.sequence.events[2].mods == 1);
    assert(rec.sequence.events[3].mods == 0);
    assert(dm_validate_and_upgrade(&rec.sequence, dm_size(&rec.sequence)));
}

static void test_storage_versions(void) {
    struct dm_sequence seq = {
        .version = 1, .flags = 1, .count = 4,
        .events = {
            {.usage = SHIFT, .flags = DM_DOWN},
            {.usage = ONE, .flags = DM_DOWN, .delay_ms = 5},
            {.usage = ONE, .delay_ms = 5},
            {.usage = SHIFT, .delay_ms = 5},
        },
    };
    assert(dm_size(&seq) == 28);
    assert(dm_validate_and_upgrade(&seq, 28));
    assert(seq.version == DM_VERSION && seq.flags == DM_SLOT_LOCKED);
    assert(dm_next_delay(&seq, 2, 50, 3) == 50);

    // A single different interval anywhere identifies a v1 raw recording.
    seq.version = 1;
    seq.events[3].delay_ms = 17;
    assert(dm_validate_and_upgrade(&seq, 28));
    assert(seq.version == DM_VERSION && seq.flags == (DM_SLOT_LOCKED | DM_SLOT_RAW));
    assert(dm_next_delay(&seq, 1, 50, 3) == 5);
    assert(dm_next_delay(&seq, 3, 50, 3) == 17);

    // A v2 raw recording stays raw even if all gaps happen to be 5 ms.
    seq.events[3].delay_ms = 5;
    assert(dm_validate_and_upgrade(&seq, 28));
    assert(dm_next_delay(&seq, 3, 50, 3) == 5);
    seq.version = 1;
    assert(!dm_validate_and_upgrade(&seq, 28)); // Unknown lock value for v1.
    seq.version = DM_VERSION;
    seq.flags = 4;
    assert(!dm_validate_and_upgrade(&seq, 28));
    seq.flags = 0;
    seq.version = 99;
    assert(!dm_validate_and_upgrade(&seq, 28));
}

static void test_slot_taps(void) {
    struct dm_slot_tap tap = {0};
    assert(!dm_tap_press(&tap, 0, 1, 0, 200));
    dm_tap_release(&tap, 0, 1);
    assert(dm_tap_press(&tap, 0, 1, 200, 200));
    dm_tap_release(&tap, 0, 1);
    assert(!dm_tap_press(&tap, 0, 1, 250, 200)); // Third tap starts a new pair.
    dm_tap_release(&tap, 0, 1);
    assert(!dm_tap_press(&tap, 0, 1, 451, 200)); // 201 ms, outside the window.
    dm_tap_release(&tap, 0, 1);
    assert(dm_tap_press(&tap, 0, 1, 500, 50));

    assert(!dm_tap_press(&tap, 7, 8, 600, 200));
    dm_tap_release(&tap, 0, 1);
    assert(!dm_tap_press(&tap, 7, 8, 610, 200)); // No matching release.
    dm_tap_release(&tap, 7, 8);
    assert(!dm_tap_press(&tap, 7, 9, 620, 200)); // Same slot on another key.
    dm_tap_release(&tap, 7, 9);
    assert(!dm_tap_press(&tap, 6, 9, 630, 200));
    dm_tap_release(&tap, 6, 9);
    dm_tap_cancel(&tap);
    assert(!dm_tap_press(&tap, 6, 9, 640, 200));
}

int main(void) {
    test_fixed_chord();
    test_raw_taps();
    test_overlap_and_storage();
    test_capacity();
    test_repeated_modifier();
    test_storage_versions();
    test_slot_taps();
    puts("Dynamic macro tests passed");
    return 0;
}
