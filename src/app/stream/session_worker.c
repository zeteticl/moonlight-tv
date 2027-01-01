#include "video/lab_delivery.h"
#include "video/lab_log.h"
#include <SDL_timer.h>
#include "session_worker.h"
#ifdef ML_DUAL_CORE
#include "rust_engine.h"
#endif
#include "video/idr_retry.h"
#include "video/lab_packet.h"
#include "session_priv.h"
#include "app.h"
#include "backend/pcmanager/priv.h"
#ifdef ML_LAB_IDR
extern void ml_lab_fixed(int enable);
#endif
#include "util/bus.h"
#include "logging.h"
#include "errors.h"
#include "util/user_event.h"
#include "input/input_gamepad.h"
#include "stream/connection/session_connection.h"
#include "stream/audio/session_audio.h"
#include "stream/video/session_video.h"
#include "app_session.h"
#include "backend/pcmanager/worker/worker.h"

static void close_player(session_t *session) {
    SDL_LockMutex(session->mutex);
    SS4S_Player *player = session->player;
    session->player = NULL;
    SDL_UnlockMutex(session->mutex);
    if (player) SS4S_PlayerClose(player);
}

typedef enum { END_STOP, END_RETRY, END_ADVANCE, END_WARMUP } lab_end_t;
static lab_end_t wait_for_end(session_t *s, GS_CLIENT client) {
    uint32_t last_sample = SDL_GetTicks(), last_change = last_sample;
    uint64_t cpu = 0;
    unsigned asked=0;
    uint32_t stalled_at=0, last_request=last_sample-1200u;
    bool burst_tried=false;
    const bool burst=s->lab.watchdog && s->lab.burst_guard;
    bool probed = false, restart = false;
    SDL_AtomicSet(&s->last_video, (int)last_sample);
    SDL_LockMutex(s->mutex);
    while (!s->interrupted && !s->recover_pending) {
        SDL_CondWaitTimeout(s->cond, s->mutex, burst ? 60 : 250);
        if (s->interrupted || s->recover_pending || SDL_AtomicGet(&s->round_done)) break;
        SDL_UnlockMutex(s->mutex);
        uint32_t now = SDL_GetTicks();
        vdec_log_pump();
        if (s->lab.watchdog) {
            uint32_t age = now - (uint32_t)SDL_AtomicGet(&s->last_video);
            if (stalled_at!=now-age) {
                stalled_at=now-age;
                asked=0;
                burst_tried=false;
            }
            bool started=SDL_AtomicGet(&s->video_started)!=0;
            bool urgent=burst && lab_burst_due(age,started,burst_tried,now-last_request,asked);
            if ((urgent || lab_request_refresh(age,s->lab.fast_keyframe,started,asked)) &&
                (uint32_t)SDL_AtomicGet(&s->last_video)==stalled_at) {
                SDL_AtomicAdd(&s->watchdogs,1);
                LiRequestIdrFrame();
                last_request=now;
                if (urgent) burst_tried=true;
                else ++asked;
                commons_log_warn("Lab", "Video stalled. Requesting a keyframe.");
            } else if (age >= 8000 && age <= INT32_MAX && (s->lab.retry || s->lab.auto_test)) {
                // Never replace a measured window or repeat automatic input.
                if (lab_retry_warmup(s->lab.auto_test, s->lab.compare_1080,
                                     s->lab.sweep_left || s->lab.sweep_right, s->warmup_retried,
                                     SDL_AtomicGet(&s->sample_start)!=0, age)) {
                    SDL_LockMutex(s->mutex);
                    if (SDL_AtomicGet(&s->sample_start) ||
                        (uint32_t)SDL_AtomicGet(&s->last_video)!=now-age) continue;
                    restart=true;
                    break;
                }
                session_interrupt(s, false, STREAMING_INTERRUPT_WATCHDOG);
            }
        }
        if (s->lab.system && now - last_sample >= 1000) {
            int pct, rss, temp, mhz;
            lab_read_system(&cpu, now - last_sample, &pct, &rss, &temp, &mhz);
            SDL_AtomicSet(&s->cpu_pct,pct);
            SDL_AtomicSet(&s->rss_kib,rss);
            SDL_AtomicSet(&s->thermal,temp);
            SDL_AtomicSet(&s->mhz,mhz);
            last_sample = now;
        }
        if (s->lab.adaptive_rate && !s->config.view_only) {
            if (!probed) {
                probed = true;
                SDL_AtomicSet(&s->abr_state, gs_lab_rate(client,s->server,0) ? 1 : -1);
            } else if (SDL_AtomicGet(&s->abr_state) > 0 && now - last_change >= 2500) {
                int next = SDL_AtomicGet(&s->desired_rate);
                if (next != SDL_AtomicGet(&s->target_rate)) {
                    if (gs_lab_rate(client,s->server,next)) {
                        SDL_AtomicSet(&s->target_rate,next);
                        SDL_AtomicSet(&s->abr_state,2);
                    } else SDL_AtomicSet(&s->abr_state,-1);
                    last_change = now;
                }
            }
        }
        SDL_LockMutex(s->mutex);
    }
    lab_end_t outcome = END_STOP;
    if (!s->interrupted) {
        if (s->recover_pending) outcome=END_RETRY;
        else if (restart) outcome=END_WARMUP;
        else if (s->lab.auto_test && s->lab.plan_at+1 < s->lab.plan_len &&
                 SDL_AtomicGet(&s->round_done))
            outcome=END_ADVANCE;
    }
    s->recover_pending = false;
    s->state = STREAMING_DISCONNECTING;
    SDL_UnlockMutex(s->mutex);
    return outcome;
}

static bool retry_after_pause(session_t *s, bool use_h264, lab_end_t action) {
    bool advance=action==END_ADVANCE, restart=action==END_WARMUP;
    SDL_LockMutex(s->mutex);
    if (!s->interrupted && (advance || (restart && !s->warmup_retried) ||
                            (action==END_RETRY && s->attempts < s->lab.retry))) {
        if (action==END_RETRY) s->attempts++;
        uint32_t delay = advance || restart ? 1800u : 1500u * s->attempts;
        uint32_t start = SDL_GetTicks();
        while (!s->interrupted) {
            uint32_t elapsed = SDL_GetTicks() - start;
            if (elapsed >= delay) break;
            SDL_CondWaitTimeout(s->cond,s->mutex,delay - elapsed);
        }
        if (!s->interrupted) {
            if (advance) {
                if (s->lab.plan_at+1>=s->lab.plan_len) {
                    SDL_UnlockMutex(s->mutex);
                    return false;
                }
                int next=s->lab.plan[++s->lab.plan_at];
                s->warmup_retried=false;
                s->lab.engine=next;
                s->lab.queued_video=next!=LAB_DIRECT;
            }
            if (restart) {
                s->warmup_retried=true;
                commons_log_warn("Lab", "No video during warm-up. Retrying this test once.");
            }
            if (use_h264 && s->lab.fallback && (s->config.stream.supportedVideoFormats & VIDEO_FORMAT_H264)) {
                s->config.stream.supportedVideoFormats = VIDEO_FORMAT_H264;
                s->config.stream.colorSpace = COLORSPACE_REC_709;
                s->server->serverInfo.serverCodecModeSupport = SCM_H264;
            }
            free((void *)s->server->serverInfo.rtspSessionUrl);
            s->server->serverInfo.rtspSessionUrl = NULL;
            s->state = STREAMING_CONNECTING;
            SDL_UnlockMutex(s->mutex);
            streaming_error(s, GS_OK, "");
            return true;
        }
    }
    SDL_UnlockMutex(s->mutex);
    return false;
}

static void stop_core(session_t *s) {
#ifdef ML_DUAL_CORE
    if (s->lab.engine>=LAB_RUST) { rust_stop(); return; }
#else
    (void)s;
#endif
    LiStopConnection();
}

static bool same_game(GS_CLIENT client,session_t *s) {
    const SERVER_DATA *old=s->server;
    if (!old->uuid || !old->serverInfo.address || old->currentGame!=s->app_id) return false;
    PSERVER_DATA check=serverdata_new();
    check->httpsPort=old->httpsPort;
    int ret=gs_get_status(client,check,strdup(old->serverInfo.address),old->extPort,old->unsupported);
    bool ok=ret==GS_OK && check->paired && check->uuid && !strcmp(check->uuid,old->uuid)
            && check->currentGame==s->app_id;
    serverdata_free(check);
    return ok;
}

int session_worker(session_t *session) {
    app_t *app = session->app;
    session_set_state(session, STREAMING_CONNECTING);
    bus_pushevent(USER_STREAM_CONNECTING, NULL, NULL);
    streaming_error(session, GS_OK, "");
    PSERVER_DATA server = session->server;
    int appId = session->app_id;
    session->player = NULL;

#if FEATURE_INPUT_EVMOUSE
    if (!session->config.view_only && session->config.hardware_mouse) {
        session_evmouse_wait_ready(&session->input.evmouse);
    }
#endif

    commons_log_info("Session", "Launch app %d...", appId);
    GS_CLIENT client = app_gs_client_new(app);
    if (!client) {
        streaming_error(session,GS_BAD_CONF,"Could not read Moonlight client settings.");
        session_set_state(session,STREAMING_ERROR);
        goto thread_cleanup;
    }
    if (session->lab.auto_test && !session->lab.plan_len) {
        streaming_error(session,GS_BAD_CONF,"Run a comparison with at least two eligible modes before the 15-minute test.");
        session_set_state(session,STREAMING_ERROR);
        goto thread_cleanup;
    }
    const char *surround_params = NULL;
#if TARGET_WEBOS
    if (session->config.stream.audioConfiguration == AUDIO_CONFIGURATION_51_SURROUND) {
        // 6 channels, 4 streams, 2 coupled streams, FL, FR, SL, SR, FC, LFE
        surround_params = "642014523";
    }
#endif
    const int mask = app_input_gamepads_mask(&app->input) |
                     ((session->lab.touch==3 || session->lab.sweep_left || session->lab.sweep_right) &&
                      !session->config.view_only ? 1 : 0);
start_stream:
    SDL_AtomicSet(&session->watchdogs,0);
    SDL_AtomicSet(&session->sample_start,0);
    SDL_AtomicSet(&session->video_started,0);
    SDL_AtomicSet(&session->sweep_sent,0);
    SDL_AtomicSet(&session->round_done,0);
    SDL_LockMutex(session->mutex);
    bool stop_now=session->interrupted;
    SDL_UnlockMutex(session->mutex);
    if (stop_now) goto thread_cleanup;
    bool resume=session->attempts || session->warmup_retried || (session->lab.auto_test && session->lab.plan_at>0);
    gs_limit_start(client,resume);
    if ((resume && !same_game(client,session)) ||
        (session->lab.auto_test && !resume && server->currentGame && server->currentGame!=appId)) {
        streaming_error(session,GS_WRONG_STATE,"Reconnect stopped. Check that the paired PC is still running the same game.");
        session_set_state(session,STREAMING_ERROR);
        goto thread_cleanup;
    }
    SDL_LockMutex(session->mutex);
    stop_now=session->interrupted;
    SDL_UnlockMutex(session->mutex);
    if (stop_now) goto thread_cleanup;
    SDL_AtomicSet(&session->target_rate,session->config.stream.bitrate);
    SDL_AtomicSet(&session->desired_rate,session->config.stream.bitrate);
    SDL_AtomicSet(&session->abr_state,0);
    SDL_AtomicSet(&session->thermal,-1);
    SDL_AtomicSet(&session->mhz,-1);
    SDL_AtomicSet(&session->cpu_pct,-1);
    SDL_AtomicSet(&session->rss_kib,-1);
    if (session->lab.engine>=LAB_RUST && server->isGfe) {
        streaming_error(session,GS_BAD_CONF,"NVIDIA GameStream needs a Common C mode. Select Direct in Stream Engines.");
        session_set_state(session,STREAMING_ERROR);
        goto thread_cleanup;
    }
    int ret = gs_start_app(client, server, &session->config.stream, appId, server->isGfe, session->config.sops,
                           session->config.local_audio, mask, surround_params);
    SDL_LockMutex(session->mutex);
    stop_now=session->interrupted;
    SDL_UnlockMutex(session->mutex);
    if (stop_now) goto thread_cleanup;
    if (ret != GS_OK) {
        if (session->attempts && retry_after_pause(session, false, END_RETRY)) goto start_stream;
        session_set_state(session, STREAMING_ERROR);
        const char *gs_error = NULL;
        gs_get_error(&gs_error);
        if (gs_error) {
            streaming_error(session, ret, "Failed to launch session: %s (code %d)", gs_error, ret);
        } else {
            streaming_error(session, ret, "Failed to launch session: gamestream returned %d", ret);
        }
        commons_log_error("Session", "Failed to launch session: gamestream returned %d, gs_error=%s", ret, gs_error);
        goto thread_cleanup;
    }

    commons_log_info("Session", "Video %d x %d, %d net_fps, %d kbps", session->config.stream.width,
                     session->config.stream.height, session->config.stream.fps, session->config.stream.bitrate);
    commons_log_info("Session", "Audio %d channels",
                     CHANNEL_COUNT_FROM_AUDIO_CONFIGURATION(session->config.stream.audioConfiguration));

    SDL_LockMutex(session->mutex);
    session->player = SS4S_PlayerOpen();
    if (!session->player) {
        SDL_UnlockMutex(session->mutex);
        streaming_error(session, GS_WRONG_STATE, "Player unavailable.");
        goto thread_cleanup;
    }
    SS4S_PlayerSetVideoStatsEnabled(session->player, session->video_stats_enabled || session->lab.bench || session->lab.auto_test);
    SDL_UnlockMutex(session->mutex);
    SS4S_PlayerSetWaitAudioVideoReady(session->player, true);
    SS4S_PlayerSetViewportSize(session->player, app->ui.width, app->ui.height);
    SS4S_PlayerSetUserdata(session->player, app);

#ifdef ML_LAB_IDR
    ml_lab_limit(session->lab.idr_limit);
    ml_lab_fixed(session->lab.rate_mode==2);
    (void)ml_lab_rtp_bytes();
    bool use_c=session->lab.engine < LAB_RUST;
    lab_begin_rx(&ml_rx, use_c && (session->lab.trace ||
                 (session->lab.adaptive_rate && session->lab.protect_local)));
    ml_rx.stamp_requested=use_c && session->lab.trace;
    ml_rx.expedite=use_c && session->lab.fec_drain && session->lab.pacing &&
                   (session->lab.engine==LAB_ADAPT || session->lab.engine==LAB_SMOOTH);
#endif
    // Keep the callback template immutable across A/B runs. Without DIRECT_SUBMIT
    // common-c uses its own bounded queue, decoder thread and shutdown protocol.
    DECODER_RENDERER_CALLBACKS video = ss4s_dec_callbacks;
    video.capabilities = lab_video_capabilities(video.capabilities, session->lab.queued_video);
    AUDIO_RENDERER_CALLBACKS audio = ss4s_aud_callbacks;
    if (session->lab.audio_queue) audio.capabilities &= ~CAPABILITY_DIRECT_SUBMIT;
    CONNECTION_LISTENER_CALLBACKS *cb=session_connection_callbacks_prepare(session);
    int startResult;
#ifdef ML_DUAL_CORE
    if (session->lab.engine>=LAB_RUST) startResult=rust_start(session,mask,cb);
    else
#endif
        startResult=LiStartConnection(&server->serverInfo,&session->config.stream,cb,
                                      &video,&audio,session,0,session,0);
    if (startResult != 0) {
        bool decoder_error = startResult == CALLBACKS_SESSION_ERROR_VDEC_UNSUPPORTED ||
                             startResult == CALLBACKS_SESSION_ERROR_VDEC_ERROR ||
                             (session->lab.engine>=LAB_RUST && (startResult==-304 || startResult==-302));
        if (session->lab.auto_test && session->lab.engine>=LAB_RUST &&
            (startResult==-304 || startResult==-305 || startResult==-307)) {
            lab_test_mark(session->lab.engine,LAB_FAIL,startResult);
            session_connection_callbacks_reset(session);
            close_player(session);
            if (retry_after_pause(session,false,END_ADVANCE)) goto start_stream;
        }
        if ((decoder_error && session->lab.fallback) || session->attempts) {
            session_connection_callbacks_reset(session);
            close_player(session);
            if (retry_after_pause(session, decoder_error, END_RETRY)) goto start_stream;
        }
        session_set_state(session, STREAMING_ERROR);
        switch (startResult) {
            case -302:
                streaming_error(session,startResult,"Rust handshake failed. Check Sunshine and the video format. Try H.264 or C - Direct.");
                break;
            case -304:
                streaming_error(session,startResult,"Unsupported Rust media setup. Try H.264 with stereo audio or select C - Direct.");
                break;
            case -301: case -303: case -305: case -306: case -307:
                streaming_error(session, startResult,
                    "Rust could not start (%d). Check the host or select Direct in Stream Engines.", startResult);
                break;
            case CALLBACKS_SESSION_ERROR_VDEC_UNSUPPORTED:
                streaming_error(session, GS_WRONG_STATE, "Unsupported video codec.");
                break;
            case CALLBACKS_SESSION_ERROR_VDEC_ERROR:
                streaming_error(session, GS_WRONG_STATE, "Failed to open video decoder.");
                break;
            case CALLBACKS_SESSION_ERROR_ADEC_UNSUPPORTED:
                streaming_error(session, GS_WRONG_STATE, "Unsupported audio codec.");
                break;
            case CALLBACKS_SESSION_ERROR_ADEC_ERROR:
                streaming_error(session, GS_WRONG_STATE, "Failed to open audio backend.");
                break;
            default: {
                if (!streaming_errno) {
                    streaming_error(session, GS_WRONG_STATE, "Failed to start connection: Limelight returned %d (%s)",
                                    startResult, strerror(startResult));
                }
                break;
            }
        }
        commons_log_error("Session", "Failed to start connection: Limelight returned %d", startResult);
        goto thread_cleanup;
    }
    SDL_LockMutex(session->mutex);
    stop_now=session->interrupted;
    if (!stop_now) session->state=STREAMING_STREAMING;
    SDL_UnlockMutex(session->mutex);
    if (stop_now) {
        stop_core(session);
        goto thread_cleanup;
    }
    bus_pushevent(USER_STREAM_OPEN, NULL, NULL);
    lab_end_t outcome = wait_for_end(session,client);
    session_stop_sweep(session,false);
    // Allow the common-c input thread to flush the final neutral report.
    if (SDL_AtomicGet(&session->sweep_sent)) SDL_Delay(50);
    bus_pushevent(USER_STREAM_CLOSE, NULL, NULL);
    stop_core(session);
    if (outcome != END_STOP) {
        session_connection_callbacks_reset(session);
        close_player(session);
        if (retry_after_pause(session, outcome==END_RETRY, outcome)) goto start_stream;
    }

    if (session->quitapp) {
        commons_log_info("Session", "Sending app quit request ...");
        gs_quit_app(client, server);
    }
    worker_context_t update_ctx = {
            .app = app,
            .manager = pcmanager,
    };
    uuidstr_fromstr(&update_ctx.uuid, server->uuid);
    pcmanager_update_by_host(&update_ctx, server->serverInfo.address, server->extPort, true);

    // Don't always reset status as error state should be kept
    session_set_state(session, STREAMING_NONE);
    thread_cleanup:
    if (session->lab.auto_test && session->lab.plan_len) {
        SDL_LockMutex(session->mutex);
        lab_test_finish(session->lab.engine,streaming_errno,session->interrupted);
        SDL_UnlockMutex(session->mutex);
    }
    session_connection_callbacks_reset(session);
    close_player(session);
    if (client) gs_destroy(client);
    bus_pushevent(USER_STREAM_FINISHED, NULL, NULL);
    app_bus_post(app, (bus_actionfunc) app_session_destroy, app);
    return 0;
}
