// Benchmark record format from repparw/moonlight-tv, PR #640 (0635307).
// Keep optional Lab counters on separate lines for strict V1 readers.
#include "lab_log.h"
#include <inttypes.h>
#include <time.h>
#include <string.h>
#ifdef __linux__
#include <fcntl.h>
#include <unistd.h>
#endif

static uint64_t cpu_us(void) {
#ifdef CLOCK_PROCESS_CPUTIME_ID
    struct timespec t;
    if (!clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t))
        return (uint64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
#endif
    return 0;
}

static long resident_kib(void) {
#ifdef __linux__
    FILE *f = fopen("/proc/self/statm", "r");
    if (f) {
        long pages = -1, size = sysconf(_SC_PAGESIZE);
        int n = fscanf(f, "%*d %ld", &pages);
        fclose(f);
        if (n == 1 && pages >= 0 && size >= 1024) return pages * (size / 1024);
    }
#endif
    return -1;
}

void lab_log_close(lab_log_t *log) {
    if (log->file) fclose(log->file);
    *log = (lab_log_t){0};
}

void lab_log_open(lab_log_t *log, const char *dir, bool bench, bool history, bool system_stats) {
    lab_log_close(log);
    if (!dir || !(bench || history || system_stats)) return;
    char path[1024];
    int n = snprintf(path, sizeof(path), "%s/lab-stream.log", dir);
    if (n <= 0 || (size_t)n >= sizeof(path)) return;
#ifdef __linux__
    int fd = open(path, O_CREAT | O_TRUNC | O_WRONLY | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) return;
    log->file = fdopen(fd, "w");
    if (!log->file) close(fd);
#else
    log->file = fopen(path, "wb");
#endif
    log->bench = bench;
    log->history = history;
    log->system = system_stats;
}

void lab_log_sample(lab_log_t *log, const lab_window_t *w, uint32_t ms, uint32_t gaps, uint32_t submitted,
                    uint64_t host_tenths, uint32_t submit_us, int decoder_us, uint32_t rtt, uint32_t variance) {
    if (!log->file || !ms) return;
    char out[1024];
    int n = 0;
#define APPEND(...) do { \
    int count = snprintf(out + n, sizeof(out) - n, __VA_ARGS__); \
    if (count < 0 || (size_t)count >= sizeof(out) - n) return; \
    n += count; \
} while (0)
    // V1 counts every decode unit, including repeats that reached the decoder.
    if (log->bench) {
        APPEND("ML_BENCH_V1 duration_ms=%u total=%" PRIu64 " received=%u submitted=%u dropped=%u "
               "host_01ms=%" PRIu64 " submit_us=%u decoder_us=%d rtt_ms=%u rtt_var_ms=%u "
               "tv_copy_us=%" PRIu64 " tv_feed_us=%" PRIu64 "\n",
               ms, (uint64_t)w->arrivals + gaps, w->arrivals, submitted, gaps,
               host_tenths, submit_us, decoder_us, rtt, variance, w->copy_us, w->feed_us);
    }
    if (log->history) {
        APPEND("ML_VIDEO_V1 duration_ms=%u bytes=%" PRIu64 " mbps=%.3f gaps=%u not_ready=%u "
               "decoder_idr=%u loss_idr=%u\n", ms, w->bytes, lab_mbps(w->bytes, ms), gaps,
               w->pauses, w->refreshes, w->retries);
    }
    if (log->system) {
        uint64_t now = cpu_us();
        double cpu = log->last_cpu_us && now >= log->last_cpu_us ?
                     (double)(now - log->last_cpu_us) / (10.0 * ms) : -1.0;
        log->last_cpu_us = now;
        APPEND("ML_PROCESS_V1 duration_ms=%u cpu_pct=%.1f rss_kib=%ld\n", ms, cpu, resident_kib());
    }
#undef APPEND
    if (log->written + n > 1024 * 1024 || fwrite(out, 1, n, log->file) != (size_t)n || fflush(log->file)) {
        lab_log_close(log);
        return;
    }
    log->written += n;
}
