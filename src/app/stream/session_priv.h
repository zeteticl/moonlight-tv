#pragma once

#include "config.h"
#include <SDL_thread.h>
#include "ss4s.h"
#include "client.h"
#include "app_settings.h"
#include "stream/input/session_input.h"
#include "stream/session.h"
#include "embed_wrapper.h"

typedef struct app_t app_t;

struct session_t {
    session_config_t config;

    app_t *app;

    STREAMING_STATE state;
    int display_width, display_height;

    stream_input_t input;
    /* SERVER_DATA and CONFIGURATION is cloned rather than referenced */
    SERVER_DATA *server;
    int app_id;
    char *app_name;
    SDL_atomic_t round_done, sample_start, sweep_cancelled, sweep_sent;
    bool sweep_active;
    uint32_t sweep_last;
    short sweep_mask;
    SDL_atomic_t audio_peak, audio_feed_peak, audio_hist[33], audio_duration, audio_trim, watchdogs;
    SDL_atomic_t last_video, video_started, target_rate, desired_rate, abr_state;
    SDL_atomic_t cpu_pct, rss_kib, thermal, mhz;
    bool recover_pending;
    bool warmup_retried;
    int attempts;
    unsigned logged_runs;
    bool interrupted;
    bool quitapp;
#if FEATURE_EMBEDDED_SHELL
    bool embed;
    embed_process_t *embed_process;
#endif
    SS4S_AudioCapabilities audio_cap;
    SS4S_VideoCapabilities video_cap;
    SDL_cond *cond;
    SDL_mutex *mutex;
    SDL_atomic_t notice_pending; // 0 = none, 1 = clear, 2 = poor connection
    SDL_Thread *thread;
    /** Guarded by `mutex`: the worker sets and clears it around the player's lifetime */
    SS4S_Player *player;
    /** Guarded by `mutex`: whether the UI wants video stats, applied to the player as soon as it opens */
    lab_options_t lab;
    bool video_stats_enabled;
};

void session_set_state(session_t *session, STREAMING_STATE state);

#if FEATURE_EMBEDDED_SHELL
bool session_use_embedded(session_t *session);
#endif
