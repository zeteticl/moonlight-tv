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
    unsigned merged, stalls, late, discarded, frames;
    unsigned builds, hits;
    uint32_t build_us, copy_us, present_us;
    bool trial_pending;
    uint32_t trial_frame_ms, trial_render_us;
} ui_timing_t;

// Latch only the first submission after each simulated action. Subsequent
// animation frames must not overwrite its latency before the next timer tick.
static inline void ui_trial_frame(ui_timing_t *t, uint32_t now) {
    if (!t->trial_pending) return;
    t->trial_pending=false;
    t->trial_frame_ms=now;
    t->trial_render_us=t->copy_us+t->present_us;
}

static inline void ui_timing_start(ui_timing_t *t, uint32_t event_ms) {
    // Keep the oldest outstanding input. Multiple events may share a frame.
    if (t->pending) { t->merged++; return; }
    t->start = event_ms;
    t->pending = true;
}

static inline void ui_timing_present(ui_timing_t *t, uint32_t now) {
    if (!t->pending) return;
    t->pending = false;
    uint32_t delta = now - t->start;
    if (delta > INT32_MAX) { t->discarded++; return; }
    if (delta > 2000) t->late++;
    t->samples[t->next] = delta;
    t->next = (t->next + 1) % UI_TIMING_LENGTH;
    if (t->count < UI_TIMING_LENGTH) t->count++;
}

static inline unsigned ui_timing_average(const ui_timing_t *t, unsigned *peak) {
    uint64_t sum = 0;
    *peak = 0;
    for (unsigned i = 0; i < t->count; ++i) {
        sum += t->samples[i];
        if (t->samples[i] > *peak) *peak = t->samples[i];
    }
    return t->count ? (sum + t->count / 2) / t->count : 0;
}

static inline unsigned ui_timing_p95(const ui_timing_t *t) {
    uint32_t sorted[UI_TIMING_LENGTH];
    for (unsigned i=0; i<t->count; ++i) {
        unsigned j=i;
        while(j && sorted[j-1]>t->samples[i]) { sorted[j]=sorted[j-1]; --j; }
        sorted[j]=t->samples[i];
    }
    return t->count ? sorted[(t->count*95+99)/100-1] : 0;
}
