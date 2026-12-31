#include "settings.controller.h"
#include "lvgl/lv_disp_drv_app.h"

#include "ui/root.h"

#include "lvgl/font/material_icons_regular_symbols.h"
#include "lvgl/ext/lv_child_group.h"
#include "lvgl/util/lv_app_utils.h"

#include "util/user_event.h"
#include "util/font.h"
#include "util/i18n.h"
#include "lvgl/theme/lv_theme_moonlight.h"

typedef struct {
    const char *icon;
    const char *name;
    const lv_fragment_class_t *cls;
} settings_entry_t;

static const settings_entry_t entries[] = {
        {MAT_SYMBOL_TUNE,            translatable("Basic Settings"), &settings_pane_basic_cls},
        {MAT_SYMBOL_DESKTOP_WINDOWS, translatable("Host Settings"),  &settings_pane_host_cls},
        {MAT_SYMBOL_SPORTS_ESPORTS,  translatable("Input Settings"), &settings_pane_input_cls},
        {MAT_SYMBOL_VOLUME_UP,       translatable("Audio Settings"), &settings_pane_audio_cls},
        {MAT_SYMBOL_VIDEO_SETTINGS,  translatable("Video Settings"), &settings_pane_video_cls},
        {MAT_SYMBOL_TUNE,            translatable("Moonlight Lab"),  &settings_pane_lab_cls},
        {MAT_SYMBOL_TUNE,            translatable("UI Performance"), &settings_pane_performance_cls},
        {MAT_SYMBOL_TUNE,            translatable("Stream Engines"), &settings_pane_engines_cls},
        {MAT_SYMBOL_TUNE,            translatable("Auto Test"), &settings_pane_auto_test_cls},
        {MAT_SYMBOL_TUNE,            translatable("Rate & Recovery"), &settings_pane_recover_cls},
        {MAT_SYMBOL_TUNE,            translatable("Live Metrics"), &settings_pane_monitor_cls},
        {MAT_SYMBOL_TUNE,            translatable("Touch Screen"), &settings_pane_touch_cls},
        {MAT_SYMBOL_TUNE,            translatable("Menus & Profiles"), &settings_pane_layout_cls},
        {MAT_SYMBOL_INFO,            translatable("About"),          &settings_pane_about_cls},
};
static const int entries_len = sizeof(entries) / sizeof(settings_entry_t);

static void on_view_created(lv_fragment_t *self, lv_obj_t *view);

static void on_destroy_view(lv_fragment_t *self, lv_obj_t *view);

static void on_entry_focus(lv_event_t *event);
static void preview_due(lv_timer_t *timer);
static void before_delete(lv_fragment_t *self, lv_obj_t *view);

static void focus_without_scroll_animation(lv_event_t *e) {
    lv_obj_t *obj = lv_event_get_current_target(e);
    if (lv_event_get_target(e) != obj || !menu_current()->no_scroll_anim) return;
    for (lv_obj_t *p = obj; p; p = lv_obj_get_parent(p)) {
        if (p->being_deleted) return;
    }
    // Avoid a forced layout for rows already inside the scroll viewport.
    lv_obj_t *viewport = lv_obj_get_parent(obj);
    while (viewport && !lv_obj_has_flag(viewport, LV_OBJ_FLAG_SCROLLABLE))
        viewport = lv_obj_get_parent(viewport);
    if (viewport && lv_obj_get_height(obj) > 0) {
        lv_area_t inner, row;
        lv_obj_get_content_coords(viewport, &inner);
        lv_obj_get_coords(obj, &row);
        if (row.y1 >= inner.y1 && row.y2 <= inner.y2 &&
            row.x1 >= inner.x1 && row.x2 <= inner.x2) return;
    }
    lv_obj_scroll_to_view_recursive(obj, LV_ANIM_OFF);
}

static void quick_focus(lv_obj_t *obj) {
    if (!menu_current()->no_scroll_anim) {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_SCROLL_ON_FOCUS);
        lv_obj_add_event_cb(obj,focus_without_scroll_animation,LV_EVENT_FOCUSED,NULL);
        return;
    }
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLL_ON_FOCUS);
    lv_obj_add_event_cb(obj, focus_without_scroll_animation, LV_EVENT_FOCUSED, NULL);
}

static void on_entry_click(lv_event_t *event);

static void on_nav_key(lv_event_t *event);

static void on_detail_key(lv_event_t *e);

static void on_back_request(lv_event_t *e);

static void on_tab_key(lv_event_t *event);

static void on_tab_content_key(lv_event_t *e);

static void on_dropdown_clicked(lv_event_t *event);

static void settings_controller_ctor(lv_fragment_t *self, void *args);

static bool on_event(lv_fragment_t *self, int code, void *userdata);

static void detail_defocus(settings_controller_t *controller, lv_event_t *e);

static bool detail_item_needs_lrkey(lv_obj_t *obj);

static void show_pane(settings_controller_t *controller, const lv_fragment_class_t *cls);

static void settings_close(lv_event_t *e);

static void restart_confirm_cb(lv_event_t *e);

static void pane_child_added(lv_event_t *e);

#define UI_IS_MINI(width) ((width) < LV_DPX(240))

const lv_fragment_class_t settings_controller_cls = {
        .constructor_cb = settings_controller_ctor,
        .create_obj_cb = settings_win_create,
        .obj_created_cb = on_view_created,
        .obj_will_delete_cb = before_delete,
        .obj_deleted_cb = on_destroy_view,
        .event_cb = on_event,
        .instance_size = sizeof(settings_controller_t),
};

static void settings_controller_ctor(lv_fragment_t *self, void *args) {
    settings_controller_t *fragment = (settings_controller_t *) self;
    fragment->app = args;
    fragment->mini = fragment->pending_mini = UI_IS_MINI(fragment->app->ui.width);
    os_info_get(&fragment->os_info);
#if TARGET_WEBOS
    if (!SDL_webOSGetPanelResolution(&fragment->panel_width, &fragment->panel_height)) {
        fragment->panel_width = 1920;
        fragment->panel_height = 1080;
    }
    if (!SDL_webOSGetRefreshRate(&fragment->panel_fps)) {
        fragment->panel_fps = 60;
    }
#endif
}

static void render_overlay(lv_timer_t *t) {
    settings_controller_t *c=t->user_data;
    if (c->benchmark || !c->header_title) return;
    char text[144]="Settings";
    if (menu_current()->ui_overlay) {
        unsigned peak,mean=ui_timing_average(&menu_timing,&peak);
        if (menu_timing.count)
            SDL_snprintf(text,sizeof(text),"Settings   |   UI avg %u   P95 %u   max %u ms",mean,
                         ui_timing_p95(&menu_timing),peak);
        else SDL_strlcpy(text,"Settings   |   Press an arrow to measure response time",sizeof(text));
    }
    if (SDL_strcmp(lv_label_get_text(c->header_title),text)) lv_label_set_text(c->header_title,text);
}

static void on_view_created(lv_fragment_t *self, lv_obj_t *view) {
    settings_controller_t *controller = (settings_controller_t *) self;
    controller->overlay_timer=lv_timer_create(render_overlay,500,controller);
    lv_obj_add_event_cb(controller->close_btn, settings_close, LV_EVENT_CLICKED, controller);
    if (controller->mini) {
        controller->nav_group = lv_group_create();
        controller->tab_groups = lv_mem_alloc(sizeof(lv_group_t *) * entries_len);
        app_input_set_group(&controller->app->ui.input, controller->nav_group);

        lv_obj_t *btns = lv_tabview_get_tab_btns(controller->tabview);
        lv_obj_set_style_text_font(btns, lv_theme_moonlight_get_iconfont_large(btns), 0);
        lv_group_remove_obj(btns);

        lv_group_add_obj(controller->nav_group, controller->nav);
        lv_obj_add_event_cb(controller->nav, on_tab_key, LV_EVENT_KEY, controller);

        for (int i = 0; i < entries_len; ++i) {
            settings_entry_t entry = entries[i];
            lv_group_t *tab_group = lv_group_create();
            controller->tab_groups[i] = tab_group;
            lv_obj_t *page = lv_tabview_add_tab(controller->tabview, entry.icon);
            lv_obj_add_event_cb(page, cb_child_group_add, LV_EVENT_CHILD_CREATED, tab_group);
            lv_obj_add_event_cb(page, pane_child_added, LV_EVENT_CHILD_CREATED, controller);
            lv_fragment_t *pane = lv_fragment_create(entry.cls, controller);
            lv_fragment_create_obj(pane, page);
            lv_obj_set_user_data(page, pane);

            lv_obj_t *tab_focused = lv_group_get_focused(tab_group);
            if (tab_focused) {
                lv_obj_clear_state(tab_focused, LV_STATE_FOCUS_KEY);
            }
        }
    } else {
        controller->nav_group = lv_group_create();
        controller->detail_group = lv_group_create();
        controller->navigation = (menu_navigation_t){0};
        controller->preview = lv_timer_create(preview_due, MENU_SETTLE_MS, controller);
        if (controller->preview) lv_timer_pause(controller->preview);
        lv_group_set_wrap(controller->detail_group, false);

        lv_obj_add_event_cb(controller->nav, cb_child_group_add, LV_EVENT_CHILD_CREATED, controller->nav_group);
        lv_obj_add_event_cb(controller->detail, cb_child_group_add, LV_EVENT_CHILD_CREATED, controller->detail_group);
        lv_obj_add_event_cb(controller->detail, pane_child_added, LV_EVENT_CHILD_CREATED, controller);
        lv_obj_add_event_cb(controller->detail, on_back_request, LV_EVENT_CANCEL, controller);

        lv_obj_add_event_cb(controller->nav, on_entry_focus, LV_EVENT_FOCUSED, controller);
        lv_obj_add_event_cb(controller->nav, on_entry_click, LV_EVENT_CLICKED, controller);
        lv_obj_add_event_cb(controller->nav, on_nav_key, LV_EVENT_KEY, controller);
        lv_obj_add_event_cb(controller->nav, on_back_request, LV_EVENT_CANCEL, controller);

        app_input_set_group(&controller->app->ui.input, controller->nav_group);

        for (int i = 0; i < entries_len; ++i) {
            settings_entry_t entry = entries[i];
            lv_obj_t *item_view = lv_list_add_btn(controller->nav, entry.icon, locstr(entry.name));
            lv_btn_set_icon_font(item_view, lv_theme_moonlight_get_iconfont_normal(item_view));

            lv_obj_set_style_bg_opa(item_view, LV_OPA_COVER, LV_STATE_FOCUS_KEY);
            quick_focus(item_view);
            if (menu_current()->fast_ui) {
                lv_obj_t *text = lv_obj_get_child(item_view, -1);
                if (text && lv_obj_check_type(text, &lv_label_class))
                    lv_label_set_long_mode(text, LV_LABEL_LONG_WRAP);
            }
            lv_obj_set_style_bg_color(item_view, lv_color_hex(0x15505a), LV_STATE_CHECKED);
            lv_obj_set_style_bg_color(item_view, lv_color_hex(0x166879), LV_STATE_FOCUS_KEY);
            lv_obj_set_style_text_color(item_view, lv_color_white(), LV_STATE_CHECKED);
            lv_obj_add_flag(item_view, LV_OBJ_FLAG_EVENT_BUBBLE);
            item_view->user_data = (void *) entry.cls;
        }
        controller->selected_entry = lv_obj_get_child(controller->nav, 0);
        if (controller->selected_entry) lv_obj_add_state(controller->selected_entry, LV_STATE_CHECKED);
        show_pane(controller, entries[0].cls);
    }
}

static void before_delete(lv_fragment_t *self, lv_obj_t *view) {
    LV_UNUSED(view);
    settings_controller_t *c = (settings_controller_t *) self;
    if (c->overlay_timer) lv_timer_del(c->overlay_timer);
    c->overlay_timer=NULL;
    c->header_title=NULL;
    menu_benchmark_destroy(c);
    if (c->preview) lv_timer_del(c->preview);
    c->preview = NULL;
    c->pending_pane = NULL;
    c->active_dropdown = NULL;
    c->selected_entry = NULL;
    if (!c->mini) menu_pages_clear(&c->pages,c->detail_group);
    else {
        lv_obj_t *content=lv_tabview_get_content(c->tabview);
        for (int i=0;i<entries_len;i++) {
            lv_obj_t *page=lv_obj_get_child(content,i);
            if (!page || !page->user_data) continue;
            lv_group_remove_all_objs(c->tab_groups[i]);
            lv_fragment_del(page->user_data);
            page->user_data=NULL;
        }
    }
    if (c->nav_group) lv_group_remove_all_objs(c->nav_group);
}

static void on_destroy_view(lv_fragment_t *self, lv_obj_t *view) {
    settings_controller_t *controller = (settings_controller_t *) self;

    app_input_set_group(&controller->app->ui.input, NULL);
    if (controller->mini) {
        for (int i = 0; i < entries_len; i++) {
            lv_group_del(controller->tab_groups[i]);
        }
        lv_mem_free(controller->tab_groups);
        lv_group_del(controller->nav_group);
    } else {
        lv_group_del(controller->nav_group);
        lv_group_del(controller->detail_group);
    }
}

static bool on_event(lv_fragment_t *self, int code, void *userdata) {
    LV_UNUSED(userdata);
    settings_controller_t *controller = (settings_controller_t *) self;
    app_ui_t *ui = &controller->app->ui;
    switch (code) {
        case USER_SIZE_CHANGED: {
            lv_obj_set_size(self->obj, ui->width, ui->height);
            bool mini = UI_IS_MINI(ui->width);
            if (mini != controller->mini) {
                controller->pending_mini = mini;
                lv_fragment_recreate_obj(self);
            }
            break;
        }
    }
    return false;
}

static void select_entry(settings_controller_t *c, lv_obj_t *target) {
    if (c->selected_entry == target) return;
    if (c->selected_entry) lv_obj_clear_state(c->selected_entry, LV_STATE_CHECKED);
    lv_obj_add_state(target, LV_STATE_CHECKED);
    c->selected_entry = target;
}

static void preview_due(lv_timer_t *timer) {
    settings_controller_t *c = timer->user_data;
    lv_timer_pause(timer);
    const lv_fragment_class_t *cls = c->pending_pane;
    c->pending_pane = NULL;
    if (!cls || !c->base.obj || !c->base.managed || c->base.managed->destroying_obj) return;
    lv_obj_t *target = lv_group_get_focused(c->nav_group);
    if (!target || target->user_data != cls) return;
    // A finger interacting with the visible page wins over a pending preview.
    if (c->app->ui.input.pointer_state == LV_INDEV_STATE_PRESSED || c->active_dropdown ||
        app_input_get_group(&c->app->ui.input) != c->nav_group) return;
    select_entry(c, target);
    show_pane(c, cls);
}

static void on_entry_focus(lv_event_t *event) {
    settings_controller_t *c = lv_event_get_user_data(event);
    if (!c->base.managed || c->base.managed->destroying_obj) return;
    lv_obj_t *target = lv_event_get_target(event);
    if (lv_obj_get_parent(target) != c->nav || !target->user_data) return;
    const lv_fragment_class_t *cls = target->user_data;
    lv_indev_t *indev = lv_indev_get_act();
    bool key = menu_current()->fast_ui && (c->trial_key ||
               (indev && lv_indev_get_type(indev) == LV_INDEV_TYPE_KEYPAD));
    if (key && c->app->ui.disp && c->app->ui.disp->refr_timer)
        lv_timer_ready(c->app->ui.disp->refr_timer);
    if (menu_defer(&c->navigation, lv_tick_get(), key) && c->preview) {
        // The checked row identifies the visible details. OK and Right
        // commit the focused row immediately, even during a long key hold.
        c->pending_pane = cls;
        lv_timer_reset(c->preview);
        lv_timer_resume(c->preview);
        return;
    }
    select_entry(c, target);
    show_pane(c, cls);
}

static void show_pane(settings_controller_t *controller, const lv_fragment_class_t *cls) {
    if (controller->preview) lv_timer_pause(controller->preview);
    controller->pending_pane = NULL;
    menu_pages_t *pages=&controller->pages;
    if (pages->active && pages->active->cls==cls) return;
    controller->active_dropdown=NULL;
    controller->dropdown_esc=false;
    bool clean=!controller->invalidate_pages;
    if (!clean) menu_pages_trim(pages,0);
    controller->invalidate_pages=false;
    const lv_fragment_class_t *old=pages->active ? pages->active->cls : NULL;
    // Dynamic panes and the preferences editor are always reconstructed.
    bool keep=clean && old!=&settings_pane_performance_cls && old!=&settings_pane_host_cls &&
              old!=&settings_pane_engines_cls && old!=&settings_pane_auto_test_cls;
    uint64_t start=SDL_GetPerformanceCounter();
    bool hit=menu_pages_show(pages,controller->detail,controller->detail_group,cls,controller,
                             menu_current()->page_cache,keep);
    if (hit) ++menu_timing.hits;
    else ++menu_timing.builds;
    menu_timing.build_us=(uint32_t)((SDL_GetPerformanceCounter()-start)*1000000ULL/SDL_GetPerformanceFrequency());
}

static void on_entry_click(lv_event_t *event) {
    settings_controller_t *controller = event->user_data;
    lv_obj_t *target = lv_event_get_target(event);
    if (lv_obj_get_parent(target) != controller->nav || !target->user_data) return;
    select_entry(controller, target);
    controller->navigation.started = false;
    show_pane(controller, target->user_data);
    lv_fragment_t *pane = controller->pages.active;
    if (!pane || !pane->obj) { return; }
    lv_obj_t *first_focusable = NULL;
    for (int i = 0, j = (int) lv_obj_get_child_cnt(pane->obj); i < j; i++) {
        lv_obj_t *child = lv_obj_get_child(pane->obj, i);
        if (lv_obj_get_group(child)) {
            first_focusable = child;
            break;
        }
    }
    if (!first_focusable) { return; }
    app_input_set_group(&controller->app->ui.input, controller->detail_group);
    lv_indev_t *indev = lv_indev_get_act();
    if (!indev || lv_indev_get_type(indev) != LV_INDEV_TYPE_KEYPAD) { return; }
    lv_group_focus_obj(first_focusable);
}

static void on_nav_key(lv_event_t *event) {
    settings_controller_t *controller = event->user_data;
    switch (lv_event_get_key(event)) {
        case LV_KEY_DOWN: {
            lv_obj_t *target = lv_event_get_target(event);
            if (lv_obj_get_parent(target) != controller->nav) { return; }
            lv_group_t *group = controller->nav_group;
            lv_group_focus_next(group);
            break;
        }
        case LV_KEY_UP: {
            lv_obj_t *target = lv_event_get_target(event);
            if (lv_obj_get_parent(target) != controller->nav) { return; }
            lv_group_t *group = controller->nav_group;
            lv_group_focus_prev(group);
            break;
        }
        case LV_KEY_RIGHT: {
            lv_obj_t *target = lv_event_get_target(event);
            if (lv_obj_get_parent(target) != controller->nav) { return; }
            on_entry_click(event);
            break;
        }
    }
}

static void on_detail_key(lv_event_t *e) {
    settings_controller_t *controller = e->user_data;
    if (controller->mini) {
        on_tab_content_key(e);
        return;
    }
    lv_fragment_t *pane = controller->pages.active;
    if (settings_lab_move(pane, lv_event_get_target(e), lv_event_get_key(e))) return;
    switch (lv_event_get_key(e)) {
        case LV_KEY_UP: {
            if (controller->active_dropdown) { return; }
            lv_group_t *group = controller->detail_group;
            lv_group_focus_prev(group);
            break;
        }
        case LV_KEY_DOWN: {
            if (controller->active_dropdown) { return; }
            lv_group_t *group = controller->detail_group;
            lv_group_focus_next(group);
            break;
        }
        case LV_KEY_LEFT: {
            lv_obj_t *target = lv_event_get_target(e);
            if (detail_item_needs_lrkey(target)) { return; }
            if (controller->active_dropdown) { return; }
            detail_defocus(controller, e);
            break;
        }
        case LV_KEY_RIGHT: {
            lv_obj_t *target = lv_event_get_target(e);
            if (detail_item_needs_lrkey(target)) { return; }
            if (controller->active_dropdown) { return; }
            if (lv_obj_has_class(target, &lv_dropdown_class)) {
                lv_dropdown_close(target);
                controller->active_dropdown = NULL;
            }
            break;
        }
    }
}

static void on_back_request(lv_event_t *e) {
    if (lv_event_get_param(e) == NULL) { return; }
    settings_controller_t *controller = e->user_data;
    if (controller->dropdown_esc || controller->active_dropdown) {
        controller->dropdown_esc=false;
        controller->active_dropdown = NULL;
        return;
    }
    if (lv_obj_has_state(controller->detail, LV_STATE_FOCUS_KEY)) {
        detail_defocus(controller, e);
    } else {
        settings_close(e);
    }
}

static void on_tab_key(lv_event_t *event) {
    settings_controller_t *controller = event->user_data;
    switch (lv_event_get_key(event)) {
        case LV_KEY_LEFT: {
            uint16_t act = lv_tabview_get_tab_act(controller->tabview);
            if (act <= 0) { return; }
            lv_tabview_set_act(controller->tabview, act - 1, true);
            break;
        }
        case LV_KEY_RIGHT: {
            uint16_t act = lv_tabview_get_tab_act(controller->tabview);
            if (act + 1 >= entries_len) { return; }
            lv_tabview_set_act(controller->tabview, act + 1, true);
            break;
        }
        case LV_KEY_UP:
        case LV_KEY_DOWN:
        case LV_KEY_ENTER: {
            uint16_t act = lv_tabview_get_tab_act(controller->tabview);
            lv_group_t *content_group = controller->tab_groups[act];
            if (lv_group_get_obj_count(content_group) == 0) {
                break;
            }
            app_input_set_group(&controller->app->ui.input, content_group);
            lv_obj_t *focused = lv_group_get_focused(content_group);
            if (focused) {
                lv_obj_add_state(focused, LV_STATE_FOCUS_KEY);
            }
            break;
        }
    }
}

static void on_tab_content_key(lv_event_t *e) {
    settings_controller_t *controller = e->user_data;
    switch (lv_event_get_key(e)) {
        case LV_KEY_DOWN: {
            if (controller->active_dropdown) { return; }
            lv_obj_t *target = lv_event_get_target(e);
            if (lv_obj_get_parent(target) == controller->tabview) { return; }
            uint16_t act = lv_tabview_get_tab_act(controller->tabview);
            lv_group_t *group = controller->tab_groups[act];
            lv_group_focus_next(group);
            break;
        }
        case LV_KEY_UP: {
            if (controller->active_dropdown) { return; }
            lv_obj_t *target = lv_event_get_target(e);
            if (lv_obj_get_parent(target) == controller->tabview) { return; }
            uint16_t act = lv_tabview_get_tab_act(controller->tabview);
            lv_group_t *group = controller->tab_groups[act];
            lv_group_focus_prev(group);
            break;
        }
        case LV_KEY_LEFT: {
            lv_obj_t *target = lv_event_get_target(e);
            if (detail_item_needs_lrkey(target)) { return; }
            break;
        }
        case LV_KEY_RIGHT: {
            lv_obj_t *target = lv_event_get_target(e);
            if (detail_item_needs_lrkey(target)) { return; }
            if (controller->active_dropdown) { return; }
            if (lv_obj_has_class(target, &lv_dropdown_class)) {
                lv_dropdown_close(target);
                controller->active_dropdown = NULL;
            }
            break;
        }
    }
}

static bool detail_item_needs_lrkey(lv_obj_t *obj) {
    if (lv_obj_has_class(obj, &lv_slider_class)) {
        return true;
    } else {
        return false;
    }
}

static void detail_defocus(settings_controller_t *controller, lv_event_t *e) {
    lv_obj_t *detail_focused = lv_group_get_focused(controller->detail_group);
    if (detail_focused) {
        lv_event_send(detail_focused, LV_EVENT_DEFOCUSED, lv_indev_get_act());
    }
    app_input_set_group(&controller->app->ui.input, controller->nav_group);
    lv_obj_t *nav_focused = lv_group_get_focused(controller->nav_group);
    if (nav_focused) {
        lv_obj_add_state(nav_focused, LV_STATE_FOCUS_KEY);
    }
}

static void on_dropdown_clicked(lv_event_t *event) {
    settings_controller_t *c=lv_event_get_user_data(event);
    lv_obj_t *target=lv_event_get_current_target(event);
    lv_event_code_t code=lv_event_get_code(event);
    if (code==LV_EVENT_DELETE || code==LV_EVENT_DEFOCUSED ||
        code==LV_EVENT_CANCEL || !lv_dropdown_is_open(target)) {
        if (c->active_dropdown==target) c->active_dropdown=NULL;
    } else if (code!=LV_EVENT_READY || menu_current()->instant_dropdown) {
        c->active_dropdown=target;
    }
}

static void dropdown_pre_key(lv_event_t *e) {
    settings_controller_t *c=lv_event_get_user_data(e);
    lv_obj_t *obj=lv_event_get_current_target(e);
    uint32_t key=lv_event_get_key(e);
    if (lv_dropdown_is_open(obj)) {
        c->active_dropdown=obj;
        c->dropdown_esc=key==LV_KEY_ESC;
        return;
    }
    c->active_dropdown=NULL;
    if (!menu_current()->instant_dropdown) return;
    if (key!=LV_KEY_DOWN && key!=LV_KEY_UP && key!=LV_KEY_LEFT && key!=LV_KEY_RIGHT) return;
    // Handle navigation before LVGL measures and positions a closed list.
    lv_event_stop_processing(e);
    if (key!=LV_KEY_RIGHT) on_detail_key(e);
}

static void changed(lv_event_t *e) {
    settings_controller_t *c=lv_event_get_user_data(e);
    c->invalidate_pages=true;
}

static void close_save_error(lv_event_t *e) {
    lv_obj_t *box=lv_event_get_current_target(e);
    settings_controller_t *c=lv_event_get_user_data(e);
    bool leave=lv_msgbox_get_active_btn(box)==1;
    lv_msgbox_close_async(box);
    if (leave) lv_fragment_del(&c->base);
}

static void settings_close(lv_event_t *e) {
    settings_controller_t *fragment = lv_event_get_user_data(e);
    if (!settings_save(app_configuration)) {
        static const char *buttons[]={"Stay","Leave settings",""};
        lv_obj_t *box=lv_msgbox_create_i18n(NULL,"Settings could not be saved",
            "Changes are in memory only. Stay to check free space and try again, or leave without saving now.",buttons,false);
        lv_obj_add_event_cb(box,close_save_error,LV_EVENT_VALUE_CHANGED,fragment);
        lv_btnmatrix_set_selected_btn(lv_msgbox_get_btns(box),0);
        lv_obj_center(box);
        return;
    }
    if (fragment->needs_restart) {
        static const char *btn_txts[] = {translatable("Later"), translatable("Quit"), ""};
        lv_obj_t *msgbox = lv_msgbox_create_i18n(NULL, NULL, locstr("Some settings require a restart to take effect."),
                                                 btn_txts, false);
        lv_obj_center(msgbox);
        lv_obj_add_event_cb(msgbox, restart_confirm_cb, LV_EVENT_VALUE_CHANGED, fragment);
        return;
    }
    lv_fragment_del((lv_fragment_t *) fragment);
}

static void restart_confirm_cb(lv_event_t *e) {
    settings_controller_t *fragment = lv_event_get_user_data(e);
    lv_obj_t *msgbox = lv_event_get_current_target(e);
    uint16_t selected = lv_msgbox_get_active_btn(msgbox);
    if (selected == 1) {
        app_request_exit();
    } else {
        lv_msgbox_close_async(msgbox);
        lv_fragment_del((lv_fragment_t *) fragment);
    }
}

static void pane_child_added(lv_event_t *e) {
    settings_controller_t *controller = lv_event_get_user_data(e);
    lv_obj_t *child = lv_event_get_param(e);
    if (!child || !lv_obj_is_group_def(child)) { return; }
    lv_obj_add_flag(child, LV_OBJ_FLAG_EVENT_BUBBLE);
    if (!controller->mini && !lv_obj_has_class(child, &lv_btn_class)) quick_focus(child);
    lv_obj_add_event_cb(child, on_detail_key, LV_EVENT_KEY, controller);
    lv_obj_add_event_cb(child, changed, LV_EVENT_VALUE_CHANGED, controller);
    if (lv_obj_has_class(child,&lv_btn_class) || lv_obj_has_class(child,&lv_checkbox_class))
        lv_obj_add_event_cb(child,changed,LV_EVENT_CLICKED,controller);
    if (lv_obj_has_class(child, &lv_dropdown_class)) {
        lv_obj_add_event_cb(child, dropdown_pre_key, LV_EVENT_KEY | LV_EVENT_PREPROCESS, controller);
        const lv_event_code_t codes[]={LV_EVENT_CLICKED,LV_EVENT_CANCEL,LV_EVENT_READY,
            LV_EVENT_DEFOCUSED,LV_EVENT_DELETE,LV_EVENT_VALUE_CHANGED};
        for (size_t i=0;i<sizeof(codes)/sizeof(*codes);i++)
            lv_obj_add_event_cb(child,on_dropdown_clicked,codes[i],controller);
    }
}