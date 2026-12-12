#include "authored_clock.h"

void func_002323E0_recomp(uint8_t* rdram, recomp_context* ctx);
void func_00232934_recomp(uint8_t* rdram, recomp_context* ctx);

static AuthoredClock g_particle_clock;

static int particle_authored_tick(uint8_t* rdram, recomp_context* ctx) {
    return authored_clock_tick(&g_particle_clock, rdram, n64_arg(ctx, 0));
}

static void particle_fire_update_event(uint8_t* rdram, recomp_context* ctx) {
    if (particle_authored_tick(rdram, ctx)) {
        func_002323E0_recomp(rdram, ctx);
    }
}

static void particle_spawn_along_path(uint8_t* rdram, recomp_context* ctx) {
    if (particle_authored_tick(rdram, ctx)) {
        func_00232934_recomp(rdram, ctx);
    }
}

HYBRID_REPLACE(002323E0, particle_fire_update_event)
HYBRID_REPLACE(00232934, particle_spawn_along_path)
