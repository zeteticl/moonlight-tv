#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#define locstr(x) (x)
#include <lvgl.h>
static lv_obj_t *removed_label;
static void removed(lv_event_t *e) {
    removed_label = lv_event_get_target(e);
}

// Detect stale description writes without dereferencing a freed LVGL object.
static void checked_text(lv_obj_t *label, const char *text) {
    if (label == NULL || label == removed_label || !lv_obj_is_valid(label)) {
        fprintf(stderr, "FAIL focus callback wrote to a deleted label while leaving Lab\n");
        exit(2);
    }
    lv_label_set_text_static(label, text);
}
#define lv_label_set_text_static checked_text
#include "lab_content.h"
#undef lv_label_set_text_static
#include "screen_touch.h"

static lv_indev_data_t finger;
static uint64_t flushed;
static void touch_read(lv_indev_drv_t *drv, lv_indev_data_t *data) {
    (void)drv;
    *data = finger;
}
static void flush(lv_disp_drv_t *d, const lv_area_t *area, lv_color_t *pixels) {
    flushed += (uint64_t)lv_area_get_width(area) * lv_area_get_height(area);
    (void)pixels;
    lv_disp_flush_ready(d);
}
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d failed: %s\n",__LINE__, #x); exit(1); } } while (0)

static int inside(lv_obj_t *inner, lv_obj_t *outer) {
    lv_area_t a, b;
    lv_obj_get_coords(inner, &a);
    lv_obj_get_coords(outer, &b);
    if (!(a.x1 >= b.x1 && a.x2 <= b.x2 && a.y1 >= b.y1 && a.y2 <= b.y2)) {
        fprintf(stderr,"inner [%d %d %d %d] outer [%d %d %d %d]\n",
                a.x1,a.y1,a.x2,a.y2,b.x1,b.y1,b.x2,b.y2);
        return 0;
    }
    return 1;
}

int main(int argc, char **argv) {
    CHECK(argc == 2);
    int w = atoi(argv[1]), h = w * 9 / 16;
    lv_init();
    static lv_disp_drv_t drv;
    static lv_disp_draw_buf_t buf;
    static lv_color_t pixels[3840 * 64];
    lv_disp_draw_buf_init(&buf, pixels, NULL, 3840 * 64);
    lv_disp_drv_init(&drv);
    drv.draw_buf = &buf;
    drv.flush_cb = flush;
    drv.hor_res = w;
    drv.ver_res = h;
    drv.dpi = w / 6;
    lv_disp_t *disp = lv_disp_drv_register(&drv);
    const lv_font_t *font = w == 1280 ? &lv_font_montserrat_22 :
                            w == 1920 ? &lv_font_montserrat_28 : &lv_font_montserrat_32;
    lv_disp_set_theme(disp, lv_theme_default_init(disp, lv_palette_main(LV_PALETTE_BLUE),
                      lv_palette_main(LV_PALETTE_INDIGO), true, font));
    lv_obj_t *detail = lv_obj_create(lv_scr_act());
    lv_obj_remove_style_all(detail);
    lv_obj_set_size(detail, (w - LV_DPX(2)) * 2 / 3, h - LV_DPX(50));
    lv_obj_set_flex_flow(detail, LV_FLEX_FLOW_COLUMN);
    lv_group_t *group = lv_group_create();
    lv_group_set_default(group);
    lv_obj_t *view = lv_obj_create(detail);
    lab_grid_t g = {0};
    bool flags[LAB_COUNT] = {0};
    bool *refs[LAB_COUNT];
    for (int i=0; i<LAB_COUNT; ++i) refs[i] = &flags[i];
    lab_content(&g,view,refs);
    lv_obj_update_layout(view);
    CHECK(lv_group_get_obj_count(group) == LAB_COUNT);
    CHECK(inside(view,detail) && inside(g.footer,view));
    lv_label_set_text(g.timing,"UI avg / P95 / max    120 / 300 / 999 ms    (32 inputs)");
    lv_obj_update_layout(view);
    CHECK(inside(g.timing,view) && g.footer->coords.y2 < g.timing->coords.y1);
    CHECK(lv_obj_get_child_cnt(view) == LAB_COUNT + 7);
    int route[] = {0,1,2,3,7,6,5,4,0};
    uint32_t keys[] = {LV_KEY_DOWN,LV_KEY_DOWN,LV_KEY_DOWN,LV_KEY_RIGHT,
                       LV_KEY_UP,LV_KEY_UP,LV_KEY_UP,LV_KEY_LEFT};
    for (int j=0; j<LAB_COUNT; ++j) {
        int i = route[j];
        lab_tile_t *t = &g.tiles[i];
        lv_obj_t *btn = t->button, *caption = lv_obj_get_child(btn, 0);
        lv_obj_update_layout(view);
        CHECK(lv_group_get_focused(group)==btn);
        CHECK(!strcmp(lv_label_get_text(g.description), t->hint));
        CHECK(inside(btn, view) && inside(caption, btn) && inside(t->value, btn));
        CHECK(caption->coords.x2 < t->value->coords.x1);
        CHECK(g.description->coords.y2 < lv_obj_get_child(view, 3)->coords.y1);
        CHECK(btn->coords.y2 < g.footer->coords.y1);
        CHECK(lv_obj_get_scroll_y(detail) == 0);
        lv_event_send(btn, LV_EVENT_CLICKED, NULL);
        CHECK(flags[i] && !strcmp(lv_label_get_text(t->value), "On"));
        CHECK(lab_grid_move(&g, btn, keys[j]));
        CHECK(lv_group_get_focused(group)==g.tiles[route[j+1]].button);
    }
    CHECK(!lab_grid_move(&g, g.tiles[0].button, LV_KEY_LEFT));
    for (int i=0; i<LAB_COUNT; ++i) CHECK(flags[i]);
    lv_indev_drv_t pointer;
    lv_indev_drv_init(&pointer);
    pointer.type = LV_INDEV_TYPE_POINTER;
    pointer.read_cb = touch_read;
    lv_indev_drv_register(&pointer);
    for (int i = 0; i < LAB_COUNT; ++i) {
        lv_obj_t *button = g.tiles[i].button;
        lv_obj_update_layout(view);
        float x = (button->coords.x1 + button->coords.x2) / (2.0f * w);
        float y = (button->coords.y1 + button->coords.y2) / (2.0f * h);
        finger.point.x = screen_pixel(x,w);
        finger.point.y = screen_pixel(y,h);
        finger.state = LV_INDEV_STATE_PRESSED;
        lv_indev_read_timer_cb(pointer.read_timer);
        finger.state = LV_INDEV_STATE_RELEASED;
        lv_indev_read_timer_cb(pointer.read_timer);
        for (int n=0;n<LAB_COUNT;n++) CHECK(flags[n] == (n>i));
    }
    lv_group_focus_obj(g.tiles[0].button);
    CHECK(lab_grid_move(&g,g.tiles[0].button,LV_KEY_RIGHT));
    CHECK(lv_group_get_focused(group)==g.tiles[4].button);
    lv_refr_now(disp);
    flushed = 0;
    for (int i = 0; i < 16; ++i) {
        lv_group_focus_obj(g.tiles[(i + 5) % LAB_COUNT].button);
        lv_refr_now(disp);
    }
    printf("%dx%d: average refreshed area = %.2f%% of the screen per focus change\n",
           w,h,100.0 * (double)flushed / (w * h * 16.0));
    CHECK(flushed > 0 && flushed < (uint64_t)w * h * 16 / 2);
    printf("%dx%d: all controls visible, eight independent clicks, full focus circuit, zero scroll\n", w, h);
    for (int visit=0; visit<100; ++visit) {
        lv_group_focus_obj(g.tiles[visit % LAB_COUNT].button);
        lv_obj_add_event_cb(g.description, removed, LV_EVENT_DELETE, NULL);
        lv_obj_del(view);
        CHECK(lv_group_get_obj_count(group)==0);
        removed_label = NULL;
        lv_obj_t *other_page = lv_btn_create(detail);
        lv_group_focus_obj(other_page);
        lv_obj_del(other_page);
        if (visit == 99) break;
        view = lv_obj_create(detail);
        lab_content(&g, view, refs);
        lv_obj_update_layout(view);
    }
    puts("PASS 100 Lab exits, replacement page focus and re-entry");
    return 0;
}
