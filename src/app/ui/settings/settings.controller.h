#pragma once

#include <stdbool.h>
#include <stdint.h>

#include <lvgl.h>
#include "lvgl/menu_schedule.h"
#include "menu_pages.h"
#include "lvgl/menu_runtime.h"

#include "app.h"

#include "ui/config.h"
#include "util/navkey.h"
#include "os_info.h"

#include "app_settings.h"

typedef struct app_t app_t;

typedef struct {
    lv_fragment_t base;
    app_t *app;

    bool mini, pending_mini;

    lv_obj_t *nav;
    lv_group_t *nav_group;

    lv_obj_t *detail;
    lv_group_t *detail_group, *section_group;
    lv_obj_t *sections;
    int section;

    lv_obj_t *tabview;
    lv_group_t **tab_groups;

    lv_obj_t *close_btn, *header_title;
    lv_timer_t *overlay_timer;
    struct menu_benchmark *benchmark;
    bool trial_key;

    menu_pages_t pages;
    bool invalidate_pages, dropdown_esc;
    lv_obj_t *active_dropdown;
    lv_obj_t *selected_entry;
    menu_navigation_t navigation;
    lv_timer_t *preview;
    const lv_fragment_class_t *pending_pane;

    os_info_t os_info;
    bool needs_restart;
#if TARGET_WEBOS
    int panel_width;
    int panel_height;
    int panel_fps;
#endif
} settings_controller_t;

lv_obj_t *settings_win_create(lv_fragment_t *self, lv_obj_t *parent);

extern const lv_fragment_class_t settings_controller_cls;
extern const lv_fragment_class_t settings_pane_auto_test_cls;
extern const lv_fragment_class_t settings_pane_engines_cls;
extern const lv_fragment_class_t settings_pane_recover_cls;
extern const lv_fragment_class_t settings_pane_tuning_cls;
extern const lv_fragment_class_t settings_pane_monitor_cls;
extern const lv_fragment_class_t settings_pane_touch_cls;
extern const lv_fragment_class_t settings_pane_layout_cls;
extern const lv_fragment_class_t settings_pane_lab_cls;
extern const lv_fragment_class_t settings_pane_performance_cls;
bool settings_lab_move(lv_fragment_t *pane, lv_obj_t *target, uint32_t key);
extern const lv_fragment_class_t settings_pane_basic_cls;
extern const lv_fragment_class_t settings_pane_host_cls;
extern const lv_fragment_class_t settings_pane_input_cls;
extern const lv_fragment_class_t settings_pane_audio_cls;
extern const lv_fragment_class_t settings_pane_video_cls;
extern const lv_fragment_class_t settings_pane_about_cls;
void settings_show_section(settings_controller_t *c, int at);
void menu_benchmark_start(settings_controller_t *c, int test);
void menu_benchmark_destroy(settings_controller_t *c);
