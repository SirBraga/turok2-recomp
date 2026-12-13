#ifndef TUROK2_HYBRID_AUTHORED_CLOCK_H
#define TUROK2_HYBRID_AUTHORED_CLOCK_H

#include "n64mem.h"

#define AUTHORED_CLOCK_SLOTS 1024

typedef struct AuthoredClockSlot {
    n64ptr key;
    uint32_t gen;
    float credit;
    int tick;
} AuthoredClockSlot;

typedef struct AuthoredClock {
    AuthoredClockSlot slots[AUTHORED_CLOCK_SLOTS];
} AuthoredClock;

float turok2_visual_step_scale(uint8_t* rdram);
uint32_t turok2_update_gen(void);

int authored_clock_tick(AuthoredClock* clock, uint8_t* rdram, n64ptr key);

#endif
