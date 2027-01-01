// Benchmark record format from repparw/moonlight-tv, PR #640 (0635307).
// Keep optional Lab counters on separate lines for strict V1 readers.
#include "lab_log.h"
#include <inttypes.h>
#include <time.h>
#include <string.h>
#include <stdlib.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/stat.h>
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

static int lab_read_number(const char *path, int scale) {
#ifdef __linux__
    FILE *file = fopen(path, "r");
    if (file) {
        long value = -1;
        int read = fscanf(file, "%ld", &value);
        fclose(file);
        if (read == 1 && value >= scale && value / scale < 100000) return (int)(value / scale);
    }
#else
    (void)path;
    (void)scale;
#endif
    return -1;
}

void lab_read_system(uint64_t *cpu, unsigned ms, int *pct, int *rss, int *temp, int *mhz) {
    uint64_t now = cpu_us();
    *pct = *cpu && now >= *cpu && ms ? (int)((now - *cpu) / (10ull * ms)) : -1;
    *cpu = now;
    *rss = (int)resident_kib();
    *temp = lab_read_number("/sys/class/thermal/thermal_zone0/temp", 1000);
    *mhz = lab_read_number("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq", 1000);
}

static void log_error(lab_log_t *log) {
    log->summary.failed = true;
    atomic_store(&log->active, 0);
}

void lab_log_open(lab_log_t *log, const char *dir, bool bench, bool history, bool system_stats, bool trace, unsigned run) {
    memset(log, 0, sizeof(*log));
    atomic_init(&log->active, 0);
    atomic_init(&log->head, 0);
    atomic_init(&log->tail, 0);
    if (!(bench || history || system_stats || trace)) return;
    log->bench = bench;
    log->summary.history = log->history = history;
    log->system = system_stats;
    log->summary.run = run;
    int n = dir ? snprintf(log->path, sizeof(log->path), "%s/lab-stream.log", dir) : -1;
    if (n <= 0 || (size_t)n >= sizeof(log->path)) {
        log_error(log);
        return;
    }
    atomic_store(&log->active, 1);
}

// Defer replacement until the first complete sample. Empty connections and
// disabled logging leave the last useful file alone.
static bool open_file(lab_log_t *log, bool append) {
#ifdef _WIN32
    log->file = fopen(log->path, append ? "rb+" : "wb+");
#else
    int flags = O_RDWR | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK;
    int fd = open(log->path, append ? flags : flags | O_CREAT, 0600);
    if (fd < 0) return false;
    struct stat st;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_nlink != 1 ||
        st.st_uid != geteuid() || fchmod(fd, 0600) || (!append && ftruncate(fd, 0))) {
        close(fd);
        return false;
    }
    log->file = fdopen(fd, "r+");
    if (!log->file) close(fd);
#endif
    if (!log->file || fseek(log->file, 0, SEEK_END)) return false;
    long size = ftell(log->file);
    if (size < 0 || size > (long)LAB_LOG_CAP) return false;
    log->written = (unsigned)size;
    return true;
}

// Keep the newest half, starting at a whole sample. Never truncate the
// existing log on a failed copy. The temporary file is private and exclusive.
static bool compact(lab_log_t *log) {
    if (fflush(log->file) || fseek(log->file, -(long)(LAB_LOG_CAP / 2), SEEK_END)) return false;
    char tmp[sizeof(log->path) + 16];
#ifdef _WIN32
    snprintf(tmp, sizeof(tmp), "%s.%lu", log->path, (unsigned long)GetCurrentProcessId());
    FILE *out = fopen(tmp, "wbx");
    if (!out) return false;
#else
    snprintf(tmp, sizeof(tmp), "%s.XXXXXX", log->path);
    int fd = mkstemp(tmp);
    if (fd < 0) return false;
    FILE *out = fdopen(fd, "w");
    if (!out) {
        close(fd);
        remove(tmp);
        return false;
    }
#endif
    char line[1024];
    bool copying = false, ok = true;
    while (fgets(line, sizeof(line), log->file)) {
        if (!strncmp(line, "ML_SAMPLE_V1 ", 13)) copying = true;
        if (copying && fputs(line, out) == EOF) {
            ok = false;
            break;
        }
    }
    if (ferror(log->file) || !copying) ok = false;
    if (fclose(out)) ok = false;
    if (fclose(log->file)) ok = false;
    log->file = NULL;
#ifdef _WIN32
    if (ok) ok = MoveFileExA(tmp, log->path, MOVEFILE_REPLACE_EXISTING) != 0;
#else
    if (ok) ok = rename(tmp, log->path) == 0;
#endif
    if (!ok) {
        remove(tmp);
        return false;
    }
    ++log->summary.rotations;
    return open_file(log, true);
}

static bool write_record(lab_log_t *log, const char *out, size_t size, bool flush) {
    if (!log->file && !open_file(log, log->summary.run > 1)) return false;
    if (size > LAB_LOG_CAP - log->written && !compact(log)) return false;
    if (fwrite(out, 1, size, log->file) != size) return false;
    log->written += (unsigned)size;
    if (++log->pending >= 5 || flush) {
        if (fflush(log->file)) return false;
        log->pending = 0;
    }
    return true;
}

void lab_log_sample(lab_log_t *log, const lab_window_t *w, uint32_t ms, uint32_t gaps, uint32_t submitted,
                    uint64_t host_tenths, uint32_t submit_us, int decoder_us, uint32_t rtt, uint32_t variance) {
    if (!ms || !lab_log_active(log)) return;
    ++log->seq;
    log->elapsed_ms += ms;
    unsigned head = atomic_load_explicit(&log->head, memory_order_relaxed);
    if (head - atomic_load_explicit(&log->tail, memory_order_acquire) >= LAB_LOG_QUEUE) {
        ++log->skipped;
        return;
    }
    log->queue[head % LAB_LOG_QUEUE] = (lab_sample_t){
        .window = *w, .seq = log->seq, .elapsed_ms = log->elapsed_ms, .skipped = log->skipped,
        .ms = ms, .gaps = gaps, .submitted = submitted, .host_tenths = host_tenths,
        .submit_us = submit_us, .decoder_us = decoder_us, .rtt = rtt, .variance = variance
    };
    atomic_store_explicit(&log->head, head + 1, memory_order_release);
}

static bool write_sample(lab_log_t *log, const lab_sample_t *s) {
    const lab_window_t *w = &s->window;
    double rate = lab_mbps(w->bytes, s->ms);
    bool drop = log->history && !w->warmup && log->prev_seq + 1 == s->seq &&
                log->prev_rate >= 2.0 && rate * 10.0 <= log->prev_rate * 7.0;
    uint32_t ms = s->ms, gaps = s->gaps;
    lab_log_summary_t *summary = &log->summary;
    char out[5632];
    int n = 0;
#define APPEND(...) do { \
    int count = snprintf(out + n, sizeof(out) - n, __VA_ARGS__); \
    if (count < 0 || (size_t)count >= sizeof(out) - n) return false; \
    n += count; \
} while (0)
    APPEND("ML_SAMPLE_V1 run=%u mode=%d seq=%u elapsed_ms=%" PRIu64 " warmup=%d skipped=%u\n",
           summary->run, w->mode, s->seq, s->elapsed_ms, (int)w->warmup, s->skipped);
    if (w->trace) {
        const lab_timing_t *t = &w->timing;
        APPEND("ML_TIMING_V1 duration_ms=%u accepted=%u bytes=%" PRIu64
               " jitter_n=%u jitter_sum_us=%" PRIu64 " over33=%u over50=%u over100=%u events=%u\n",
               ms,s->submitted,t->accepted_bytes,t->jitter_n,t->jitter_sum,
               t->gaps33,t->gaps50,t->gaps100,t->saved);
        APPEND("ML_INGRESS_V1 packets=%u app_gap_us=%u stamps=%u kernel_gap_us=%u read_lag_us=%u "
               "drop_counter=%u drops=%u peak_step=%u peak_media_us=%u\n",
               w->rx.packets,w->rx.silence,w->rx.stamps,w->rx.kernel_gap,w->rx.read_lag,
               (unsigned)w->rx.overflow_supported,w->rx.overflows,t->peak.frame_step,t->peak.media_us);
        if (w->host_timing)
            APPEND("ML_PATH_V1 last_frame=%u media_pause=%u late_arrival=%u multi_step=%u local_delay=%u host_01ms=%" PRIu64 " submitted=%u\n",
                   w->last_accepted,t->source_pauses,t->late_arrivals,t->multi_step,
                   t->local_delays,s->host_tenths,s->submitted);
        if (w->fec_advice && w->rx.packets) {
            bool outage=w->rx.silence>=180000;
            bool pressure=lab_fec_candidate(w->seq_gaps,w->late,w->fec,gaps,w->rx.silence);
            APPEND("ML_FEC_V1 holes=%u late=%u repaired=%u missing=%u outage=%u candidate=%u\n",
                   w->seq_gaps,w->late,w->fec,gaps,(unsigned)outage,(unsigned)pressure);
            if (!w->warmup) {
                summary->fec_advice=true;
                summary->valid_rx++;
                summary->blackouts+=outage;
                summary->loss_windows+=pressure;
            }
        }
        if (w->have_rx)
            APPEND("ML_PACKET_V1 packets=%u holes=%u late_or_repeat=%u silence_us=%u repaired=%u block_to_repair_us=%u\n",
                   w->rx.packets,w->rx.holes,w->rx.late,w->rx.silence,w->rx.repaired,w->rx.repair_span);
        for (unsigned i=0; i<=t->saved && i<=LAB_EVENTS; i++) {
            const lab_event_t *e = i ? &t->events[i-1] : &t->peak;
            if (!e->gap || (i && e->frame==t->peak.frame && e->gap==t->peak.gap)) continue;
            APPEND("ML_FRAME_V1 peak=%u frame=%u gap_us=%u arrival_us=%u assembly_us=%u queue_us=%u "
                   "prepare_us=%u feed_us=%u host_01ms=%u\n",
                   i==0 ? 1u : 0u,e->frame,e->gap,e->arrival,e->assembly,e->queue,e->prepare,e->feed,e->host);
        }
    }
    if (w->rust_details && (log->bench || log->history)) {
        APPEND("ML_RUST_V1 assembly_max_us=%u queue_full=%u skipped_video=%u skipped_audio=%u idr=%u "
               "packets=%u seq_gaps=%u late_or_repeat=%u fec_repaired=%u\n",
               w->assembly_max,w->total[0],w->total[1],w->total[2],w->total[3],
               w->total[4],w->total[5],w->total[6],w->total[7]);
        APPEND("ML_RUST_V2 driver_max_us=%u driver_peak=%u incomplete_max=%u oldest_ms=%u last_frame=%u "
               "packets=%u seq_gaps=%u late_or_repeat=%u fec_repaired=%u queue_full=%u skipped_video=%u skipped_audio=%u "
               "loss_idr=%u decoder_idr=%u queue_idr=%u watchdog_idr=%u\n",
               w->driver_us,w->driver_peak,w->incomplete,w->oldest_ms,w->last_frame,
               w->packets,w->seq_gaps,w->late,w->fec,w->queue_full,w->video_skipped,w->audio_skipped,
               w->loss_idr,w->decoder_idr,w->queue_idr,w->watchdog);
    }
    if (log->history || log->bench) {
        APPEND("ML_FLOW_V1 guard=%d fps_target=%u duration_ms=%u received=%u accepted=%u "
               "borrowed=%u late=%u peak_handoff_us=%u\n",
               w->guard_60,w->target_fps,ms,w->received,s->submitted,w->fast_frames,
               w->over_budget,w->peak_handoff_us);
        APPEND("ML_MEDIA_V1 client_formats=%u server_formats=%u chosen=%u rtp_video_bytes=%u "
               "submitted_payload_bytes=%" PRIu64 " complete_age_ms=%d key_accept_ms=%d "
               "loss_idr_total=%u decoder_idr_total=%u queue_idr_total=%u watchdog_idr_total=%u\n",
               w->client_formats,w->server_formats,w->selected_format,w->rtp_bytes,w->bytes,
               w->complete_age,w->key_delay,w->idr_total[0],w->idr_total[1],w->idr_total[2],w->idr_total[3]);
        const char *reason[]={"steady","network","local","uncertain"};
        APPEND("ML_DIAG_V1 pressure=%s budget=%d watchdog=%u recovery_ms=%u recoveries=%u "
               "audio_valid=%d audio_queue_max_ms=%d audio_feed_max_us=%d audio_p95_us=%d "
               "audio_trim=%d av_submit_delta_ms=%d\n",
               reason[w->pressure&3],w->budget,w->watchdog,w->recovered_ms,w->recovered_n,
               w->audio_valid,w->audio_peak,w->audio_feed_peak,w->audio_p95,w->audio_trim,w->av_delta);
    }
    // V1 counts every decode unit, including repeats that reached the decoder.
    if (log->bench) {
        APPEND("ML_BENCH_V1 duration_ms=%u total=%" PRIu64 " received=%u submitted=%u dropped=%u "
               "host_01ms=%" PRIu64 " submit_us=%u decoder_us=%d rtt_ms=%u rtt_var_ms=%u "
               "tv_copy_us=%" PRIu64 " tv_feed_us=%" PRIu64 "\n",
               ms, (uint64_t)w->arrivals + gaps, w->arrivals, s->submitted, gaps,
               s->host_tenths, s->submit_us, s->decoder_us, s->rtt, s->variance, w->copy_us, w->feed_us);
    }
    if (log->history) {
        APPEND("ML_LAB_V2 mode=%d target_kbps=%d advised_kbps=%d depth=%d p95_ms=%d p99_ms=%d resets=%d\n",
               w->mode, w->target, w->advised, w->depth, w->p95, w->p99, w->resets);
        APPEND("ML_VIDEO_V1 duration_ms=%u bytes=%" PRIu64 " mbps=%.3f gaps=%u not_ready=%u "
               "decoder_idr=%u loss_idr=%u queued=%d max_wait_us=%u\n", ms, w->bytes, lab_mbps(w->bytes, ms), gaps,
               w->pauses, w->refreshes, w->retries, (int)w->queued, w->max_queue_us);
    }
    if (drop) {
        APPEND("ML_DROP_V1 before_mbps=%.3f after_mbps=%.3f gaps=%u not_ready=%u depth=%d\n",
               log->prev_rate, rate, gaps, w->pauses, w->depth);
    }
    if (log->system) {
        APPEND("ML_PROCESS_V1 duration_ms=%u cpu_pct=%.1f rss_kib=%d\n", ms, (double)w->cpu_pct, w->rss_kib);
        APPEND("ML_SENSOR_V1 zone0_c=%d cpu0_mhz=%d\n", w->temp_c, w->mhz);
    }
#undef APPEND
    bool urgent = drop || (w->trace && w->timing.gaps100) || !summary->samples || (log->history && (gaps || w->pauses));
    if (!write_record(log, out, (size_t)n, urgent)) return false;
    ++summary->samples;
    if (w->trace && !w->warmup) {
        summary->timing = true;
        if (w->host_timing) {
            summary->host_timing=true;
            summary->source_pauses+=w->timing.source_pauses;
            summary->late_arrivals+=w->timing.late_arrivals;
            summary->multi_step+=w->timing.multi_step;
            summary->local_delays+=w->timing.local_delays;
        }
        summary->gaps33 += w->timing.gaps33;
        summary->gaps50 += w->timing.gaps50;
        summary->gaps100 += w->timing.gaps100;
        if (w->timing.peak.gap > summary->max_gap) {
            summary->max_gap=w->timing.peak.gap;
            summary->longest=w->timing.peak;
        }
    }
    summary->elapsed_ms = s->elapsed_ms;
    summary->mode = w->mode;
    if (drop) {
        ++summary->drops;
        summary->last_drop_ms = s->elapsed_ms;
        summary->before = log->prev_rate;
        summary->after = rate;
        summary->gaps = gaps;
        summary->pauses = w->pauses;
        summary->rtt = log->bench ? s->rtt : 0;
        summary->cpu_pct = log->system ? w->cpu_pct : -1;
        summary->temp_c = log->system ? w->temp_c : -1;
    }
    log->prev_rate = w->warmup ? 0 : rate;
    log->prev_seq = s->seq;
    return true;
}

void lab_log_pump(lab_log_t *log) {
    unsigned head = atomic_load_explicit(&log->head, memory_order_acquire);
    unsigned tail = atomic_load_explicit(&log->tail, memory_order_relaxed);
    while (tail != head && lab_log_active(log)) {
        lab_sample_t sample = log->queue[tail % LAB_LOG_QUEUE];
        atomic_store_explicit(&log->tail, ++tail, memory_order_release);
        if (!write_sample(log, &sample)) log_error(log);
    }
}

void lab_log_close(lab_log_t *log) {
    lab_log_pump(log);
    lab_log_summary_t *s = &log->summary;
    s->skipped = log->skipped;
    s->elapsed_ms = log->elapsed_ms;
    if (s->samples && lab_log_active(log)) {
        char end[160];
        int n = snprintf(end, sizeof(end), "ML_END_V1 run=%u samples=%u skipped=%u drops=%u\n",
                         s->run, s->samples, s->skipped, s->drops);
        if (n < 0 || (size_t)n >= sizeof(end) || !write_record(log, end, (size_t)n, true)) log_error(log);
    }
    if (log->file && fclose(log->file)) log_error(log);
    log->file = NULL;
    atomic_store(&log->active, 0);
}

void lab_log_describe(const lab_log_summary_t *s, const char *mode, char *buf, size_t size) {
    if (s->failed) {
        snprintf(buf, size, "Log incomplete. Check free space and write access on the TV, then try again.");
        return;
    }
    if (!s->samples) {
        snprintf(buf, size, "Enable Log frame gaps here. End a stream to see its summary until you exit.");
        return;
    }
    char detail[320];
    if (!s->history) {
        snprintf(detail, sizeof(detail), "Enable Bitrate history in Moonlight Lab to flag sudden drops.");
    } else if (!s->drops) {
        snprintf(detail, sizeof(detail), "No drops of 30%% or more between consecutive samples starting at 2 Mbps or higher.");
    } else {
        char rtt[32] = "", cpu[32] = "", zone[32] = "";
        if (s->rtt) snprintf(rtt, sizeof(rtt), " RTT %u ms.", s->rtt);
        if (s->cpu_pct >= 0) snprintf(cpu, sizeof(cpu), " App CPU %d%%.", s->cpu_pct);
        if (s->temp_c >= 0) snprintf(zone, sizeof(zone), " Zone 0 %d C.", s->temp_c);
        snprintf(detail, sizeof(detail), "Drops of at least 30%% from 2 Mbps or higher: %u. Last at %.1f s, "
                 "%.2f to %.2f Mbps. Frame gaps: %u. Decoder pauses: %u.%s%s%s\nScene changes can also lower bitrate.",
                 s->drops, s->last_drop_ms / 1000., s->before, s->after, s->gaps, s->pauses, rtt, cpu, zone);
    }
    char timing[320] = "";
    if (s->timing && s->max_gap)
        snprintf(timing, sizeof(timing), "\nLongest gap %.1f ms. Above 33.33 ms %u, above 50 ms %u, above 100 ms %u."
                 "\nCounts overlap. Warm-up and skipped samples are excluded.",
                 s->max_gap / 1000., s->gaps33, s->gaps50, s->gaps100);
    else if (s->timing)
        snprintf(timing,sizeof(timing),"\nNeed two accepted frames to measure a gap.");
    if (s->timing && s->max_gap>50000 && s->longest.arrival) {
        const lab_event_t *e=&s->longest;
        size_t used=strlen(timing);
        snprintf(timing+used,sizeof(timing)-used,
            "\nAt that gap, arrivals were %.1f ms apart. Queue %.1f ms. Player call %.1f ms.",
            e->arrival/1000.,e->queue/1000.,e->feed/1000.);
    }
    char path[320]="";
    if (s->host_timing)
        snprintf(path,sizeof(path),"\nOver 50 ms: media pauses %u, late arrivals %u, frame jumps %u, local waits %u. Counts can overlap.",
                 s->source_pauses,s->late_arrivals,s->multi_step,s->local_delays);
    const char *fec="";
    if (s->fec_advice) {
        if (s->blackouts) fec="\nPacket pause of 180 ms or more. Check PC send times before adding FEC.";
        else if (lab_fec_target(s)) fec="\nRepeated gaps. If Sunshine uses 20% FEC, compare 25% on the PC. More FEC can reduce picture quality.";
        else fec="\nNo clear reason to raise Sunshine FEC. Keep the current PC setting.";
    }
    snprintf(buf, size, "%s, run %u, %.1f s. Logged samples: %u. Skipped: %u.\n%s%s%s%s%s",
             mode, s->run, s->elapsed_ms / 1000., s->samples, s->skipped, detail, timing, path, fec,
             s->rotations ? "\nOlder samples were removed to keep the file within 1 MiB." : "");
}
