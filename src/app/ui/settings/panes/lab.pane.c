#include "app.h"
#include "ui/settings/settings.controller.h"
#include "util/i18n.h"
#include "lab_content.h"
#include "lvgl/lv_disp_drv_app.h"

static void fast_menu_stats(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_CLICKED) {
        menu_timing = (ui_timing_t){0};
        return;
    }
    if (!menu_timing.count) return;
    lab_grid_t *grid = lv_event_get_user_data(e);
    if (!grid->description) return;
    unsigned peak, mean = ui_timing_average(&menu_timing, &peak);
    char detail[360];
    SDL_snprintf(detail, sizeof(detail), "%s  %s  %u / %u ms  (n=%u)",
                 locstr("Reduce animations. Reopen Settings after switching."),
                 locstr("Input to frame, mean / max"), mean, peak, menu_timing.count);
    lv_label_set_text(grid->description, detail);
}

typedef struct {
    lv_fragment_t base;
    lab_grid_t grid;
} lab_pane_t;

static lv_obj_t *create_lab(lv_fragment_t *self, lv_obj_t *container) {
    lab_grid_t *g = &((lab_pane_t *)self)->grid;
    lab_options_t *lab = &app_configuration->lab;
    lv_obj_t *view = lv_obj_create(container);
    lv_obj_add_flag(view, LV_OBJ_FLAG_EVENT_BUBBLE);
    bool *values[LAB_COUNT] = {
        &lab->idr_limit, &lab->resume, &lab->unique_frames, &lab->bitrate,
        &lab->fast_ui, &lab->bench, &lab->history, &lab->system};
    lab_content(g, view, values);
    lv_obj_add_event_cb(g->tiles[4].button, fast_menu_stats, LV_EVENT_FOCUSED, g);
    lv_obj_add_event_cb(g->tiles[4].button, fast_menu_stats, LV_EVENT_CLICKED, g);
    return view;
}

bool settings_lab_move(lv_fragment_t *pane, lv_obj_t *target, uint32_t key) {
    return pane && pane->cls == &settings_pane_lab_cls &&
           lab_grid_move(&((lab_pane_t *)pane)->grid, target, key);
}

const lv_fragment_class_t settings_pane_lab_cls = {
    .create_obj_cb = create_lab,
    .instance_size = sizeof(lab_pane_t),
};
