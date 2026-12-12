#include "authored_clock.h"

static AuthoredClockSlot* slot_for(AuthoredClock* clock, n64ptr key) {
    AuthoredClockSlot* slot = &clock->slots[(key >> 2) % AUTHORED_CLOCK_SLOTS];
    if (slot->key != key) {
        slot->key = key;
        slot->gen = 0;
        slot->credit = 1.0f;
        slot->tick = 0;
    }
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
