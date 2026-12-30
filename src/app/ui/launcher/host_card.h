#pragma once
#include <lvgl.h>

// The launcher detail view spans the collapsed sidebar's remaining width.
// It can slide right by the entire sidebar expansion during navigation.
static inline void host_card_resize(lv_obj_t *view, lv_obj_t *card, lv_coord_t slide) {
    lv_coord_t available = lv_obj_get_content_width(view) - slide;
    if (available < 1) return;
    lv_coord_t margin = LV_MIN(LV_DPX(24), available / 16);
    lv_coord_t width = LV_MIN(available - 2 * margin, LV_DPX(680));
    lv_obj_set_size(card, width, LV_PCT(82));
    lv_obj_align(card, LV_ALIGN_LEFT_MID, (available - width) / 2, 0);
}

static inline void host_card_content(lv_obj_t *card, lv_obj_t **title, lv_obj_t **hint,
                                     lv_obj_t **detail, lv_obj_t **buttons) {
    lv_obj_add_flag(card, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_all(card, LV_DPX(14), 0);
    lv_obj_set_style_pad_row(card, LV_DPX(10), 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);

    // Only the text can scroll. A long server error must never push controls off screen.
    lv_obj_t *body = lv_obj_create(card);
    lv_obj_remove_style_all(body);
    lv_obj_set_size(body, LV_PCT(100), 0);
    lv_obj_set_flex_grow(body, 1);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(body, LV_DPX(10), 0);
    lv_obj_set_scroll_dir(body, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(body, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_add_flag(body, LV_OBJ_FLAG_EVENT_BUBBLE);

    *title = lv_label_create(body);
    lv_obj_set_width(*title, LV_PCT(100));
    lv_obj_set_style_text_font(*title, lv_theme_get_font_large(card), 0);
    *hint = lv_label_create(body);
    lv_obj_set_width(*hint, LV_PCT(100));
    lv_label_set_long_mode(*hint, LV_LABEL_LONG_WRAP);
    *detail = lv_label_create(body);
    lv_obj_set_width(*detail, LV_PCT(100));
    lv_label_set_long_mode(*detail, LV_LABEL_LONG_WRAP);
    lv_obj_add_flag(*detail, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *actions = *buttons = lv_btnmatrix_create(card);
    lv_obj_set_style_outline_width(actions, 0, 0);
    lv_obj_set_style_outline_width(actions, 0, LV_STATE_FOCUS_KEY);
    lv_obj_set_style_pad_all(actions, LV_DPX(5), 0);
    lv_obj_set_style_pad_all(actions, LV_DPX(5), LV_STATE_FOCUS_KEY);
    lv_obj_set_style_border_width(actions, 0, 0);
    const lv_font_t *font = lv_obj_get_style_text_font(actions, LV_PART_ITEMS);
    lv_obj_set_size(actions, LV_PCT(100), lv_font_get_line_height(font) + LV_DPX(28));
    lv_obj_add_flag(actions, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_clear_flag(actions, LV_OBJ_FLAG_SCROLL_ON_FOCUS);
}

static inline void host_card_text(lv_obj_t *title, lv_obj_t *hint, lv_obj_t *detail,
                                  const char *heading, const char *message, const char *extra) {
    lv_label_set_text(title, heading);
    lv_label_set_text(hint, message);
    if (extra && *extra) {
        lv_label_set_text(detail, extra);
        lv_obj_clear_flag(detail, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(detail, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_scroll_to_y(lv_obj_get_parent(hint), 0, LV_ANIM_OFF);
}
