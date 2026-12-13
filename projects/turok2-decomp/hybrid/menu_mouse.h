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
void turok2_title_mark_drawn(float fade);
float turok2_title_fade(void);
int turok2_title_recently_drawn(void);
void turok2_set_window_aspect(float aspect);
float turok2_window_aspect(void);
void turok2_set_menu_art_path(const char* path);
const char* turok2_menu_art_path(void);

#ifdef __cplusplus
}
#endif

#endif
