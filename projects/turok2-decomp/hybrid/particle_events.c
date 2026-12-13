#include <stdio.h>
#include <stdlib.h>
#include "authored_clock.h"

void func_002323E0_recomp(uint8_t* rdram, recomp_context* ctx);
void func_00232934_recomp(uint8_t* rdram, recomp_context* ctx);

enum {
    FRAME_INCREMENT = 0x800B6D28,
    PARTICLE_EFFECT = 0xF8,
    PARTICLE_AGE = 0x11C,
    EFFECT_PARAMS = 0x38,
    PARAMS_TRAIL_COUNT = 0x0C,
    TRAIL_SLOTS = 256,
};

static AuthoredClock g_particle_clock;

static int particle_authored_tick(uint8_t* rdram, recomp_context* ctx) {
    return authored_clock_tick(&g_particle_clock, rdram, n64_arg(ctx, 0));
}

static float load_f32(uint8_t* rdram, n64ptr addr);

// TUROK2_PARTICLE_TRACE=1 logs the first Updates of each particle: type,
// age, position, speed and the frame increment, to measure travel per Update.
static void trace_particle(uint8_t* rdram, n64ptr particle) {
    static int enabled = -1;
    static unsigned lines;
    if (enabled < 0) {
        enabled = getenv("TUROK2_PARTICLE_TRACE") != NULL;
    }
    if (!enabled || lines > 20000 || !turok2_n64_in_ram(particle)) {
        return;
    }
    const float age = load_f32(rdram, particle + PARTICLE_AGE);
    const float increment = load_f32(rdram, FRAME_INCREMENT);
    if (!(age <= increment * 12.5f)) {
        return;
    }
    const float vx = load_f32(rdram, particle + 0x18);
    const float vy = load_f32(rdram, particle + 0x1C);
    const float vz = load_f32(rdram, particle + 0x20);
    lines++;
    fprintf(stderr, "[ptrace] gen=%u p=%08X type=%u age=%.3f inc=%.4f pos=%.1f,%.1f,%.1f vel=%.1f,%.1f,%.1f\n",
            turok2_update_gen(), particle, (unsigned)n64_load_u16(rdram, particle + 2), age, increment,
            load_f32(rdram, particle + 4), load_f32(rdram, particle + 8), load_f32(rdram, particle + 12),
            vx, vy, vz);
}

static void particle_fire_update_event(uint8_t* rdram, recomp_context* ctx) {
    trace_particle(rdram, n64_arg(ctx, 0));
    if (particle_authored_tick(rdram, ctx)) {
        func_002323E0_recomp(rdram, ctx);
    }
}

static float load_f32(uint8_t* rdram, n64ptr addr) {
    union { uint32_t u; float f; } value;
    value.u = n64_load_u32(rdram, addr);
    return value.f;
}

typedef struct TrailCredit {
    n64ptr particle;
    float credit;
} TrailCredit;

static TrailCredit g_trail[TRAIL_SLOTS];

// Each Update spawns its share of the authored per-step trail copies along
// the segment it covered, so the trail is laid every 120 Hz Update with the
// same copies per second and the same spacing as the 30 Hz original.
static int trail_copies_now(uint8_t* rdram, n64ptr particle, int authored_count) {
    const float scale = turok2_visual_step_scale(rdram);
    if (scale <= 0.0f || scale >= 1.0f) {
        return authored_count;
    }
    TrailCredit* slot = &g_trail[(particle >> 2) % TRAIL_SLOTS];
    const float increment = load_f32(rdram, FRAME_INCREMENT);
    const float age = load_f32(rdram, particle + PARTICLE_AGE);
    if (slot->particle != particle || !(age > increment * 1.5f)) {
        slot->particle = particle;
        slot->credit = 0.5f;
    }
    slot->credit += (float)authored_count * scale;
    const int copies = (int)slot->credit;
    slot->credit -= (float)copies;
    return copies;
}

static void particle_spawn_along_path(uint8_t* rdram, recomp_context* ctx) {
    const n64ptr particle = n64_arg(ctx, 0);
    const n64ptr effect = n64_load_u32(rdram, particle + PARTICLE_EFFECT);
    const n64ptr params = turok2_n64_in_ram(effect) ? n64_load_u32(rdram, effect + EFFECT_PARAMS) : 0;
    if (!turok2_n64_in_ram(params)) {
        func_00232934_recomp(rdram, ctx);
        return;
    }
    const n64ptr count_addr = params + PARAMS_TRAIL_COUNT;
    const int8_t authored = (int8_t)MEM_B(0, n64_reg(count_addr));
    if (authored <= 0) {
        return;
    }
    const int copies = trail_copies_now(rdram, particle, authored);
    if (copies <= 0) {
        return;
    }
    MEM_B(0, n64_reg(count_addr)) = (int8_t)(copies > 127 ? 127 : copies);
    func_00232934_recomp(rdram, ctx);
    MEM_B(0, n64_reg(count_addr)) = authored;
}

HYBRID_REPLACE(002323E0, particle_fire_update_event)
HYBRID_REPLACE(00232934, particle_spawn_along_path)
