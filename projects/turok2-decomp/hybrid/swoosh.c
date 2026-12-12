#include "authored_clock.h"

enum {
    FRAME_INCREMENT = 0x800B6D28,
    ENEMY_TIME_SCALE = 0x800B6D2C,
    PARTICLE_TIME_SCALE = 0x800B6D30,

    SWOOSH_OWNER = 0x1C,
    SWOOSH_TIME = 0x24,
    SWOOSH_END_FRAME = 0x2C,
    SWOOSH_FRAME = 0x30,
    SWOOSH_FLAGS = 0x3C,
    SWOOSH_NODES_HEAD = 0x40,
    SWOOSH_NODES_COUNT = 0x48,
    SWOOSH_DETACH_COUNT = 0x50,

    NODE_NEXT = 0x04,
    NODE_LIFE = 0x08,

    OBJECT_FLAGS = 0x00,
    OBJECT_ACTIVE = 0x200,

    FLAG_ENEMY_TIME = 1,
    FLAG_PARTICLE_TIME = 2,
    FLAG_DETACH = 8,

    DETACH_AFTER = 3,
};

static const float kFadeFloor = -3.0f;

void func_00235FF4_recomp(uint8_t* rdram, recomp_context* ctx);
void func_00236040(uint8_t* rdram, recomp_context* ctx);
void func_002368B0(uint8_t* rdram, recomp_context* ctx);

static AuthoredClock g_swoosh_clock;

static float load_f32(uint8_t* rdram, n64ptr addr) {
    union { uint32_t u; float f; } v;
    v.u = n64_load_u32(rdram, addr);
    return v.f;
}

static void store_f32(uint8_t* rdram, n64ptr addr, float value) {
    union { uint32_t u; float f; } v;
    v.f = value;
    n64_store_u32(rdram, addr, v.u);
}

static int authored_tick(uint8_t* rdram, n64ptr swoosh) {
    return authored_clock_tick(&g_swoosh_clock, rdram, swoosh);
}

static void swoosh_take_node(uint8_t* rdram, recomp_context* ctx) {
    if (!authored_tick(rdram, n64_arg(ctx, 1))) {
        ctx->r2 = 0;
        return;
    }
    func_00235FF4_recomp(rdram, ctx);
}

static void call_remove_node(uint8_t* rdram, recomp_context* ctx, n64ptr system, n64ptr swoosh, n64ptr node) {
    ctx->r4 = n64_reg(system);
    ctx->r5 = n64_reg(swoosh);
    ctx->r6 = n64_reg(node);
    func_00236040(rdram, ctx);
}

static void call_release_owner(uint8_t* rdram, recomp_context* ctx, n64ptr swoosh) {
    ctx->r4 = n64_reg(swoosh);
    func_002368B0(rdram, ctx);
}

static void swoosh_update(uint8_t* rdram, recomp_context* ctx) {
    const n64ptr system = n64_arg(ctx, 0);
    const n64ptr swoosh = n64_arg(ctx, 1);
    const int tick = authored_tick(rdram, swoosh);
    const float step = turok2_visual_step_scale(rdram);
    const float fade_step = (step > 0.0f && step < 1.0f) ? step : 1.0f;
    const uint32_t flags = n64_load_u32(rdram, swoosh + SWOOSH_FLAGS);

    const float saved = load_f32(rdram, FRAME_INCREMENT);
    float increment = saved;
    if (flags & FLAG_PARTICLE_TIME) {
        increment *= load_f32(rdram, PARTICLE_TIME_SCALE);
    }
    if (flags & FLAG_ENEMY_TIME) {
        increment *= load_f32(rdram, ENEMY_TIME_SCALE);
    }
    store_f32(rdram, FRAME_INCREMENT, increment);

    if ((flags & FLAG_DETACH) && tick) {
        const int32_t detach = (int32_t)n64_load_u32(rdram, swoosh + SWOOSH_DETACH_COUNT) + 1;
        n64_store_u32(rdram, swoosh + SWOOSH_DETACH_COUNT, (uint32_t)detach);
        if (detach >= DETACH_AFTER) {
            n64_store_u32(rdram, swoosh + SWOOSH_OWNER, 0);
        }
    }
    if (load_f32(rdram, swoosh + SWOOSH_END_FRAME) >= 0.0f) {
        store_f32(rdram, swoosh + SWOOSH_FRAME, load_f32(rdram, swoosh + SWOOSH_FRAME) + increment);
    }
    float time = load_f32(rdram, swoosh + SWOOSH_TIME) - increment;
    if (time < 0.0f) {
        time = 0.0f;
    }
    store_f32(rdram, swoosh + SWOOSH_TIME, time);

    n64ptr node = n64_load_u32(rdram, swoosh + SWOOSH_NODES_HEAD);
    while (node != 0) {
        const n64ptr next = n64_load_u32(rdram, node + NODE_NEXT);
        float life = load_f32(rdram, node + NODE_LIFE);
        if (time <= 0.0f && life > 0.0f) {
            life = 0.0f;
        }
        if (life <= 0.0f) {
            life -= fade_step;
            store_f32(rdram, node + NODE_LIFE, life);
            if (life < kFadeFloor) {
                call_remove_node(rdram, ctx, system, swoosh, node);
            }
        } else {
            life -= increment;
            store_f32(rdram, node + NODE_LIFE, life < 0.0f ? 0.0f : life);
        }
        node = next;
    }

    const n64ptr owner = n64_load_u32(rdram, swoosh + SWOOSH_OWNER);
    if (owner != 0 && (flags & FLAG_ENEMY_TIME) && turok2_n64_readable(owner) &&
        !(n64_load_u32(rdram, owner + OBJECT_FLAGS) & OBJECT_ACTIVE)) {
        call_release_owner(rdram, ctx, swoosh);
    }
    store_f32(rdram, FRAME_INCREMENT, saved);

    const int32_t count = (int32_t)n64_load_u32(rdram, swoosh + SWOOSH_NODES_COUNT);
    const n64ptr owner_now = n64_load_u32(rdram, swoosh + SWOOSH_OWNER);
    const float time_now = load_f32(rdram, swoosh + SWOOSH_TIME);
    ctx->r2 = (count != 0 || (time_now != 0.0f && owner_now != 0)) ? 1 : 0;
}

HYBRID_REPLACE(00235FF4, swoosh_take_node)
HYBRID_REPLACE(00233BD4, swoosh_update)
