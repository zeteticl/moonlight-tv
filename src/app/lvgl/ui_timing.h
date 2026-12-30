#pragma once
#include <stdbool.h>
#include <stdint.h>

// UI thread only. Each arrow press or finger down can start one observation.
// Retain only elapsed times, never key codes, touch coordinates or host details.
enum { UI_TIMING_LENGTH = 32 };
typedef struct {
    uint32_t samples[UI_TIMING_LENGTH];
    uint32_t start;
    unsigned count, next;
    bool pending;
} ui_timing_t;

static inline void ui_timing_start(ui_timing_t *t, uint32_t event_ms) {
    t->start = event_ms;
    t->pending = true;
}

static inline void ui_timing_present(ui_timing_t *t, uint32_t now) {
    if (!t->pending) return;
    t->pending = false;
    uint32_t delta = now - t->start;
    if (delta > 2000) return; // No visible change before the next activity or app switch.
    t->samples[t->next] = delta;
    t->next = (t->next + 1) % UI_TIMING_LENGTH;
    if (t->count < UI_TIMING_LENGTH) t->count++;
}

static inline unsigned ui_timing_average(const ui_timing_t *t, unsigned *peak) {
    unsigned sum = 0;
    *peak = 0;
    for (unsigned i = 0; i < t->count; ++i) {
        sum += t->samples[i];
        if (t->samples[i] > *peak) *peak = t->samples[i];
    }
    return t->count ? (sum + t->count / 2) / t->count : 0;
}
