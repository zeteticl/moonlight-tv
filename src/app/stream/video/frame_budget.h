#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <Limelight.h>

#define LAB_FRAME_LIMIT (32u * 1024u * 1024u)

// SS4S consumes a frame synchronously. A single complete entry stays owned
// by the calling engine until the callback returns. Never combine adjacent
// pointers: Common C fragments may come from separate allocations.
static inline const unsigned char *lab_frame_data(const LENTRY *part, size_t bytes,
                                                  unsigned char *scratch, size_t capacity,
                                                  bool borrow) {
    if (!part || !bytes || bytes > LAB_FRAME_LIMIT) return NULL;
    if (borrow && !part->next)
        return part->length > 0 && (size_t)part->length == bytes ?
            (const unsigned char *)part->data : NULL;
    if (!scratch || capacity < bytes) return NULL;
    size_t used = 0;
    for (; part; part = part->next) {
        if (!part->data || part->length <= 0 || (size_t)part->length > bytes - used) return NULL;
        memcpy(scratch + used, part->data, (size_t)part->length);
        used += (size_t)part->length;
    }
    return used == bytes ? scratch : NULL;
}

// Leave a 1 ms margin for timer granularity. A slow handoff temporarily
// disables optional smoothing, never dependency checks or keyframe recovery.
static inline int lab_guard_pause(int ms, unsigned hold, uint64_t age_us) {
    if (ms <= 0) return ms;
    if (hold || age_us >= 1000) return 0;
    return ms > 1 ? 1 : ms;
}

static inline unsigned lab_guard_hold(unsigned hold, uint64_t elapsed_us) {
    return elapsed_us >= 8000 ? 8 : hold ? hold - 1 : 0;
}

static inline bool lab_late_frame(uint64_t elapsed_us, unsigned fps) {
    return fps && elapsed_us > 1000000u / fps;
}
