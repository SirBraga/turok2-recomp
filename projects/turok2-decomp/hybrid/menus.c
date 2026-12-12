#include <stdio.h>

#include "n64mem.h"

enum {
    ITEM_FLAGS = 0x08,
    ITEM_TEXT = 0x14,
    ITEM_SHOWN_AND_ENABLED = 0x01800000,
    DESC_ROW_SIZE = 0x24,
    OPTIONS_MENU_DESC = 0x0043A230,
};

enum {
    SETTINGS = 0x8011AAD8,
    SETTINGS_DEFAULT_SLOT = SETTINGS + 0x40,
    SETTINGS_SLOTS = SETTINGS + 0x80,
    PLAYER_OPTIONS_SIZE = 0x40,
    OPTION_CONTROL_TYPE = 0x2B,
    OPTION_LOOK_SPRING = 0x2D,
    OPTION_AUTO_AIM = 0x2E,
    OPTION_WEAPON_SELECT = 0x31,
    PAK_CHECK_STARTED = 0x800B6D64,
    PAK_CHECK_DONE = 0x8011F148,
    SHOW_EXPANSION_PAK_SCREEN = 0x800B6D68,
};

void func_0041BD2C_recomp(uint8_t* rdram, recomp_context* ctx);
void func_0028917C_recomp(uint8_t* rdram, recomp_context* ctx);
void func_00289258_recomp(uint8_t* rdram, recomp_context* ctx);
void func_0028908C(uint8_t* rdram, recomp_context* ctx);
void func_0028932C_recomp(uint8_t* rdram, recomp_context* ctx);
void func_00416644_recomp(uint8_t* rdram, recomp_context* ctx);
void func_0042085C(uint8_t* rdram, recomp_context* ctx);

enum {
    RUMBLE_PAK_MSG_DESC = 0x0043BD20,
    RUMBLE_PAK_MSG_B_DESC = 0x0043BD44,
    PAK_MESSAGE_KIND = 0x801309C0,
    PAK_MESSAGE_RUMBLE_B = 0x8013098C,
    PAK_MESSAGE_KIND_RUMBLE = 9,
    STUB_MENU = 0x00475800,
    STUB_MENU_SIZE = 0x60,
    MENU_PLAYER = 0x1C,
    MENU_CONTROLLER = 0x20,
    MENU_CONTEXT = 0x24,
};

static void force_option_off(uint8_t* rdram, uint32_t offset) {
    MEM_B(offset, n64_reg(SETTINGS_DEFAULT_SLOT)) = 0;
    for (uint32_t slot = 0; slot < 4; ++slot) {
        MEM_B(offset, n64_reg(SETTINGS_SLOTS + slot * PLAYER_OPTIONS_SIZE)) = 0;
    }
}

static void hide_menu_item(uint8_t* rdram, recomp_context* ctx) {
    const n64ptr item = n64_arg(ctx, 0);
    const uint32_t flags = n64_load_u32(rdram, item + ITEM_FLAGS);
    n64_store_u32(rdram, item + ITEM_FLAGS, flags & ~(uint32_t)ITEM_SHOWN_AND_ENABLED);
    ctx->r2 = 0;
}

static void print_guest_string(uint8_t* rdram, n64ptr text) {
    if (!turok2_n64_in_ram(text)) {
        return;
    }
    fputs(" \"", stderr);
    for (uint32_t i = 0; i < 48; ++i) {
        const char c = (char)MEM_BU(0, n64_reg(text + i));
        if (c == '\0') {
            break;
        }
        fputc((c >= 32 && c < 127) ? c : '?', stderr);
    }
    fputc('"', stderr);
}

static void dump_menu_desc(uint8_t* rdram, n64ptr desc) {
    const n64ptr rows = n64_load_u32(rdram, desc);
    const int16_t count = (int16_t)n64_load_u16(rdram, desc + 4);
    fprintf(stderr, "[menu:dump] desc=%08X rows=%08X count=%d\n", desc, rows, count);
    for (int16_t i = 0; i < count && i < 64; ++i) {
        const n64ptr row = rows + (uint32_t)i * DESC_ROW_SIZE;
        const n64ptr data = n64_load_u32(rdram, row + 0x10);
        fprintf(stderr,
            "[menu:dump] %2d type=%d flags=%08X x=%u y=%u link=%08X data=%08X draw=%08X update=%08X select=%08X param=%04X",
            i, (int16_t)n64_load_u16(rdram, row), n64_load_u32(rdram, row + 4),
            n64_load_u16(rdram, row + 8), n64_load_u16(rdram, row + 0xA),
            n64_load_u32(rdram, row + 0xC), data, n64_load_u32(rdram, row + 0x14),
            n64_load_u32(rdram, row + 0x18), n64_load_u32(rdram, row + 0x1C),
            n64_load_u16(rdram, row + 0x20));
        print_guest_string(rdram, data);
        fputc('\n', stderr);
    }
}

static void options_menu_init(uint8_t* rdram, recomp_context* ctx) {
    func_0041BD2C_recomp(rdram, ctx);
    static int dumped = 0;
    if (!dumped) {
        dumped = 1;
        dump_menu_desc(rdram, OPTIONS_MENU_DESC);
    }
}

static void hide_control_type(uint8_t* rdram, recomp_context* ctx) {
    force_option_off(rdram, OPTION_CONTROL_TYPE);
    hide_menu_item(rdram, ctx);
}

static void legal_retrace(uint8_t* rdram, recomp_context* ctx) {
    MEM_W(0, n64_reg(SHOW_EXPANSION_PAK_SCREEN)) = 0;
    func_0028932C_recomp(rdram, ctx);
}

static void hide_look_spring(uint8_t* rdram, recomp_context* ctx) {
    force_option_off(rdram, OPTION_LOOK_SPRING);
    hide_menu_item(rdram, ctx);
}

static void hide_auto_aim(uint8_t* rdram, recomp_context* ctx) {
    force_option_off(rdram, OPTION_AUTO_AIM);
    hide_menu_item(rdram, ctx);
}

static void hide_weapon_select(uint8_t* rdram, recomp_context* ctx) {
    force_option_off(rdram, OPTION_WEAPON_SELECT);
    hide_menu_item(rdram, ctx);
}

static void pak_check_retrace(uint8_t* rdram, recomp_context* ctx) {
    if (MEM_W(0, n64_reg(PAK_CHECK_STARTED)) != 0) {
        MEM_W(0, n64_reg(PAK_CHECK_DONE)) = 1;
    }
    func_0028917C_recomp(rdram, ctx);
}

static void pak_check_draw(uint8_t* rdram, recomp_context* ctx) {
    if (MEM_W(0, n64_reg(PAK_CHECK_STARTED)) != 0) {
        func_0028908C(rdram, ctx);
    }
}

static void confirm_rumble_notice(uint8_t* rdram, recomp_context* ctx, int variant_b) {
    const n64ptr context = n64_load_u32(rdram, (n64ptr)ctx->r29 + 0x10);
    for (uint32_t offset = 0; offset < STUB_MENU_SIZE; offset += 4) {
        n64_store_u32(rdram, STUB_MENU + offset, 0);
    }
    n64_store_u32(rdram, STUB_MENU + MENU_PLAYER, n64_arg(ctx, 2));
    n64_store_u32(rdram, STUB_MENU + MENU_CONTROLLER, n64_arg(ctx, 3));
    n64_store_u32(rdram, STUB_MENU + MENU_CONTEXT, context);
    MEM_W(0, n64_reg(PAK_MESSAGE_KIND)) = PAK_MESSAGE_KIND_RUMBLE;
    MEM_W(0, n64_reg(PAK_MESSAGE_RUMBLE_B)) = variant_b;
    ctx->r4 = 0;
    ctx->r5 = n64_reg(STUB_MENU);
    func_0042085C(rdram, ctx);
    ctx->r2 = 0;
}

static void menu_pool_open_menu(uint8_t* rdram, recomp_context* ctx) {
    const n64ptr desc = n64_arg(ctx, 1);
    if (desc == RUMBLE_PAK_MSG_DESC || desc == RUMBLE_PAK_MSG_B_DESC) {
        confirm_rumble_notice(rdram, ctx, desc == RUMBLE_PAK_MSG_B_DESC);
        return;
    }
    func_00416644_recomp(rdram, ctx);
}

HYBRID_REPLACE(00416644, menu_pool_open_menu)
HYBRID_REPLACE(0041BF6C, hide_control_type)
HYBRID_REPLACE(0028932C, legal_retrace)
HYBRID_REPLACE(0041C0F4, hide_look_spring)
HYBRID_REPLACE(0041C1BC, hide_auto_aim)
HYBRID_REPLACE(0041C718, hide_weapon_select)
HYBRID_REPLACE(0028917C, pak_check_retrace)
HYBRID_REPLACE(00289258, pak_check_draw)
HYBRID_REPLACE(0041C798, hide_menu_item)
HYBRID_REPLACE(0041A1D8, hide_menu_item)
HYBRID_REPLACE(0041BD2C, options_menu_init)
