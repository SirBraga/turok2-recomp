#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "n64mem.h"
#include "menu_mouse.h"
#include "rate_fixes.h"

// Optional local main-menu art (assets/menu-art.rgba, never shipped): raw
// 960x540 RGBA8 bytes. The pixels live in extended RDRAM above the game's
// 8 MiB, and the menu draws them as wide texture rectangles right after the
// 3D backdrop, so the menu items and the game's fade stay on top.
enum {
    GDLIST = 0x800D8E24,
    DISPLAY_LIST_SIZE = 0x800C2214,
    CURRENT_FRAME_DATA = 0x800F7070,
    FRAME_DISPLAY_LIST = 0x114,
    SCREEN_HEIGHT = 0x800C2034,

    ART_WIDTH = 960,
    ART_HEIGHT = 540,
    ART_PHYSICAL = 0x00900000,
    TITLE_MENU_DESC = 0x004392B0,

    STEP_S = 62,
    STEP_T = 14,
    LOAD_LINE = 16,
    GAME_MARGIN = 3000,

    RT64_HOOK = (0xE0u << 24) | 0x525464,
    RT64_EXT = 0x64,
    G_EX_TEXRECT_V1 = 0x02,
    G_EX_SETSCISSOR_V1 = 0x05,
    G_EX_PUSHSCISSOR_V1 = 0x17,
    G_EX_POPSCISSOR_V1 = 0x18,
    G_EX_PUSHOTHERMODE_V1 = 0x19,
    G_EX_POPOTHERMODE_V1 = 0x1A,
    G_EX_PUSHCOMBINE_V1 = 0x1B,
    G_EX_POPCOMBINE_V1 = 0x1C,
    ORIGIN_LEFT = 0x0,
    ORIGIN_CENTER = 0x200,
    ORIGIN_RIGHT = 0x400,
};

static uint32_t* g_pixels;
static uint32_t* g_sub_pixels;
static int g_sub_this_frame;
static int g_sub_shown;
static int g_load_failed;
static int g_in_main_menu;
static int g_drawn_this_frame;
static int g_uploaded;
static int g_fresh = 1;
// Each art follows its own window's fade, so switching back never reuses
// the closing window's faded-out level.
static float g_backdrop_fade[2] = { 1.0f, 1.0f };
static double g_entered_at;

static double now_seconds(void) {
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

// The art comes in from black like the game's own screens: a short ramp
// from entering the menu, capped by the game's screen fade. The windows' own
// fades are left out: a window closing would black the art for a frame.
static float art_level(uint8_t* rdram) {
    union { uint32_t u; float f; } screen;
    screen.u = n64_load_u32(rdram, 0x8011AC94);
    float level = (float)((now_seconds() - g_entered_at) / 0.6);
    if (screen.f < level) {
        level = screen.f;
    }
    return level < 0.0f ? 0.0f : (level > 1.0f ? 1.0f : level);
}

// Art 0 sits behind the title menu (menu-art.rgba), art 1 behind every
// window opened from it (menu-sub-art.rgba, falls back to art 0).
static uint32_t* read_art(const char* name) {
    char path[1024];
    const char* base = turok2_menu_art_path();
    const char* slash = base != NULL ? strrchr(base, '/') : NULL;
    const char* back = base != NULL ? strrchr(base, '\\') : NULL;
    if (back > slash) {
        slash = back;
    }
    if (slash == NULL) {
        return NULL;
    }
    snprintf(path, sizeof(path), "%.*s%s", (int)(slash - base + 1), base, name);
    FILE* file = fopen(path, "rb");
    if (file == NULL) {
        return NULL;
    }
    const size_t count = (size_t)ART_WIDTH * ART_HEIGHT;
    uint8_t* bytes = (uint8_t*)malloc(count * 4);
    uint32_t* pixels = (uint32_t*)malloc(count * 4);
    if (bytes == NULL || pixels == NULL || fread(bytes, 4, count, file) != count) {
        free(pixels);
        pixels = NULL;
    } else {
        for (size_t i = 0; i < count; i++) {
            const uint8_t* p = bytes + i * 4;
            pixels[i] = ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | 0xFFu;
        }
    }
    free(bytes);
    fclose(file);
    return pixels;
}

static int load_pixels(void) {
    if (g_pixels != NULL || g_load_failed) {
        return g_pixels != NULL;
    }
    g_pixels = read_art("menu-art.rgba");
    g_sub_pixels = read_art("menu-sub-art.rgba");
    g_load_failed = g_pixels == NULL;
    return g_pixels != NULL;
}

typedef struct Emitter {
    uint8_t* rdram;
    n64ptr cursor;
} Emitter;

static void emit(Emitter* e, uint32_t w0, uint32_t w1) {
    n64_store_u32(e->rdram, e->cursor, w0);
    n64_store_u32(e->rdram, e->cursor + 4, w1);
    e->cursor += 8;
}

static void emit_ext(Emitter* e, uint32_t command) {
    emit(e, (RT64_EXT << 24) | command, 0);
}

static uint32_t pack16(int hi, int lo) {
    return ((uint32_t)(hi & 0xFFFF) << 16) | (uint32_t)(lo & 0xFFFF);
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

static int div_up(int a, int b) {
    return (a + b - 1) / b;
}

static void emit_art(uint8_t* rdram, int want, float forced_level) {
    if (getenv("TUROK2_NO_MENU_ART") != NULL || !load_pixels()) {
        return;
    }
    const int cols = div_up(ART_WIDTH, STEP_S);
    const int rows = div_up(ART_HEIGHT, STEP_T);
    const size_t needed = (size_t)cols * rows * 5 + 32;
    const n64ptr start = n64_load_u32(rdram, GDLIST);
    const size_t spare = free_commands(rdram, start);
    static unsigned logs;
    if (!turok2_n64_in_ram(start) || spare < needed + GAME_MARGIN) {
        if ((logs++ % 600) == 0) {
            fprintf(stderr, "[menu:art] skipped, free=%zu needed=%zu\n", spare, needed + GAME_MARGIN);
        }
        return;
    }
    if (want == 2 && g_sub_pixels == NULL) {
        want = 1;
    }
    if (g_fresh && forced_level < 0.0f) {
        g_entered_at = now_seconds();
        g_fresh = 0;
    }
    if (g_uploaded != want) {
        memcpy(rdram + ART_PHYSICAL, want == 2 ? g_sub_pixels : g_pixels, (size_t)ART_WIDTH * ART_HEIGHT * 4);
        g_uploaded = want;
    }

    const int height = (int)n64_load_u32(rdram, SCREEN_HEIGHT);
    float aspect = turok2_window_aspect();
    if (aspect <= 0.0f) {
        aspect = 16.0f / 9.0f;
    }
    const float art_aspect = (float)ART_WIDTH / (float)ART_HEIGHT;
    const float wide = (float)height * aspect;
    float draw_w = (float)height * art_aspect;
    float draw_h = (float)height;
    if (aspect > art_aspect) {
        draw_w = wide;
        draw_h = wide / art_aspect;
    }
    const float scale = draw_w / (float)ART_WIDTH;
    const float left = -draw_w * 0.5f;
    const float top = ((float)height - draw_h) * 0.5f;
    const int dsdx = (int)(1024.0f / scale + 0.5f);

    Emitter e = { rdram, start };
    emit(&e, RT64_HOOK, (0x1u << 28) | RT64_EXT);
    emit_ext(&e, G_EX_PUSHSCISSOR_V1);
    emit(&e, (RT64_EXT << 24) | G_EX_SETSCISSOR_V1, (ORIGIN_LEFT << 2) | ((uint32_t)ORIGIN_RIGHT << 14));
    emit(&e, pack16(0, 0), pack16(-4, (height - 1) * 4));
    emit_ext(&e, G_EX_PUSHOTHERMODE_V1);
    emit_ext(&e, G_EX_PUSHCOMBINE_V1);
    emit(&e, 0xE7000000u, 0);
    // 1-cycle, bilinear, no TLUT; opaque surface without Z.
    emit(&e, 0xE300001Fu, 0x00002C00u);
    emit(&e, 0xE200001Fu, 0x0F0A4000u);
    emit_ext(&e, 0x27);
    {
        const float f = forced_level >= 0.0f ? forced_level : art_level(rdram);
        const uint32_t level = (uint32_t)(f * 255.0f + 0.5f);
        emit(&e, 0xFA000000u, (level << 24) | (level << 16) | (level << 8) | 0xFFu);
    }
    // Colour = TEXEL0 * PRIM (the backdrop's own fade), alpha = 1.
    emit(&e, 0xFC11FE23u, 0xFFFFFDFEu);
    emit(&e, 0xFD180000u | (ART_WIDTH - 1), ART_PHYSICAL);
    const uint32_t clamp = (2u << 18) | (2u << 8);
    emit(&e, 0xF5180000u | (LOAD_LINE << 9), (7u << 24) | clamp);
    emit(&e, 0xF5180000u | (LOAD_LINE << 9), clamp);

    for (int row = 0; row < rows; row++) {
        const int t0 = row * STEP_T;
        const int t1 = t0 + STEP_T < ART_HEIGHT ? t0 + STEP_T : ART_HEIGHT;
        const int lt0 = t0 > 0 ? t0 - 1 : 0;
        const int lt1 = t1 < ART_HEIGHT ? t1 + 1 : ART_HEIGHT;
        const int y0 = (int)((top + t0 * scale) * 4.0f);
        const int y1 = (int)((top + t1 * scale) * 4.0f);
        for (int col = 0; col < cols; col++) {
            const int s0 = col * STEP_S;
            const int s1 = s0 + STEP_S < ART_WIDTH ? s0 + STEP_S : ART_WIDTH;
            const int ls0 = s0 > 0 ? s0 - 1 : 0;
            const int ls1 = s1 < ART_WIDTH ? s1 + 1 : ART_WIDTH;
            const uint32_t ul = ((uint32_t)(ls0 * 4) << 12) | (uint32_t)(lt0 * 4);
            const uint32_t lr = ((uint32_t)((ls1 - 1) * 4) << 12) | (uint32_t)((lt1 - 1) * 4);
            emit(&e, 0xF4000000u | ul, (7u << 24) | lr);
            emit(&e, 0xF2000000u | ul, lr);
            const int x0 = (int)((left + s0 * scale) * 4.0f);
            const int x1 = (int)((left + s1 * scale) * 4.0f);
            emit(&e, (RT64_EXT << 24) | G_EX_TEXRECT_V1, (ORIGIN_CENTER << 3) | ((uint32_t)ORIGIN_CENTER << 15));
            emit(&e, pack16(x0, y0), pack16(x1, y1));
            emit(&e, pack16(s0 * 32, t0 * 32), pack16(dsdx, dsdx));
        }
    }

    emit(&e, 0xE7000000u, 0);
    emit_ext(&e, 0x28);
    emit_ext(&e, G_EX_POPCOMBINE_V1);
    emit_ext(&e, G_EX_POPOTHERMODE_V1);
    emit_ext(&e, G_EX_POPSCISSOR_V1);
    emit(&e, RT64_HOOK, 0x2u << 28);
    n64_store_u32(rdram, GDLIST, e.cursor);
    if ((logs++ % 600) == 0) {
        fprintf(stderr, "[menu:art] drawn cmds=%u free=%zu aspect=%.3f\n",
                (unsigned)((e.cursor - start) / 8), spare, aspect);
    }
}

void func_0020B5B8_recomp(uint8_t* rdram, recomp_context* ctx);
void func_0020B5B8(uint8_t* rdram, recomp_context* ctx);
void func_00289758_recomp(uint8_t* rdram, recomp_context* ctx);
void func_002800A0_recomp(uint8_t* rdram, recomp_context* ctx);

static void main_menu_draw(uint8_t* rdram, recomp_context* ctx) {
    g_in_main_menu = 1;
    g_drawn_this_frame = 0;
    g_sub_shown = g_sub_this_frame;
    g_sub_this_frame = 0;
    func_00289758_recomp(rdram, ctx);
    g_in_main_menu = 0;
}

static void advance_text(uint8_t* rdram, recomp_context* ctx) {
    if (g_in_main_menu && !g_drawn_this_frame) {
        g_drawn_this_frame = 1;
        const gpr a0 = ctx->r4;
        const gpr a1 = ctx->r5;
        const n64ptr before = n64_load_u32(rdram, GDLIST);
        emit_art(rdram, g_sub_shown ? 2 : 1, -1.0f);
        if (n64_load_u32(rdram, GDLIST) != before) {
            func_0020B5B8(rdram, ctx);
        }
        ctx->r4 = a0;
        ctx->r5 = a1;
    } else if (!g_in_main_menu) {
        g_fresh = 1;
        g_backdrop_fade[0] = 1.0f;
        g_backdrop_fade[1] = 1.0f;
    }
    rate_fixes_text_before(rdram, n64_arg(ctx, 1));
    func_002800A0_recomp(rdram, ctx);
    rate_fixes_text_after(rdram);
}

void func_004143DC_recomp(uint8_t* rdram, recomp_context* ctx);

static float load_f32(uint8_t* rdram, n64ptr addr) {
    union { uint32_t u; float f; } v;
    v.u = n64_load_u32(rdram, addr);
    return v.f;
}

// Menus opened over the game (Single, pause, options) draw the same 4:3 backdrop;
// the wide sub-menu art takes its place, faded with the window.
static int game_menu_backdrop(uint8_t* rdram, recomp_context* ctx) {
    const n64ptr box = n64_arg(ctx, 1);
    const n64ptr window = n64_arg(ctx, 3);
    const float width = (float)(int32_t)n64_load_u32(rdram, box + 0x04) * load_f32(rdram, box + 0x0C);
    const float height = (float)(int32_t)n64_load_u32(rdram, box + 0x08) * load_f32(rdram, box + 0x10);
    if (width < 300.0f || height < 200.0f || !turok2_n64_in_ram(window)) {
        return 0;
    }
    float level = load_f32(rdram, window + 0x30) * load_f32(rdram, window + 0x34);
    level = level < 0.0f ? 0.0f : (level > 1.0f ? 1.0f : level);
    const gpr a0 = ctx->r4;
    const gpr a1 = ctx->r5;
    const n64ptr before = n64_load_u32(rdram, GDLIST);
    emit_art(rdram, 2, level);
    if (n64_load_u32(rdram, GDLIST) == before) {
        return 0;
    }
    func_0020B5B8(rdram, ctx);
    ctx->r4 = a0;
    ctx->r5 = a1;
    return 1;
}

// The title menu's own 4:3 backdrop is a big menu image; with the local art
// drawn behind the menu it is skipped so the wide art shows through.
static void draw_menu_image(uint8_t* rdram, recomp_context* ctx) {
    if (g_in_main_menu && g_pixels != NULL && getenv("TUROK2_NO_MENU_ART") == NULL) {
        const n64ptr item = n64_arg(ctx, 0);
        const n64ptr box = n64_arg(ctx, 1);
        const float width = (float)(int32_t)n64_load_u32(rdram, box + 0x04) * load_f32(rdram, box + 0x0C);
        const float height = (float)(int32_t)n64_load_u32(rdram, box + 0x08) * load_f32(rdram, box + 0x10);
        const uint32_t flags = n64_load_u32(rdram, item + 0x08);
        static unsigned logs;
        const int backdrop = width >= 300.0f && height >= 200.0f;
        if ((logs++ % 600) == 0) {
            fprintf(stderr, "[menu:art] image %.0fx%.0f flags=%08X skip=%d desc=%08X\n", width, height, flags, backdrop,
                    n64_load_u32(rdram, n64_arg(ctx, 3) + 0x14));
        }
        if (backdrop) {
            const n64ptr window = n64_arg(ctx, 3);
            const int sub = n64_load_u32(rdram, window + 0x14) != TITLE_MENU_DESC;
            if (sub) {
                g_sub_this_frame = 1;
            }
            g_backdrop_fade[sub] = load_f32(rdram, window + 0x30) * load_f32(rdram, window + 0x34);
            return;
        }
    }
    if (!g_in_main_menu && getenv("TUROK2_NO_MENU_ART") == NULL && load_pixels() && game_menu_backdrop(rdram, ctx)) {
        return;
    }
    func_004143DC_recomp(rdram, ctx);
}

HYBRID_REPLACE(004143DC, draw_menu_image)
HYBRID_REPLACE(00289758, main_menu_draw)
HYBRID_REPLACE(002800A0, advance_text)
