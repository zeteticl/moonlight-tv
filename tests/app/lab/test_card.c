#include "host_card.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"failed line %d: %s\n",__LINE__,#x); exit(1); } } while (0)

int main(int argc, char **argv) {
    CHECK(argc == 2);
    int width = atoi(argv[1]), height = width * 9 / 16;
    lv_init();
    static lv_disp_drv_t drv;
    static lv_disp_draw_buf_t buf;
    static lv_color_t pixels[3840];
    lv_disp_draw_buf_init(&buf, pixels, NULL, 3840);
    lv_disp_drv_init(&drv);
    drv.draw_buf = &buf;
    drv.hor_res = width;
    drv.ver_res = height;
    drv.dpi = width / 6;
    lv_disp_t *disp = lv_disp_drv_register(&drv);
    lv_disp_set_theme(disp, lv_theme_default_init(disp, lv_palette_main(LV_PALETTE_BLUE),
        lv_palette_main(LV_PALETTE_INDIGO), true, width == 1280 ? &lv_font_montserrat_22 : &lv_font_montserrat_32));
    lv_obj_t *view = lv_obj_create(lv_scr_act());
    lv_obj_remove_style_all(view);
    lv_obj_set_size(view, width - LV_DPX(44), height);
    lv_obj_update_layout(view);
    lv_obj_t *card = lv_obj_create(view), *title, *hint, *detail, *actions;
    host_card_content(card, &title, &hint, &detail, &actions);
    host_card_resize(view, card, LV_DPX(196));
    const char *map[] = {"Wake","Retry",""};
    const char *cancel[] = {"Cancel",""};
    lv_obj_add_state(actions, LV_STATE_FOCUS_KEY);
    lv_area_t box, row, text;
    char long_name[1024];
    memset(long_name, 'X', sizeof(long_name)-1);
    long_name[sizeof(long_name)-1] = 0;
    for (int open = 0; open <= 1; ++open) {
        lv_obj_set_x(view, LV_DPX(44) + (open ? 0 : LV_DPX(196)));
        for (int i = 0; i < 4; ++i) {
            lv_btnmatrix_set_map(actions, i == 2 ? cancel : map);
            host_card_text(title, hint, detail, i == 2 ? "Waking computer" : i == 1 ? "Host error" : "Offline",
                           i == 2 ? "Checking for up to 2 minutes. Cancel stops future checks. The PC may still start." :
                           "Wake sends a Wake-on-LAN packet if your PC supports it. Choose Retry to reconnect.", i == 1 ? long_name : NULL);
            lv_obj_update_layout(view);
            lv_obj_get_coords(card,&box);
            lv_obj_get_coords(actions,&row);
            lv_obj_get_coords(lv_obj_get_parent(hint),&text);
            CHECK(box.x1 >= lv_obj_get_x(view) && box.x2 < width && box.y1 >= 0 && box.y2 < height);
            CHECK(row.x1 >= box.x1 && row.x2 <= box.x2 && row.y1 > text.y2 && row.y2 < box.y2);
            CHECK(row.y2 - row.y1 >= LV_DPX(25));
            CHECK(lv_obj_has_flag(detail, LV_OBJ_FLAG_HIDDEN) == (i != 1));
            if (i != 1) CHECK(lv_obj_get_scroll_bottom(lv_obj_get_parent(hint)) <= 0);
            lv_btnmatrix_t *matrix = (lv_btnmatrix_t *) actions;
            if (i == 2) {
                CHECK(matrix->btn_cnt == 1 && matrix->button_areas[0].x2 <= row.x2-row.x1);
                continue;
            }
            CHECK(matrix->btn_cnt == 2);
            CHECK(matrix->button_areas[0].x2 < matrix->button_areas[1].x1);
            CHECK(matrix->button_areas[1].x2 <= row.x2 - row.x1);
            CHECK(matrix->button_areas[1].y2 > matrix->button_areas[1].y1);
            lv_btnmatrix_set_selected_btn(actions, 0);
            uint32_t key = LV_KEY_RIGHT;
            lv_event_send(actions, LV_EVENT_KEY, &key);
            CHECK(lv_btnmatrix_get_selected_btn(actions) == 1);
            key = LV_KEY_LEFT;
            lv_event_send(actions, LV_EVENT_KEY, &key);
            CHECK(lv_btnmatrix_get_selected_btn(actions) == 0);
        }
        printf("%dx%d detail=%d card=[%d,%d] buttons=[%d,%d] y=[%d,%d]\n", width,height,open,
               box.x1,box.x2,row.x1,row.x2,row.y1,row.y2);
    }
    return 0;
}
