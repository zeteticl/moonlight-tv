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

static inline void lab_toggle_details(lv_obj_t *dialog) {
    lv_obj_t *body=lv_msgbox_get_content(dialog);
    for(unsigned i=0;i<lv_obj_get_child_cnt(body);i++) {
        lv_obj_t *o=lv_obj_get_child(body,i);
        if (!lv_obj_has_flag(o,LV_OBJ_FLAG_USER_2)) continue;
        if (lv_obj_has_flag(o,LV_OBJ_FLAG_HIDDEN)) lv_obj_clear_flag(o,LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(o,LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_update_layout(body);
    lv_obj_scroll_to_y(body,0,LV_ANIM_OFF);
}

static inline lv_obj_t *lab_result_page(const lab_result_t runs[LAB_MODE_COUNT], int best) {
    const lab_result_t *r=&runs[best];
    lab_validity_t status=lab_validity(runs);
    static const char *apply[]={"Close","Apply video mode","Details","Retest",""};
    static const char *retest[]={"Close","Retest next stream","Details",""};
    bool comparable=lab_can_apply(runs);
    const char **buttons=comparable ? apply : retest;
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
    char text[650];
    if (comparable) lab_recommendation(text,sizeof(text),runs,best);
    else snprintf(text,sizeof(text),"%s No recommendation. Retest next stream runs a comparison without automatic movement.",
                  status==LAB_CHANGED ? "Stream settings changed." :
                  status==LAB_MOTION_STOPPED ? "Test or movement stopped." :
                  status==LAB_VALID ? "One mode measured." : "Too few completed modes.");
    result_text(body,text,true);
    int count=lab_result_count(runs),done=0,order[LAB_MODE_COUNT];
    for(int i=0;i<count;i++) {
        int j=i;
        if (!runs[i].status) done++;
        if(comparable && !runs[i].status) {
            while(j && (runs[order[j-1]].status || lab_prefer(runs+i,runs+order[j-1]))){
                order[j]=order[j-1];j--;
            }
        }
        order[j]=i;
    }
    snprintf(text,sizeof(text),"%d of %d modes completed. FPS counts frames accepted by the player. Samples last about one second. "
             "Select Details for scores. Retest turns off stick movement.",done,count);
    result_text(body,text,false);
    if (comparable) {
        static const char *names[]={"Smoothest","Fastest processing","Most stable","Fastest recovery","Lowest load"};
        size_t at=0;
        for(int d=0;d<5;d++){
            if((d==3 && !r->score_rec)||(d==4 && !r->score_cpu)) continue;
            int id=-1,value=-1,ties=0;
            for(int i=0;i<lab_result_count(runs);i++){
                int score=lab_component(runs+i,d);
                if(score>value) {value=score;id=i;ties=1;}
                else if(score==value) ties++;
            }
            if(id>=0) at+=(size_t)snprintf(text+at,sizeof(text)-at,"%s%s  %s (%d)",at?"   |   ":"",
                    names[d],ties>1?"Tie":lab_engine_name(id),value);
        }
        if(at)result_text(body,text,false);
        if(r->score_cpu) {
            int lowest=best;
            for(int i=0;i<count;i++)
                if(!runs[i].status && runs[i].cpu_n &&
                    runs[i].cpu_sum/(double)runs[i].cpu_n < runs[lowest].cpu_sum/(double)runs[lowest].cpu_n) lowest=i;
            snprintf(text,sizeof(text),"Lowest CPU   %s (%.1f%%)",lab_engine_name(lowest),runs[lowest].cpu_sum/(double)runs[lowest].cpu_n);
            result_text(body,text,false);
        }
    }
    for (int k=0;k<count;k++) {
        int i=order[k];
        const lab_result_t *a=&runs[i];
        lab_test_line(text,sizeof(text),i,a);
        size_t used=strlen(text);
        if(!a->status && a->tested && a->seconds && a->submitted && a->elapsed){
            char cpu[40]="n/a",rec[40]="n/a",dec[40]="n/a",slow[40]="none";
            if (a->cpu_n) snprintf(cpu,sizeof(cpu),"%.1f%%",a->cpu_sum/(double)a->cpu_n);
            if (a->rec_n) snprintf(rec,sizeof(rec),"%.1f ms",a->rec_sum/(double)a->rec_n);
            if (a->decoder_n) snprintf(dec,sizeof(dec),"%.2f ms",a->decoder_sum/(1000.*a->decoder_n));
            if (a->first_slow) snprintf(slow,sizeof(slow),"%ds",a->first_slow);
            snprintf(text+used,sizeof(text)-used,"\nCPU %s   Decoder %s   Recovery %s   First below 90%% FPS %s"
                     "\nLowest %.1f FPS   Below %.1f FPS in %u/%u samples"
                     "\n%u frames took over %.2f ms to submit. Longest %.2f ms.%s",
                     cpu,dec,rec,slow,a->lowest_submit_fps,a->fps*.95,a->slow_windows,a->seconds,
                     a->late,a->fps>0 ? 1000./a->fps : 0.,a->peak_handoff_us/1000.,
                     a->warmup_retried ? " Warm-up restarted once." : "");
            if(a->elapsed>=240000 && a->start.ms && a->end.ms){
                used=strlen(text);
                char load[100]="";
                if(a->start.cpu_n && a->end.cpu_n && a->start.rss_n && a->end.rss_n)
                    snprintf(load,sizeof(load),"   CPU %.0f/%.0f%%   RAM %.1f/%.1f MiB",
                        a->start.cpu/(double)a->start.cpu_n,a->end.cpu/(double)a->end.cpu_n,
                        a->start.rss/(1024.*a->start.rss_n),a->end.rss/(1024.*a->end.rss_n));
                snprintf(text+used,sizeof(text)-used,"\nFirst/last 2 min   %.1f/%.1f FPS   %.1f/%.1f Mbps%s   Mean Q peak %.1f/%.1f",
                    a->start.submitted*1000./a->start.ms,a->end.submitted*1000./a->end.ms,
                    a->start.bytes*.008/a->start.ms,a->end.bytes*.008/a->end.ms,load,
                    a->start.windows ? a->start.peak_sum/(double)a->start.windows : 0.,
                    a->end.windows ? a->end.peak_sum/(double)a->end.windows : 0.);
            }
        }
        lv_obj_t *row=result_text(body,text,comparable && i==best);
        lv_obj_set_style_pad_ver(row,LV_DPX(4),0);
        lv_obj_set_style_bg_opa(row,LV_OPA_COVER,0);
        lv_obj_set_style_bg_color(row,lv_color_hex(comparable && i==best ? 0x135949 : i%2 ? 0x1d3a46 : 0x18303b),0);
        if(!a->status && a->tested) {
            char score[5][12];
            for(int d=0;d<5;d++) {
                int value=lab_component(a,d);
                if(value<0 || (d==3 && !a->score_rec) || (d==4 && !a->score_cpu))
                    strcpy(score[d],"n/a");
                else snprintf(score[d],sizeof(score[d]),"%d",value);
            }
            snprintf(text,sizeof(text),"Smoothness %s   Latency %s   Stability %s   Recovery %s   Efficiency %s\n"
                "Pauses %u   Overflows %u   Stall samples %u   Budget %s",score[0],score[1],score[2],score[3],score[4],
                a->pauses,a->overflows,a->stalls,a->budget==2?"Fixed video":"Matched");
            lv_obj_t *detail=result_text(body,text,false);
            lv_obj_add_flag(detail,LV_OBJ_FLAG_USER_2|LV_OBJ_FLAG_HIDDEN);
        }
    }
    if(count>LAB_C_COUNT) {
        for(int i=LAB_RUST;i<count-1;i++) {
            if ((runs[i].status==LAB_FAIL || runs[i].status==LAB_TIMEOUT) && runs[i+1].status==LAB_SKIP) {
                result_text(body,"Rust could not continue. Check Sunshine and try C - Direct.",false);
                break;
            }
        }
    }
    if (lab_result_count(runs)==LAB_C_COUNT)
        result_text(body,"Only Common C was tested. Rust was off or unavailable.",false);
    result_text(body,"WebRTC skipped. A relay and compatible client are required.",false);
    result_text(body,"Score weights smoothness 30, delay 25, stability 20, recovery 15 and load 10. Missing categories are excluded for all. Gaps count missing frame numbers. Recovery measures time between accepted frames across a gap or pause.",false);
    if (status==LAB_VALID && r->sweep)
        result_text(body,"Stick commands were sent. Check that the game actually moved.",false);
    if (comparable)
        result_text(body,"Apply video mode selects Manual and the highlighted mode only. Other settings stay unchanged.",false);
    lv_obj_set_width(lv_msgbox_get_btns(box),LV_PCT(100));
    lv_btnmatrix_set_selected_btn(lv_msgbox_get_btns(box),0);
    lv_obj_center(box);
    return box;
}
