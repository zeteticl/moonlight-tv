#pragma once

#include <stdint.h>
#include <stdio.h>
#include <stdbool.h>

typedef struct {
    FILE *file;
    unsigned written;
    uint64_t last_cpu_us;
    bool bench, history, system;
} lab_log_t;

typedef struct {
    uint64_t copy_us, feed_us, bytes;
    uint32_t arrivals, pauses, refreshes, retries;
    uint32_t max_queue_us;
    int mode, target, advised, depth, p95, p99, resets;
    bool queued;
} lab_window_t;

static inline double lab_mbps(uint64_t bytes, uint32_t ms) {
    return ms ? (double)bytes * 0.008 / ms : 0;
}

void lab_read_system(uint64_t *cpu, unsigned ms, int *pct, int *rss, int *temp, int *mhz);
void lab_log_open(lab_log_t *log, const char *dir, bool bench, bool history, bool system_stats);
void lab_log_close(lab_log_t *log);
void lab_log_sample(lab_log_t *log, const lab_window_t *w, uint32_t ms, uint32_t gaps, uint32_t submitted,
                    uint64_t host_tenths, uint32_t submit_us, int decoder_us, uint32_t rtt, uint32_t variance);
