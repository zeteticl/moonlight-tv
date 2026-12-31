#pragma once
#include "pref_obj.h"
#include "lab_options.h"
#include "stream/video/lab_policy.h"

#ifdef ML_DUAL_CORE
#include "rust_replay.h"
#endif
#define CHOICE(title,field,...) do { \
    static const pref_dropdown_int_entry_t list[] = { __VA_ARGS__ }; \
    pref_title_label(v,title); \
    lv_obj_t *dd = pref_dropdown_int(v,list,sizeof(list)/sizeof(list[0]), &l->field,NULL); \
    lv_obj_set_width(dd,LV_PCT(100)); \
} while (0)
#define CHECK(title,field) pref_checkbox(v,title,&l->field,false)
#define NOTE(text) pref_desc_label(v,text,false)
#define START(name) static lv_obj_t *name##_page(lv_fragment_t *self, lv_obj_t *parent) { \
    (void)self; lab_options_t *l = &app_configuration->lab; \
    lv_obj_t *v = pref_pane_container(parent); \
    lv_obj_set_flex_flow(v,LV_FLEX_FLOW_ROW_WRAP);
#define END(name) return v; } \
    const lv_fragment_class_t settings_pane_##name##_cls = { \
        .create_obj_cb = name##_page, .instance_size = sizeof(lv_fragment_t) \
    };

START(engines)
#ifdef ML_DUAL_CORE
    CHOICE("Streaming core and video mode",engine,
           {"C - Direct",0},{"C - Queued",1},{"C - Adaptive",2},{"C - Low delay",3},{"C - Smooth",4},
           {"Rust Standard",5},{"Rust Low Delay",6},{"Rust Adaptive",7},{"Rust Recovery",8});
    NOTE("Rust is experimental. Use Sunshine or Apollo. For NVIDIA GameStream or a failed connection, select C - Direct.");
    NOTE("Rust Standard queues up to 4 frames. Low Delay queues 2 and requests a new keyframe if video falls behind.");
    NOTE("Rust Adaptive varies pacing up to 3.5 ms. Recovery allows 4.5 ms and requests a keyframe after a frame gap.");
    NOTE("With the retry limit on, Recovery waits 200 ms between keyframe requests. Other Rust modes wait 300 ms.");
    CHECK("Log Rust queue and recovery details",rust_diagnostics);
    NOTE("Also enable Stream logging or Bitrate history in Moonlight Lab. Includes queue overflows and skipped frames.");
#else
    CHOICE("Common C video mode",engine,{"Direct",0},{"Queued",1},{"Adaptive",2},{"Low delay",3},{"Smooth",4});
#endif
    NOTE("For a controlled test, set Menus & Profiles to Manual. Changes apply at the next connection.");
    NOTE("Common C modes only. Direct feeds video on arrival. Queued moves decoding work to a separate thread.");
    NOTE("Adaptive waits up to 2 ms for early frames. Smooth allows 5 ms. Low delay skips the wait and clears sustained backlogs sooner.");
    CHOICE("Audio delivery",audio_queue,{"Direct",0},{"Queued",1},{"Trim above 45 ms",2});
    NOTE("Trim skips queued audio when it falls behind. You may hear gaps.");
    CHECK("Compare completed runs",compare);
    NOTE("Keeps the last run per mode in memory until exit. Use the same game, FPS and bitrate. Gaps count missing frame numbers.");
    if (l->compare) {
        char line[192];
        for (int i=0; i<LAB_MODE_COUNT; ++i) {
            lab_last_run(i,line,sizeof(line));
            pref_desc_label(v,line,true);
        }
    }
END(engines)

START(auto_test)
    CHECK("Run once on the next stream",auto_test);
#ifdef ML_DUAL_CORE
    CHECK("Include four Rust modes",rust_test);
    NOTE("Start a game on the paired PC. Test 5 Common C modes, then 4 Rust modes if enabled. NVIDIA GameStream only runs C.");
    NOTE("Lab reconnects to the same game between modes. Video and controls pause during each reconnect.");
#else
    NOTE("Start a game on the paired PC. Lab tests five Common C modes. Video and controls pause during each reconnect.");
#endif
    CHOICE("Measure each mode for",test_seconds,{"15 seconds",15},{"30 seconds",30},{"60 seconds",60},{"120 seconds",120});
    CHECK("Left stick - move side to side",sweep_left);
    CHECK("Right stick - turn side to side",sweep_right);
    NOTE("Optional input for this test only. Use a safe offline scene. The game may move your character. For camera tests use the right stick alone.");
    CHOICE("Stick strength",sweep_strength,{"25%",25},{"50%",50},{"75%",75},{"100%",100});
    CHOICE("Change direction every",sweep_period,{"0.5 s",500},{"0.75 s",750},{"1 s",1000},{"1.5 s",1500});
    CHECK("Start by moving right",sweep_reverse);
    NOTE("Opening the menu, losing focus or using the controller stops automatic movement for all remaining runs. View-only blocks movement.");
    NOTE("Use a repeating scene. Each run skips three warm-up samples and keeps the same starting bitrate. Adaptive rate, presets and retries are paused.");
    NOTE("Choose Disconnect to stop. Lab leaves the game running on the PC. Results stay in memory until the next test or exit.");
    pref_header(v,"Live test results");
    for (int i=0; i<LAB_MODE_COUNT; ++i) {
        char summary[210];
        lab_test_report(i,summary,sizeof(summary));
        pref_desc_label(v,summary,true);
    }
#ifndef ML_DUAL_CORE
    pref_desc_label(v,"Rust - Skipped. This build has no webOS Rust core.",true);
#endif
    pref_desc_label(v,"WebRTC - Skipped. Requires a PC relay and a compatible client.",true);
    NOTE("Score = 100 x submitted FPS / target FPS (up to 1) x received frame share / (1 + mean submit time / frame budget). Higher is better.");
    NOTE("P95 is the mean of each sample's 95th percentile arrival interval. Submit includes queue and player feed. Screen delay is excluded.");
#ifdef ML_DUAL_CORE
    replay_controls(v);
#endif
END(auto_test)

START(recover)
    CHECK("Adaptive bitrate",adaptive_rate);
    NOTE("Allows live bitrate requests to a compatible paired PC. Other hosts show a suggested rate only. The cap also limits the starting rate.");
    CHOICE("Minimum rate",floor_mbps,{"2 Mbps",2},{"5 Mbps",5},{"8 Mbps",8},{"10 Mbps",10});
    CHOICE("Maximum rate",cap_mbps,{"Use stream setting",0},{"10 Mbps",10},{"15 Mbps",15},{"20 Mbps",20},{"30 Mbps",30},{"40 Mbps",40},{"60 Mbps",60});
    NOTE("The lower of the stream setting and maximum wins. If it is below the minimum, Lab uses that lower rate.");
    CHOICE("Reduce after two poor samples",priority,{"Low latency - 1% gaps",0},{"Balanced - 2% gaps",1},{"Quality - 4% gaps",2});
    CHOICE("Increase after stable samples",recovery,{"Slow - 12 samples",0},{"Normal - 8 samples",1},{"Fast - 4 samples",2});
    CHECK("Watch for stalled video",watchdog);
    NOTE("Request a fresh frame after 2.5 seconds without accepted video. With retries enabled, reconnect after 8 seconds.");
    CHOICE("Automatic reconnect",retry,{"Off",0},{"Once",1},{"Twice",2});
    NOTE("Retries a dropped stream after 1.5 s, then 3 s. Leaving the game cancels pending retries.");
    CHECK("Try H.264 on reconnect",fallback);
    NOTE("Requires retries and H.264 support. This can disable HDR for the new connection.");
END(recover)

START(monitor)
    CHECK("Detailed Performance panel",dashboard);
    CHECK("FPS history",graph);
    NOTE("Each point shows received FPS as a share of target FPS. The graph holds 60 samples, about one minute.");
    CHECK("Show troubleshooting hints",hints);
    NOTE("P95 and P99 are frame arrival intervals in ms. Values at 100 include longer waits. Queue peak counts waiting frames.");
    NOTE("Feed measures time inside the player call. It excludes time to display. Frame gaps can occur during recovery.");
    NOTE("Enable App CPU and memory in Moonlight Lab for process load, memory change and available sensors. Zone 0 may measure a different component.");
    CHECK("Quick video mode in the stream menu",quick);
    NOTE("Cycle video modes for your next connection. This selects Manual and leaves the current stream unchanged.");
    pref_title_label(v,"Last logged connection");
    char report[512];
    lab_log_report(report,sizeof(report));
    pref_desc_label(v,report,true);
END(monitor)

START(touch)
    CHOICE("During a stream",touch,{"Native or mouse",0},{"Direct mouse",1},{"Trackpad",2},{"Touch gamepad",3});
    NOTE("Native sends touch if the PC accepts it. Direct mouse maps a touch to the same position. View-only blocks all remote input.");
    CHECK("Trackpad gestures",gestures);
    NOTE("Tap to click. Hold then drag to move items. Hold and release for right-click. Use two fingers to scroll or tap for right-click.");
    NOTE("Hold two fingers and release for the keyboard. Touch with three fingers or swipe in from the left edge to open the menu.");
    CHECK("Pinch to zoom in PC apps",pinch);
    NOTE("Trackpad only. Sends Ctrl and the mouse wheel. The PC app must support this shortcut.");
    CHOICE("Gamepad size",pad_scale,{"Small",0},{"Medium",1},{"Large",2});
    CHOICE("Gamepad opacity",pad_alpha,{"30%",0},{"55%",1},{"80%",2});
    CHECK("Place gamepad at the top",pad_top);
    NOTE("Use the left pad to move and the right buttons for A, B, X and Y. A physical controller in slot 1 takes priority.");
END(touch)

START(layout)
    NOTE("For menu speed, cover downloads and the UI benchmark, open UI Performance.");
    CHECK("Keep the sidebar open",sidebar);
    CHECK("Compact game grid",compact);
    CHECK("Recent games first",recents);
    NOTE("Shows up to three recent games on each PC. Reopen the launcher for layout changes.");
    CHOICE("Streaming preset",profile,{"Manual - use Stream Engines",0},{"Action - Low delay",1},{"Balanced - Adaptive",2},{"Cinema - Smooth",3},{"Auto - recall or use FPS",4});
    CHOICE("Remember presets",remember,{"Off",0},{"Per PC",1},{"Per game on this PC",2});
    NOTE("Play with a preset, then choose Auto to recall it. With no saved preset, Auto uses Balanced at 60 FPS or higher and Cinema below 60.");
    NOTE("Recents and presets share 12 local entries. No game titles or PC addresses are stored in this list.");
END(layout)

#undef START
#undef END
#undef NOTE
#undef CHOICE
#undef CHECK
