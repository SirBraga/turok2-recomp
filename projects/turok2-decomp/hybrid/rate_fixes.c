#include <math.h>

#include "authored_clock.h"
#include "rate_fixes.h"

// Steps the game takes as a fixed amount per Update or per Draw. At unique
// 120 Hz they ran 4x faster than the authored 30 Hz.

enum {
    ORBIT_ANGLE = 0x800AE308,
    ORBIT_DISTANCE = 0x800AE30C,
    CREDITS_SCROLL = 0x8011F120,

    CAMERA_TEXT_LIST = 0xE28,
    TEXT_NEXT = 0x04,
    TEXT_TIME = 0x08,
    TEXT_SCALE = 0x10,
    TEXT_MODE = 0x14,
    TEXT_ALPHA = 0x18,
    TEXT_MODE_ZOOM_IN = 2,
    TEXT_MODE_ZOOM_OUT = 4,
    MAX_TEXTS = 16,
};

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

static void scale_step(uint8_t* rdram, n64ptr addr, float before, float limit) {
    const float after = load_f32(rdram, addr);
    const float step = after - before;
    if (isfinite(step) && step != 0.0f && fabsf(step) <= limit) {
        store_f32(rdram, addr, before + step * turok2_visual_step_scale(rdram));
    }
}

// CPlayer__UpdateOrbitCamera: the orbit camera turns 4 degrees and moves
// 4.096 units per Update while a C button is held.
void func_0024CF58_recomp(uint8_t* rdram, recomp_context* ctx);

static void update_orbit_camera(uint8_t* rdram, recomp_context* ctx) {
    const float angle = load_f32(rdram, ORBIT_ANGLE);
    const float distance = load_f32(rdram, ORBIT_DISTANCE);
    func_0024CF58_recomp(rdram, ctx);
    scale_step(rdram, ORBIT_ANGLE, angle, 0.1f);
    scale_step(rdram, ORBIT_DISTANCE, distance, 5.0f);
}

// Credits_Update: the roll moves 1 (or 0.5) per Update. The wrap to the
// next line is a larger jump and is left as it is.
void func_002862A4_recomp(uint8_t* rdram, recomp_context* ctx);

static void update_credits(uint8_t* rdram, recomp_context* ctx) {
    const float scroll = load_f32(rdram, CREDITS_SCROLL);
    func_002862A4_recomp(rdram, ctx);
    scale_step(rdram, CREDITS_SCROLL, scroll, 1.01f);
}

// CCameraPool__AdvanceText zooms a message in (+31 alpha) and out (-12)
// once per call. Between authored steps the zoom state is put back, so the
// message pops and fades at the authored speed. A step that changes the
// mode is kept, since mode 0 may already have freed the text.
typedef struct TextSnapshot {
    n64ptr text;
    uint32_t mode;
    uint32_t alpha;
    uint32_t scale;
    uint32_t time;
} TextSnapshot;

static TextSnapshot g_texts[MAX_TEXTS];
static int g_text_count;
static AuthoredClock g_text_clock;

void rate_fixes_text_before(uint8_t* rdram, n64ptr camera) {
    g_text_count = 0;
    if (!turok2_n64_in_ram(camera)) {
        return;
    }
    n64ptr text = n64_load_u32(rdram, camera + CAMERA_TEXT_LIST);
    while (turok2_n64_in_ram(text) && g_text_count < MAX_TEXTS) {
        const uint32_t mode = n64_load_u32(rdram, text + TEXT_MODE);
        if (mode == TEXT_MODE_ZOOM_IN || mode == TEXT_MODE_ZOOM_OUT) {
            TextSnapshot* snap = &g_texts[g_text_count++];
            snap->text = text;
            snap->mode = mode;
            snap->alpha = n64_load_u32(rdram, text + TEXT_ALPHA);
            snap->scale = n64_load_u32(rdram, text + TEXT_SCALE);
            snap->time = n64_load_u32(rdram, text + TEXT_TIME);
        }
        text = n64_load_u32(rdram, text + TEXT_NEXT);
    }
}

void rate_fixes_text_after(uint8_t* rdram) {
    for (int i = 0; i < g_text_count; i++) {
        const TextSnapshot* snap = &g_texts[i];
        if (authored_clock_tick(&g_text_clock, rdram, snap->text)) {
            continue;
        }
        if (n64_load_u32(rdram, snap->text + TEXT_MODE) != snap->mode) {
            continue;
        }
        n64_store_u32(rdram, snap->text + TEXT_ALPHA, snap->alpha);
        n64_store_u32(rdram, snap->text + TEXT_SCALE, snap->scale);
        n64_store_u32(rdram, snap->text + TEXT_TIME, snap->time);
    }
    g_text_count = 0;
}

HYBRID_REPLACE(0024CF58, update_orbit_camera)
HYBRID_REPLACE(002862A4, update_credits)
