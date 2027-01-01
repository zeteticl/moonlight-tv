#include "app.h"
#include "config.h"

#include "pref_obj.h"
#include "pref_fps.h"
#include "pref_res.h"
#include "stream_picker.h"
#include "ui/settings/settings.controller.h"

#include "util/i18n.h"
#include "logging.h"

typedef struct {
    lv_fragment_t base;
    settings_controller_t *parent;

    lv_obj_t *picker, *optimization;
    lv_obj_t *summary, *hint, *quality, *resolution, *fps;
    lv_obj_t *res_warning;
    lv_obj_t *bitrate_label;
    lv_obj_t *bitrate_slider;
    lv_obj_t *bitrate_warning;

    pref_dropdown_string_entry_t *lang_entries;
    int lang_entries_len;
} basic_pane_t;

static void pane_ctor(lv_fragment_t *self, void *args);

static void pane_dtor(lv_fragment_t *self);

static lv_obj_t *create_obj(lv_fragment_t *self, lv_obj_t *container);

static void on_bitrate_changed(lv_event_t *e);

static void on_res_fps_updated(lv_event_t *e);

static void on_fullscreen_updated(lv_event_t *e);

static void update_bitrate_label(basic_pane_t *pane);

#if FEATURE_I18N_LANGUAGE_SETTINGS || !defined(TARGET_WEBOS)
static void init_locale_entries(basic_pane_t *pane);

static void pref_mark_restart_cb(lv_event_t *e);
#endif

static void update_bitrate_hint(basic_pane_t *pane);

static void update_stream(basic_pane_t *pane) {
    int id = app_configuration->lab.stream_preset;
    const ml_picture_t *p = ml_picture(id, false);
    lv_obj_t *manual[] = {pane->quality, pane->resolution, pane->fps,
                          pane->bitrate_label, pane->bitrate_slider};
    for (unsigned i = 0; i < sizeof(manual) / sizeof(*manual); i++) {
        if (p) lv_obj_add_flag(manual[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_clear_flag(manual[i], LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_add_flag(pane->res_warning, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(pane->bitrate_warning, LV_OBJ_FLAG_HIDDEN);
    if (p) {
        SS4S_VideoCapabilities cap = pane->parent->app->ss4s.video_cap;
        ml_picture_t target = ml_limit_picture(*p, cap.maxWidth, cap.maxHeight, cap.maxFps, cap.maxBitrate);
        const lab_options_t *lab = &app_configuration->lab;
        if (lab->adaptive_rate && lab->cap_mbps && lab->cap_mbps * 1000 < target.kbps)
            target.kbps = lab->cap_mbps * 1000;
        const char *codec = p->hevc && (cap.codecs & SS4S_VIDEO_H265) ? "H.265" : "H.264";
        lv_label_set_text_fmt(pane->summary, "Target    %dp  /  %d FPS     %s     %d %s",
                              target.height, target.fps, codec, target.kbps % 1000 ? target.kbps : target.kbps / 1000,
                              target.kbps % 1000 ? "kbps" : "Mbps");
        lv_label_set_text_static(pane->hint, target.kbps != p->kbps || target.height != p->height || target.fps != p->fps
            ? "The decoder or a limit in Moonlight Lab > Recovery reduced this target."
            : id == ML_HIGH_QUALITY
            ? "Try 20 Mbps for fast camera turns. If playback stutters, try Balanced."
            : id == ML_BALANCED ? "Keep 1080p60 at half the High quality bitrate."
                               : "Use H.264 at 720p. The bitrate target matches Balanced.");
    } else {
        lv_label_set_text_static(pane->summary, "Adjust Quality and Bitrate below.");
        lv_label_set_text_static(pane->hint, "Choose your codec and HDR in Stream > Video.");
        if (app_configuration->stream.width > 1920 && app_configuration->stream.height > 1080 &&
            app_configuration->stream.fps > 60) {
            lv_label_set_text_static(pane->res_warning, "If playback stutters, try 1080p or 60 FPS.");
            lv_obj_clear_flag(pane->res_warning, LV_OBJ_FLAG_HIDDEN);
        }
        update_bitrate_label(pane);
        update_bitrate_hint(pane);
    }
}

static const char optimize_hint[] =
    "High quality with C Low Delay and early recovery. Disables Auto Test, Auto Engine, adaptive bitrate and stream logs.";

static void optimize_stream(lv_event_t *e) {
    basic_pane_t *pane = lv_event_get_user_data(e);
    lab_options_t *lab = &app_configuration->lab;
    lab->auto_test = lab->sweep_left = lab->sweep_right = false;
    lab->auto_engine = lab->adaptive_rate = false;
    lab->trace = lab->history = lab->bench = lab->rust_diagnostics = false;
    lab->host_timing = lab->fec_advice = lab->system = false;
    lab->catchup = lab->idr_limit = lab->resume = lab->unique_frames = true;
    lab->fec_drain = lab->pacing = lab->jitter_buffer = true;
    pane->parent->invalidate_pages = true;
    lab->watchdog = lab->burst_guard = lab->burst_pace = lab->fast_keyframe = true;
    ml_stream_defaults(lab);
    ml_connection_apply(lab);
    lv_btnmatrix_clear_btn_ctrl_all(pane->picker, LV_BTNMATRIX_CTRL_CHECKED);
    lv_btnmatrix_set_btn_ctrl(pane->picker, ML_HIGH_QUALITY, LV_BTNMATRIX_CTRL_CHECKED);
    lv_btnmatrix_set_selected_btn(pane->picker, ML_HIGH_QUALITY);
    update_stream(pane);
    lv_label_set_text_static(pane->optimization,
        "C Low Delay selected. Reconnect after closing Settings.");
}

static void on_preset_changed(lv_event_t *e) {
    basic_pane_t *pane = lv_event_get_user_data(e);
    lv_label_set_text_static(pane->optimization, optimize_hint);
    update_stream(pane);
}

const lv_fragment_class_t settings_pane_basic_cls = {
    .constructor_cb = pane_ctor,
    .destructor_cb = pane_dtor,
    .create_obj_cb = create_obj,
    .instance_size = sizeof(basic_pane_t),
};
#define BITRATE_STEP 1000

static void pane_ctor(lv_fragment_t *self, void *args) {
    basic_pane_t *pane = (basic_pane_t *) self;
    pane->parent = args;
#if FEATURE_I18N_LANGUAGE_SETTINGS || !defined(TARGET_WEBOS)
    init_locale_entries(pane);
#endif
}

static void pane_dtor(lv_fragment_t *self) {
    (void)self;
#if FEATURE_I18N_LANGUAGE_SETTINGS || !defined(TARGET_WEBOS)
    basic_pane_t *pane = (basic_pane_t *) self;
    lv_mem_free(pane->lang_entries);
#endif
}

static lv_obj_t *create_obj(lv_fragment_t *self, lv_obj_t *container) {
    basic_pane_t *pane = (basic_pane_t *) self;
    settings_controller_t *parent = pane->parent;
    app_t *app = parent->app;
    lv_obj_t *view = pref_pane_container(container);
    lv_obj_set_layout(view, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(view, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_t *optimize = lv_btn_create(view);
    lv_obj_set_size(optimize, LV_PCT(30), lv_font_get_line_height(lv_theme_get_font_normal(view)) + LV_DPX(40));
    lv_obj_set_style_bg_color(optimize, lv_color_hex(0x00665d), 0);
    lv_obj_set_style_text_color(optimize, lv_color_white(), 0);
    lv_obj_set_style_shadow_width(optimize, 0, 0);
    lv_obj_set_style_outline_width(optimize, LV_DPX(3), LV_STATE_FOCUS_KEY);
    lv_obj_set_style_outline_color(optimize, lv_color_white(), LV_STATE_FOCUS_KEY);
    lv_obj_set_style_outline_opa(optimize, LV_OPA_COVER, LV_STATE_FOCUS_KEY);
    lv_obj_set_style_bg_color(optimize, lv_color_hex(0x00413b), LV_STATE_PRESSED);
    lv_obj_t *label = lv_label_create(optimize);
    lv_label_set_text_static(label, "Optimize");
    lv_obj_center(label);
    pane->optimization = pref_desc_label(view, optimize_hint, false);
    lv_obj_set_width(pane->optimization, LV_PCT(62));
    lv_obj_set_flex_grow(pane->optimization, 1);
    lv_obj_set_style_pad_left(pane->optimization, LV_DPX(8), 0);
    lv_obj_set_style_pad_row(view, LV_DPX(14), 0);
    lv_obj_add_event_cb(optimize, optimize_stream, LV_EVENT_CLICKED, pane);
    pref_title_label(view, "Picture preset");
    lv_obj_t *picker = stream_picker(view, &app_configuration->lab.stream_preset);
    pane->picker = picker;
    pane->summary = pref_desc_label(view, NULL, false);
    pane->hint = pref_desc_label(view, NULL, false);
    pane->quality = pref_title_label(view, "Quality");

    int max_width = (int) app->ss4s.video_cap.maxWidth, max_height = (int) app->ss4s.video_cap.maxHeight;
    int native_width = app->ui.width, native_height = app->ui.height;

#if TARGET_WEBOS
    if (parent->panel_width > 0 && parent->panel_height > 0) {
        native_width = parent->panel_width;
        native_height = parent->panel_height;
    }

    commons_log_info("Settings", "Panel native resolution: %d x %d, maximum video resolution: %d x %d",
                     native_width, native_height, max_width, max_height);
#endif
    if (max_width == 0 || max_height == 0) {
        max_width = native_width;
        max_height = native_height;
    }

    lv_obj_t *res_dropdown = pref_dropdown_res(view, native_width, native_height, max_width, max_height,
                                               &app_configuration->stream.width, &app_configuration->stream.height);
    lv_obj_set_width(res_dropdown, LV_PCT(60));
    pane->resolution = res_dropdown;
    lv_obj_add_event_cb(res_dropdown, on_res_fps_updated, LV_EVENT_VALUE_CHANGED, self);

    unsigned int max_fps = app->ss4s.video_cap.maxFps;
#if TARGET_WEBOS
    if (parent->panel_fps > 0 && (max_fps == 0 || parent->panel_fps < max_fps)) {
        max_fps = parent->panel_fps;
    }
#endif
    const static int fps_options[] = {30, 60, 90, 120, 144, 240, 0};
    lv_obj_t *fps_dropdown = pref_dropdown_fps(view, fps_options, (int) max_fps, &app_configuration->stream.fps);
    lv_obj_set_flex_grow(fps_dropdown, 1);
    pane->fps = fps_dropdown;
    lv_obj_add_event_cb(fps_dropdown, on_res_fps_updated, LV_EVENT_VALUE_CHANGED, self);

    pane->res_warning = lv_label_create(view);
    lv_obj_add_flag(pane->res_warning, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_width(pane->res_warning, LV_PCT(100));
    lv_obj_set_style_text_font(pane->res_warning, lv_theme_get_font_small(view), 0);
    lv_obj_set_style_text_color(pane->res_warning, lv_palette_main(LV_PALETTE_AMBER), 0);
    lv_label_set_long_mode(pane->res_warning, LV_LABEL_LONG_WRAP);

    pane->bitrate_label = pref_title_label(view, "Bitrate");

    unsigned int max = app->ss4s.video_cap.maxBitrate ? app->ss4s.video_cap.maxBitrate : 100000;
    lv_obj_t *bitrate_slider = pref_slider(view, &app_configuration->stream.bitrate, 5000, (int) max, BITRATE_STEP);
    lv_obj_set_width(bitrate_slider, LV_PCT(100));
    lv_obj_add_event_cb(bitrate_slider, on_bitrate_changed, LV_EVENT_VALUE_CHANGED, self);
    pane->bitrate_slider = bitrate_slider;

    pane->bitrate_warning = lv_label_create(view);
    lv_obj_add_flag(pane->bitrate_warning, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_width(pane->bitrate_warning, LV_PCT(100));
    lv_obj_set_style_text_font(pane->bitrate_warning, lv_theme_get_font_small(view), 0);
    lv_obj_set_style_text_color(pane->bitrate_warning, lv_palette_main(LV_PALETTE_AMBER), 0);
    lv_label_set_long_mode(pane->bitrate_warning, LV_LABEL_LONG_WRAP);

#if !FEATURE_FORCE_FULLSCREEN
    lv_obj_t *checkbox = pref_checkbox(view, locstr("Fullscreen UI"), &app_configuration->fullscreen, false);
    if (app->ss4s.video_cap.transform & SS4S_VIDEO_CAP_TRANSFORM_AREA_DEST) {
        lv_obj_add_event_cb(checkbox, on_fullscreen_updated, LV_EVENT_VALUE_CHANGED, pane);
    } else {
        lv_obj_add_state(checkbox, LV_STATE_DISABLED);
        pref_desc_label(view, locstr("Can't use windowed UI for this decoder"), false);
    }
#endif

#if FEATURE_I18N_LANGUAGE_SETTINGS || !defined(TARGET_WEBOS)
    lv_obj_t *lang_label = pref_title_label(view, "Language");
    if (strcmp(locstr("Language"), "Language") != 0) {
        lv_label_set_text_fmt(lang_label, "%s (Language)", locstr("Language"));
    }

    lv_obj_t *language_dropdown = pref_dropdown_string(view, pane->lang_entries, pane->lang_entries_len,
                                                       &app_configuration->language);
    lv_obj_add_event_cb(language_dropdown, pref_mark_restart_cb, LV_EVENT_VALUE_CHANGED, pane);
    lv_obj_set_width(language_dropdown, LV_PCT(100));
#endif

    pref_desc_label(view, "Close Settings and reconnect to apply changes.", false);
    lv_obj_add_event_cb(picker, on_preset_changed, LV_EVENT_VALUE_CHANGED, pane);
    update_stream(pane);

    return view;
}

static void on_bitrate_changed(lv_event_t *e) {
    basic_pane_t *pane = lv_event_get_user_data(e);
    update_bitrate_label(pane);
    update_bitrate_hint(pane);
}

static void on_res_fps_updated(lv_event_t *e) {
    basic_pane_t *pane = lv_event_get_user_data(e);
    int bitrate = settings_optimal_bitrate(&pane->parent->app->ss4s.video_cap, app_configuration->stream.width,
                                           app_configuration->stream.height, app_configuration->stream.fps);
    if (bitrate > app_configuration->stream.bitrate) {
        lv_slider_set_value(pane->bitrate_slider, bitrate / BITRATE_STEP, LV_ANIM_OFF);
        app_configuration->stream.bitrate = lv_slider_get_value(pane->bitrate_slider) * BITRATE_STEP;
    }
    update_stream(pane);
}

static void on_fullscreen_updated(lv_event_t *e) {
    basic_pane_t *pane = lv_event_get_user_data(e);
    app_set_fullscreen(pane->parent->app, app_configuration->fullscreen);
}

static void update_bitrate_label(basic_pane_t *pane) {
    int kbps = app_configuration->stream.bitrate;
    if (kbps % 1000) lv_label_set_text_fmt(pane->bitrate_label, "Bitrate - %d kbps", kbps);
    else lv_label_set_text_fmt(pane->bitrate_label, "Bitrate - %d Mbps", kbps / 1000);
}

static void update_bitrate_hint(basic_pane_t *pane) {
    app_t *app = pane->parent->app;
    if (app->ss4s.video_cap.suggestedBitrate > 0 &&
        app_configuration->stream.bitrate > app->ss4s.video_cap.suggestedBitrate) {
        lv_obj_clear_flag(pane->bitrate_warning, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text_static(pane->bitrate_warning, locstr("Higher bitrate may cause performance issue, "
                                                               "try with caution."));
    } else {
        lv_obj_add_flag(pane->bitrate_warning, LV_OBJ_FLAG_HIDDEN);
    }
}

#if FEATURE_I18N_LANGUAGE_SETTINGS || !defined(TARGET_WEBOS)
static void init_locale_entries(basic_pane_t *pane) {
    pane->lang_entries = lv_mem_alloc(sizeof(pref_dropdown_string_entry_t) * (I18N_LOCALES_LEN + 2));
    lv_memset_00(pane->lang_entries, sizeof(pref_dropdown_string_entry_t) * (I18N_LOCALES_LEN + 2));
    for (int i = 0; i < 2; i++) {
        pref_dropdown_string_entry_t *def_entry = &pane->lang_entries[i];
        const i18n_entry_t *entry = i18n_entry_at(i);
        def_entry->value = entry->locale;
        def_entry->name = locstr(entry->name);
        def_entry->fallback = i == 0;
        pane->lang_entries_len++;
    }
    char *input = strdup(I18N_LOCALES), *tok = NULL, *saveptr = input;
    while ((tok = strtok_r(saveptr, ";", &saveptr)) != NULL) {
        const i18n_entry_t *entry = i18n_entry(tok);
        if (entry) {
            pref_dropdown_string_entry_t *pref_entry = &pane->lang_entries[pane->lang_entries_len];
            pref_entry->value = entry->locale;
            pref_entry->name = entry->name;
            pane->lang_entries_len++;
        }
    }
    free(input);
}

static void pref_mark_restart_cb(lv_event_t *e) {
    basic_pane_t *pane = (basic_pane_t *) lv_event_get_user_data(e);
    settings_controller_t *parent = pane->parent;
    parent->needs_restart |= strcasecmp(i18n_locale(), app_configuration->language) != 0;
}
#endif
