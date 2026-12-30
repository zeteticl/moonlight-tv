#pragma once

#include <stdbool.h>
#include <stdint.h>

// Frame numbers belong to the stream, not to a one-second stats window.
// A gap means a frame did not reach this callback in sequence. It can also
// result from waiting for a keyframe, so it is not a count of lost UDP packets.
typedef struct {
    uint32_t newest;
    bool started;
} video_sequence_t;

// Zero means a duplicate or stale sample. Otherwise, advance minus one is the gap.
static inline uint32_t video_frame_advance(video_sequence_t *sequence, uint32_t number) {
    if (!sequence->started) {
        sequence->started = true;
        sequence->newest = number;
        return 1;
    }
    // Use unsigned modular distance even when Limelight's signed int wraps.
    uint32_t distance = number - sequence->newest;
    if (distance == 0 || distance > INT32_MAX) {
        return 0;
    }
    sequence->newest = number;
    return distance;
}

typedef struct {
    uint64_t total;
    uint32_t samples;
} host_latency_t;

static inline void host_latency_add(host_latency_t *latency, uint16_t tenths_ms) {
    // Limelight uses zero for a missing measurement, including repeated frames.
    if (tenths_ms != 0) {
        latency->total += tenths_ms;
        latency->samples++;
    }
}

static inline float host_latency_ms(const host_latency_t *latency) {
    return latency->samples ? (float) latency->total / (float) latency->samples / 10.0f : 0.0f;
}
