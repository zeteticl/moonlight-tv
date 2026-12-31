#include "session_video.h"
#include "idr_retry.h"
#include "lab_log.h"
#ifdef ML_DUAL_CORE
#include "stream/rust_engine.h"
#endif

#include <stddef.h>

#include "stream/session.h"

#include "sps_parser.h"

#include "ui/streaming/streaming.controller.h"
#include "util/bus.h"
#include "logging.h"
#include "ss4s.h"
#include "stream/connection/session_connection.h"
#include "stream/session_priv.h"
#include "app.h"

#include <SDL.h>
#include <assert.h>

// Starting capacity for the decode-unit reassembly buffer. Grows on
// demand to accommodate larger frames (e.g. 4K IDR frames at high
// bitrate routinely exceed 2 MB), capped to keep a malformed stream
// from exhausting memory.
#define DECODER_BUFFER_INITIAL_SIZE (2 * 1024 * 1024)
#define DECODER_BUFFER_MAX_SIZE (32 * 1024 * 1024)

static session_t *session = NULL;
static SS4S_Player *player = NULL;
static unsigned char *buffer = NULL;
static size_t buffer_size = 0;
static video_sequence_t sequence;
static lab_window_t metrics;
static lab_policy_t policy;
static lab_result_t result, previous[LAB_MODE_COUNT];
static SDL_SpinLock previous_lock;
static lab_result_t comparisons[LAB_MODE_COUNT];
static int warmup;
static bool report_pending;

void lab_test_start(void) {
    SDL_AtomicLock(&previous_lock);
    memset(comparisons,0,sizeof(comparisons));
    report_pending=false;
    SDL_AtomicUnlock(&previous_lock);
}

void lab_test_report(int mode, char *buf, size_t n) {
    if (!n || mode<0 || mode>=LAB_MODE_COUNT) return;
    SDL_AtomicLock(&previous_lock);
    lab_result_t run=comparisons[mode];
    SDL_AtomicUnlock(&previous_lock);
    lab_test_line(buf,n,mode,&run);
}

int lab_test_completed(lab_result_t runs[LAB_MODE_COUNT]) {
    SDL_AtomicLock(&previous_lock);
    bool ready=report_pending;
    report_pending=false;
    memcpy(runs,comparisons,sizeof(comparisons));
    SDL_AtomicUnlock(&previous_lock);
    if (!ready) return -1;
    int best=lab_best(runs);
    // A completed comparison with missing samples still needs an explanation.
    // The result page suppresses Apply and offers a fresh test.
    return best>=0 ? best : 0;
}

static uint8_t timeline[60];
static int timeline_count, base_rss;

void lab_last_run(int mode, char *buf, size_t size) {
    if (mode < 0 || mode >= LAB_MODE_COUNT || !size) return;
    SDL_AtomicLock(&previous_lock);
    lab_result_t snapshot = previous[mode];
    SDL_AtomicUnlock(&previous_lock);
    lab_summary(buf, size, mode, &snapshot);
}
static lab_log_t lab_log;
static lab_log_summary_t last_log;

void vdec_log_pump(void) {
    if (lab_log_active(&lab_log)) lab_log_pump(&lab_log);
}

void lab_log_report(char *buf, size_t size) {
    SDL_AtomicLock(&previous_lock);
    lab_log_summary_t snapshot = last_log;
    SDL_AtomicUnlock(&previous_lock);
    lab_log_describe(&snapshot, lab_engine_name(snapshot.mode), buf, size);
}

// Set when SS4S_PlayerVideoFeed returns NOT_READY (decoder is in an
// exclusive op like HDR toggle or resolution change). Consumed on the
// next successful Feed: we ask Limelight for one IDR so the decoder
// can resync from a known-good keyframe instead of decoding the next
// P-frame against a discontinuity.
static bool need_idr_on_resume = false;
static struct VIDEO_STATS vdec_temp_stats;
static int vdec_stream_format = 0;
static VIDEO_INFO vdec_stream_info;
// Shared with the UI thread, which switches stats on and off and compares epochs
static SDL_atomic_t vdec_stats_epoch_value;
static SDL_atomic_t vdec_stats_enabled;

void vdec_stats_set_enabled(bool enabled) {
    bool was = SDL_AtomicGet(&vdec_stats_enabled) != 0;
    if (enabled && !was) {
        // Epoch first, so a snapshot that observes enabled also observes the new epoch
        SDL_AtomicAdd(&vdec_stats_epoch_value, 1);
    }
    SDL_AtomicSet(&vdec_stats_enabled, enabled ? 1 : 0);
}

int vdec_stats_epoch(void) {
    return SDL_AtomicGet(&vdec_stats_epoch_value);
}

static void vdec_stats_post(const struct VIDEO_STATS *stats, const struct VIDEO_INFO *info, int epoch) {
    streaming_stats_snapshot_t *snapshot = malloc(sizeof(streaming_stats_snapshot_t));
    if (snapshot == NULL) { return; }
    snapshot->stats = *stats;
    snapshot->info = *info;
    snapshot->epoch = epoch;
    if (!app_bus_post(session->app, (bus_actionfunc) streaming_stats_publish, snapshot)) {
        free(snapshot);
    }
}

static int vdec_delegate_setup(int videoFormat, int width, int height, int redrawRate, void *context, int drFlags);

static void vdec_delegate_cleanup();

static int vdec_delegate_submit(PDECODE_UNIT decodeUnit);

static void vdec_stat_submit(const struct VIDEO_STATS *src, uint32_t now);

static void stream_info_parse_size(PDECODE_UNIT decodeUnit, struct VIDEO_INFO *info);

static void vdec_buffer_free();

DECODER_RENDERER_CALLBACKS ss4s_dec_callbacks = {
        .setup = vdec_delegate_setup,
        .cleanup = vdec_delegate_cleanup,
        .submitDecodeUnit = vdec_delegate_submit,
        .capabilities = CAPABILITY_DIRECT_SUBMIT,
};

static const char *video_format_name(int videoFormat) {
    switch (videoFormat) {
        case VIDEO_FORMAT_H264:
            return "H264";
        case VIDEO_FORMAT_H265:
            return "H265";
        case VIDEO_FORMAT_H265_MAIN10:
            return "H265 10bit";
        case VIDEO_FORMAT_AV1_MAIN8:
            return "AV1 8bit";
        case VIDEO_FORMAT_AV1_MAIN10:
            return "AV1 10bit";
        default:
            return "Unknown";
    }
}

int vdec_delegate_setup(int videoFormat, int width, int height, int redrawRate, void *context, int drFlags) {
    (void) redrawRate;
    (void) drFlags;
    session = context;
    player = session->player;
    memset(&vdec_temp_stats, 0, sizeof(vdec_temp_stats));
    memset(&vdec_stream_info, 0, sizeof(vdec_stream_info));
    SDL_AtomicAdd(&vdec_stats_epoch_value, 1);
    SDL_LockMutex(session->mutex);
    SDL_AtomicSet(&vdec_stats_enabled, session->video_stats_enabled ? 1 : 0);
    SDL_UnlockMutex(session->mutex);
    vdec_stream_format = videoFormat;
    vdec_stream_info.format = video_format_name(videoFormat);
    sequence = (video_sequence_t) {0};
    policy = (lab_policy_t){.last_flush = SDL_GetTicks()};
    result = (lab_result_t){.width=width, .height=height, .fps=redrawRate};
    result.target_kbps=session->config.stream.bitrate;
    result.audio_mode=session->lab.audio_queue;
    result.test_count=lab_test_count(session->lab.rust_test);
    if (session->lab.engine>=LAB_RUST) {
        vdec_stream_info.width=width;
        vdec_stream_info.height=height;
    }
    result.sweep=session->lab.sweep_left || session->lab.sweep_right;
    snprintf(result.codec,sizeof(result.codec),"%s",vdec_stream_info.format);
    timeline_count = 0;
    warmup = session->lab.auto_test ? 3 : 0;
    base_rss = -1;
    need_idr_on_resume = false;
    SS4S_VideoInfo info = {
            .width = width,
            .height = height,
            .frameRateNumerator = redrawRate,
            .frameRateDenominator = 1,
    };
    switch (videoFormat) {
        case VIDEO_FORMAT_H264:
            info.codec = SS4S_VIDEO_H264;
            break;
        case VIDEO_FORMAT_H265:
        case VIDEO_FORMAT_H265_MAIN10:
            info.codec = SS4S_VIDEO_H265;
            break;
        case VIDEO_FORMAT_AV1_MAIN8:
        case VIDEO_FORMAT_AV1_MAIN10:
            info.codec = SS4S_VIDEO_AV1;
            break;
        default: {
            commons_log_error("Session", "Unsupported codec %s", vdec_stream_info.format);
            return CALLBACKS_SESSION_ERROR_VDEC_UNSUPPORTED;
        }
    }

    // Leaving buffer NULL while buffer_size advertises capacity would make vdec_delegate_submit
    // skip the grow path and memcpy every frame into a NULL pointer, so fail the stream instead.
    buffer = malloc(DECODER_BUFFER_INITIAL_SIZE);
    if (buffer == NULL) {
        commons_log_error("Session", "Failed to allocate %zu byte decode buffer",
                          (size_t) DECODER_BUFFER_INITIAL_SIZE);
        return CALLBACKS_SESSION_ERROR_VDEC_ERROR;
    }
    buffer_size = DECODER_BUFFER_INITIAL_SIZE;

    app_t *app = session->app;
    if (app->ss4s.video_cap.transform & SS4S_VIDEO_CAP_TRANSFORM_UI_EXCLUSIVE) {
        app_bus_post_sync(app, (bus_actionfunc) app_ui_close, &app->ui);
    }

    switch (SS4S_PlayerVideoOpen(player, &info)) {
        case SS4S_VIDEO_OPEN_OK: {
            metrics = (lab_window_t){0};
            lab_log_open(&lab_log, app->settings.conf_dir, session->lab.bench, session->lab.history,
                         session->lab.system, session->logged_runs + 1);
            // Let the overlay name the codec before the first once-a-second update
            struct VIDEO_STATS empty;
            memset(&empty, 0, sizeof(empty));
            vdec_stats_post(&empty, &vdec_stream_info, vdec_stats_epoch());
            return 0;
        }
        case SS4S_VIDEO_OPEN_UNSUPPORTED_CODEC:
            // vdec_delegate_cleanup only runs once the video stream has started, so a failed
            // setup has to release the buffer itself.
            vdec_buffer_free();
            return CALLBACKS_SESSION_ERROR_VDEC_UNSUPPORTED;
        default:
            vdec_buffer_free();
            return CALLBACKS_SESSION_ERROR_VDEC_ERROR;
    }
}

void vdec_delegate_cleanup() {
    assert(player != NULL);
    vdec_buffer_free();
    if (session->lab.compare && !session->lab.auto_test && result.seconds) {
        SDL_AtomicLock(&previous_lock);
        previous[session->lab.engine] = result;
        SDL_AtomicUnlock(&previous_lock);
    }
    lab_log_close(&lab_log);
    if (lab_log.summary.samples || lab_log.summary.failed) {
        if (lab_log.summary.samples) ++session->logged_runs;
        if (lab_log.summary.failed) commons_log_warn("Session", "Local Lab log incomplete");
        SDL_AtomicLock(&previous_lock);
        last_log = lab_log.summary;
        SDL_AtomicUnlock(&previous_lock);
    }
    SS4S_PlayerVideoClose(player);
    session = NULL;
}

void vdec_buffer_free() {
    free(buffer);
    buffer = NULL;
    buffer_size = 0;
}

int vdec_delegate_submit(PDECODE_UNIT decodeUnit) {
    assert(buffer != NULL);
    // Both timestamps use the common-c monotonic clock. Include scheduling
    // delay but exclude the copy, log write and decoder call for this unit.
    uint64_t began = LiGetMicroseconds();
    int pending = session->lab.queued_video ? LiGetPendingVideoFrames() : 0;
    uint64_t age = began > decodeUnit->enqueueTimeUs ? began - decodeUnit->enqueueTimeUs : 0;
    int pause = lab_schedule(&policy, session->lab.engine, session->config.stream.fps, pending,
                             began, age, SDL_GetTicks(), decodeUnit->frameType == FRAME_TYPE_IDR);
    if (pause < 0) return DR_NEED_IDR;
    if (pause > 0) SDL_Delay((unsigned)pause);
    policy.last_submit = pause ? LiGetMicroseconds() : began;
    if (decodeUnit->fullLength <= 0) return DR_NEED_IDR;
    if ((size_t) decodeUnit->fullLength > buffer_size) {
        if ((size_t) decodeUnit->fullLength > DECODER_BUFFER_MAX_SIZE) {
            commons_log_error("Session", "Decode unit %d bytes exceeds %zu byte cap, dropping",
                              decodeUnit->fullLength, (size_t) DECODER_BUFFER_MAX_SIZE);
            return DR_NEED_IDR;
        }
        size_t new_size = buffer_size > 0 ? buffer_size : DECODER_BUFFER_INITIAL_SIZE;
        while (new_size < (size_t) decodeUnit->fullLength) {
            new_size *= 2;
        }
        unsigned char *new_buffer = realloc(buffer, new_size);
        if (new_buffer == NULL) {
            commons_log_error("Session", "Failed to grow decode buffer to %zu bytes", new_size);
            return DR_NEED_IDR;
        }
        commons_log_info("Session", "Grew decode buffer %zu -> %zu bytes (frame needed %d)",
                         buffer_size, new_size, decodeUnit->fullLength);
        buffer = new_buffer;
        buffer_size = new_size;
    }
    uint32_t ticksms = SDL_GetTicks();
    if (!sequence.started) {
        vdec_temp_stats.measurementStartTimestamp = ticksms;
    }
    uint32_t advance = video_frame_advance(&sequence, (uint32_t) decodeUnit->frameNumber);
    uint32_t gap = advance ? advance - 1 : 0;
    vdec_temp_stats.networkDroppedFrames += gap;
    vdec_temp_stats.totalFrames += gap;
    // Flip stats windows roughly every second
    if (ticksms - vdec_temp_stats.measurementStartTimestamp > 1000) {
#ifdef ML_LAB_IDR
        metrics.retries = ml_lab_requests();
#endif
#ifdef ML_DUAL_CORE
        if (session->lab.engine>=LAB_RUST) {
            metrics.retries=ml_rs_stat(RS_IDR);
            if (session->lab.rust_diagnostics && (lab_log.bench || lab_log.history)) {
                metrics.rust_details=true;
                metrics.packets=ml_rs_stat(RS_PACKETS);
                metrics.seq_gaps=ml_rs_stat(RS_SEQ_GAPS);
                metrics.late=ml_rs_stat(RS_LATE);
                metrics.fec=ml_rs_stat(RS_FEC);
                metrics.assembly_max=ml_rs_stat(RS_ASSEMBLY_MAX);
                metrics.queue_full=ml_rs_stat(RS_OVERFLOW);
                metrics.video_skipped=ml_rs_stat(RS_SKIPPED);
                metrics.audio_skipped=ml_rs_stat(RS_AUDIO_LOST);
            }
        }
#endif
        vdec_stat_submit(&vdec_temp_stats, ticksms);
        metrics = (lab_window_t){0};

        // Move this window into the last window slot and clear it for next window
        memset(&vdec_temp_stats, 0, sizeof(vdec_temp_stats));
        vdec_temp_stats.measurementStartTimestamp = ticksms;
    }

    // Ignore repeated samples for network FPS, but still submit every unit to SS4S.
    metrics.queued = session->lab.queued_video;
    if (began > decodeUnit->enqueueTimeUs) {
        uint64_t wait = began - decodeUnit->enqueueTimeUs;
        if (wait > metrics.max_queue_us) metrics.max_queue_us = wait > UINT32_MAX ? UINT32_MAX : (uint32_t)wait;
    }
    lab_interval(&policy, decodeUnit->receiveTimeUs, pending);
    metrics.arrivals++;
    if (advance || !session->lab.unique_frames) {
        vdec_temp_stats.receivedFrames++;
        vdec_temp_stats.totalFrames++;
    }

    host_latency_add(&vdec_temp_stats.hostLatency, decodeUnit->frameHostProcessingLatency);
    vdec_temp_stats.totalReassemblyTimeUs += (uint32_t) (decodeUnit->enqueueTimeUs - decodeUnit->receiveTimeUs);
    uint64_t copy_start = lab_log.bench ? LiGetMicroseconds() : 0;
    size_t length = 0;
    for (PLENTRY entry = decodeUnit->bufferList; entry != NULL; entry = entry->next) {
        if (entry->length <= 0 || !entry->data || (size_t)entry->length > (size_t)decodeUnit->fullLength - length) {
            return DR_NEED_IDR;
        }
        memcpy(buffer + length, entry->data, entry->length);
        length += entry->length;
    }
    if (length != (size_t)decodeUnit->fullLength) return DR_NEED_IDR;
    if (lab_log.bench) metrics.copy_us += LiGetMicroseconds() - copy_start;
    metrics.bytes += length;
    SS4S_VideoFeedFlags flags = SS4S_VIDEO_FEED_DATA_FRAME_START | SS4S_VIDEO_FEED_DATA_FRAME_END;
    if (decodeUnit->frameType == FRAME_TYPE_IDR) {
        flags |= SS4S_VIDEO_FEED_DATA_KEYFRAME;
    }
    uint64_t feed_start = LiGetMicroseconds();
    SS4S_VideoFeedResult result = SS4S_PlayerVideoFeed(player, buffer, length, flags);
    metrics.feed_us += LiGetMicroseconds() - feed_start;
    if (result == SS4S_VIDEO_FEED_OK) {
        if (vdec_stream_info.width == 0 || vdec_stream_info.height == 0) {
            stream_info_parse_size(decodeUnit, &vdec_stream_info);
        }
        // Both sides come from PltGetMicroseconds(), so they share an epoch. Limelight.h documents
        // neither that fact nor a supported way to age enqueueTimeUs, so re-check this subtraction
        // whenever moonlight-common-c is bumped: a different clock underflows it silently.
        vdec_temp_stats.totalSubmitTimeUs += (uint32_t) (LiGetMicroseconds() - decodeUnit->enqueueTimeUs);
        vdec_temp_stats.submittedFrames++;
        SDL_AtomicSet(&session->last_video, (int)SDL_GetTicks());
        if (need_idr_on_resume) {
            // A successfully submitted IDR already restores the reference chain.
            need_idr_on_resume = false;
            if (!session->lab.resume || decodeUnit->frameType != FRAME_TYPE_IDR) {
                metrics.refreshes++;
                return DR_NEED_IDR;
            }
        }
        return DR_OK;
    } else if (result == SS4S_VIDEO_FEED_REQUEST_KEYFRAME) {
        metrics.refreshes++;
        need_idr_on_resume = false;
        return DR_NEED_IDR;
    } else if (result == SS4S_VIDEO_FEED_NOT_READY) {
        // Transient: the ss4s FeedGuard is in an exclusive op
        // (SetHDRInfo / SizeChanged on a driver that does Unload+Load
        // internally). Drop the frame silently; set the flag so the
        // next successful Feed requests an IDR. This avoids tearing
        // down the stream on a routine HDR toggle, and avoids spamming
        // NEED_IDR on every dropped frame for the duration of the
        // toggle.
        metrics.pauses++;
        need_idr_on_resume = true;
        return DR_OK;
    } else {
        commons_log_error("Session", "Video feed error %d", result);
        session_interrupt(session, false, STREAMING_INTERRUPT_DECODER);
        return DR_OK;
    }
}

void vdec_stat_submit(const struct VIDEO_STATS *src, uint32_t now) {
    struct VIDEO_STATS stats = *src;
    uint32_t delta = now - stats.measurementStartTimestamp;
    if (delta == 0) { return; }
    stats.totalFps = (float) stats.totalFrames / ((float) delta / 1000);
    stats.receivedFps = (float) stats.receivedFrames / ((float) delta / 1000);
    stats.decodedFps = (float) stats.submittedFrames / ((float) delta / 1000);
    LiGetEstimatedRttInfo(&stats.rtt, &stats.rttVariance);
    // Epoch before enabled: a switch-on bumps the epoch first, so seeing it enabled here means any
    // sample queried below was taken after ss4s cleared its counter, or carries a stale epoch.
    int epoch = vdec_stats_epoch();
    bool visible = SDL_AtomicGet(&vdec_stats_enabled) != 0;
    lab_options_t *l = &session->lab;
    metrics.mode = l->engine;
    metrics.warmup = warmup > 0;
    metrics.p95 = lab_percentile(&policy, 95);
    metrics.p99 = lab_percentile(&policy, 99);
    metrics.depth = policy.peak;
    metrics.resets = policy.resets;
    policy.peak = policy.intervals = 0;
    memset(policy.histogram, 0, sizeof(policy.histogram));
    metrics.target = SDL_AtomicGet(&session->target_rate);
    metrics.advised = SDL_AtomicGet(&session->desired_rate);
    if (l->adaptive_rate) {
        metrics.advised = lab_next_rate(&policy, metrics.advised, l->floor_mbps * 1000,
                session->config.stream.bitrate, l->priority, l->recovery,
                stats.networkDroppedFrames, stats.totalFrames, stats.rtt, stats.rttVariance);
        SDL_AtomicSet(&session->desired_rate, metrics.advised);
    }
    if (warmup > 0) {
        if (--warmup == 0) SDL_AtomicSet(&session->sample_start,(int)now);
    }
    else if (!l->auto_test || !SDL_AtomicGet(&session->round_done)) {
        lab_record(&result, delta, stats.receivedFrames, stats.networkDroppedFrames, metrics.bytes,
                   metrics.p95, stats.rtt);
        result.submitted += stats.submittedFrames;
        result.submit_us += stats.totalSubmitTimeUs;
        if (l->auto_test && lab_finished(&result, l->test_seconds) && result.submitted) {
            SDL_AtomicLock(&previous_lock);
            result.motion_incomplete=result.sweep && (!SDL_AtomicGet(&session->sweep_sent) ||
                                                      SDL_AtomicGet(&session->sweep_cancelled));
            comparisons[l->engine]=result;
            report_pending=l->engine==result.test_count-1;
            SDL_AtomicUnlock(&previous_lock);
            SDL_AtomicSet(&session->round_done,1);
        }
    }
    if (l->graph) {
        if (timeline_count == 60) {
            memmove(timeline, timeline + 1, 59);
            timeline_count--;
        }
        int fps = session->config.stream.fps;
        int value = fps > 0 ? (int)(stats.receivedFps * 100 / fps) : 0;
        timeline[timeline_count++] = value > 100 ? 100 : value;
        stats.graph_len = timeline_count;
        memcpy(stats.graph, timeline, timeline_count);
    }
    if (!visible && !lab_log_active(&lab_log)) {
        return;
    }
    struct VIDEO_INFO info = vdec_stream_info;
    int latencyUs = 0;
    if ((visible || lab_log.bench) && SS4S_PlayerGetVideoLatency(player, 0, &latencyUs)) {
        stats.avgDecoderLatency = (float) latencyUs / 1000.0f;
        info.has_decoder_latency = true;
    } else {
        // No sample yet (e.g. just re-enabled): show "not available" instead of 0 ms
        stats.avgDecoderLatency = 0;
        info.has_decoder_latency = false;
    }
    if (lab_log.system) {
        metrics.cpu_pct = SDL_AtomicGet(&session->cpu_pct);
        metrics.rss_kib = SDL_AtomicGet(&session->rss_kib);
        metrics.temp_c = SDL_AtomicGet(&session->thermal);
        metrics.mhz = SDL_AtomicGet(&session->mhz);
    }
    lab_log_sample(&lab_log, &metrics, delta, stats.networkDroppedFrames, stats.submittedFrames,
                   stats.hostLatency.total, stats.totalSubmitTimeUs, info.has_decoder_latency ? latencyUs : -1,
                   stats.rtt, stats.rttVariance);
    if (visible) {
        stats.showVideoMbps = session->lab.bitrate;
        stats.videoMbps = (float)lab_mbps(metrics.bytes, delta);
        if (l->dashboard) {
            char extra[150] = "", rate[100] = "";
            if (l->system) {
                int rss = SDL_AtomicGet(&session->rss_kib);
                int cpu = SDL_AtomicGet(&session->cpu_pct);
                int temp = SDL_AtomicGet(&session->thermal), mhz = SDL_AtomicGet(&session->mhz);
                if (base_rss < 0 && rss >= 0) base_rss = rss;
                char t[20]="n/a", c[20]="n/a", m[20]="n/a", r[45]="n/a";
                if (cpu >= 0) snprintf(c,sizeof(c),"%d%%",cpu);
                if (rss >= 0) snprintf(r,sizeof(r),"%d MB (%+d)",rss/1024,(rss-base_rss)/1024);
                if (temp >= 0) snprintf(t,sizeof(t),"%d C",temp);
                if (mhz >= 0) snprintf(m,sizeof(m),"%d MHz",mhz);
                snprintf(extra,sizeof(extra),"\nCPU %s   RSS %s\nZone 0 %s   CPU0 %s", c,r,t,m);
            }
            if (l->auto_test) {
                snprintf(rate,sizeof(rate),"\nTest %d/%d   %s   %u/%d s", l->engine+1,result.test_count,
                         warmup ? "Warm-up" : "Measuring",(unsigned)(result.elapsed/1000),l->test_seconds);
            } else if (l->adaptive_rate) {
                int state = SDL_AtomicGet(&session->abr_state);
                snprintf(rate,sizeof(rate),"\n%s %.1f Mbps", state == 2 ? "Requested" :
                     state == 1 ? "Host ready / target" : "Suggested", metrics.advised/1000.);
            }
            double feed = metrics.arrivals ? metrics.feed_us / (1000. * metrics.arrivals) : 0;
            const char *tip = "";
            if (l->auto_test && (l->sweep_left || l->sweep_right)) {
                tip = SDL_AtomicGet(&session->sweep_cancelled) ? "\nAuto input stopped" :
                      SDL_AtomicGet(&session->sweep_sent) ? "\nAuto input active" : "\nWaiting for auto input";
            } else if (l->hints) {
                if (metrics.pauses) tip = "\nDecoder busy. Try H.264.";
                else if (metrics.depth >= 3 || feed > 12) tip = "\nQueue delay. Try Low delay.";
                else if (stats.networkDroppedFrames || stats.rttVariance > 12)
                    tip = "\nFrame gaps or jitter. Check Wi-Fi.";
                else if (stats.hostLatency.total && host_latency_ms(&stats.hostLatency) > 15)
                    tip = "\nSlow host. Check PC load.";
            }
            snprintf(stats.lab_text, sizeof(stats.lab_text),
                "%s   Target %.1f Mbps\nArrival P95 / P99   %d / %d ms\nQueue peak %d   Wait max %.1f ms\nFeed %.1f ms   Min %.1f FPS%s%s%s",
                lab_engine_name(l->engine), metrics.target / 1000., metrics.p95, metrics.p99,
                metrics.depth, metrics.max_queue_us / 1000., feed, result.low, rate, extra, tip);
        }
        vdec_stats_post(&stats, &info, epoch);
    }
}

void stream_info_parse_size(PDECODE_UNIT decodeUnit, struct VIDEO_INFO *info) {
    if (decodeUnit->frameType != FRAME_TYPE_IDR) { return; }
    for (PLENTRY entry = decodeUnit->bufferList; entry != NULL; entry = entry->next) {
        if (entry->bufferType != BUFFER_TYPE_SPS) { continue; }
        sps_dimension_t dimension;
        if (vdec_stream_format & VIDEO_FORMAT_MASK_H264) {
            sps_parse_dimension_h264((const unsigned char *) &entry->data[4], &dimension);
        } else if (vdec_stream_format & VIDEO_FORMAT_MASK_H265) {
            sps_parse_dimension_hevc((const unsigned char *) &entry->data[4], &dimension);
        } else {
            info->width = info->height = -1;
            return;
        }
        info->width = dimension.width;
        info->height = dimension.height;
        return;
    }
}
