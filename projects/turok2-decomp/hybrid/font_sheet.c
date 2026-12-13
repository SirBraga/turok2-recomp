#include "authored_clock.h"
#include <stdlib.h>

/* TUROK2_FONT_SHEET=1: every COnScreen__DrawText also draws one page of every font's glyphs,
 * cycling through the three fonts and all character codes, so a texture dump catches every
 * glyph for the HD font pack. Off by default; the game's own text is drawn unchanged. */

enum {
    FIRST_CHAR = 0x20,
    LAST_CHAR = 0xFF,
    PER_LINE = 8,
    LINES = 4,
    PAGE_CHARS = PER_LINE * LINES,
    LANGUAGES = 3,
    GENS_PER_PAGE = 24,

    FRAME_SIZE = 0x200,
    TEXT_AT = 0x40,
    ARG_HEIGHT = 0x10,
    ARG_SHADOW = 0x14,
    ARG_ALPHA = 0x18,
    ARG_LANGUAGE = 0x1C,
};

void func_0027874C_recomp(uint8_t* rdram, recomp_context* ctx);

static int sheet_enabled(void) {
    static int enabled = -1;
    if (enabled < 0) {
        const char* v = getenv("TUROK2_FONT_SHEET");
        enabled = v != NULL && v[0] == '1';
    }
    return enabled;
}

static uint32_t f32_bits(float value) {
    union { float f; uint32_t u; } v;
    v.f = value;
    return v.u;
}

static void draw_line(uint8_t* rdram, recomp_context* ctx, const recomp_context* entry, int language,
                      int first, int count, float x, float y) {
    const n64ptr sp = (n64ptr)entry->r29 - FRAME_SIZE;
    const n64ptr text = sp + TEXT_AT;
    for (int i = 0; i < count; i++) {
        MEM_B(i, n64_reg(text)) = (int8_t)(first + i);
    }
    MEM_B(count, n64_reg(text)) = 0;

    *ctx = *entry;
    ctx->r29 = n64_reg(sp);
    ctx->r4 = n64_reg(text);
    ctx->r5 = (gpr)(int32_t)f32_bits(x);
    ctx->r6 = (gpr)(int32_t)f32_bits(y);
    ctx->r7 = (gpr)(int32_t)f32_bits(1.0f);
    n64_store_u32(rdram, sp + ARG_HEIGHT, f32_bits(1.0f));
    n64_store_u32(rdram, sp + ARG_SHADOW, 0);
    n64_store_u32(rdram, sp + ARG_ALPHA, 255);
    n64_store_u32(rdram, sp + ARG_LANGUAGE, (uint32_t)language);
    func_0027874C_recomp(rdram, ctx);
}

static void draw_page(uint8_t* rdram, recomp_context* ctx, const recomp_context* entry) {
    const int pages_per_language = (LAST_CHAR - FIRST_CHAR + PAGE_CHARS) / PAGE_CHARS;
    const uint32_t page = (turok2_update_gen() / GENS_PER_PAGE) % (uint32_t)(pages_per_language * LANGUAGES);
    const int language = (int)(page / (uint32_t)pages_per_language);
    const int start = FIRST_CHAR + (int)(page % (uint32_t)pages_per_language) * PAGE_CHARS;
    for (int line = 0; line < LINES; line++) {
        const int first = start + line * PER_LINE;
        if (first > LAST_CHAR) {
            break;
        }
        const int count = (LAST_CHAR - first + 1) < PER_LINE ? (LAST_CHAR - first + 1) : PER_LINE;
        draw_line(rdram, ctx, entry, language, first, count, 24.0f, 24.0f + (float)line * 36.0f);
    }
}

static void font_sheet_draw_text(uint8_t* rdram, recomp_context* ctx) {
    if (!sheet_enabled()) {
        func_0027874C_recomp(rdram, ctx);
        return;
    }
    static uint32_t drawn_gen = 0xFFFFFFFFu;
    const recomp_context entry = *ctx;
    func_0027874C_recomp(rdram, ctx);
    const uint32_t gen = turok2_update_gen();
    if (gen != drawn_gen) {
        drawn_gen = gen;
        draw_page(rdram, ctx, &entry);
    }
    const recomp_context after = *ctx;
    *ctx = entry;
    ctx->r2 = after.r2;
}

HYBRID_REPLACE(0027874C, font_sheet_draw_text)
