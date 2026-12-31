#pragma once
#include <lvgl.h>
#include "stream_preset.h"

// Only a tap or OK commits a choice. Arrows move focus without editing.
static void stream_picker_commit(lv_event_t *event) {
    int *choice = lv_event_get_user_data(event);
    unsigned id = lv_btnmatrix_get_selected_btn(lv_event_get_target(event));
    if (id < ML_PRESET_COUNT) *choice = (int) id;
}

static lv_obj_t *stream_picker(lv_obj_t *parent, int *choice) {
    static const char *names[] = {"720p60", "Balanced", "High quality", "Custom", ""};
    static const uint8_t widths[] = {3, 4, 5, 3};
    int active = ml_picture(*choice, false) ? *choice : ML_CUSTOM;
    const lv_font_t *font = lv_theme_get_font_small(parent);
    lv_obj_t *picker = lv_btnmatrix_create(parent);
    lv_obj_set_size(picker, LV_PCT(100), lv_font_get_line_height(font) + LV_DPX(42));
    lv_obj_set_style_pad_all(picker, LV_DPX(5), 0);
    lv_obj_set_style_pad_column(picker, LV_DPX(6), 0);
    lv_obj_set_style_text_font(picker, font, LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(picker, LV_OPA_COVER, LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(picker, lv_color_hex(0x00665d), LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_text_color(picker, lv_color_white(), LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_outline_width(picker, LV_DPX(2), LV_PART_ITEMS | LV_STATE_FOCUS_KEY);
    lv_obj_set_style_outline_color(picker, lv_theme_get_color_primary(parent), LV_PART_ITEMS | LV_STATE_FOCUS_KEY);
    lv_obj_set_style_outline_opa(picker, LV_OPA_COVER, LV_PART_ITEMS | LV_STATE_FOCUS_KEY);
    lv_btnmatrix_set_map(picker, names);
    for (int i = 0; i < ML_PRESET_COUNT; ++i) lv_btnmatrix_set_btn_width(picker, i, widths[i]);
    lv_btnmatrix_set_btn_ctrl_all(picker, LV_BTNMATRIX_CTRL_CHECKABLE | LV_BTNMATRIX_CTRL_NO_REPEAT |
                                         LV_BTNMATRIX_CTRL_CLICK_TRIG);
    lv_btnmatrix_set_one_checked(picker, true);
    lv_btnmatrix_set_btn_ctrl(picker, active, LV_BTNMATRIX_CTRL_CHECKED);
    lv_btnmatrix_set_selected_btn(picker, active);
    lv_obj_add_event_cb(picker, stream_picker_commit, LV_EVENT_VALUE_CHANGED, choice);
    return picker;
}
