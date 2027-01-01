#pragma once

#include <stdint.h>
#include <stdio.h>
#include <stdbool.h>

#include "lab_packet.h"

#define LAB_LOG_CAP (1024u * 1024u)
#define LAB_LOG_QUEUE 16u

typedef struct {
    lab_timing_t timing;
    lab_rx_window_t rx;
    bool trace, have_rx;
    uint64_t copy_us, feed_us, bytes;
    uint32_t arrivals, pauses, refreshes, retries;
    uint32_t max_queue_us;
    uint32_t fast_frames, over_budget, peak_handoff_us, target_fps, received;
    bool guard_60;
    int mode, target, advised, depth, p95, p99, resets;
    int cpu_pct, rss_kib, temp_c, mhz;
    uint32_t assembly_max, queue_full, video_skipped, audio_skipped;
    uint32_t packets, seq_gaps, late, fec;
    uint32_t driver_us, driver_peak, incomplete, oldest_ms, last_frame, loss_idr, decoder_idr, queue_idr, watchdog;
    uint32_t total[8], recovered_ms, recovered_n, rtp_bytes;
    uint32_t client_formats, server_formats, selected_format, idr_total[4];
    int complete_age, key_delay;
    int pressure, budget, audio_peak, audio_feed_peak, audio_p95, audio_trim, av_delta;
    bool queued, warmup, rust_details, audio_valid;
} lab_window_t;

typedef struct {
    lab_window_t window;
    uint64_t elapsed_ms, host_tenths;
    uint32_t seq, skipped, ms, gaps, submitted, submit_us, rtt, variance;
    int decoder_us;
} lab_sample_t;

typedef struct {
    unsigned run, samples, skipped, drops, rotations;
    unsigned gaps33, gaps50, gaps100, max_gap;
    bool timing;
    lab_event_t longest;
    int mode;
    bool failed, history;
    uint64_t elapsed_ms, last_drop_ms;
    double before, after;
    uint32_t gaps, pauses, rtt;
    int cpu_pct, temp_c;
} lab_log_summary_t;

// Single producer (video) and single consumer (session worker). Setup and
// close run with the producer stopped. Only the consumer touches the file.
typedef struct {
    atomic_uint head, tail, active;
    lab_sample_t queue[LAB_LOG_QUEUE];
    unsigned seq, skipped;
    uint64_t elapsed_ms;
    bool bench, history, system;
    char path[1024];
    FILE *file;
    unsigned written, pending, prev_seq;
    double prev_rate;
    lab_log_summary_t summary;
} lab_log_t;

static inline bool lab_log_active(const lab_log_t *log) {
    return atomic_load(&log->active) != 0;
}

static inline double lab_mbps(uint64_t bytes, uint32_t ms) {
    return ms ? (double)bytes * 0.008 / ms : 0;
}

void lab_read_system(uint64_t *cpu, unsigned ms, int *pct, int *rss, int *temp, int *mhz);
void lab_log_open(lab_log_t *log, const char *dir, bool bench, bool history, bool system_stats, bool trace, unsigned run);
void lab_log_pump(lab_log_t *log);
void lab_log_describe(const lab_log_summary_t *s, const char *mode, char *buf, size_t size);
void lab_log_close(lab_log_t *log);
void lab_log_sample(lab_log_t *log, const lab_window_t *w, uint32_t ms, uint32_t gaps, uint32_t submitted,
                    uint64_t host_tenths, uint32_t submit_us, int decoder_us, uint32_t rtt, uint32_t variance);
