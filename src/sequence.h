#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DM_SLOTS 8
#define DM_MAX_PRESSES 128
#define DM_VERSION 2
#define DM_SLOT_LOCKED 1
#define DM_SLOT_RAW 2
#define DM_DOWN 1
#define DM_CONSUMER 2

// Stored as one variable-length settings value, including only used events.
struct dm_event {
    uint16_t usage;
    uint16_t delay_ms;
    uint8_t mods;
    uint8_t flags;
};

struct dm_sequence {
    uint8_t version;
    uint8_t flags;
    uint16_t count;
    struct dm_event events[2 * DM_MAX_PRESSES];
};

// Indices of unmatched key-down events, in press order.
struct dm_held {
    uint8_t count;
    uint8_t indices[DM_MAX_PRESSES];
};

struct dm_recorder {
    struct dm_sequence sequence;
    struct dm_held held;
    int64_t last_ms;
};

size_t dm_size(const struct dm_sequence *seq);
bool dm_validate_and_upgrade(struct dm_sequence *seq, size_t size);
uint16_t dm_next_delay(const struct dm_sequence *seq, uint16_t next, uint16_t interval_ms,
                       uint16_t repeat_delay_ms);
const struct dm_event *dm_track(struct dm_held *held, const struct dm_sequence *seq, uint16_t index);
struct dm_event dm_release_last(struct dm_held *held, const struct dm_sequence *seq);
void dm_record(struct dm_recorder *rec, struct dm_event event, int64_t now);
void dm_finish(struct dm_recorder *rec, int64_t now);
