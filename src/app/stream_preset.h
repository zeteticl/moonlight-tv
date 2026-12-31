#pragma once
#include <stdbool.h>
#include <string.h>
#include "lab_options.h"
#include "stream/video/lab_policy.h"

enum { ML_720P60, ML_BALANCED, ML_HIGH_QUALITY, ML_CUSTOM, ML_PRESET_COUNT };

typedef struct {
    int width, height, fps, kbps;
    bool hevc;
} ml_picture_t;

static inline const char *ml_preset_key(int id) {
    static const char *const keys[] = {"720p60", "balanced", "high", "custom"};
    return keys[id >= 0 && id < ML_PRESET_COUNT ? id : ML_CUSTOM];
}

static inline int ml_preset_parse(const char *value) {
    for (int i = 0; value && i < ML_PRESET_COUNT; ++i)
        if (!strcmp(ml_preset_key(i), value)) return i;
    return ML_CUSTOM;
}

// Only the session uses these values. The saved Custom fields remain independent.
static inline const ml_picture_t *ml_picture(int id, bool compare_1080) {
    static const ml_picture_t pictures[] = {
        [ML_720P60]       = {1280,  720, 60, 10000, false},
        [ML_BALANCED]     = {1920, 1080, 60, 10000, true},
        [ML_HIGH_QUALITY] = {1920, 1080, 60, 20000, true}
    };
    if (compare_1080) id = ML_HIGH_QUALITY;
    return id >= 0 && id < ML_CUSTOM ? &pictures[id] : NULL;
}

static inline void ml_stream_defaults(lab_options_t *lab) {
    lab->stream_preset = ML_HIGH_QUALITY;
    lab->recommended = true;
}

static inline ml_picture_t ml_limit_picture(ml_picture_t p, unsigned width, unsigned height,
                                           unsigned fps, unsigned kbps) {
    // Keep the 16:9 geometry and even dimensions for the decoder.
    if ((width && width < (unsigned)p.width) || (height && height < (unsigned)p.height)) {
        unsigned units = 40; // 1280x720 or smaller
        if (width && width / 32 < units) units = width / 32;
        if (height && height / 18 < units) units = height / 18;
        if (units) {
            p.width = 32 * units;
            p.height = 18 * units;
        }
    }
    if (fps && fps < (unsigned)p.fps) p.fps = (int)fps;
    if (kbps && kbps < (unsigned)p.kbps) p.kbps = (int)kbps;
    return p;
}

// Apply only to the session copy. Auto Test must still run its own mode plan.
static inline void ml_connection_apply(lab_options_t *lab) {
    if (!lab->recommended || lab->auto_test) return;
    lab->engine = LAB_LOW;
    lab->profile = 0;
    lab->guard_60 = true;
    lab->rate_mode = 0;
}
