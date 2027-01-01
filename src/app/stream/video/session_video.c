#include "session_video.h"
#include "frame_budget.h"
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
#define DECODER_BUFFER_MAX_SIZE LAB_FRAME_LIMIT

static session_t *session = NULL;
static SS4S_Player *player = NULL;
static unsigned char *buffer = NULL;
static size_t buffer_size = 0;
static unsigned guard_hold;
static bool guard_active;
static video_sequence_t sequence;
static lab_window_t metrics;
static lab_policy_t policy;
static lab_clock_t accepted;
static lab_result_t result, previous[LAB_MODE_COUNT];
static SDL_SpinLock previous_lock;
static lab_result_t comparisons[LAB_MODE_COUNT];
static int warmup;
static uint32_t overlay_at, gap_started, last_submit_ms, idr_totals[4];
#ifdef ML_DUAL_CORE
static uint32_t last_rs[RS_RTP_BYTES+1];
static uint32_t rs_delta(int id,int total) {
    uint32_t n=ml_rs_stat(id), delta=n-last_rs[id];
    last_rs[id]=n;
    if(total>=0) metrics.total[total]=n;
    return delta;
}
#endif
static bool report_pending;
static uint32_t comparison_host;
static int comparison_game;
static bool comparison_finished;

void lab_test_start(lab_options_t *l,uint32_t host,int game) {
    int n=lab_test_count(l->rust_test);
    l->plan_at=l->plan_len=0;
    SDL_AtomicLock(&previous_lock);
    if (l->suite==1) {
        if (lab_finalists(comparisons,n,l->plan)==2) {
            l->plan_len=2;
            l->test_seconds=900;
        }
    } else if (l->suite==2 || l->suite==3) {
        if (l->engine>=0 && l->engine<LAB_MODE_COUNT) {
            l->plan[l->plan_len++]=l->engine;
            if (l->engine>=LAB_RUST) n=LAB_MODE_COUNT;
            l->test_seconds=l->suite==3 ? 600 : 1800;
        }
    } else for(int i=0;i<n;i++) l->plan[l->plan_len++]=i;
    if (l->plan_len) {
        comparison_finished=false;
        comparison_host=host;
        comparison_game=game;
        for(int i=0;i<LAB_MODE_COUNT;i++)
            comparisons[i]=(lab_result_t){.test_count=n,.tested=true,.status=LAB_SKIP};
        l->engine=l->plan[0];
    }
    report_pending=false;
    SDL_AtomicUnlock(&previous_lock);
}

void lab_test_mark(int mode,int status,int error) {
    if (mode<0 || mode>=LAB_MODE_COUNT) return;
    SDL_AtomicLock(&previous_lock);
    if (comparisons[mode].status==LAB_SKIP) {
        comparisons[mode].status=status;
        comparisons[mode].error=error;
    }
    SDL_AtomicUnlock(&previous_lock);
}
void lab_test_finish(int mode,int error,bool stopped) {
    lab_test_mark(mode,(error==STREAMING_INTERRUPT_WATCHDOG || error==-303) ? LAB_TIMEOUT :
                  stopped && !error ? LAB_CANCEL : LAB_FAIL,error);
    SDL_AtomicLock(&previous_lock);
    lab_rank(comparisons);
    comparison_finished=!stopped && !error;
    report_pending=true;
    SDL_AtomicUnlock(&previous_lock);
}
bool lab_test_ready(void) {
    SDL_AtomicLock(&previous_lock);
    bool ready=report_pending;
    SDL_AtomicUnlock(&previous_lock);
    return ready;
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

int lab_auto_engine(uint32_t host,int game,int width,int height,int fps,int kbps,
                    int budget,int audio,bool rust,int *matched_audio) {
    int mode=-1;
    SDL_AtomicLock(&previous_lock);
    if (host && comparison_finished && comparison_host==host && comparison_game==game &&
        lab_can_apply(comparisons)) {
        int i=lab_best(comparisons);
        if (i>=0 && (rust || i<LAB_RUST)) {
            const lab_result_t *r=&comparisons[i];
            if (r->width==width && r->height==height && r->fps==fps && r->target_kbps==kbps &&
                r->budget==budget && (audio==3 || audio==r->audio_mode)) {
                *matched_audio=r->audio_mode;
                mode=i;
            }
        }
    }
    SDL_AtomicUnlock(&previous_lock);
    return mode;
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

bool vdec_stats_visible(void) {
    return SDL_AtomicGet(&vdec_stats_enabled) != 0;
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
    guard_hold = 0;
    (void) drFlags;
    session = context;
    player = session->player;
    guard_active = session->lab.guard_60 && redrawRate == 60;
    memset(&vdec_temp_stats, 0, sizeof(vdec_temp_stats));
    memset(&vdec_stream_info, 0, sizeof(vdec_stream_info));
    SDL_AtomicAdd(&vdec_stats_epoch_value, 1);
    SDL_LockMutex(session->mutex);
    SDL_AtomicSet(&vdec_stats_enabled, session->video_stats_enabled ? 1 : 0);
    SDL_UnlockMutex(session->mutex);
    vdec_stream_format = videoFormat;
    vdec_stream_info.format = video_format_name(videoFormat);
    sequence = (video_sequence_t) {0};
    policy = (lab_policy_t){.last_flush=SDL_GetTicks(),.catchup=session->lab.catchup,
        .no_pacing=!session->lab.pacing,.adaptive_slack=session->lab.jitter_buffer,
        .smart_rate=session->lab.smart_rate};
    accepted = (lab_clock_t){0};
    result = (lab_result_t){.width=width, .height=height, .fps=redrawRate};
    result.target_kbps=session->config.stream.bitrate;
    result.audio_mode=session->lab.audio_queue;
    result.tested=session->lab.auto_test;
    result.warmup_retried=session->warmup_retried;
    result.budget=session->lab.rate_mode;
    result.test_count=lab_test_count(session->lab.rust_test);
    if (session->lab.engine>=LAB_RUST) {
        vdec_stream_info.width=width;
        vdec_stream_info.height=height;
    }
    result.sweep=session->lab.sweep_left || session->lab.sweep_right;
    snprintf(result.codec,sizeof(result.codec),"%s",vdec_stream_info.format);
    timeline_count = 0;
    overlay_at=gap_started=last_submit_ms=0;
    memset(idr_totals,0,sizeof(idr_totals));
#ifdef ML_DUAL_CORE
    memset(last_rs,0,sizeof(last_rs));
#endif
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
    // On FHD the scratch buffer usually only has to hold a single split P-frame.
    // Keep the same growth cap for large keyframes.
    size_t initial = guard_active && width <= 1920 && height <= 1080 ?
                     128 * 1024 : DECODER_BUFFER_INITIAL_SIZE;
    buffer = malloc(initial);
    if (buffer == NULL) {
        commons_log_error("Session", "Failed to allocate %zu byte decode buffer",
                          (size_t) DECODER_BUFFER_INITIAL_SIZE);
        return CALLBACKS_SESSION_ERROR_VDEC_ERROR;
    }
    buffer_size = initial;

    app_t *app = session->app;
    if (app->ss4s.video_cap.transform & SS4S_VIDEO_CAP_TRANSFORM_UI_EXCLUSIVE) {
        app_bus_post_sync(app, (bus_actionfunc) app_ui_close, &app->ui);
    }

    switch (SS4S_PlayerVideoOpen(player, &info)) {
        case SS4S_VIDEO_OPEN_OK: {
            metrics = (lab_window_t){.key_delay=-1};
            lab_log_open(&lab_log, app->settings.conf_dir, session->lab.bench, session->lab.history,
                         session->lab.system, session->lab.trace, session->logged_runs + 1);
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
    uint64_t queued = decodeUnit->enqueueTimeUs;
    if (!queued || queued > began) queued = began;
    uint64_t age = began - queued;
    uint32_t ticksms = SDL_GetTicks();
    bool burst = session->lab.burst_pace && session->lab.engine < LAB_RUST &&
                 lab_burst_drain(&accepted,began,session->config.stream.fps);
    if (burst) policy.jitter_us=0;
    int pause = lab_schedule(&policy, session->lab.engine, session->config.stream.fps, pending,
                             began, age, ticksms, decodeUnit->frameType == FRAME_TYPE_IDR);
    if (pause < 0) {
        if (!gap_started) gap_started=last_submit_ms;
        return DR_NEED_IDR;
    }
    pause = lab_catchup(&accepted, pause, session->config.stream.fps, began, age, pending,
                        policy.catchup && session->lab.engine >= LAB_ADAPT && session->lab.engine < LAB_RUST);
#ifdef ML_LAB_IDR
    if (lab_drain_repair(&ml_rx)) pause=0;
#endif
    if (session->lab.engine<LAB_RUST && session->lab.catchup &&
        lab_resume_burst(&accepted,began,session->config.stream.fps)) pause=0;
    if (burst) pause=0;
    if (guard_active) pause = lab_guard_pause(pause, guard_hold, age);
    if (pause > 0) SDL_Delay((unsigned)pause);
    policy.last_submit = pause ? LiGetMicroseconds() : began;
    if (decodeUnit->fullLength <= 0) return DR_NEED_IDR;
    bool borrow = guard_active && decodeUnit->bufferList && !decodeUnit->bufferList->next;
    if (!borrow && (size_t) decodeUnit->fullLength > buffer_size) {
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
    if (pause) ticksms = SDL_GetTicks();
    if (!sequence.started) {
        vdec_temp_stats.measurementStartTimestamp = ticksms;
    }
    uint32_t advance = video_frame_advance(&sequence, (uint32_t) decodeUnit->frameNumber);
    uint32_t gap = advance ? advance - 1 : 0;
    if (gap && !gap_started) gap_started=last_submit_ms;
    vdec_temp_stats.networkDroppedFrames += gap;
    vdec_temp_stats.totalFrames += gap;
    // Flip stats windows roughly every second
    if (ticksms - vdec_temp_stats.measurementStartTimestamp > 1000) {
#ifdef ML_LAB_IDR
        metrics.retries = ml_lab_requests();
        metrics.rtp_bytes=ml_lab_rtp_bytes();
        if (ml_rx.enabled) {
            metrics.have_rx = true;
            metrics.rx = lab_take_rx(&ml_rx);
            metrics.seq_gaps=metrics.rx.holes;
            metrics.fec=metrics.rx.repaired;
            metrics.late=metrics.rx.late;
        }
#endif
#ifdef ML_DUAL_CORE
        if (session->lab.engine>=LAB_RUST) {
            metrics.rust_details=session->lab.rust_diagnostics && (lab_log.bench || lab_log.history);
            metrics.rtp_bytes=rs_delta(RS_RTP_BYTES,-1);
            metrics.packets=rs_delta(RS_PACKETS,4);
            metrics.seq_gaps=rs_delta(RS_SEQ_GAPS,5);
            metrics.late=rs_delta(RS_LATE,6);
            metrics.fec=rs_delta(RS_FEC,7);
            if (session->lab.trace) {
                metrics.rx.silence=ml_rs_stat(RS_PACKET_GAP);
                metrics.rx.packets=metrics.packets;
            }
            metrics.assembly_max=ml_rs_stat(RS_ASSEMBLY_MAX);
            metrics.queue_full=rs_delta(RS_OVERFLOW,0);
            metrics.video_skipped=rs_delta(RS_SKIPPED,1);
            metrics.audio_skipped=rs_delta(RS_AUDIO_LOST,2);
            rs_delta(RS_IDR,3);
            metrics.driver_us=ml_rs_stat(RS_DRIVER_US);
            metrics.driver_peak=ml_rs_stat(RS_PEAK);
            metrics.incomplete=ml_rs_stat(RS_PENDING);
            metrics.oldest_ms=ml_rs_stat(RS_OLDEST);
            metrics.last_frame=ml_rs_stat(RS_FRAME);
            metrics.retries=metrics.loss_idr=rs_delta(RS_LOSS_IDR,-1);
            metrics.decoder_idr=rs_delta(RS_DECODER_IDR,-1);
            metrics.queue_idr=rs_delta(RS_QUEUE_IDR,-1);
            metrics.watchdog=rs_delta(RS_WATCHDOG_IDR,-1);
        }
#endif
        vdec_stat_submit(&vdec_temp_stats, ticksms);
        metrics = (lab_window_t){.key_delay=-1};

        // Move this window into the last window slot and clear it for next window
        memset(&vdec_temp_stats, 0, sizeof(vdec_temp_stats));
        vdec_temp_stats.measurementStartTimestamp = ticksms;
    }

    // Ignore repeated samples for network FPS, but still submit every unit to SS4S.
    metrics.queued = session->lab.queued_video;
    if (age > metrics.max_queue_us)
        metrics.max_queue_us = age > UINT32_MAX ? UINT32_MAX : (uint32_t)age;
    lab_slack(&policy,decodeUnit->receiveTimeUs,session->config.stream.fps);
    lab_interval(&policy, decodeUnit->receiveTimeUs, pending);
    metrics.arrivals++;
    if (advance || !session->lab.unique_frames) {
        vdec_temp_stats.receivedFrames++;
        vdec_temp_stats.totalFrames++;
    }

    host_latency_add(&vdec_temp_stats.hostLatency, decodeUnit->frameHostProcessingLatency);
    if (decodeUnit->receiveTimeUs && decodeUnit->enqueueTimeUs >= decodeUnit->receiveTimeUs)
        vdec_temp_stats.totalReassemblyTimeUs += (uint32_t)(decodeUnit->enqueueTimeUs - decodeUnit->receiveTimeUs);
    uint64_t copy_start = lab_log.bench && !borrow ? LiGetMicroseconds() : 0;
    size_t length = (size_t)decodeUnit->fullLength;
    const unsigned char *payload = lab_frame_data(decodeUnit->bufferList, length, buffer, buffer_size, borrow);
    if (!payload) return DR_NEED_IDR;
    if (borrow) metrics.fast_frames++;
    else if (lab_log.bench) metrics.copy_us += LiGetMicroseconds() - copy_start;
    metrics.bytes += length;
    SS4S_VideoFeedFlags flags = SS4S_VIDEO_FEED_DATA_FRAME_START | SS4S_VIDEO_FEED_DATA_FRAME_END;
    if (decodeUnit->frameType == FRAME_TYPE_IDR) {
        flags |= SS4S_VIDEO_FEED_DATA_KEYFRAME;
    }
    uint64_t feed_start = LiGetMicroseconds();
    SS4S_VideoFeedResult result = SS4S_PlayerVideoFeed(player, payload, length, flags);
    uint64_t finished = LiGetMicroseconds();
    metrics.feed_us += finished - feed_start;
    uint64_t elapsed = finished - queued;
    if (guard_active) guard_hold = lab_guard_hold(guard_hold, elapsed);
    if (result == SS4S_VIDEO_FEED_OK) {
        if (vdec_stream_info.width == 0 || vdec_stream_info.height == 0) {
            stream_info_parse_size(decodeUnit, &vdec_stream_info);
        }
        // Both sides come from PltGetMicroseconds(), so they share an epoch. Limelight.h documents
        // neither that fact nor a supported way to age enqueueTimeUs, so re-check this subtraction
        // whenever moonlight-common-c is bumped: a different clock underflows it silently.
        uint32_t handoff = elapsed > UINT32_MAX ? UINT32_MAX : (uint32_t)elapsed;
        if (handoff > metrics.peak_handoff_us) metrics.peak_handoff_us = handoff;
        if (lab_late_frame(elapsed, session->config.stream.fps)) metrics.over_budget++;
        vdec_temp_stats.totalSubmitTimeUs += handoff;
        vdec_temp_stats.submittedFrames++;
        if (decodeUnit->frameType==FRAME_TYPE_IDR) {
            unsigned delay=UINT32_MAX;
#ifdef ML_LAB_IDR
            delay=ml_lab_key_delay();
#endif
#ifdef ML_DUAL_CORE
            if (session->lab.engine>=LAB_RUST) delay=ml_rs_stat(RS_KEY_DELAY);
#endif
            if(delay<=INT32_MAX) metrics.key_delay=(int)delay;
        }
        if (session->lab.trace || session->lab.auto_test || session->lab.compare) {
            lab_accepted(&accepted, &metrics.timing, (unsigned)decodeUnit->frameNumber,
                         decodeUnit->receiveTimeUs, decodeUnit->enqueueTimeUs, began, feed_start,
                         finished, decodeUnit->frameHostProcessingLatency, (unsigned)length,
                         (unsigned)session->config.stream.fps,decodeUnit->rtpTimestamp);
        } else accepted.last_ok = finished;
        if (!last_submit_ms) SDL_AtomicSet(&session->video_started,1);
        last_submit_ms=SDL_GetTicks();
        if (gap_started) {
            metrics.recovered_ms+=last_submit_ms-gap_started;
            metrics.recovered_n++;
            gap_started=0;
        }
        SDL_AtomicSet(&session->last_video,(int)last_submit_ms);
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
        if(!gap_started) gap_started=last_submit_ms;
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
        if(!gap_started) gap_started=last_submit_ms;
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
    struct VIDEO_INFO info = vdec_stream_info;
    int latencyUs = 0;
    if ((visible || lab_log.bench || l->auto_test) && SS4S_PlayerGetVideoLatency(player, 0, &latencyUs)) {
        stats.avgDecoderLatency = (float) latencyUs / 1000.0f;
        info.has_decoder_latency = true;
    } else {
        // No sample yet (e.g. just re-enabled): show "not available" instead of 0 ms
        stats.avgDecoderLatency = 0;
        info.has_decoder_latency = false;
    }
    metrics.cpu_pct=metrics.rss_kib=-1;
    if (l->system) {
        metrics.cpu_pct = SDL_AtomicGet(&session->cpu_pct);
        metrics.rss_kib = SDL_AtomicGet(&session->rss_kib);
        metrics.temp_c = SDL_AtomicGet(&session->thermal);
        metrics.mhz = SDL_AtomicGet(&session->mhz);
    }
    metrics.trace = l->trace;
    metrics.host_timing = l->trace && l->host_timing;
    metrics.fec_advice = l->trace && l->fec_advice;
    metrics.last_accepted = accepted.last_frame;
    metrics.mode = l->engine;
    metrics.guard_60 = guard_active;
    metrics.target_fps = session->config.stream.fps;
    metrics.received = stats.receivedFrames;
    metrics.budget=l->rate_mode;
    metrics.client_formats=session->config.stream.supportedVideoFormats;
    metrics.server_formats=session->server->serverInfo.serverCodecModeSupport;
    metrics.selected_format=vdec_stream_format;
    metrics.complete_age=-1;
    if (l->engine<LAB_RUST) {
        metrics.watchdog=SDL_AtomicSet(&session->watchdogs,0);
        metrics.decoder_idr=metrics.refreshes;
        metrics.queue_idr=policy.resets-idr_totals[2];
    }
#ifdef ML_DUAL_CORE
    else {
        uint32_t age=ml_rs_stat(RS_COMPLETE_AGE);
        if(age<=INT32_MAX) metrics.complete_age=(int)age;
    }
#endif
    idr_totals[0]+=metrics.retries;
    idr_totals[1]+=metrics.decoder_idr;
    idr_totals[2]+=metrics.queue_idr;
    idr_totals[3]+=metrics.watchdog;
    memcpy(metrics.idr_total,idr_totals,sizeof(idr_totals));
    if (l->auto_test || l->dashboard || l->history || l->bench) {
        int bins[33],n=0;
        for(int i=0;i<33;i++) n+=bins[i]=SDL_AtomicSet(&session->audio_hist[i],0);
        int sum=0;
        for(int i=0;n && i<33;i++) {
            sum+=bins[i];
            if ((uint64_t)sum*100>=(uint64_t)n*95) {metrics.audio_p95=i*500;break;}
        }
        metrics.audio_peak=SDL_AtomicSet(&session->audio_peak,0);
        metrics.audio_feed_peak=SDL_AtomicSet(&session->audio_feed_peak,0);
        metrics.audio_trim=SDL_AtomicSet(&session->audio_trim,0);
        int duration=SDL_AtomicSet(&session->audio_duration,0);
        metrics.audio_valid=duration>0 && result.fps>0 && stats.submittedFrames>0;
        if (metrics.audio_valid)
            metrics.av_delta=duration/1000-(int)(1000LL*stats.submittedFrames/result.fps);
    }
    metrics.warmup = warmup > 0;
    metrics.p95 = lab_percentile(&policy, 95);
    metrics.p99 = lab_percentile(&policy, 99);
    metrics.depth = policy.peak;
    metrics.resets = policy.resets;
    policy.peak = policy.intervals = 0;
    memset(policy.histogram, 0, sizeof(policy.histogram));
    metrics.target = SDL_AtomicGet(&session->target_rate);
    metrics.advised = SDL_AtomicGet(&session->desired_rate);
    bool local=metrics.pauses || metrics.queue_full || metrics.video_skipped || metrics.queue_idr ||
               metrics.refreshes || metrics.depth>=3 || metrics.max_queue_us>40000 ||
               (metrics.arrivals && metrics.feed_us/metrics.arrivals>12000) || metrics.cpu_pct>=90;
    metrics.pressure=lab_pressure(stats.networkDroppedFrames,stats.rtt,stats.rttVariance,
                                  local,metrics.seq_gaps,metrics.fec,metrics.late);
    if (!metrics.pressure && (metrics.watchdog || metrics.retries || metrics.incomplete>=2)) metrics.pressure=3;
    if (l->adaptive_rate && l->protect_local && metrics.pressure>=2) {
        policy.poor=policy.clean=0;
    } else if (l->adaptive_rate) {
        metrics.advised = lab_next_rate(&policy, metrics.advised, l->floor_mbps * 1000,
                session->config.stream.bitrate, l->priority, l->recovery,
                stats.networkDroppedFrames, stats.totalFrames, stats.rtt, stats.rttVariance);
        SDL_AtomicSet(&session->desired_rate, metrics.advised);
    }
    if (warmup > 0) {
        if (--warmup == 0) {
            gap_started=0;
            accepted.last_ok=accepted.last_rx=0;
            SDL_AtomicSet(&session->sample_start,(int)now);
        }
    }
    else if (!l->auto_test || !SDL_AtomicGet(&session->round_done)) {
        lab_record(&result, delta, stats.receivedFrames, stats.networkDroppedFrames, metrics.bytes,
                   metrics.p95, stats.rtt);
        lab_handoff_window(&result, delta, stats.submittedFrames, metrics.over_budget, metrics.peak_handoff_us);
        result.p99sum+=metrics.p99;
        result.pauses+=metrics.pauses;
        result.overflows+=metrics.queue_full;
        // Count delayed acceptance even when packets arrived on time. Arrival
        // P99 is a separate, rounded statistic capped at 100 ms.
        result.stalls+=metrics.timing.gaps100 || delta>1500 || metrics.watchdog;
        result.gaps50+=metrics.timing.gaps50;
        if (metrics.timing.peak.gap>result.longest_us) result.longest_us=metrics.timing.peak.gap;
        result.rec_n+=metrics.recovered_n;
        result.rec_sum+=metrics.recovered_ms;
        if (metrics.cpu_pct>=0) {result.cpu_n++;result.cpu_sum+=metrics.cpu_pct;}
        if (info.has_decoder_latency && latencyUs>=0) {result.decoder_n++;result.decoder_sum+=latencyUs;}
        if (l->auto_test) {
            unsigned limit=l->test_seconds*1000u;
            unsigned span=limit>240000?120000:limit/2;
            uint64_t center=result.elapsed-delta/2;
            lab_span_t *bucket=center<=span ? &result.start : center>=limit-span ? &result.end : NULL;
            if(bucket) {
                lab_span_add(bucket,delta,stats.submittedFrames,metrics.bytes,metrics.cpu_pct,metrics.rss_kib);
                bucket->peak_sum+=metrics.depth;
                bucket->windows++;
            }
            if (!result.first_slow && stats.decodedFps<result.fps*.9f)
                result.first_slow=(int)(result.elapsed/1000);
        }
        result.submitted += stats.submittedFrames;
        result.submit_us += stats.totalSubmitTimeUs;
        if (l->auto_test && lab_finished(&result, l->test_seconds) && result.submitted) {
            SDL_AtomicLock(&previous_lock);
            result.motion_incomplete=result.sweep && (!SDL_AtomicGet(&session->sweep_sent) ||
                                                      SDL_AtomicGet(&session->sweep_cancelled));
            comparisons[l->engine]=result;
            if (!result.received || result.seconds<3) comparisons[l->engine].status=LAB_SHORT;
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
    lab_log_sample(&lab_log, &metrics, delta, stats.networkDroppedFrames, stats.submittedFrames,
                   stats.hostLatency.total, stats.totalSubmitTimeUs, info.has_decoder_latency ? latencyUs : -1,
                   stats.rtt, stats.rttVariance);
    unsigned interval=l->overlay_period>0?(unsigned)l->overlay_period:1;
    if ((metrics.cpu_pct>=90 || (guard_active && metrics.over_budget)) && interval<2) interval=2;
    if (visible && (!overlay_at || now-overlay_at>=interval*1000u)) {
        overlay_at=now;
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
                snprintf(rate,sizeof(rate),"\nTest %d/%d   %s   %u/%d s", l->plan_at+1,l->plan_len,
                         metrics.warmup ? "Warm-up" : "Measuring",(unsigned)(result.elapsed/1000),l->test_seconds);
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
                if (metrics.trace && metrics.timing.gaps50)
                    tip = "\nLong frame gap. See Live Metrics after play.";
                else if (metrics.pauses) tip = "\nDecoder busy. Try H.264.";
                else if (metrics.depth >= 3 || feed > 12) tip = "\nQueue delay. Try Low delay.";
                else if (metrics.pressure==3) tip = "\nGap source unknown. Compare logs.";
                else if (metrics.pressure==1)
                    tip = "\nFrame gaps or jitter. Check Wi-Fi.";
                else if (stats.hostLatency.total && host_latency_ms(&stats.hostLatency) > 15)
                    tip = "\nSlow host. Check PC load.";
            }
            char audio[100]="";
            if(metrics.audio_valid) snprintf(audio,sizeof(audio),"\nAudio Q %d ms   P95 %.1f ms   A/V sent %+d ms",
                metrics.audio_peak,metrics.audio_p95/1000.,metrics.av_delta);
            snprintf(stats.lab_text, sizeof(stats.lab_text),
                "%s   Target %.1f Mbps\nArrival P95 / P99   %d / %d ms\nQueue peak %d   Wait max %.1f ms\nFeed %.1f ms   Sent %.1f FPS   Late %u%s%s%s%s",
                lab_engine_name(l->engine), metrics.target / 1000., metrics.p95, metrics.p99,
                metrics.depth, metrics.max_queue_us / 1000., feed, stats.decodedFps, metrics.over_budget,
                rate, extra, audio, tip);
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
