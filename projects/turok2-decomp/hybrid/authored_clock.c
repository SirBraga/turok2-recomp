#include "authored_clock.h"

enum { PROBE = 16, STALE_GENS = 8 };

static void claim(AuthoredClockSlot* slot, n64ptr key) {
    slot->key = key;
    slot->gen = 0;
    slot->credit = 1.0f;
    slot->tick = 0;
}

/* Linear probing, so objects that share a hash bucket keep their own credit instead of
 * resetting each other every update (a reset slot ticks at once). */
static AuthoredClockSlot* slot_for(AuthoredClock* clock, n64ptr key) {
    const uint32_t now = turok2_update_gen();
    const uint32_t start = (uint32_t)(key >> 2) * 2654435761u;
    AuthoredClockSlot* free_slot = NULL;
    AuthoredClockSlot* oldest = NULL;
    for (uint32_t n = 0; n < PROBE; n++) {
        AuthoredClockSlot* slot = &clock->slots[(start + n) % AUTHORED_CLOCK_SLOTS];
        if (slot->key == key) {
            return slot;
        }
        if (free_slot == NULL && (slot->key == 0 || now - slot->gen > STALE_GENS)) {
            free_slot = slot;
        }
        if (oldest == NULL || (now - slot->gen) > (now - oldest->gen)) {
            oldest = slot;
        }
    }
    AuthoredClockSlot* slot = free_slot != NULL ? free_slot : oldest;
    claim(slot, key);
    return slot;
}

int authored_clock_tick(AuthoredClock* clock, uint8_t* rdram, n64ptr key) {
    AuthoredClockSlot* slot = slot_for(clock, key);
    const uint32_t gen = turok2_update_gen();
    if (slot->gen == gen) {
        return slot->tick;
    }
    slot->gen = gen;
    const float scale = turok2_visual_step_scale(rdram);
    if (scale >= 1.0f || scale <= 0.0f) {
        slot->tick = scale > 0.0f;
        slot->credit = 1.0f;
        return slot->tick;
    }
    slot->credit += scale;
    slot->tick = slot->credit >= 1.0f;
    if (slot->tick) {
        slot->credit -= 1.0f;
    }
    return slot->tick;
}
