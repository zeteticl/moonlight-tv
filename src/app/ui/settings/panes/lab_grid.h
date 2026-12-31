#pragma once
#include <lvgl.h>

// The eight buttons are direct children, so the standard Settings group can
// discover them. No animated scrolling or page reconstruction on arrow keys.
enum { LAB_ROWS = 4, LAB_COUNT = 2 * LAB_ROWS };
typedef struct {
    lv_obj_t *button;
    lv_obj_t *value;
    lv_obj_t *description;
    const char *hint;
    const char *on, *off;
    bool *setting;
} lab_tile_t;

typedef struct {
    lab_tile_t tiles[LAB_COUNT];
    lv_obj_t *description;
    lv_obj_t *footer;
    lv_obj_t *timing;
} lab_grid_t;

static inline lv_obj_t *lab_text(lv_obj_t *parent, const char *s, int x, int y, int width, uint32_t color) {
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_set_style_text_font(label, lv_theme_get_font_small(parent), 0);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    lv_obj_set_width(label, LV_PCT(width));
    lv_obj_set_pos(label, LV_PCT(x), LV_PCT(y));
    lv_label_set_text(label, s);
    return label;
}

static inline void lab_value(lab_tile_t *tile) {
    lv_label_set_text_static(tile->value, *tile->setting ? tile->on : tile->off);
    lv_obj_set_style_bg_color(tile->value, lv_color_hex(*tile->setting ? 0x086088 : 0x13262b), 0);
}

static inline void lab_tile_event(lv_event_t *e) {
    lab_tile_t *tile = lv_event_get_user_data(e);
    if (!tile->description) return;
    if (lv_event_get_code(e) == LV_EVENT_CLICKED) {
        *tile->setting = !*tile->setting;
        lab_value(tile);
    }
    if (lv_event_get_code(e)!=LV_EVENT_CLICKED ||
        lv_label_get_text(tile->description)!=tile->hint)
        lv_label_set_text_static(tile->description, tile->hint);
}

// LVGL deletes the description before the buttons. Removing a focused
// button can focus a sibling while the parent is being destroyed. Detach
// all label references before LVGL starts deleting the children.
static inline void lab_grid_teardown(lv_event_t *e) {
    if (lv_event_get_current_target(e) != lv_event_get_target(e)) return;
    lab_grid_t *g = lv_event_get_user_data(e);
    g->description = NULL;
    g->timing = NULL;
    for (int i = 0; i < LAB_COUNT; i++) g->tiles[i].description = NULL;
}

static inline void lab_grid_create(lab_grid_t *g, lv_obj_t *view, const char *copy[7]) {
    lv_obj_add_event_cb(view, lab_grid_teardown, LV_EVENT_DELETE, g);
    lv_obj_remove_style_all(view);
    lv_obj_set_size(view, LV_PCT(100), LV_PCT(100));
    lv_obj_clear_flag(view, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(view, lv_color_hex(0x081e25), 0);
    lv_obj_set_style_bg_opa(view, LV_OPA_COVER, 0);
    lv_obj_t *title = lab_text(view, copy[0], 4, 4, 40, 0xefffff);
    lv_obj_set_style_text_font(title, lv_theme_get_font_large(view), 0);
    lv_obj_t *keys = lab_text(view, copy[1], 44, 5, 52, 0xbdd6de);
    lv_obj_set_style_text_align(keys, LV_TEXT_ALIGN_RIGHT, 0);
    g->description = lab_text(view, "", 4, 12, 92, 0xd8e9ec);
    for (int col = 0; col < 2; ++col)
        lab_text(view, copy[2 + col], 4 + col * 47, 26, 45, 0x69ded3);
    g->footer = lab_text(view, copy[6], 4, 81, 92, 0xb4cfd8);
    g->timing = lab_text(view, "", 4, 93, 92, 0x86efcf);
    lv_label_set_long_mode(g->timing,LV_LABEL_LONG_DOT);
}

static inline void lab_grid_add(lab_grid_t *g, lv_obj_t *view, int i, bool *setting,
                                const char *name, const char *hint, const char *on, const char *off) {
    lab_tile_t *t = &g->tiles[i];
    lv_obj_t *btn = lv_btn_create(view);
    lv_obj_remove_style_all(btn);
    lv_obj_clear_flag(btn, LV_OBJ_FLAG_SCROLL_ON_FOCUS | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(btn, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_size(btn, LV_PCT(45), LV_PCT(10));
    lv_obj_set_pos(btn, LV_PCT(4 + (i / LAB_ROWS) * 47), LV_PCT(32 + (i % LAB_ROWS) * 12));
    lv_obj_set_style_bg_color(btn, lv_color_hex(0x193a42), 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(btn, LV_DPX(8), 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(0x30565e), LV_STATE_FOCUSED);
    lv_obj_set_style_bg_color(btn, lv_color_hex(0x17657a), LV_STATE_PRESSED);
    lv_obj_set_style_outline_width(btn, LV_DPX(2), LV_STATE_FOCUSED);
    lv_obj_set_style_outline_color(btn, lv_color_white(), LV_STATE_FOCUSED);
    lv_obj_set_style_outline_pad(btn, LV_DPX(1), LV_STATE_FOCUSED);
    lv_obj_t *caption = lab_text(btn, name, 0, 0, 74, 0xf3f8fa);
    lv_obj_align(caption, LV_ALIGN_LEFT_MID, LV_PCT(4), 0);
    lv_obj_t *value = lab_text(btn, "", 0, 0, 17, 0xffffff);
    lv_obj_set_style_text_align(value, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_radius(value, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(value, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_ver(value, LV_DPX(3), 0);
    lv_obj_align(value, LV_ALIGN_RIGHT_MID, LV_PCT(-3), 0);
    *t = (lab_tile_t){btn, value, g->description, hint, on, off, setting};
    lab_value(t);
    if (i == 0) lv_label_set_text_static(t->description, hint);
    lv_obj_add_event_cb(btn, lab_tile_event, LV_EVENT_FOCUSED, t);
    lv_obj_add_event_cb(btn, lab_tile_event, LV_EVENT_CLICKED, t);
}

static inline bool lab_grid_move(lab_grid_t *g, lv_obj_t *target, uint32_t key) {
    if (!g->description) return false;
    for (int i = 0; i < LAB_COUNT; ++i) {
        if (g->tiles[i].button != target) continue;
        int next = i;
        switch (key) {
            case LV_KEY_LEFT:
                if (i < LAB_ROWS) return false;
                next -= LAB_ROWS;
                break;
            case LV_KEY_RIGHT:
                if (i < LAB_ROWS) next += LAB_ROWS;
                break;
            case LV_KEY_UP:
                if (i % LAB_ROWS > 0) next--;
                break;
            case LV_KEY_DOWN:
                if (i % LAB_ROWS < LAB_ROWS - 1) next++;
                break;
            default: return false;
        }
        if (next != i && g->tiles[next].button) lv_group_focus_obj(g->tiles[next].button);
        return true;
    }
    return false;
}
