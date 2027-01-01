#pragma once
#include <stdbool.h>
#include <stdint.h>

// Decoder-thread only. Keep continuity between consecutive log windows, never
// between sessions. The clock is the same monotonic one used by decode units.
typedef struct {
    uint64_t last_ok, last_rx;
    bool catching_up;
    unsigned resume_frames, burst_left;
    uint32_t last_frame,last_stamp;
} lab_clock_t;

typedef struct {
    uint32_t frame, gap, arrival, assembly, queue, prepare, feed, host, frame_step, media_us;
} lab_event_t;

#define LAB_EVENTS 3
typedef struct {
    lab_event_t peak, events[LAB_EVENTS];
    unsigned saved, gaps33, gaps50, gaps100, jitter_n;
    unsigned source_pauses, late_arrivals, multi_step, local_delays;
    uint64_t jitter_sum, accepted_bytes;
} lab_timing_t;

static inline uint32_t lab_diff_us(uint64_t end, uint64_t start) {
    if (!start || start >= end) return 0;
    return end - start > UINT32_MAX ? UINT32_MAX : (uint32_t)(end - start);
}

// Only skip optional smoothing for a recovering burst. This never drops a
// frame, sleeps on the receive thread, or changes the network bitrate.
static inline int lab_catchup(lab_clock_t *c, int pause, int fps, uint64_t now,
                              uint64_t wait, int pending, bool enabled) {
    if (!enabled || fps < 1 || fps > 240 || pause < 0) return pause;
    unsigned period = 1000000u / fps;
    if (lab_diff_us(now, c->last_ok) > period * 2u || pending > 0 || wait >= period)
        c->catching_up = true;
    else if (c->last_ok && lab_diff_us(now, c->last_ok) >= period * 3u / 4u)
        c->catching_up = false;
    return c->catching_up ? 0 : pause;
}

// Small, bounded drain. Keep reference frame checks intact. This is independent of the normal jitter logic.
static inline bool lab_burst_drain(lab_clock_t *c, uint64_t now, int fps) {
    if (fps<=0 || fps>240) return false;
    if (lab_diff_us(now,c->last_ok)>6000000u/(unsigned)fps) c->burst_left=8;
    if (!c->burst_left) return false;
    --c->burst_left;
    return true;
}

// Do not stretch the first burst after a stream interruption. Preserve
// every frame and the existing reference-chain checks.
static inline bool lab_resume_burst(lab_clock_t *c, uint64_t now, int fps) {
    if (fps<=0 || fps>240) return false;
    if (lab_diff_us(now,c->last_ok)>3000000u/(unsigned)fps) c->resume_frames=4;
    if (!c->resume_frames) return false;
    --c->resume_frames;
    return true;
}

static inline void lab_accepted(lab_clock_t *c, lab_timing_t *s, unsigned frame,
        uint64_t rx, uint64_t queued, uint64_t began, uint64_t feeding, uint64_t done,
        unsigned host_tenths, unsigned bytes, unsigned fps, uint32_t stamp) {
    uint32_t gap = lab_diff_us(done, c->last_ok);
    // Compare the media timeline without subtracting clocks from different devices.
    uint32_t step=frame-c->last_frame, dt=stamp-c->last_stamp;
    c->last_frame=frame;
    c->last_stamp=stamp;
    uint32_t media=step && step<32768 && dt && dt<=900000 ? (dt*100u+4u)/9u : 0;
    c->last_ok = done;
    s->accepted_bytes += bytes;
    if (queued > began) queued = 0;
    if (rx > queued) rx = 0;
    uint32_t arrival = lab_diff_us(rx, c->last_rx);
    c->last_rx = rx;
    if (arrival && fps) {
        unsigned ideal = 1000000u / fps;
        s->jitter_sum += arrival > ideal ? arrival - ideal : ideal - arrival;
        s->jitter_n++;
    }
    if (!gap || (gap <= s->peak.gap && gap <= 33333)) return;
    lab_event_t event = {frame, gap, arrival, lab_diff_us(queued,rx), lab_diff_us(began,queued),
                         lab_diff_us(feeding,began), lab_diff_us(done,feeding), host_tenths,step<32768?step:0,media};
    // Separate media cadence from arrival timing without comparing wall
    // clocks. Independent indicators can overlap, so never add these up.
    if (gap > 50000) {
        if (step == 1 && media >= 40000) ++s->source_pauses;
        if (step == 1 && media && arrival > media + 30000u) ++s->late_arrivals;
        if (step > 1 && step < 32768) ++s->multi_step;
        if (event.queue > 30000 || event.feed > 30000 || event.prepare > 30000)
            ++s->local_delays;
    }
    if (gap > s->peak.gap) s->peak = event;
    if (gap > 33333) {
        s->gaps33++;
        s->gaps50 += gap > 50000;
        s->gaps100 += gap > 100000;
        if (s->saved < LAB_EVENTS) s->events[s->saved++] = event;
    }
}
