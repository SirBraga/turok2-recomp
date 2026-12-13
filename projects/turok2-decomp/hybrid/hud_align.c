#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "n64mem.h"
#include "menu_mouse.h"

enum {
    GDLIST = 0x800D8E24,
    DISPLAY_LIST_SIZE = 0x800C2214,
    CURRENT_FRAME_DATA = 0x800F7070,
    FRAME_DISPLAY_LIST = 0x114,
    SCREEN_WIDTH = 0x800C2030,
    SCREEN_HEIGHT = 0x800C2034,

    OP_TEXRECT = 0xE4,
    OP_TEXRECT_FLIP = 0xE5,
    OP_FILLRECT = 0xF6,
    TEXRECT_WORDS = 3,

    RT64_HOOK_OPCODE = 0xE0,
    RT64_HOOK_MAGIC = 0x525464,
    RT64_HOOK_OP_ENABLE = 0x1,
    RT64_HOOK_OP_DISABLE = 0x2,
    RT64_EXTENDED_OPCODE = 0x64,
    G_EX_SETSCISSOR_V1 = 0x000005,
    G_EX_SETRECTALIGN_V1 = 0x000006,
    G_EX_PUSHSCISSOR_V1 = 0x000017,
    G_EX_POPSCISSOR_V1 = 0x000018,

    ORIGIN_NONE = 0x800,
    ORIGIN_LEFT = 0x0,
    ORIGIN_RIGHT = 0x400,

    SPARE_COMMANDS = 64,
    MAX_CENTERED_RANGES = 16,
};

typedef struct Gfx64 {
    uint32_t w0;
    uint32_t w1;
} Gfx64;

typedef struct GfxBuffer {
    Gfx64* data;
    size_t count;
    size_t capacity;
} GfxBuffer;

static int push(GfxBuffer* out, uint32_t w0, uint32_t w1) {
    if (out->count == out->capacity) {
        return 0;
    }
    out->data[out->count].w0 = w0;
    out->data[out->count].w1 = w1;
    out->count++;
    return 1;
}

static int push_enable(GfxBuffer* out) {
    return push(out, (RT64_HOOK_OPCODE << 24) | RT64_HOOK_MAGIC,
                (RT64_HOOK_OP_ENABLE << 28) | RT64_EXTENDED_OPCODE);
}

static uint32_t pack16(int hi, int lo) {
    return ((uint32_t)(hi & 0xFFFF) << 16) | (uint32_t)(lo & 0xFFFF);
}

// RT64 moves a RIGHT-origin coordinate by the full color image width, so
// right-anchored edges shift back by one authored screen width.
static int push_align(GfxBuffer* out, uint32_t origin, int width) {
    const uint32_t left = origin;
    const uint32_t right = origin;
    const int left_offset = left == ORIGIN_RIGHT ? -width * 4 : 0;
    const int right_offset = right == ORIGIN_RIGHT ? -width * 4 : 0;
    return push(out, (RT64_EXTENDED_OPCODE << 24) | G_EX_SETRECTALIGN_V1,
                (left & 0xFFF) | ((right & 0xFFF) << 12)) &&
           push(out, pack16(left_offset, 0), pack16(right_offset, 0));
}

static int push_ext(GfxBuffer* out, uint32_t command) {
    return push(out, (RT64_EXTENDED_OPCODE << 24) | command, 0);
}

// The game scissors to (0,0)-(w-1,h-1). RT64 merges every scissor of a
// framebuffer into one rect and only widens a 3D projection whose scissor
// reaches that rect's right edge, so ending one pixel further (w instead of
// w-1) made the weapon and effects stay 4:3. Keep the same raw extent and
// only change the origins.
static int push_wide_scissor(GfxBuffer* out, int height) {
    return push(out, (RT64_EXTENDED_OPCODE << 24) | G_EX_SETSCISSOR_V1,
                (ORIGIN_LEFT << 2) | ((uint32_t)ORIGIN_RIGHT << 14)) &&
           push(out, pack16(0, 0), pack16(-4, (height - 1) * 4));
}

static int wide_scissor_enabled(void) {
    static int cached = -1;
    if (cached < 0) {
        cached = getenv("TUROK2_HUD_NO_WIDE_SCISSOR") == NULL;
    }
    return cached;
}

static int push_disable(GfxBuffer* out) {
    return push(out, (RT64_HOOK_OPCODE << 24) | RT64_HOOK_MAGIC, (uint32_t)RT64_HOOK_OP_DISABLE << 28);
}

typedef enum RangeKind {
    RANGE_CENTERED,
    RANGE_LEFT,
} RangeKind;

typedef struct CommandRange {
    n64ptr begin;
    n64ptr end;
    RangeKind kind;
} CommandRange;

// Target markers, the scope and the stick wheel are drawn inside the HUD
// pass but belong to the 4:3 centre. The ring wheel is a column of icon
// strips on the left: it is pinned to the left edge as one piece, since
// classifying each strip on its own tears the icons apart.
static int g_hud_active;
static CommandRange g_centered[MAX_CENTERED_RANGES];
static int g_centered_count;

static const CommandRange* range_at(n64ptr addr) {
    for (int i = 0; i < g_centered_count; i++) {
        if (addr >= g_centered[i].begin && addr < g_centered[i].end) {
            return &g_centered[i];
        }
    }
    return NULL;
}

static void draw_range(uint8_t* rdram, recomp_context* ctx,
                       void (*draw)(uint8_t*, recomp_context*), RangeKind kind) {
    const n64ptr begin = n64_load_u32(rdram, GDLIST);
    draw(rdram, ctx);
    if (g_hud_active && g_centered_count < MAX_CENTERED_RANGES) {
        g_centered[g_centered_count].begin = begin;
        g_centered[g_centered_count].end = n64_load_u32(rdram, GDLIST);
        g_centered[g_centered_count].kind = kind;
        g_centered_count++;
    }
}



static uint32_t rect_origin(int left, int top, int right, int bottom, int width, int height) {
    const int cx = (left + right) / 2;
    const int cy = (top + bottom) / 2;
    const int near_edge_y = cy < height / 5 || cy > (height * 3) / 4;
    if (!near_edge_y) {
        return ORIGIN_NONE;
    }
    if (cx < (width * 2) / 5) {
        return ORIGIN_LEFT;
    }
    if (cx > (width * 3) / 5) {
        return ORIGIN_RIGHT;
    }
    return ORIGIN_NONE;
}

typedef uint32_t (*RectClassifier)(int left, int top, int right, int bottom, int width, int height);


static uint32_t command_origin(const Gfx64* cmd, int width, int height, RectClassifier rect_origin) {
    const uint32_t op = cmd->w0 >> 24;
    if (op == OP_TEXRECT || op == OP_TEXRECT_FLIP) {
        const int right = (int)((cmd->w0 >> 12) & 0xFFF) >> 2;
        const int bottom = (int)(cmd->w0 & 0xFFF) >> 2;
        const int left = (int)((cmd->w1 >> 12) & 0xFFF) >> 2;
        const int top = (int)(cmd->w1 & 0xFFF) >> 2;
        return rect_origin(left, top, right, bottom, width, height);
    }
    if (op == OP_FILLRECT) {
        const int right = (int)((cmd->w0 >> 14) & 0x3FF);
        const int bottom = (int)((cmd->w0 >> 2) & 0x3FF);
        const int left = (int)((cmd->w1 >> 14) & 0x3FF);
        const int top = (int)((cmd->w1 >> 2) & 0x3FF);
        return rect_origin(left, top, right, bottom, width, height);
    }
    return ORIGIN_NONE;
}

static size_t command_words(uint32_t op) {
    return (op == OP_TEXRECT || op == OP_TEXRECT_FLIP) ? TEXRECT_WORDS : 1;
}

// Wheel icons are several tile rects scaled down. Each rect corner is rounded
// to a quarter N64 pixel on its own, which opens a one screen pixel gap
// between tiles at high resolution. Growing the lower right corner by one
// quarter pixel closes it; the extra texel is the clamped edge texel.
static uint32_t seal_tile_seam(uint32_t w0) {
    const uint32_t lrx = (w0 >> 12) & 0xFFF;
    const uint32_t lry = w0 & 0xFFF;
    const uint32_t grown_x = lrx < 0xFFF ? lrx + 1 : lrx;
    const uint32_t grown_y = lry < 0xFFF ? lry + 1 : lry;
    return (w0 & 0xFF000000u) | (grown_x << 12) | grown_y;
}

static int g_rects;
static int g_aligned;

// TUROK2_HUD_SPRITE_LOG=1 prints each HUD texture rectangle once with the
// texture images loaded for it, so the sprite tiles can be laid back out.
static void log_sprites(const Gfx64* in, size_t count) {
    static int enabled = -1;
    static uint32_t seen[1 << 16];
    static int seen_count;
    if (enabled < 0) {
        enabled = getenv("TUROK2_HUD_SPRITE_LOG") != NULL;
    }
    if (!enabled) {
        return;
    }
    uint32_t images[2] = { 0, 0 };
    uint32_t formats[2] = { 0, 0 };
    for (size_t i = 0; i < count; i++) {
        const uint32_t op = in[i].w0 >> 24;
        if (op == 0xFD) {
            images[0] = images[1];
            formats[0] = formats[1];
            images[1] = in[i].w1;
            formats[1] = in[i].w0;
        } else if ((op == OP_TEXRECT || op == OP_TEXRECT_FLIP) && i + 2 < count) {
            const uint32_t key = images[1] * 31u + (in[i].w1 & 0xFFFFFF);
            const uint32_t probe_key = key ? key : 1u;
            uint32_t slot = (probe_key * 2654435761u) >> 16;
            while (seen[slot] != 0 && seen[slot] != probe_key) {
                slot = (slot + 1) & 0xFFFF;
            }
            if (seen[slot] == probe_key || seen_count >= 60000) {
                continue;
            }
            seen[slot] = probe_key;
            seen_count++;
            fprintf(stderr, "[hud:sprite] img=%08X fmt=%08X img0=%08X fmt0=%08X rect=%d,%d-%d,%d st=%08X d=%08X\n",
                    images[1], formats[1], images[0], formats[0],
                    (int)((in[i].w1 >> 12) & 0xFFF), (int)(in[i].w1 & 0xFFF),
                    (int)((in[i].w0 >> 12) & 0xFFF), (int)(in[i].w0 & 0xFFF),
                    in[i + 1].w1, in[i + 2].w1);
        }
    }
}

static int realign(const Gfx64* in, size_t count, n64ptr start, GfxBuffer* out, int width, int height,
                   RectClassifier classify) {
    uint32_t current = ORIGIN_NONE;
    log_sprites(in, count);
    g_rects = 0;
    g_aligned = 0;
    if (!push_enable(out) ||
        (wide_scissor_enabled() && (!push_ext(out, G_EX_PUSHSCISSOR_V1) || !push_wide_scissor(out, height)))) {
        return 0;
    }
    for (size_t i = 0; i < count;) {
        const uint32_t op = in[i].w0 >> 24;
        size_t words = command_words(op);
        if (i + words > count) {
            words = count - i;
        }
        if (op == OP_TEXRECT || op == OP_TEXRECT_FLIP || op == OP_FILLRECT) {
            const CommandRange* range = range_at(start + (n64ptr)(i * 8));
            g_rects++;
            uint32_t origin = ORIGIN_NONE;
            if (range == NULL) {
                origin = command_origin(&in[i], width, height, classify);
            } else if (range->kind == RANGE_LEFT) {
                origin = ORIGIN_LEFT;
            }
            g_aligned += origin != ORIGIN_NONE;
            if (origin != current) {
                if (!push_align(out, origin, width)) {
                    return 0;
                }
                current = origin;
            }
        }
        uint32_t first_w0 = in[i].w0;
        if ((op == OP_TEXRECT || op == OP_TEXRECT_FLIP) && range_at(start + (n64ptr)(i * 8)) != NULL) {
            first_w0 = seal_tile_seam(first_w0);
        }
        for (size_t w = 0; w < words; w++) {
            if (!push(out, w == 0 ? first_w0 : in[i + w].w0, in[i + w].w1)) {
                return 0;
            }
        }
        i += words;
    }
    return (current == ORIGIN_NONE || push_align(out, ORIGIN_NONE, width)) &&
           (!wide_scissor_enabled() || push_ext(out, G_EX_POPSCISSOR_V1)) && push_disable(out);
}

static void load_commands(uint8_t* rdram, n64ptr start, Gfx64* dst, size_t count) {
    for (size_t i = 0; i < count; i++) {
        dst[i].w0 = n64_load_u32(rdram, start + (n64ptr)(i * 8));
        dst[i].w1 = n64_load_u32(rdram, start + (n64ptr)(i * 8 + 4));
    }
}

static void store_commands(uint8_t* rdram, n64ptr start, const Gfx64* src, size_t count) {
    for (size_t i = 0; i < count; i++) {
        n64_store_u32(rdram, start + (n64ptr)(i * 8), src[i].w0);
        n64_store_u32(rdram, start + (n64ptr)(i * 8 + 4), src[i].w1);
    }
}

static size_t free_commands(uint8_t* rdram, n64ptr end) {
    const n64ptr frame = n64_load_u32(rdram, CURRENT_FRAME_DATA);
    if (!turok2_n64_in_ram(frame)) {
        return 0;
    }
    const n64ptr base = n64_load_u32(rdram, frame + FRAME_DISPLAY_LIST);
    const uint32_t size = n64_load_u32(rdram, DISPLAY_LIST_SIZE);
    const uint32_t used = (end - base) / 8;
    return (used < size) ? (size_t)(size - used) : 0;
}

static void rewrite_range(uint8_t* rdram, n64ptr start, RectClassifier classify, const char* tag) {
    const n64ptr end = n64_load_u32(rdram, GDLIST);
    if (!turok2_n64_in_ram(start) || end <= start || ((end - start) & 7) != 0) {
        return;
    }
    const size_t count = (end - start) / 8;
    const size_t spare = free_commands(rdram, end);
    if (spare < SPARE_COMMANDS) {
        return;
    }
    Gfx64* in = (Gfx64*)malloc(count * sizeof(Gfx64));
    GfxBuffer out = { (Gfx64*)malloc((count + spare - SPARE_COMMANDS) * sizeof(Gfx64)), 0,
                      count + spare - SPARE_COMMANDS };
    if (in != NULL && out.data != NULL) {
        load_commands(rdram, start, in, count);
        const int width = (int)n64_load_u32(rdram, SCREEN_WIDTH);
        const int height = (int)n64_load_u32(rdram, SCREEN_HEIGHT);
        if (width > 0 && height > 0 && realign(in, count, start, &out, width, height, classify)) {
            store_commands(rdram, start, out.data, out.count);
            n64_store_u32(rdram, GDLIST, start + (n64ptr)(out.count * 8));
        }
        static unsigned calls;
        if ((calls++ % 600) == 0) {
            fprintf(stderr, "[%s] cmds=%zu rects=%d aligned=%d screen=%dx%d\n",
                    tag, count, g_rects, g_aligned, width, height);
        }
    }
    free(in);
    free(out.data);
}

void func_0024C648_recomp(uint8_t* rdram, recomp_context* ctx);

static void draw_hud_aligned(uint8_t* rdram, recomp_context* ctx) {
    const n64ptr start = n64_load_u32(rdram, GDLIST);
    g_hud_active = 1;
    g_centered_count = 0;
    func_0024C648_recomp(rdram, ctx);
    g_hud_active = 0;
    if (getenv("TUROK2_HUD_NO_EXPAND") == NULL) {
        rewrite_range(rdram, start, rect_origin, "hud:align");
    }
}

// While the title picture is up the frontend covers it with the local wide
// title art (assets/title-art.png), if one is installed.
void func_00285E60_recomp(uint8_t* rdram, recomp_context* ctx);

// GameSettings.fade: 1 fully visible, 0 black, negative while switching.
#define TITLE_FADE 0x8011AC94

static void draw_title_marked(uint8_t* rdram, recomp_context* ctx) {
    func_00285E60_recomp(rdram, ctx);
    union { uint32_t u; float f; } fade;
    fade.u = n64_load_u32(rdram, TITLE_FADE);
    turok2_title_mark_drawn(fade.f);
}

void func_00247438_recomp(uint8_t* rdram, recomp_context* ctx);
void func_0024A86C_recomp(uint8_t* rdram, recomp_context* ctx);
void func_0024B3E4_recomp(uint8_t* rdram, recomp_context* ctx);
void func_00254D5C_recomp(uint8_t* rdram, recomp_context* ctx);

static void draw_scope(uint8_t* rdram, recomp_context* ctx) {
    draw_range(rdram, ctx, func_00247438_recomp, RANGE_CENTERED);
}

static void draw_target_markers(uint8_t* rdram, recomp_context* ctx) {
    draw_range(rdram, ctx, func_0024A86C_recomp, RANGE_CENTERED);
}

static void draw_wheel_ring(uint8_t* rdram, recomp_context* ctx) {
    draw_range(rdram, ctx, func_0024B3E4_recomp, RANGE_LEFT);
}

static void draw_wheel_eight(uint8_t* rdram, recomp_context* ctx) {
    draw_range(rdram, ctx, func_00254D5C_recomp, RANGE_CENTERED);
}

HYBRID_REPLACE(0024C648, draw_hud_aligned)
HYBRID_REPLACE(00285E60, draw_title_marked)
HYBRID_REPLACE(00247438, draw_scope)
HYBRID_REPLACE(0024A86C, draw_target_markers)
HYBRID_REPLACE(0024B3E4, draw_wheel_ring)
HYBRID_REPLACE(00254D5C, draw_wheel_eight)
