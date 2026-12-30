#include "session_video.h"
#include "idr_retry.h"
#include "lab_log.h"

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
static lab_log_t lab_log;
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
                         session->lab.system);
            if (!lab_log.file && (session->lab.bench || session->lab.history || session->lab.system)) {
                commons_log_warn("Session", "Unable to open local Lab log");
            }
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
    lab_log_close(&lab_log);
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
        vdec_stat_submit(&vdec_temp_stats, ticksms);
        metrics = (lab_window_t){0};

        // Move this window into the last window slot and clear it for next window
        memset(&vdec_temp_stats, 0, sizeof(vdec_temp_stats));
        vdec_temp_stats.measurementStartTimestamp = ticksms;
    }

    // Ignore repeated samples for network FPS, but still submit every unit to SS4S.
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
        memcpy(buffer + length, entry->data, entry->length);
        length += entry->length;
    }
    if (lab_log.bench) metrics.copy_us += LiGetMicroseconds() - copy_start;
    metrics.bytes += length;
    SS4S_VideoFeedFlags flags = SS4S_VIDEO_FEED_DATA_FRAME_START | SS4S_VIDEO_FEED_DATA_FRAME_END;
    if (decodeUnit->frameType == FRAME_TYPE_IDR) {
        flags |= SS4S_VIDEO_FEED_DATA_KEYFRAME;
    }
    uint64_t feed_start = lab_log.bench ? LiGetMicroseconds() : 0;
    SS4S_VideoFeedResult result = SS4S_PlayerVideoFeed(player, buffer, length, flags);
    if (lab_log.bench) metrics.feed_us += LiGetMicroseconds() - feed_start;
    if (result == SS4S_VIDEO_FEED_OK) {
        if (vdec_stream_info.width == 0 || vdec_stream_info.height == 0) {
            stream_info_parse_size(decodeUnit, &vdec_stream_info);
        }
        // Both sides come from PltGetMicroseconds(), so they share an epoch. Limelight.h documents
        // neither that fact nor a supported way to age enqueueTimeUs, so re-check this subtraction
        // whenever moonlight-common-c is bumped: a different clock underflows it silently.
        vdec_temp_stats.totalSubmitTimeUs += (uint32_t) (LiGetMicroseconds() - decodeUnit->enqueueTimeUs);
        vdec_temp_stats.submittedFrames++;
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
    if (!visible && !lab_log.file) {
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
    lab_log_sample(&lab_log, &metrics, delta, stats.networkDroppedFrames, stats.submittedFrames,
                   stats.hostLatency.total, stats.totalSubmitTimeUs, info.has_decoder_latency ? latencyUs : -1,
                   stats.rtt, stats.rttVariance);
    if (visible) {
        stats.showVideoMbps = session->lab.bitrate;
        stats.videoMbps = (float)lab_mbps(metrics.bytes, delta);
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
