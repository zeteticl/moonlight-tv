#pragma once
#include "screen_touch.h"

typedef struct {
    float x[SCREEN_CONTACTS], y[SCREEN_CONTACTS], start_x, start_y, scroll, span;
    unsigned began, fingers, max_fingers;
    bool drag, moved, consumed, pad_active, keyboard, menu, zoom;
} lab_gesture_t;

typedef struct { int x, y, size; } lab_pad_t;
static inline lab_pad_t lab_pad(int i, int w, int h, int scale, bool top) {
    static const int dx[4]={1,2,1,0}, dy[4]={0,1,2,1};
    int short_side = w < h ? w : h;
    int unit = short_side * (9 + 2 * scale) / 100;
    if (unit < 1) unit = 1;
    int left = i < 4 ? unit/3 : w - unit*3 - unit/3;
    int y = top ? unit/3 : h - unit*3 - unit/3;
    if (i == 8) return (lab_pad_t){(w-unit)/2, y+unit, unit};
    return (lab_pad_t){left+unit*dx[i%4], y+unit*dy[i%4], unit};
}

static inline int lab_pad_hit(int x, int y, int w, int h, int scale, bool top) {
    for (int i=0; i<9; i++) {
        lab_pad_t p = lab_pad(i,w,h,scale,top);
        if (x >= p.x && x < p.x+p.size && y >= p.y && y < p.y+p.size) return i;
    }
    return -1;
}
