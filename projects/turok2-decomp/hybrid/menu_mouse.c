#include <stdio.h>

#include "menu_mouse.h"
#include "n64mem.h"

enum {
    MENU_CURSOR = 0x00,
    MENU_CONTROLLER = 0x20,
    CONTROLLER_BUTTONS_SINGLE = 0xB4,
    BUTTON_A = 0x8000,
    BUTTON_B = 0x4000,
    ITEM_FLAGS = 0x08,
    ITEM_DEF = 0x18,
    DEF_SELECT = 0x1C,
    LAYOUT_INDEX = 0x00,
    LAYOUT_LEFT = 0x14,
    LAYOUT_RIGHT = 0x18,
    LAYOUT_TOP = 0x1C,
    LAYOUT_BOTTOM = 0x20,
    ITEM_SELECTABLE = 0x01800000,
    HIGHLIGHT_MARGIN = 4,
    SCREEN_WIDTH = 0x800C2030,
    SCREEN_HEIGHT = 0x800C2034,
    MAX_ITEMS = 64,
};

typedef struct ItemRect {
    int32_t index;
    int32_t left;
    int32_t right;
    int32_t top;
    int32_t bottom;
} ItemRect;

typedef struct DrawnMenu {
    n64ptr menu;
    int count;
    ItemRect items[MAX_ITEMS];
} DrawnMenu;

static DrawnMenu g_drawing;
static DrawnMenu g_drawn;
static unsigned int g_handled_move_serial;

void func_004156FC_recomp(uint8_t* rdram, recomp_context* ctx);
void func_0041531C_recomp(uint8_t* rdram, recomp_context* ctx);
void func_00416168_recomp(uint8_t* rdram, recomp_context* ctx);

static int item_selectable(uint8_t* rdram, n64ptr item) {
    const uint32_t flags = n64_load_u32(rdram, item + ITEM_FLAGS);
    const n64ptr def = n64_load_u32(rdram, item + ITEM_DEF);
    if ((flags & ITEM_SELECTABLE) != ITEM_SELECTABLE || !turok2_n64_readable(def)) {
        return 0;
    }
    return n64_load_u32(rdram, def + DEF_SELECT) != 0;
}

static void menu_draw(uint8_t* rdram, recomp_context* ctx) {
    g_drawing.menu = n64_arg(ctx, 0);
    g_drawing.count = 0;
    func_004156FC_recomp(rdram, ctx);
    g_drawn = g_drawing;
    turok2_menu_mark_drawn();
}

static void menu_item_draw_text(uint8_t* rdram, recomp_context* ctx) {
    const n64ptr item = n64_arg(ctx, 0);
    const n64ptr layout = n64_arg(ctx, 1);
    if (n64_arg(ctx, 3) == g_drawing.menu && g_drawing.count < MAX_ITEMS && item_selectable(rdram, item)) {
        ItemRect* rect = &g_drawing.items[g_drawing.count++];
        rect->index = (int32_t)n64_load_u32(rdram, layout + LAYOUT_INDEX);
        rect->left = (int32_t)n64_load_u32(rdram, layout + LAYOUT_LEFT) - HIGHLIGHT_MARGIN;
        rect->right = (int32_t)n64_load_u32(rdram, layout + LAYOUT_RIGHT) + HIGHLIGHT_MARGIN;
        rect->top = (int32_t)n64_load_u32(rdram, layout + LAYOUT_TOP);
        rect->bottom = (int32_t)n64_load_u32(rdram, layout + LAYOUT_BOTTOM);
    }
    func_00416168_recomp(rdram, ctx);
}

static int mouse_to_screen(uint8_t* rdram, const Turok2MenuMouse* mouse, float* sx, float* sy) {
    const float screen_w = (float)(int32_t)MEM_W(0, n64_reg(SCREEN_WIDTH));
    const float screen_h = (float)(int32_t)MEM_W(0, n64_reg(SCREEN_HEIGHT));
    if (mouse->window_width <= 0.0f || mouse->window_height <= 0.0f || screen_w <= 0.0f || screen_h <= 0.0f) {
        return 0;
    }
    const float aspect = 4.0f / 3.0f;
    float content_w = mouse->window_width;
    float content_h = mouse->window_height;
    if (content_w / content_h > aspect) {
        content_w = content_h * aspect;
    } else {
        content_h = content_w / aspect;
    }
    const float origin_x = (mouse->window_width - content_w) * 0.5f;
    const float origin_y = (mouse->window_height - content_h) * 0.5f;
    *sx = (mouse->x - origin_x) * screen_w / content_w;
    *sy = (mouse->y - origin_y) * screen_h / content_h;
    return 1;
}

static const ItemRect* hovered_item(uint8_t* rdram, const Turok2MenuMouse* mouse) {
    float sx = 0.0f;
    float sy = 0.0f;
    if (!mouse_to_screen(rdram, mouse, &sx, &sy)) {
        return 0;
    }
    for (int i = 0; i < g_drawn.count; ++i) {
        const ItemRect* rect = &g_drawn.items[i];
        if (sx >= rect->left && sx < rect->right && sy >= rect->top && sy < rect->bottom) {
            return rect;
        }
    }
    return 0;
}

static void menu_update(uint8_t* rdram, recomp_context* ctx) {
    const n64ptr menu = n64_arg(ctx, 0);
    if (menu == g_drawn.menu) {
        Turok2MenuMouse mouse;
        turok2_menu_mouse_get(&mouse);
        const int clicked = turok2_menu_mouse_take_click();
        const ItemRect* hovered = hovered_item(rdram, &mouse);
        const int moved = mouse.move_serial != g_handled_move_serial;
        g_handled_move_serial = mouse.move_serial;
        if (clicked) {
            float sx = -1.0f;
            float sy = -1.0f;
            mouse_to_screen(rdram, &mouse, &sx, &sy);
            fprintf(stderr, "[menu:mouse] menu=%08X items=%d win=%.0fx%.0f mouse=%.0f,%.0f screen=%.1f,%.1f hovered=%d clicked=%d",
                menu, g_drawn.count, mouse.window_width, mouse.window_height, mouse.x, mouse.y, sx, sy,
                hovered ? hovered->index : -1, clicked);
            if (g_drawn.count > 0) {
                fprintf(stderr, " first=[%d %d %d %d]", g_drawn.items[0].left, g_drawn.items[0].right,
                    g_drawn.items[0].top, g_drawn.items[0].bottom);
            }
            fputc('\n', stderr);
        }
        if (hovered != 0 && (moved || clicked)) {
            MEM_H(MENU_CURSOR, n64_reg(menu)) = (int16_t)hovered->index;
        }
        uint32_t injected = 0;
        if (hovered != 0 && clicked) {
            injected |= BUTTON_A;
        }
        if (turok2_menu_mouse_take_back()) {
            injected |= BUTTON_B;
        }
        const n64ptr controller = n64_load_u32(rdram, menu + MENU_CONTROLLER);
        if (injected != 0 && turok2_n64_readable(controller)) {
            const n64ptr single = controller + CONTROLLER_BUTTONS_SINGLE;
            n64_store_u32(rdram, single, n64_load_u32(rdram, single) | injected);
        }
    }
    func_0041531C_recomp(rdram, ctx);
}

HYBRID_REPLACE(004156FC, menu_draw)
HYBRID_REPLACE(0041531C, menu_update)
HYBRID_REPLACE(00416168, menu_item_draw_text)
