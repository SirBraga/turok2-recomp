#ifndef TUROK2_HYBRID_MENU_MOUSE_H
#define TUROK2_HYBRID_MENU_MOUSE_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct Turok2MenuMouse {
    float x;
    float y;
    float window_width;
    float window_height;
    unsigned int move_serial;
} Turok2MenuMouse;

void turok2_menu_mouse_set_position(float x, float y, float window_width, float window_height);
void turok2_menu_mouse_get(Turok2MenuMouse* out);
void turok2_menu_mouse_click(void);
int turok2_menu_mouse_take_click(void);
void turok2_menu_mouse_back(void);
int turok2_menu_mouse_take_back(void);
void turok2_menu_mark_drawn(void);
int turok2_menu_recently_drawn(void);

#ifdef __cplusplus
}
#endif

#endif
