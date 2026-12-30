#pragma once
#include <stdbool.h>
#include <stdint.h>

// UI gestures and mouse fallback use one contact. Native host touch can
// use up to ten. Finger identifiers are opaque 64-bit values, including 0.
enum { SCREEN_CONTACTS = 10 };
typedef struct {
    int64_t device, finger;
    bool down;
} screen_contact_t;

typedef struct {
    screen_contact_t slots[SCREEN_CONTACTS];
} screen_touch_t;

typedef enum { SCREEN_DOWN, SCREEN_MOVE, SCREEN_UP } screen_action_t;

static inline int screen_contact(screen_touch_t *touch, int limit, int64_t device, int64_t finger,
                                 screen_action_t action) {
    int free_slot = -1;
    for (int i = 0; i < limit && i < SCREEN_CONTACTS; i++) {
        screen_contact_t *c = &touch->slots[i];
        if (!c->down) {
            if (free_slot < 0) free_slot = i;
            continue;
        }
        if (c->device != device || c->finger != finger) continue;
        if (action == SCREEN_DOWN) return -1;
        if (action == SCREEN_UP) c->down = false;
        return i;
    }
    if (action != SCREEN_DOWN || free_slot < 0) return -1;
    touch->slots[free_slot] = (screen_contact_t){device, finger, true};
    return free_slot;
}

static inline float screen_normal(float p) {
    if (!(p > 0)) return 0;
    return p >= 1 ? 1 : p;
}

static inline int screen_pixel(float p, int extent) {
    if (extent <= 1) return 0;
    int pos = (int)(screen_normal(p) * (float)extent);
    return pos < extent ? pos : extent - 1;
}
