#pragma once
#include <lvgl.h>
#include "stream/video/lab_policy.h"

static inline lv_obj_t *result_text(lv_obj_t *parent, const char *s, bool accent) {
    lv_obj_t *label=lv_label_create(parent);
    lv_obj_set_width(label,LV_PCT(100));
    lv_obj_set_style_text_font(label,lv_theme_get_font_small(parent),0);
    lv_label_set_text(label,s);
    if (accent) lv_obj_set_style_text_color(label,lv_color_hex(0x86efcf),0);
    return label;
}

static inline lv_obj_t *lab_result_page(const lab_result_t runs[LAB_MODE_COUNT], int best) {
    const lab_result_t *r=&runs[best];
    lab_validity_t status=lab_validity(runs);
    static const char *apply[]={"Close","Apply video mode",""};
    static const char *retest[]={"Close","Retest next stream",""};
    const char **buttons=status==LAB_VALID ? apply : retest;
    lv_obj_t *box=lv_msgbox_create(NULL,"Auto Test results",NULL,buttons,false);
    lv_obj_set_style_max_width(box,LV_PCT(96),0);
    lv_obj_set_width(box,LV_PCT(88));
    lv_obj_set_style_max_height(box,LV_PCT(96),0);
    lv_obj_set_style_pad_all(box,LV_DPX(16),0);
    lv_obj_set_style_pad_row(box,LV_DPX(8),0);
    lv_obj_set_style_bg_color(box,lv_color_hex(0x10232b),0);
    lv_obj_set_style_text_color(box,lv_color_white(),0);
    lv_obj_t *body=lv_msgbox_get_content(box);
    lv_obj_set_size(body,LV_PCT(100),LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(body,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_gap(body,LV_DPX(6),0);
    lv_obj_set_style_max_height(body,lv_disp_get_ver_res(NULL)*67/100,0);
    lv_obj_set_style_text_color(body,lv_color_white(),0);
    char text[360];
    if (status==LAB_VALID) lab_recommendation(text,sizeof(text),runs,best);
    else snprintf(text,sizeof(text),"%s No recommendation. Retest on your next stream with automatic movement off.",
                  status==LAB_CHANGED ? "Stream settings changed." :
                  status==LAB_MOTION_STOPPED ? "Automatic movement stopped." : "Insufficient samples.");
    result_text(body,text,true);
    if (status!=LAB_VALID) best=-2;
    for (int i=-1;i<lab_result_count(runs);i++) {
        lv_obj_t *row=lv_obj_create(body);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row,LV_PCT(100),LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(row,LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_ver(row,LV_DPX(4),0);
        lv_obj_clear_flag(row,LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_opa(row,LV_OPA_COVER,0);
        lv_obj_set_style_bg_color(row,lv_color_hex(i==best ? 0x135949 : i%2 ? 0x1d3a46 : 0x18303b),0);
        lv_obj_set_style_text_color(row,lv_color_white(),0);
        const char *head[]={"Mode","Score","FPS","Mbps","RTT ms","Submit* ms","Gaps"};
        char vals[7][32]={{0}};
        if (i>=0) {
            const lab_result_t *a=&runs[i];
            snprintf(vals[0],32,"%s",lab_engine_name(i));
            if (!a->submitted || !a->elapsed || !a->seconds || !a->received) {
                for (int j=1;j<7;j++) snprintf(vals[j],32,"n/a");
            } else {
                snprintf(vals[1],32,"%d",lab_index(a));
                snprintf(vals[2],32,"%.1f",a->submitted*1000./a->elapsed);
                snprintf(vals[3],32,"%.1f",a->bytes*.008/a->elapsed);
                snprintf(vals[4],32,"%.1f",(double)a->rttsum/a->seconds);
                snprintf(vals[5],32,"%.2f",a->submit_us/(1000.*a->submitted));
                snprintf(vals[6],32,"%u",a->gaps);
            }
        }
        static const int widths[]={20,12,12,13,14,17,12};
        for(int j=0;j<7;j++) {
            lv_obj_t *label=result_text(row,i<0?head[j]:vals[j],i==best);
            lv_obj_set_style_text_align(label,LV_TEXT_ALIGN_CENTER,0);
            lv_obj_set_width(label,LV_PCT(widths[j]));
        }
    }
    if (lab_result_count(runs)==LAB_C_COUNT)
        result_text(body,"Only Common C was tested. Rust was off or unavailable.",false);
    result_text(body,"WebRTC skipped. A relay and compatible client are required.",false);
    result_text(body,"Score out of 100 rewards submitted frames and low delay. *Includes queue wait. Gaps count missing frame numbers.",false);
    if (status==LAB_VALID && r->sweep)
        result_text(body,"Stick commands were sent. Check that the game actually moved.",false);
    if (status==LAB_VALID)
        result_text(body,"Apply video mode selects Manual and the highlighted mode only. Other settings stay unchanged.",false);
    lv_obj_set_width(lv_msgbox_get_btns(box),LV_PCT(100));
    lv_btnmatrix_set_selected_btn(lv_msgbox_get_btns(box),0);
    lv_obj_center(box);
    return box;
}
