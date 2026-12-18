#include "sequence.h"
#include <string.h>

_Static_assert(sizeof(struct dm_event) == 6, "Unexpected settings format");
_Static_assert(offsetof(struct dm_sequence, events) == 4, "Unexpected settings header");
_Static_assert(2 * DM_MAX_PRESSES <= UINT8_MAX + 1, "Event indices must fit in a byte");

size_t dm_size(const struct dm_sequence *seq) {
    return offsetof(struct dm_sequence, events) + seq->count * sizeof(struct dm_event);
}

const struct dm_event *dm_track(struct dm_held *held, const struct dm_sequence *seq, uint16_t index) {
    const struct dm_event *event = &seq->events[index];
    if (event->flags & DM_DOWN) {
        // Two events per completed press and one per key still held.
        if (index + held->count >= 2 * DM_MAX_PRESSES) {
            return NULL;
        }
        held->indices[held->count++] = index;
        return event;
    }

    // Prefer exact matches for overlapping presses of the same key. Caps
    // Word can add implicit modifiers only on press, so allow a fallback.
    int match = -1;
    for (int i = held->count - 1; i >= 0; i--) {
        const struct dm_event *down = &seq->events[held->indices[i]];
        if (down->usage == event->usage && down->flags == (event->flags | DM_DOWN)) {
            if (down->mods == event->mods) {
                match = i;
                break;
            }
            if (match < 0) {
                match = i;
            }
        }
    }
    if (match < 0) {
        return NULL;
    }
    const struct dm_event *down = &seq->events[held->indices[match]];
    held->count--;
    memmove(&held->indices[match], &held->indices[match + 1], held->count - match);
    return down;
}

bool dm_validate_and_upgrade(struct dm_sequence *seq, size_t size) {
    // In v1 the second byte was just the lock bit. Only v2 stores the timing mode.
    bool legacy = seq->version == 1;
    uint8_t allowed = legacy ? DM_SLOT_LOCKED : (DM_SLOT_LOCKED | DM_SLOT_RAW);
    if ((!legacy && seq->version != DM_VERSION) || (seq->flags & ~allowed) ||
        seq->count > 2 * DM_MAX_PRESSES || size != dm_size(seq)) {
        return false;
    }
    bool legacy_raw = false;
    struct dm_held held = {0};
    for (uint16_t i = 0; i < seq->count; i++) {
        const struct dm_event *event = &seq->events[i];
        const struct dm_event *down = dm_track(&held, seq, i);
        if (event->flags & ~(DM_CONSUMER | DM_DOWN) ||
            event->usage > ((event->flags & DM_CONSUMER) ? 0xfff : 0xff) ||
            !down || down->mods != event->mods) {
            return false;
        }
        if (legacy && i > 0 && event->delay_ms != 5) {
            legacy_raw = true;
        }
    }
    if (held.count) {
        return false;
    }
    if (legacy_raw) {
        seq->flags |= DM_SLOT_RAW;
    }
    seq->version = DM_VERSION;
    return true;
}

// Called only after an event. Index zero starts another repetition.
uint16_t dm_next_delay(const struct dm_sequence *seq, uint16_t next, uint16_t interval_ms,
                       uint16_t repeat_delay_ms) {
    if (next == 0) {
        return repeat_delay_ms;
    }
    return (seq->flags & DM_SLOT_RAW) ? seq->events[next].delay_ms : interval_ms;
}

static void append(struct dm_recorder *rec, struct dm_event event, int64_t now) {
    event.delay_ms = 0;
    if ((rec->sequence.flags & DM_SLOT_RAW) && rec->sequence.count) {
        int64_t gap = now - rec->last_ms;
        event.delay_ms = gap > UINT16_MAX ? UINT16_MAX : gap;
    }
    rec->last_ms = now;
    rec->sequence.events[rec->sequence.count++] = event;
}

void dm_record(struct dm_recorder *rec, struct dm_event event, int64_t now) {
    struct dm_sequence *seq = &rec->sequence;
    if (seq->count == 2 * DM_MAX_PRESSES) {
        return;
    }
    seq->events[seq->count] = event;
    const struct dm_event *down = dm_track(&rec->held, seq, seq->count);
    if (!down) {
        // Ignore extra downs after the limit, but keep accepting releases.
        return;
    }
    event.mods = down->mods;
    append(rec, event, now);
}

struct dm_event dm_release_last(struct dm_held *held, const struct dm_sequence *seq) {
    struct dm_event up = seq->events[held->indices[--held->count]];
    up.flags &= ~DM_DOWN;
    return up;
}

void dm_finish(struct dm_recorder *rec, int64_t now) {
    while (rec->held.count) {
        append(rec, dm_release_last(&rec->held, &rec->sequence), now);
    }
}
