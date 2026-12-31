#pragma once
#include <stdbool.h>
#include <stdint.h>

// LVGL's four SDL input drivers all request another read after 1 ms. SDL
// events stay queued until the next pump. Limit the idle polling frequency
// without changing the streaming loop or sleeping for a full frame on input.
static inline unsigned menu_wait_ms(int mode, bool stream, uint32_t inactive, uint32_t elapsed) {
    if (stream) return 1;
    static const uint8_t busy_ms[] = {6, 5, 3, 2};
    static const uint8_t quiet_ms[] = {15, 12, 10, 8};
    if (mode < 0 || mode > 3) mode = 2;
    unsigned goal = inactive < 260 ? busy_ms[mode] : quiet_ms[mode];
    return elapsed < goal ? goal - elapsed : 1;
}

// The decoder and network run independently of the main input loop.
static inline unsigned stream_wait_ms(bool idle_stream, uint32_t since_input, uint32_t elapsed) {
    if (!idle_stream || since_input < 500 || elapsed >= 2) return 1;
    return 3 - elapsed;
}

static inline unsigned stream_poll_ms(bool idle,bool quiet,uint32_t inactive,uint32_t elapsed) {
    if (idle && quiet && inactive>=2000 && elapsed<5) return 6-elapsed;
    return stream_wait_ms(idle,inactive,elapsed);
}

// LVGL repeats held direction keys every 100 ms. Show the first selection
// immediately and settle the details once the user stops traversing the list.
enum { MENU_SETTLE_MS = 125 };
typedef struct {
    uint32_t last;
    bool started;
} menu_navigation_t;

static inline bool menu_defer(menu_navigation_t *nav, uint32_t now, bool keypad) {
    bool defer = keypad && nav->started && now - nav->last < MENU_SETTLE_MS;
    nav->started = keypad;
    nav->last = now;
    return defer;
}
