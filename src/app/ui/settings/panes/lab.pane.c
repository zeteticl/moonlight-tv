#include "app.h"
#include "pref_obj.h"
#include "ui/settings/settings.controller.h"
#include "util/i18n.h"

static lv_obj_t *create_lab(lv_fragment_t *self, lv_obj_t *container) {
    (void) self;
    lv_obj_t *view = pref_pane_container(container);
    lv_obj_set_flex_flow(view, LV_FLEX_FLOW_COLUMN);
    lab_options_t *lab = &app_configuration->lab;
    pref_desc_label(view, locstr("Changes apply to the next stream."), false);
    pref_checkbox(view, locstr("Limit repeat keyframe requests"), &lab->idr_limit, false);
    pref_desc_label(view, locstr("Request the first keyframe immediately. Wait 200 ms between retries during the same loss."), false);
    pref_checkbox(view, locstr("Count unique frames"), &lab->unique_frames, false);
    pref_desc_label(view, locstr("Exclude repeated and late frame numbers from received FPS. Off counts all arrivals. Neither mode changes playback."), false);
    pref_checkbox(view, locstr("Skip redundant decoder refresh"), &lab->resume, false);
    pref_desc_label(view, locstr("After a decoder pause, request a keyframe only if the first accepted frame is not already one."), false);
    pref_checkbox(view, locstr("Show video bitrate"), &lab->bitrate, false);
    pref_desc_label(view, locstr("Open stream statistics to see received video Mbps. The value is based on compressed video bytes per second."), false);
    pref_header(view, locstr("Local logs"));
    pref_desc_label(view, locstr("Logs stay on this TV. Starting a logged stream replaces the previous log (up to 1 MiB). No video, audio, addresses or pairing data are recorded."), false);
    pref_checkbox(view, locstr("Benchmark log (#640)"), &lab->bench, false);
    pref_desc_label(view, locstr("Record frame counts, copy and feed times, decoder latency and network round trips every second, even with stats hidden."), false);
    pref_checkbox(view, locstr("Bitrate and recovery history"), &lab->history, false);
    pref_desc_label(view, locstr("Log video Mbps, missing frame numbers, decoder pauses and keyframe requests. A gap alone cannot confirm packet loss."), false);
    pref_checkbox(view, locstr("App CPU and memory log"), &lab->system, false);
    pref_desc_label(view, locstr("Sample CPU time and resident memory for Moonlight Lab only. CPU use can exceed 100% across cores. This does not measure heat."), false);
    return view;
}

const lv_fragment_class_t settings_pane_lab_cls = {
    .create_obj_cb = create_lab,
    .instance_size = sizeof(lv_fragment_t),
};
