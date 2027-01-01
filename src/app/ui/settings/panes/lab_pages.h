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

// Keep one focus target and one wrapped text object per group. Construct
// detailed summaries only on demand, even when the page cache is disabled.
static void lab_summary_group(lv_event_t *event) {
    lv_obj_t *dd=lv_event_get_target(event);
    lv_obj_t *label=lv_event_get_user_data(event);
    int group=lv_dropdown_get_selected(dd);
    char s[1024]={0};
    bool tests=lv_obj_has_flag(dd,LV_OBJ_FLAG_USER_1);
    int start=(group-1)*3;
    if(!group) snprintf(s,sizeof(s),"Select three modes to view their latest results.");
    else if (start>=LAB_MODE_COUNT) {
        for(int i=0;i<5;i++) {
            const char *row=app_configuration->lab.scores[i];
            if (*row) snprintf(s+strlen(s),sizeof(s)-strlen(s),"%s%d. %s",*s?"\n":"",i+1,row);
        }
        if(!*s) snprintf(s,sizeof(s),"No saved tests. Enable Save test summaries before a live test.");
    } else for(int i=start;i<start+3 && i<LAB_MODE_COUNT;i++) {
        char line[250];
        if(tests) lab_test_report(i,line,sizeof(line));
        else lab_last_run(i,line,sizeof(line));
        snprintf(s+strlen(s),sizeof(s)-strlen(s),"%s%s",*s?"\n":"",line);
    }
    lv_label_set_text(label,s);
}
static void lab_summary_picker(lv_obj_t *v,bool tests) {
    lv_obj_t *dd=lv_dropdown_create(v);
    lv_obj_set_width(dd,LV_PCT(100));
    if (tests) lv_obj_add_flag(dd,LV_OBJ_FLAG_USER_1);
#ifdef ML_DUAL_CORE
    const char *options="Show results\nDirect / Queued / Adaptive\nLow delay / Smooth / Rust Standard\nRust Low Delay / Adaptive / Recovery";
#else
    const char *options="Show results\nDirect / Queued / Adaptive\nLow delay / Smooth";
#endif
    lv_dropdown_set_options(dd,options);
    if(tests) lv_dropdown_add_option(dd,"Five saved summaries",LV_DROPDOWN_POS_LAST);
    lv_obj_t *label=pref_desc_label(v,"Select a group to see the latest results.",true);
    lv_obj_add_event_cb(dd,lab_summary_group,LV_EVENT_VALUE_CHANGED,label);
}

static void lab_engine_controls(lv_obj_t *view) {
    for (uint32_t i = 0; i < lv_obj_get_child_cnt(view); ++i) {
        lv_obj_t *control = lv_obj_get_child(view, i);
        if (!lv_obj_has_flag(control, LV_OBJ_FLAG_USER_2)) continue;
        if (app_configuration->lab.recommended) lv_obj_add_state(control, LV_STATE_DISABLED);
        else lv_obj_clear_state(control, LV_STATE_DISABLED);
    }
}

static void lab_connection_changed(lv_event_t *e) {
    lab_engine_controls(lv_obj_get_parent(lv_event_get_target(e)));
}

START(engines)
    lv_obj_t *recommended = CHECK("Use recommended connection",recommended);
    lv_obj_add_event_cb(recommended,lab_connection_changed,LV_EVENT_VALUE_CHANGED,NULL);
    NOTE("Use C - Low delay, 60 FPS guard and Matched bitrate. Auto Engine in Tuning can override the mode after a matching test.");
    NOTE("Turn this off to edit the controls below or use a profile. Auto Test uses the saved controls.");
#ifdef ML_DUAL_CORE
    CHOICE("Streaming core and video mode",engine,
           {"C - Direct",0},{"C - Queued",1},{"C - Adaptive",2},{"C - Low delay",3},{"C - Smooth",4},
           {"Rust Standard",5},{"Rust Low Delay",6},{"Rust Adaptive",7},{"Rust Recovery",8});
    lv_obj_add_flag(lv_obj_get_child(v,-1),LV_OBJ_FLAG_USER_2);
    NOTE("Rust is experimental. Use Sunshine or Apollo. For NVIDIA GameStream or a failed connection, select C - Direct.");
    NOTE("Rust Adaptive varies pacing up to 3.5 ms. Recovery allows 4.5 ms and can request a keyframe early when multiple frames remain incomplete.");
    CHECK("Log Rust queue and recovery details",rust_diagnostics);
    NOTE("Also enable Stream logging or Bitrate history in Moonlight Lab. Includes queue overflows and skipped frames.");
#else
    CHOICE("Common C video mode",engine,{"Direct",0},{"Queued",1},{"Adaptive",2},{"Low delay",3},{"Smooth",4});
    lv_obj_add_flag(lv_obj_get_child(v,-1),LV_OBJ_FLAG_USER_2);
#endif
    lv_obj_add_flag(CHECK("60 FPS guard",guard_60),LV_OBJ_FLAG_USER_2);
    NOTE("At 60 FPS, skip extra frame copies when possible and limit pacing waits to 1 ms. Turn off to compare on the next stream.");
    NOTE("To use a manual mode, set the profile in Interface > Layout to Manual and turn off Auto Engine. Reconnect to apply.");
    NOTE("Common C modes only. Direct feeds video on arrival. Queued moves decoding work to a separate thread.");
    NOTE("Low delay skips pacing. To change the timing of Adaptive and Smooth, open Tuning.");
    CHOICE("Video bitrate budget",rate_mode,{"Matched",0},{"Engine default",1},{"Fixed video",2},{"Auto by host",3});
    lv_obj_add_flag(lv_obj_get_child(v,-1),LV_OBJ_FLAG_USER_2);
    lab_engine_controls(v);
    NOTE("Matched reserves space for recovery. Fixed video requests the full target before network overhead. Actual Mbps varies with the scene.");
    NOTE("Auto uses Matched on Sunshine and the engine default on NVIDIA. The C default already matches. Auto Test uses Matched unless you select Fixed video.");
    CHOICE("Audio delivery",audio_queue,{"Direct",0},{"Queued",1},{"Trim above 45 ms",2},{"Auto",3});
    NOTE("Auto queues audio for Rust and Auto Test. Regular C streams use Direct. If audio stalls, switch Direct to Queued.");
    NOTE("Trim skips queued audio when it falls behind. You may hear gaps.");
    CHECK("Compare completed runs",compare);
    NOTE("Keeps the last run per mode in memory until exit. Use the same game, FPS and bitrate. Gaps count missing frame numbers.");
    if (l->compare) lab_summary_picker(v,false);
END(engines)

static void lab_picture_select(lv_event_t *event) {
    lv_obj_t *dd=lv_event_get_target(event);
    lv_obj_t *rating=lv_event_get_user_data(event);
    unsigned i=lv_dropdown_get_selected(dd);
    if(i<LAB_MODE_COUNT) lv_dropdown_set_selected(rating,app_configuration->lab.picture[i]);
}
static void lab_picture_rate(lv_event_t *event) {
    lv_obj_t *mode=lv_event_get_user_data(event);
    unsigned i=lv_dropdown_get_selected(mode);
    if(i<LAB_MODE_COUNT) app_configuration->lab.picture[i]=lv_dropdown_get_selected(lv_event_get_target(event));
}
static void lab_picture_controls(lv_obj_t *v) {
    pref_title_label(v,"Your picture rating");
    lv_obj_t *mode=lv_dropdown_create(v), *rating=lv_dropdown_create(v);
    lv_obj_set_width(mode,LV_PCT(100));
    lv_obj_set_width(rating,LV_PCT(100));
    lv_dropdown_clear_options(mode);
    for(int i=0;i<LAB_MODE_COUNT;i++) lv_dropdown_add_option(mode,lab_engine_name(i),LV_DROPDOWN_POS_LAST);
    lv_dropdown_set_options_static(rating,"Unrated\nClear\nOccasional blur\nFrequent blocks");
    lv_dropdown_set_selected(rating,app_configuration->lab.picture[0]);
    lv_obj_add_event_cb(mode,lab_picture_select,LV_EVENT_VALUE_CHANGED,rating);
    lv_obj_add_event_cb(rating,lab_picture_rate,LV_EVENT_VALUE_CHANGED,mode);
    pref_desc_label(v,"Choose a mode and rate what you saw. Ratings stay separate from scores and clear on the next test or exit.",false);
}
START(auto_test)
    CHECK("Run once on the next stream",auto_test);
    CHECK("Use 1080p60 for Auto Test",compare_1080);
    NOTE("Request 1080p at 60 FPS, 20 Mbps and SDR for each test. Use HEVC when available or H.264 otherwise. Regular streams keep your video settings.");
#ifdef ML_DUAL_CORE
    CHECK("Include four Rust modes",rust_test);
    NOTE("Compare modes runs 5 Common C modes and optionally 4 Rust modes on a paired PC. NVIDIA GameStream only runs C.");
    NOTE("Lab reconnects to the same game between modes. Video and controls pause during each reconnect.");
#else
    NOTE("Start a game on the paired PC. Lab tests five Common C modes. Video and controls pause during each reconnect.");
#endif
    CHOICE("Next test",suite,{"Compare modes",0},{"Top two - 15 min each",1},{"Selected mode - 10 min",3},{"Selected mode - 30 min",2});
    NOTE("Top two needs a comparison since launch. Selected mode uses your saved engine. Disconnect ends the test.");
    CHOICE("Comparison time per mode",test_seconds,{"Quick - 15 seconds",15},{"30 seconds",30},{"Standard - 60 seconds",60},{"120 seconds",120},{"Extended - 180 seconds",180});
    CHECK("Save test summaries on this TV",save_scores);
    NOTE("Keep five summaries, newest first. No PC or game names. Turning this off stops new saves and keeps previous entries.");
    CHECK("Left stick - move side to side",sweep_left);
    CHECK("Right stick - turn side to side",sweep_right);
    NOTE("Optional input for this test only. Use a safe offline scene. The game may move your character. For camera tests use the right stick alone.");
    CHOICE("Stick strength",sweep_strength,{"25%",25},{"50%",50},{"75%",75},{"100%",100});
    CHOICE("Change direction every",sweep_period,{"0.5 s",500},{"0.75 s",750},{"1 s",1000},{"1.5 s",1500});
    CHECK("Start by moving right",sweep_reverse);
    NOTE("Opening the menu, losing focus or using the controller stops automatic movement for all remaining runs. View-only blocks movement.");
    NOTE("Use a repeating scene. Each run skips three warm-up samples. Adaptive bitrate and engine profiles pause during the test.");
    NOTE("The 1080p60 test retries once after 8 seconds without video during warm-up. Automatic stick movement disables this retry. Measured stalls stay in the results.");
    NOTE("Disconnect leaves the game running on the PC. Completed rows stay available until the next test or exit.");
    pref_header(v,"Live test results");
    lab_summary_picker(v,true);
    lab_picture_controls(v);
    pref_desc_label(v,"WebRTC - Skipped. Requires a PC relay and a compatible client.",true);
    NOTE("Score out of 100 weights smoothness 30%, delay 25%, stability 20%, recovery 15% and app load 10%. Missing categories are excluded for all modes.");
    NOTE("P95 is the mean of each sample's 95th percentile arrival interval. Submit includes queue and player feed. Screen delay is excluded.");
#ifdef ML_DUAL_CORE
    replay_controls(v);
#endif
END(auto_test)

START(tuning)
    CHECK("Auto Engine",auto_engine);
    NOTE("Use the winning Auto Test mode for this PC and game until exit. Match resolution, FPS, bitrate, budget and audio. Otherwise keep the selected mode.");
    CHECK("Frame pacing",pacing);
    CHECK("Adaptive jitter buffer",jitter_buffer);
    NOTE("Adaptive and Smooth wait up to 2 and 5 ms for early frames. Rust Adaptive and Recovery allow 3.5 and 4.5 ms. The buffer shortens these waits on steady streams.");
    CHECK("Catch up after a burst",catchup);
    CHECK("Catch up after FEC repair",fec_drain);
    NOTE("Common C can skip pacing after a burst or for three frames after a packet repair. Error correction stays on.");
#ifdef ML_DUAL_CORE
    CHECK("Rust queue catch-up",rust_drain);
    NOTE("Skip pacing after a queue builds up or a keyframe arrives. Rust Standard and Low Delay already skip pacing.");
#endif
    CHECK("Drain after a long pause",burst_pace);
    NOTE("After more than six frame periods, skip up to eight pacing waits. Modes without pacing already send immediately.");
    CHECK("Early keyframe request",burst_guard);
    NOTE("With the watchdog on, request a fresh frame after 220 ms of stalled playback. Early requests are at least 1.2 seconds apart.");
    CHECK("Fast recovery",fast_keyframe);
    NOTE("With the watchdog on during playback, request a keyframe after 750 ms without video. Retry once at 2.5 s if the stall continues.");
    CHECK("Smart bitrate",smart_rate);
    NOTE("With adaptive bitrate on, wait for three poor samples before cutting 10%. At 10% frame loss or more, allow a larger cut after two samples.");
    CHECK("Reduce idle polling",idle_stream);
    CHECK("Extra CPU savings",quiet_cpu);
    NOTE("Idle polling checks input every 3 ms after 0.5 s of inactivity. Extra savings extends this to 6 ms after 2 s and can delay the first input.");
END(tuning)

START(recover)
    CHECK("Adaptive bitrate",adaptive_rate);
    CHECK("Hold bitrate for local or unclear delays",protect_local);
    NOTE("Hold the rate when the TV queue backs up or a gap has no network evidence. High RTT with jitter can still reduce it.");
    NOTE("Allows live bitrate requests to a compatible paired PC. Other hosts show a suggested rate only. The cap also limits the starting rate.");
    CHOICE("Minimum rate",floor_mbps,{"2 Mbps",2},{"5 Mbps",5},{"8 Mbps",8},{"10 Mbps",10});
    CHOICE("Maximum rate",cap_mbps,{"Use stream setting",0},{"10 Mbps",10},{"15 Mbps",15},{"20 Mbps",20},{"30 Mbps",30},{"40 Mbps",40},{"60 Mbps",60});
    NOTE("The lower of the stream setting and maximum wins. If it is below the minimum, Lab uses that lower rate.");
    CHOICE("Gap threshold to reduce bitrate",priority,{"Low latency - 1% gaps",0},{"Balanced - 2% gaps",1},{"Quality - 4% gaps",2});
    CHOICE("Increase after stable samples",recovery,{"Slow - 12 samples",0},{"Normal - 8 samples",1},{"Fast - 4 samples",2});
    CHECK("Watch for stalled video",watchdog);
    NOTE("Request a fresh frame after 2.5 s without video. Tuning can add earlier requests. Automatic reconnect needs 8 s of stalled playback.");
    CHOICE("Automatic reconnect",retry,{"Off",0},{"Once",1},{"Twice",2});
    NOTE("Retries a dropped stream after 1.5 s, then 3 s. Leaving the game cancels pending retries.");
    CHECK("Try H.264 on reconnect",fallback);
    NOTE("Requires retries and H.264 support. This can disable HDR for the new connection.");
END(recover)

START(monitor)
    CHECK("Log frame gaps",trace);
    NOTE("Saves timing on this TV. After disconnecting, check Last logged connection for gaps above 33.33, 50 and 100 ms between frames accepted by the player.");
    NOTE("The 1 MiB log compares frame arrival and media timestamps. Common C adds TV socket timing when available. No audio or video is saved.");
    CHECK("Compare media and arrival times",host_timing);
    NOTE("With Log frame gaps on, count pauses above 50 ms. Media time comes from the host. Actual send times require a separate PC log.");
    CHECK("Adaptive FEC advice",fec_advice);
    NOTE("With Log frame gaps on, check Last logged connection for a Sunshine recovery suggestion. Only the PC can change the FEC percentage.");
    CHECK("Detailed Performance panel",dashboard);
    CHOICE("Panel refresh",overlay_period,{"1 second",1},{"2 seconds",2},{"5 seconds",5});
    NOTE("Refresh slows to at least 2 seconds at 90% app CPU. Logging still samples about once per second.");
    NOTE("Audio P95 measures processing time, capped at 16 ms. A/V sent compares audio duration with frames sent at target FPS per sample. It cannot measure lip sync.");
    CHECK("FPS history",graph);
    NOTE("Each point shows received FPS as a share of target FPS. The graph holds 60 samples, about one minute.");
    CHECK("Show troubleshooting hints",hints);
    NOTE("P95 and P99 are frame arrival intervals in ms. Values at 100 include longer waits. Queue peak counts waiting frames.");
    NOTE("Input FPS counts received frames. Sent FPS counts frames accepted by the player, not frames displayed. Late counts handoffs longer than one frame, including queue time.");
    NOTE("Enable App CPU and memory in Moonlight Lab for process load, memory change and available sensors. Zone 0 may measure a different component.");
    CHECK("Quick video mode in the stream menu",quick);
    NOTE("Cycle modes for the next connection. This selects Manual and turns off Auto Engine.");
    pref_title_label(v,"Last logged connection");
    char report[1280];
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
    NOTE("For menu speed, cover downloads and the UI benchmark, open Interface > Performance.");
    CHECK("Keep the sidebar open",sidebar);
    CHECK("Compact game grid",compact);
    CHECK("Recent games first",recents);
    NOTE("Shows up to three recent games on each PC. Reopen the launcher for layout changes.");
    CHOICE("Engine profile",profile,{"Manual - use Stream Engines",0},{"Action - Low delay",1},{"Balanced - Adaptive",2},{"Cinema - Smooth",3},{"Auto - recall or use FPS",4});
    NOTE("To use an engine profile, turn off Use recommended connection in Moonlight Lab > Engines. Picture quality stays the same.");
    CHOICE("Remember profiles",remember,{"Off",0},{"Per PC",1},{"Per game on this PC",2});
    NOTE("Play with a profile, then choose Auto to recall it. With no saved profile, Auto uses Balanced at 60 FPS or higher and Cinema below 60.");
    NOTE("Recents and profiles share 12 local entries. No game titles or PC addresses are stored in this list.");
END(layout)

#undef START
#undef END
#undef NOTE
#undef CHOICE
#undef CHECK
