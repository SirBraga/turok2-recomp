#include <atomic>
#include <chrono>
#include <mutex>

#include "menu_mouse.h"

namespace {
using Clock = std::chrono::steady_clock;
constexpr auto kMenuActiveWindow = std::chrono::milliseconds(250);

std::mutex g_mouse_mutex;
Turok2MenuMouse g_mouse{};
std::atomic<bool> g_click{false};
std::atomic<bool> g_back{false};
std::atomic<Clock::rep> g_last_drawn{0};
}

extern "C" void turok2_menu_mouse_set_position(float x, float y, float window_width, float window_height) {
    std::lock_guard lock(g_mouse_mutex);
    g_mouse.x = x;
    g_mouse.y = y;
    g_mouse.window_width = window_width;
    g_mouse.window_height = window_height;
    ++g_mouse.move_serial;
}

extern "C" void turok2_menu_mouse_get(Turok2MenuMouse* out) {
    std::lock_guard lock(g_mouse_mutex);
    *out = g_mouse;
}

extern "C" void turok2_menu_mouse_click(void) {
    g_click.store(true, std::memory_order_release);
}

extern "C" int turok2_menu_mouse_take_click(void) {
    return g_click.exchange(false, std::memory_order_acq_rel) ? 1 : 0;
}

extern "C" void turok2_menu_mouse_back(void) {
    g_back.store(true, std::memory_order_release);
}

extern "C" int turok2_menu_mouse_take_back(void) {
    return g_back.exchange(false, std::memory_order_acq_rel) ? 1 : 0;
}

extern "C" void turok2_menu_mark_drawn(void) {
    g_last_drawn.store(Clock::now().time_since_epoch().count(), std::memory_order_relaxed);
}

extern "C" int turok2_menu_recently_drawn(void) {
    const Clock::rep last = g_last_drawn.load(std::memory_order_relaxed);
    if (last == 0) {
        return 0;
    }
    const Clock::duration age = Clock::now().time_since_epoch() - Clock::duration(last);
    return age < kMenuActiveWindow ? 1 : 0;
}
