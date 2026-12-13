#include "authored_clock.h"
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

enum {
    FRAME_INCREMENT = 0x800B6D28,
    ENEMY_TIME_SCALE = 0x800B6D2C,
    PARTICLE_TIME_SCALE = 0x800B6D30,

    SWOOSH_OWNER = 0x1C,
    SWOOSH_TIME = 0x24,
    SWOOSH_END_FRAME = 0x2C,
    SWOOSH_FRAME = 0x30,
    SWOOSH_FLAGS = 0x3C,
    SWOOSH_INFO = 0x08,
    SWOOSH_TEX_RUN = 0x28,
    SWOOSH_NODES_HEAD = 0x40,
    SWOOSH_NODES_TAIL = 0x44,
    SWOOSH_LENGTH = 0x4C,
    SWOOSH_NODES_COUNT = 0x48,
    SWOOSH_DETACH_COUNT = 0x50,

    NODE_NEXT = 0x04,
    NODE_LIFE = 0x08,
    NODE_PREV = 0x00,
    NODE_POS = 0x10,
    NODE_SCALE = 0x1C,
    NODE_MTX = 0x28,
    MTX_SIZE = 0x40,
    NODE_FRACTION = 0xA8,
    NODE_LENGTH = 0xAC,

    INFO_NODE_LIFE = 0x08,

    SYSTEM_FREE_COUNT = 0x6A88 + 0x08,
    START_RESERVE = 16,

    INFO_TEX_MODE = 0x1C,

    OBJECT_FLAGS = 0x00,
    OBJECT_ACTIVE = 0x200,

    FLAG_ENEMY_TIME = 1,
    FLAG_PARTICLE_TIME = 2,
    FLAG_SCALE_ONLY = 4,
    FLAG_DETACH = 8,

    DETACH_AFTER = 3,
};

static const float kFadeFloor = -3.0f;

void func_002333C0_recomp(uint8_t* rdram, recomp_context* ctx);
void func_002101A0(uint8_t* rdram, recomp_context* ctx);
void func_002101BC(uint8_t* rdram, recomp_context* ctx);
void func_0020D274(uint8_t* rdram, recomp_context* ctx);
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

static void call_remove_node(uint8_t* rdram, recomp_context* ctx, n64ptr system, n64ptr swoosh, n64ptr node) {
    ctx->r4 = n64_reg(system);
    ctx->r5 = n64_reg(swoosh);
    ctx->r6 = n64_reg(node);
    func_00236040(rdram, ctx);
}

static void trace_take(uint8_t* rdram, n64ptr swoosh, int commit, n64ptr node) {
    static int enabled = -1;
    static int lines = 0;
    if (enabled < 0) {
        const char* v = getenv("TUROK2_SWOOSH_TRACE");
        enabled = v != NULL && v[0] == '1';
    }
    if (!enabled || lines >= 30000) {
        return;
    }
    lines++;
    fprintf(stderr, "[swoosh] gen=%u s=%08X commit=%d node=%08X n=%d len=%.0f time=%.2f\n",
        turok2_update_gen(), swoosh, commit, node,
        (int)n64_load_u32(rdram, swoosh + SWOOSH_NODES_COUNT), load_f32(rdram, swoosh + SWOOSH_LENGTH),
        load_f32(rdram, swoosh + SWOOSH_TIME));
}

static void call2(uint8_t* rdram, recomp_context* ctx, void (*fn)(uint8_t*, recomp_context*), n64ptr a0, n64ptr a1) {
    ctx->r4 = n64_reg(a0);
    ctx->r5 = n64_reg(a1);
    fn(rdram, ctx);
}

static float node_distance(uint8_t* rdram, n64ptr a, n64ptr b) {
    const float dx = load_f32(rdram, a + NODE_POS) - load_f32(rdram, b + NODE_POS);
    const float dy = load_f32(rdram, a + NODE_POS + 4) - load_f32(rdram, b + NODE_POS + 4);
    const float dz = load_f32(rdram, a + NODE_POS + 8) - load_f32(rdram, b + NODE_POS + 8);
    return sqrtf(dx * dx + dy * dy + dz * dz);
}

static void spread_fractions(uint8_t* rdram, n64ptr swoosh) {
    const float total = load_f32(rdram, swoosh + SWOOSH_LENGTH);
    if (!(total > 0.0f)) {
        return;
    }
    float run = 0.0f;
    for (n64ptr node = n64_load_u32(rdram, swoosh + SWOOSH_NODES_HEAD); node != 0;
         node = n64_load_u32(rdram, node + NODE_NEXT)) {
        store_f32(rdram, node + NODE_FRACTION, run / total);
        run += load_f32(rdram, node + NODE_LENGTH);
    }
}

/* Moves the newest point to matrix mtx, as Swoosh_NewNode would have placed a new one. */
static void follow_tail(uint8_t* rdram, recomp_context* ctx, n64ptr swoosh, n64ptr tail, n64ptr mtx) {
    const n64ptr info = n64_load_u32(rdram, swoosh + SWOOSH_INFO);
    n64_store_u32(rdram, swoosh + SWOOSH_DETACH_COUNT, 0);
    store_f32(rdram, tail + NODE_LIFE, load_f32(rdram, info + INFO_NODE_LIFE));
    call2(rdram, ctx, func_002101A0, mtx, tail + NODE_POS);
    if (n64_load_u32(rdram, swoosh + SWOOSH_FLAGS) & FLAG_SCALE_ONLY) {
        call2(rdram, ctx, func_002101BC, mtx, tail + NODE_SCALE);
    } else {
        call2(rdram, ctx, func_0020D274, mtx, tail + NODE_MTX);
        call2(rdram, ctx, func_0020D274, mtx, tail + NODE_MTX + MTX_SIZE);
    }
    const n64ptr prev = n64_load_u32(rdram, tail + NODE_PREV);
    if (prev == 0) {
        return;
    }
    const float span = node_distance(rdram, tail, prev);
    const float grow = span - load_f32(rdram, prev + NODE_LENGTH);
    store_f32(rdram, prev + NODE_LENGTH, span);
    store_f32(rdram, swoosh + SWOOSH_LENGTH, load_f32(rdram, swoosh + SWOOSH_LENGTH) + grow);
    if ((uint8_t)MEM_BU(0, n64_reg(info + INFO_TEX_MODE)) == 0) {
        spread_fractions(rdram, swoosh);
    } else {
        const float run = load_f32(rdram, swoosh + SWOOSH_TEX_RUN) + grow * 0.005f;
        store_f32(rdram, swoosh + SWOOSH_TEX_RUN, run);
        store_f32(rdram, tail + NODE_FRACTION, run);
    }
}

/* New points are committed at the authored 30 Hz, so the shared 96-point pool lasts as on
 * the N64; between commits the newest point follows the owner every frame. With many trails
 * alive the pool runs dry, so the last points are kept for new trails to start: an old trail
 * stretches its newest point instead of taking one. */
static void swoosh_new_node(uint8_t* rdram, recomp_context* ctx) {
    const n64ptr system = n64_arg(ctx, 0);
    const n64ptr swoosh = n64_arg(ctx, 1);
    const n64ptr mtx = n64_arg(ctx, 2);
    const n64ptr tail = n64_load_u32(rdram, swoosh + SWOOSH_NODES_TAIL);
    const int32_t count = (int32_t)n64_load_u32(rdram, swoosh + SWOOSH_NODES_COUNT);
    const int32_t free_nodes = (int32_t)n64_load_u32(rdram, system + SYSTEM_FREE_COUNT);
    const int tick = authored_tick(rdram, swoosh) && free_nodes > START_RESERVE;
    if (tick || count < 2 || tail == 0) {
        ctx->r4 = n64_reg(system);
        ctx->r5 = n64_reg(swoosh);
        ctx->r6 = n64_reg(mtx);
        func_002333C0_recomp(rdram, ctx);
        trace_take(rdram, swoosh, 1, (n64ptr)ctx->r2);
        return;
    }
    follow_tail(rdram, ctx, swoosh, tail, mtx);
    trace_take(rdram, swoosh, 0, tail);
    ctx->r2 = n64_reg(tail);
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

HYBRID_REPLACE(002333C0, swoosh_new_node)
HYBRID_REPLACE(00233BD4, swoosh_update)
