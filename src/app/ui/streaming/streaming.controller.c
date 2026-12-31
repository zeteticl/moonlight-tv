#include "app.h"
#include "app_session.h"
#include "streaming.controller.h"
#include "stream/video/session_video.h"
#include "stream/session_priv.h"
#include "ui/root.h"
#include "ui/common/progress_dialog.h"
#include "lvgl/lv_ext_utils.h"

#include "util/user_event.h"
#include "util/i18n.h"
#include "logging.h"

static void exit_streaming(lv_event_t *event);

static void suspend_streaming(lv_event_t *event);

static void open_keyboard(lv_event_t *event);

static void toggle_vmouse(lv_event_t *event);

static void hide_overlay(lv_event_t *event);

static bool show_overlay(streaming_controller_t *controller);

static void on_view_created(lv_fragment_t *self, lv_obj_t *view);

static void on_delete_obj(lv_fragment_t *self, lv_obj_t *view);

static void on_obj_deleted(lv_fragment_t *self, lv_obj_t *view);

static bool on_event(lv_fragment_t *self, int code, void *userdata);

static void constructor(lv_fragment_t *self, void *args);

static void controller_dtor(lv_fragment_t *self);

static void overlay_key_cb(lv_event_t *e);

static void update_buttons_layout(streaming_controller_t *controller);

static void pin_toggle(lv_event_t *e);

static void pin_clicked(lv_event_t *e);

const lv_fragment_class_t streaming_controller_class = {
        .constructor_cb = constructor,
        .destructor_cb = controller_dtor,
        .create_obj_cb = streaming_scene_create,
        .obj_created_cb = on_view_created,
        .obj_will_delete_cb = on_delete_obj,
        .obj_deleted_cb = on_obj_deleted,
        .event_cb = on_event,
        .instance_size = sizeof(streaming_controller_t),
};

static bool overlay_showing = false, overlay_pinned = false;
static streaming_controller_t *current_controller = NULL;

bool streaming_overlay_shown() {
    return overlay_showing;
}

bool streaming_stats_shown() {
    return overlay_showing || overlay_pinned;
}

// What the overlay shows. UI thread only; the decode thread hands over snapshots instead of sharing state.
static struct {
    struct VIDEO_STATS stats;
    struct VIDEO_INFO info;
    bool valid;
} displayed;

void streaming_stats_publish(streaming_stats_snapshot_t *snapshot) {
    if (snapshot->epoch == vdec_stats_epoch()) {
        displayed.stats = snapshot->stats;
        displayed.info = snapshot->info;
        displayed.valid = true;
        streaming_refresh_stats();
    }
    free(snapshot);
}

// Called when stats go from hidden to shown: nothing was sampled meanwhile, so the old figure is stale
static void stats_reopened(void) {
    displayed.info.has_decoder_latency = false;
}

#include <stdarg.h>
static void lab_stat_label(lv_obj_t *label,const char *format,...) {
    char value[192];
    va_list args;
    va_start(args,format);
    SDL_vsnprintf(value,sizeof(value),format,args);
    va_end(args);
    if (strcmp(lv_label_get_text(label),value)) lv_label_set_text(label,value);
}

bool streaming_refresh_stats() {
    streaming_controller_t *controller = current_controller;
    if (!controller || !controller->base.obj) { return false; }
    if (!streaming_stats_shown()) {
        return false;
    }
    app_t *app = controller->global;
    const struct VIDEO_STATS *dst = &displayed.stats;
    const struct VIDEO_INFO *info = &displayed.info;
    if (strcmp(lv_label_get_text(controller->extra),dst->lab_text))
        lv_label_set_text(controller->extra,dst->lab_text);
    if (dst->graph_len>1 && dst->graph_len<=60) {
        int width=lv_obj_get_width(controller->stats) - LV_DPX(30);
        if (width<1) width=LV_DPX(320);
        for (int i=0;i<dst->graph_len;i++) {
            controller->points[i].x=LV_DPX(15)+(60-dst->graph_len+i)*width/59;
            controller->points[i].y=LV_DPX(3)+(100-dst->graph[i])*LV_DPX(30)/100;
        }
        lv_line_set_points(controller->graph,controller->points,dst->graph_len);
        lv_obj_clear_flag(controller->graph,LV_OBJ_FLAG_HIDDEN);
        lv_obj_invalidate(controller->graph);
    } else lv_obj_add_flag(controller->graph,LV_OBJ_FLAG_HIDDEN);
    const char *module_id = SS4S_ModuleInfoGetId(app->ss4s.selection.video_module);
    if (!displayed.valid || info->format == NULL) {
        // Nothing received for this stream yet
        lab_stat_label(controller->stats_items.decoder, "- (%s)", module_id);
    } else if (info->width > 0 && info->height > 0) {
        lab_stat_label(controller->stats_items.decoder, "%s, %d\u00d7%d (%s)", info->format, info->width,
                              info->height, module_id);
    } else {
        lab_stat_label(controller->stats_items.decoder, "%s (%s)", info->format, module_id);
    }
    lab_stat_label(controller->stats_items.audio, "%s, %s (%s)", audio_stream_info.format ? audio_stream_info.format : "-",
                          audio_stream_info.channels ? audio_stream_info.channels : "-", SS4S_ModuleInfoGetId(app->ss4s.selection.audio_module));
    lab_stat_label(controller->stats_items.rtt, "%d ms (var. %d ms)", dst->rtt, dst->rttVariance);
    if (dst->showVideoMbps) {
        lab_stat_label(controller->stats_items.net_fps, "%.1f FPS / %.1f Mbps", dst->receivedFps, dst->videoMbps);
    } else {
        lab_stat_label(controller->stats_items.net_fps, "%.2f FPS", dst->receivedFps);
    }

    if (dst->totalFrames) {
        lab_stat_label(controller->stats_items.drop_rate, "%.2f%%",
                              (float) dst->networkDroppedFrames / (float) dst->totalFrames * 100);
    } else {
        lab_stat_label(controller->stats_items.drop_rate, "-");
    }
    if (dst->hostLatency.samples) {
        lab_stat_label(controller->stats_items.host_latency, "avg %.2f ms", host_latency_ms(&dst->hostLatency));
    } else {
        lab_stat_label(controller->stats_items.host_latency, dst->receivedFrames ? "not available" : "-");
    }
    if (dst->submittedFrames) {
        if (info->has_decoder_latency) {
            float avgSubmitTime = (float) dst->totalSubmitTimeUs / (float) dst->submittedFrames / 1000.0f;
            lab_stat_label(controller->stats_items.vdec_latency, "avg %.2f ms",
                                  avgSubmitTime + dst->avgDecoderLatency);
        } else {
            lab_stat_label(controller->stats_items.vdec_latency, "not available");
        }
    } else {
        lab_stat_label(controller->stats_items.vdec_latency, "-");
    }
    return true;
}

void streaming_notice_show(const char *message) {
    streaming_controller_t *controller = current_controller;
    if (!controller || !controller->notice) { return; }
    if (message && message[0]) {
        lv_label_set_text(controller->notice_label, message);
        lv_obj_clear_flag(controller->notice, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(controller->notice, LV_OBJ_FLAG_HIDDEN);
    }
}

static void constructor(lv_fragment_t *self, void *args) {
    streaming_controller_t *controller = (streaming_controller_t *) self;
    current_controller = controller;

    overlay_showing = false;
    // The new panel starts unpinned, so a pin left over from the last stream must not count
    overlay_pinned = false;
    memset(&displayed, 0, sizeof(displayed));

    streaming_styles_init(controller);

    const streaming_scene_arg_t *arg = (streaming_scene_arg_t *) args;
    controller->global = arg->global;
    app_session_begin(arg->global, &arg->uuid, &arg->app);
}

static void controller_dtor(lv_fragment_t *self) {
    streaming_controller_t *fragment = (streaming_controller_t *) self;
    streaming_styles_reset(fragment);
    if (current_controller == fragment) {
        current_controller = NULL;
    }
}

static void render_pad(streaming_controller_t *c) {
    if (c->pad) {
        lv_obj_del(c->pad);
        c->pad=NULL;
    }
    session_t *s=c->global->session;
    if (!s || s->config.view_only || s->lab.touch!=3 || (app_input_gamepads_mask(&c->global->input)&1)) return;
    int w=c->global->ui.width, h=c->global->ui.height;
    static const char *const names[]={"Up","R","Dn","L","Y","B","A","X","Menu"};
    c->pad=lv_obj_create(c->detached_root);
    lv_obj_remove_style_all(c->pad);
    lv_obj_set_size(c->pad,LV_PCT(100),LV_PCT(100));
    lv_obj_clear_flag(c->pad,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    for (int i=0;i<9;i++) {
        lab_pad_t p=lab_pad(i,w,h,s->lab.pad_scale,s->lab.pad_top);
        lv_obj_t *key=lv_obj_create(c->pad);
        lv_obj_remove_style_all(key);
        lv_obj_clear_flag(key,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_pos(key,p.x+2,p.y+2);
        lv_obj_set_size(key,p.size-4,p.size-4);
        lv_obj_set_style_radius(key,LV_RADIUS_CIRCLE,0);
        lv_obj_set_style_bg_opa(key,76+64*s->lab.pad_alpha,0);
        lv_obj_set_style_bg_color(key,lv_color_hex(0x174351),0);
        lv_obj_t *label=lv_label_create(key);
        lv_obj_set_style_text_font(label,lv_theme_get_font_small(key),0);
        lv_obj_set_style_text_color(label,lv_color_white(),0);
        lv_label_set_text_static(label,names[i]);
        lv_obj_center(label);
    }
    if (overlay_showing) lv_obj_add_flag(c->pad,LV_OBJ_FLAG_HIDDEN);
}

static void cycle_engine(lv_event_t *event) {
    lab_options_t *l=&app_configuration->lab;
    l->engine=((l->recommended ? LAB_LOW : l->engine)+1)%LAB_MODE_COUNT;
    l->recommended=false;
    l->profile=0;
    lv_label_set_text_fmt(lv_obj_get_child(lv_event_get_target(event),0),"Next mode: %s",lab_engine_name(l->engine));
    lv_event_stop_bubbling(event);
}

static bool on_event(lv_fragment_t *self, int code, void *userdata) {
    LV_UNUSED(userdata);
    streaming_controller_t *controller = (streaming_controller_t *) self;
    switch (code) {
        case USER_STREAM_CONNECTING: {
            controller->progress = progress_dialog_create(locstr("Connecting..."));
            if (lv_obj_check_type(controller->progress->parent, &lv_msgbox_backdrop_class)) {
                lv_obj_set_style_bg_opa(controller->progress->parent, LV_OPA_TRANSP, 0);
            }
            lv_obj_set_width(controller->progress, LV_DPX(300));
            lv_obj_set_height(controller->progress, LV_DPX(100));
            lv_obj_add_flag(controller->overlay, LV_OBJ_FLAG_HIDDEN);
            lv_obj_clear_flag(controller->hint, LV_OBJ_FLAG_HIDDEN);
            return true;
        }
        case USER_STREAM_OPEN: {
            session_t *s=controller->global->session;
            if (s) {
                app_settings_t *cfg=&controller->global->settings;
                uint32_t key=lab_host_key(s->server->uuid);
                int game=s->app_id;
                bool preset=s->lab.profile>0 && s->lab.profile<4;
                if (s->lab.remember==1 && preset)
                    lab_remember(cfg->slots,key,0,s->lab.profile);
                if (s->lab.recents || (s->lab.remember==2 && preset))
                    lab_remember(cfg->slots,key,game,s->lab.remember==2 && preset ?
                                 s->lab.profile : lab_lookup(cfg->slots,key,game));
                render_pad(controller);
            }
            lv_obj_clear_flag(controller->stats,LV_OBJ_FLAG_HIDDEN);
            if (controller->progress) {
                lv_msgbox_close(controller->progress);
                controller->progress = NULL;
            }
            lv_obj_add_flag(controller->overlay, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(controller->hint, LV_OBJ_FLAG_HIDDEN);
            if (s && s->lab.pin_stats && !overlay_pinned) {
                lv_obj_add_state(controller->stats_pin, LV_STATE_CHECKED);
                lv_event_send(controller->stats_pin, LV_EVENT_VALUE_CHANGED, NULL);
                lv_obj_clear_flag(controller->stats, LV_OBJ_FLAG_HIDDEN);
            }
            break;
        }
        case USER_STREAM_CLOSE: {
            overlay_showing=false;
            if (controller->pad) lv_obj_add_flag(controller->pad,LV_OBJ_FLAG_HIDDEN);
            // The overlay closes the keyboard, but the stream can also end without it
            app_stop_text_input(&controller->global->ui.input);
            controller->progress = progress_dialog_create(controller->global->session &&
                   controller->global->session->lab.auto_test ? "Auto Test - changing connection..." : locstr("Disconnecting..."));
            lv_obj_add_flag(controller->overlay, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(controller->stats, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(controller->hint, LV_OBJ_FLAG_HIDDEN);
            break;
        }
        case USER_STREAM_FINISHED: {
            if (controller->progress) {
                lv_msgbox_close(controller->progress);
                controller->progress = NULL;
            }
            lv_async_call((lv_async_cb_t) lv_fragment_del, controller);
            break;
        }
        case USER_OPEN_OVERLAY: {
            show_overlay(controller);
            return true;
        }
        case USER_SIZE_CHANGED: {
            update_buttons_layout(controller);
            streaming_overlay_resized(controller);
            if (controller->global->session) {
                streaming_display_size(controller->global->session,controller->global->ui.width,controller->global->ui.height);
                if (controller->pad) render_pad(controller);
            }
            return false;
        }
        default: {
            break;
        }
    }
    return false;
}

static void on_view_created(lv_fragment_t *self, lv_obj_t *view) {
    streaming_controller_t *controller = (streaming_controller_t *) self;
    app_input_set_group(&controller->global->ui.input, controller->group);
    if (controller->quick) {
        if (controller->global->session && controller->global->session->lab.auto_test)
            lv_obj_add_flag(controller->quick,LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_event_cb(controller->quick,cycle_engine,LV_EVENT_CLICKED,NULL);
    }
    lv_obj_add_event_cb(controller->quit_btn, exit_streaming, LV_EVENT_CLICKED, self);
    lv_obj_add_event_cb(controller->suspend_btn, suspend_streaming, LV_EVENT_CLICKED, self);
    lv_obj_add_event_cb(controller->kbd_btn, open_keyboard, LV_EVENT_CLICKED, self);
    lv_obj_add_event_cb(controller->vmouse_btn, toggle_vmouse, LV_EVENT_CLICKED, self);
    lv_obj_add_event_cb(controller->base.obj, hide_overlay, LV_EVENT_CLICKED, self);
    lv_obj_add_event_cb(controller->overlay, overlay_key_cb, LV_EVENT_KEY, controller);
    lv_obj_add_event_cb(controller->base.obj, hide_overlay, LV_EVENT_CANCEL, controller);

    lv_obj_t *notice = lv_obj_create(lv_layer_sys());
    lv_obj_set_size(notice, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_align(notice, LV_ALIGN_TOP_RIGHT, -LV_DPX(20), LV_DPX(20));
    lv_obj_set_style_radius(notice, LV_DPX(5), 0);
    lv_obj_set_style_pad_hor(notice, LV_DPX(5), 0);
    lv_obj_set_style_pad_ver(notice, LV_DPX(3), 0);
    lv_obj_set_style_border_opa(notice, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_opa(notice, LV_OPA_40, 0);
    lv_obj_set_style_bg_color(notice, lv_color_black(), 0);
    lv_obj_t *notice_label = lv_label_create(notice);
    lv_obj_set_size(notice_label, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_text_font(notice_label, lv_theme_get_font_small(view), 0);
    lv_obj_add_flag(notice, LV_OBJ_FLAG_HIDDEN);

    controller->notice = notice;
    controller->notice_label = notice_label;

    lv_obj_add_event_cb(controller->stats_pin, pin_toggle, LV_EVENT_VALUE_CHANGED, controller->stats);
    lv_obj_add_event_cb(controller->stats_pin, pin_clicked, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(controller->stats_pin, overlay_key_cb, LV_EVENT_KEY, controller);

#if !defined(TARGET_WEBOS)
    const app_settings_t *settings = &controller->global->settings;
    if (settings->syskey_capture) {
        SDL_SetWindowGrab(controller->global->ui.window, SDL_TRUE);
    }
#endif
}

static void on_delete_obj(lv_fragment_t *self, lv_obj_t *view) {
    LV_UNUSED(view);
    streaming_controller_t *controller = (streaming_controller_t *) self;
    if (controller->notice) {
        lv_obj_del(controller->notice);
        controller->notice = NULL;
        controller->notice_label = NULL;
    }
    if (controller->stats->parent != controller->overlay) {
        lv_obj_del(controller->stats);
    }
    app_input_set_group(&controller->global->ui.input, NULL);
    lv_group_del(controller->group);

#if !defined(TARGET_WEBOS)
    SDL_SetWindowGrab(controller->global->ui.window, SDL_FALSE);
#endif
}

static void on_obj_deleted(lv_fragment_t *self, lv_obj_t *view) {
    LV_UNUSED(view);
    streaming_controller_t *controller = (streaming_controller_t *) self;
    lv_obj_del(controller->detached_root);
}

static void exit_streaming(lv_event_t *event) {
    streaming_controller_t *self = lv_event_get_user_data(event);
    session_interrupt(self->global->session, true, STREAMING_INTERRUPT_USER);
}

static void suspend_streaming(lv_event_t *event) {
    streaming_controller_t *self = lv_event_get_user_data(event);
    session_interrupt(self->global->session, false, STREAMING_INTERRUPT_USER);
}

static void open_keyboard(lv_event_t *event) {
    streaming_controller_t *controller = lv_event_get_user_data(event);
    hide_overlay(event);
    app_t *app = controller->global;
    app_start_text_input(&app->ui.input, 0, app->ui.height / 2 - 40, app->ui.width, 40);
    session_screen_keyboard_opened(app->session);
}

static void toggle_vmouse(lv_event_t *event) {
    streaming_controller_t *controller = lv_event_get_user_data(event);
    hide_overlay(event);
    app_t *app = controller->global;
    session_toggle_vmouse(app->session);
}

void streaming_touch_action(bool keyboard) {
    streaming_controller_t *c = current_controller;
    if (!c || !c->base.obj || !c->global->session || overlay_showing) return;
    if (keyboard) {
        app_t *app=c->global;
        app_start_text_input(&app->ui.input,0,app->ui.height/2-40,app->ui.width,40);
        session_screen_keyboard_opened(app->session);
    } else show_overlay(c);
}

bool show_overlay(streaming_controller_t *controller) {
    if (overlay_showing || !controller->global->session || !session_has_input(controller->global->session)) {
        return false;
    }
    bool was_shown = streaming_stats_shown();
    session_cancel_screen_touch(controller->global->session);
    overlay_showing = true;
    if (controller->pad) lv_obj_add_flag(controller->pad,LV_OBJ_FLAG_HIDDEN);
    if (!was_shown) { stats_reopened(); }
    session_set_video_stats_enabled(controller->global->session, streaming_stats_shown());
    lv_obj_clear_flag(controller->base.obj, LV_OBJ_FLAG_HIDDEN);

    lv_area_t coords = controller->video->coords;
    streaming_enter_overlay(controller->global->session, coords.x1, coords.y1, lv_area_get_width(&coords),
                            lv_area_get_height(&coords));
    streaming_refresh_stats();

    app_stop_text_input(&controller->global->ui.input);
    if (controller->global->session && session_has_input(controller->global->session)) {
        session_screen_keyboard_closed(controller->global->session);
    }

    update_buttons_layout(controller);
    return true;
}

static void hide_overlay(lv_event_t *event) {
    streaming_controller_t *controller = (streaming_controller_t *) lv_event_get_user_data(event);
    app_input_set_button_points(&controller->global->ui.input, NULL);
    lv_obj_add_flag(controller->base.obj, LV_OBJ_FLAG_HIDDEN);
    if (!overlay_showing) {
        return;
    }
    overlay_showing = false;
    if (controller->pad) lv_obj_clear_flag(controller->pad,LV_OBJ_FLAG_HIDDEN);
    session_set_video_stats_enabled(controller->global->session, streaming_stats_shown());
    app_set_mouse_grab(&global->input, true);
    session_set_mouse_grab(controller->global->session, true);
    streaming_enter_fullscreen(controller->global->session);
}

static void overlay_key_cb(lv_event_t *e) {
    streaming_controller_t *controller = lv_event_get_user_data(e);
    lv_group_t *group = controller->group;
    bool on_pin = lv_group_get_focused(group) == controller->stats_pin;
    switch (lv_event_get_key(e)) {
        case LV_KEY_LEFT:
            lv_group_focus_prev(group);
            break;
        case LV_KEY_RIGHT:
            lv_group_focus_next(group);
            break;
        case LV_KEY_UP:
            if (!on_pin) {
                lv_group_focus_obj(controller->stats_pin);
            }
            break;
        case LV_KEY_DOWN:
            if (on_pin) {
                lv_group_focus_obj(controller->quit_btn);
            }
            break;
        default:
            break;
    }
}

static void update_buttons_layout(streaming_controller_t *controller) {
    lv_area_t coords;
    lv_obj_get_coords(controller->quit_btn, &coords);
    lv_area_center(&coords, &controller->button_points[1]);
    lv_obj_get_coords(controller->suspend_btn, &coords);
    lv_area_center(&coords, &controller->button_points[3]);
    lv_obj_get_coords(controller->kbd_btn, &coords);
    lv_area_center(&coords, &controller->button_points[4]);
    app_input_set_button_points(&controller->global->ui.input, controller->button_points);
}

static void pin_toggle(lv_event_t *e) {
    lv_obj_t *toggle_view = lv_event_get_user_data(e);
    lv_fragment_t *fragment = lv_obj_get_user_data(toggle_view);
    bool checked = lv_obj_has_state(lv_event_get_current_target(e), LV_STATE_CHECKED);
    bool pinned = toggle_view->parent != fragment->obj;
    bool was_shown = streaming_stats_shown();
    overlay_pinned = checked;
    bool reopened = !was_shown && streaming_stats_shown();
    if (reopened) { stats_reopened(); }
    streaming_controller_t *controller = (streaming_controller_t *) fragment;
    session_set_video_stats_enabled(controller->global->session, streaming_stats_shown());
    if (reopened) { streaming_refresh_stats(); }
    if (checked == pinned) {
        return;
    }
    if (checked) {
        lv_obj_set_parent(toggle_view, lv_layer_top());
        lv_obj_add_state(toggle_view, LV_STATE_USER_1);
    } else {
        lv_obj_set_parent(toggle_view, fragment->obj);
        lv_obj_clear_state(toggle_view, LV_STATE_USER_1);
    }
}

// Not LV_OBJ_FLAG_CHECKABLE: that also flips it on the arrow keys used to move focus away.
static void pin_clicked(lv_event_t *e) {
    lv_obj_t *pin = lv_event_get_current_target(e);
    if (lv_obj_has_state(pin, LV_STATE_CHECKED)) {
        lv_obj_clear_state(pin, LV_STATE_CHECKED);
    } else {
        lv_obj_add_state(pin, LV_STATE_CHECKED);
    }
    lv_event_send(pin, LV_EVENT_VALUE_CHANGED, NULL);
}
