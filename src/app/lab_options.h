#pragma once
#include <stdbool.h>

typedef struct lab_options_t {
    bool auto_test; // one-shot, never written to disk
    int test_seconds;
    bool sweep_left, sweep_right; // one-shot opt-ins, never restored on next app launch
    bool sweep_reverse;
    int sweep_strength, sweep_period;
    int engine;
    int stream_preset;
    bool recommended;
    bool rust_test, rust_diagnostics;
    int rate_mode, overlay_period, suite;
    bool protect_local, save_scores, guard_60, compare_1080;
    char scores[5][168];
    // Per-session only. Never use these values from a configuration file.
    int plan[9], plan_len, plan_at;
    int picture[9]; // subjective notes for the current comparison only
    bool adaptive_rate;
    int floor_mbps;
    int cap_mbps;
    int priority;
    int recovery;
    bool watchdog;
    int retry;
    bool fallback;
    bool dashboard;
    bool graph;
    bool compare;
    bool hints;
    int audio_queue;
    int touch;
    bool gestures;
    bool pinch;
    int pad_scale;
    int pad_alpha;
    bool pad_top;
    int menu_mode;
    int page_cache;
    bool instant_dropdown;
    bool stall_recovery;
    bool no_scroll_anim;
    bool reduce_text;
    bool dynamic_poll;
    bool merge_updates;
    bool lightweight;
    bool ui_diagnostics;
    bool ui_overlay;
    bool sidebar;
    bool compact;
    bool recents;
    int profile;
    int remember;
    bool quick;
    bool fast_ui;
    bool queued_video;
    bool pin_stats;
    bool idr_limit;
    bool unique_frames;
    bool resume;
    bool bitrate;
    bool trace, catchup, idle_stream;
    bool pacing, jitter_buffer, fast_keyframe, fec_drain, smart_rate, rust_drain, auto_engine;
    bool burst_guard, burst_pace, host_timing, fec_advice;
    bool quiet_cpu;
    bool bench;
    bool history;
    bool system;
} lab_options_t;

// An explicit Apply or Next mode must survive the following connection.
static inline void lab_select_manual(lab_options_t *lab,int mode) {
    lab->engine=mode;
    lab->recommended=false;
    lab->auto_engine=false;
    lab->profile=0;
}
