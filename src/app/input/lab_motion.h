#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    int16_t left, right;
} lab_axes_t;

// Horizontal sweep only. Use an integral number of cycles to avoid one-sided travel.
static inline lab_axes_t lab_sweep(uint32_t elapsed, int seconds, bool left, bool right,
                                  int strength, int half_period, bool reverse) {
    if (seconds<1 || seconds>1800 || half_period<250 || half_period>2000 ||
        strength<1 || strength>100 || (!left && !right)) return (lab_axes_t){0};
    uint32_t length = seconds * 1000u;
    uint32_t cycle = 2u * half_period;
    if (elapsed >= length - length%cycle) return (lab_axes_t){0};
    int x = 32767 * strength / 100;
    if (!!(elapsed % cycle < (uint32_t)half_period) != reverse) x = -x;
    return (lab_axes_t){left ? x : 0, right ? x : 0};
}
