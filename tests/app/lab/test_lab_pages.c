#include <lvgl.h>
#include <stdlib.h>
#include <string.h>
#include "lvgl/menu_schedule.h"
#include <stdio.h>
#include "lab_options.h"
#include "stream/video/lab_policy.h"
static struct { lab_options_t lab; } config;
#define app_configuration (&config)
static void lab_last_run(int i,char *s,size_t n) {
    lab_result_t r={.height=1080,.fps=60};
    lab_record(&r,1000,60,0,2450000,21,5);
    lab_summary(s,n,i,&r);
}
static void lab_test_report(int i,char *s,size_t n) {
    lab_result_t r={.height=1080,.fps=60,.submitted=60,.submit_us=60000};
    lab_record(&r,1000,60,0,2450000,21,5);
    lab_test_line(s,n,i,&r);
}
static void lab_log_report(char *s,size_t n) {
    snprintf(s,n,"Adaptive, run 3, 1800.8 s. Logged samples: 1800. Skipped: 0.\n"
             "Drops of at least 30%% from 2 Mbps or higher: 15. Last at 1800.8 s, "
             "25.00 to 12.30 Mbps. Frame gaps: 4. Decoder pauses: 0. RTT 5 ms. App CPU 124%%. Zone 0 56 C.\nScene changes can also lower bitrate.\n"
             "Longest gap 112.4 ms. Above 33.33 ms 100, above 50 ms 22, above 100 ms 7.\n"
             "Counts overlap. Warm-up and skipped samples are excluded.\n"
             "Older samples were removed to keep the file within 1 MiB.");
}
#ifdef ML_DUAL_CORE
#define LAB_REPLAY_TEST
typedef int SDL_atomic_t;
static int SDL_AtomicGet(int *v){return *v;}
static void SDL_AtomicSet(int *v,int value){*v=value;}
static int SDL_AtomicCAS(int *v,int a,int b){if(*v!=a)return 0; *v=b;return 1;}
int ml_rs_replay(uint32_t scenario,uint32_t out[4]){
    out[0]=600;out[1]=scenario;out[2]=120-scenario;out[3]=1;
    return 0;
}
#endif
#include "lab_pages.h"
#include "stream_picker.h"
#include "ui/streaming/lab_results.h"
#define CHECK(x) do { if(!(x)) {fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);return 1;} } while(0)
static void flush(lv_disp_drv_t *d,const lv_area_t *a,lv_color_t *b) {
    (void)a;(void)b;lv_disp_flush_ready(d);
}
int main(int argc,char **argv) {
    CHECK(argc==2);
    for (int mode=-1; mode<=4; ++mode) {
        CHECK(menu_wait_ms(mode,true,500,0)==1);
        CHECK(menu_wait_ms(mode,false,0,0)<menu_wait_ms(mode,false,500,0));
        CHECK(menu_wait_ms(mode,false,0,120)==1);
    }
    CHECK(menu_wait_ms(2,false,500,1)==9);
    CHECK(stream_wait_ms(false,500,0)==1 && stream_wait_ms(true,499,0)==1);
    CHECK(stream_wait_ms(true,500,0)==3 && stream_wait_ms(true,500,1)==2);
    CHECK(stream_wait_ms(true,500,17)==1);
    menu_navigation_t nav={0};
    CHECK(!menu_defer(&nav,UINT32_MAX-20,true));
    CHECK(menu_defer(&nav,40,true));
    CHECK(!menu_defer(&nav,50,false));  // Finger tap interrupts the hold.
    CHECK(!menu_defer(&nav,60,true));
    CHECK(!menu_defer(&nav,60+MENU_SETTLE_MS,true));
    int w=atoi(argv[1]);
    lv_init();
    static lv_disp_drv_t driver;
    static lv_disp_draw_buf_t buffer;
    static lv_color_t pixels[3840*20];
    lv_disp_draw_buf_init(&buffer,pixels,NULL,3840*20);
    lv_disp_drv_init(&driver);
    driver.draw_buf=&buffer;
    driver.flush_cb=flush;
    driver.hor_res=w;
    driver.ver_res=w==1080?1920:w*9/16;
    driver.dpi=w/6;
    CHECK(lv_disp_drv_register(&driver));
    lv_obj_t *container=lv_obj_create(lv_scr_act());
    lv_obj_set_size(container,LV_PCT(64),LV_PCT(90));
    lv_obj_set_flex_flow(container,LV_FLEX_FLOW_COLUMN);
    lv_obj_t *panel=pref_pane_container(container);
    lv_obj_set_flex_flow(panel,LV_FLEX_FLOW_ROW_WRAP);
    int chosen=ML_HIGH_QUALITY;
    lv_obj_t *picker=stream_picker(panel,&chosen);
    lv_obj_update_layout(panel);
    CHECK(lv_btnmatrix_has_btn_ctrl(picker,chosen,LV_BTNMATRIX_CTRL_CHECKED));
    const char *names[]={"720p60","Balanced","High quality","Custom"};
    for (int i=0;i<ML_PRESET_COUNT;++i) {
        CHECK(!strcmp(lv_btnmatrix_get_btn_text(picker,i),names[i]));
        const lv_font_t *font=lv_obj_get_style_text_font(picker,LV_PART_ITEMS);
        CHECK(lv_txt_get_width(names[i],strlen(names[i]),font,0,LV_TEXT_FLAG_NONE) <
              lv_area_get_width(&((lv_btnmatrix_t *)picker)->button_areas[i]));
    }
    for(int n=0;n<100;n++) {
        uint32_t key=n<50?LV_KEY_RIGHT:LV_KEY_LEFT;
        int previous=chosen;
        lv_event_send(picker,LV_EVENT_KEY,&key);
        CHECK(chosen==previous);
        lv_event_send(picker,LV_EVENT_RELEASED,NULL);
        CHECK(chosen==(previous+(n<50?1:3))%4);
        CHECK(lv_btnmatrix_has_btn_ctrl(picker,chosen,LV_BTNMATRIX_CTRL_CHECKED));
        CHECK(!lv_btnmatrix_has_btn_ctrl(picker,previous,LV_BTNMATRIX_CTRL_CHECKED));
    }
    lv_obj_del(panel);
    config.lab.recommended=true;
    lv_obj_t *engines=engines_page(NULL,container);
    lv_obj_t *toggle=lv_obj_get_child(engines,0);
    lv_obj_t *mode=lv_obj_get_child(engines,4);
    CHECK(lv_obj_has_class(mode,&lv_dropdown_class) && lv_obj_has_state(mode,LV_STATE_DISABLED));
    lv_obj_clear_state(toggle,LV_STATE_CHECKED);
    lv_event_send(toggle,LV_EVENT_CLICKED,NULL);
    CHECK(!config.lab.recommended && !lv_obj_has_state(mode,LV_STATE_DISABLED));
    lv_obj_del(engines);
    const lv_fragment_class_t *classes[]={&settings_pane_engines_cls,&settings_pane_recover_cls,
        &settings_pane_monitor_cls,&settings_pane_touch_cls,&settings_pane_layout_cls,&settings_pane_auto_test_cls,
        &settings_pane_tuning_cls};
    // Exceed the small list buffer midway, then edit the original input.
    char long_name[425];
    memset(long_name,'Q',sizeof(long_name)-1);
    long_name[sizeof(long_name)-1]=0;
    int value=22;
    pref_dropdown_int_entry_t choices[]={{"One",11},{long_name,22},{"Three",33}};
    lv_obj_t *dd=pref_dropdown_int(container,choices,3,&value,NULL);
    long_name[0]='X';
    CHECK(lv_dropdown_get_option_cnt(dd)==3 && lv_dropdown_get_selected(dd)==1);
    CHECK(strncmp(lv_dropdown_get_options(dd),"One\nQQ",6)==0);
    lv_dropdown_set_selected(dd,2);
    lv_event_send(dd,LV_EVENT_VALUE_CHANGED,NULL);
    CHECK(value==33);
    lv_obj_del(dd);
    lv_group_t *g=lv_group_create();
    unsigned controls=0;
    for (int n=0;n<120;n++) {
        config.lab.compare=true;
        lv_fragment_t *f=lv_fragment_create(classes[n%7],NULL);
        lv_obj_t *view=lv_fragment_create_obj(f,container);
        lv_obj_update_layout(view);
        CHECK(lv_obj_get_width(view)<=lv_obj_get_width(container));
        int last=-1;
        for (int i=0;i<lv_obj_get_child_cnt(view);i++) {
            lv_obj_t *o=lv_obj_get_child(view,i);
            CHECK(lv_obj_get_width(o)<=lv_obj_get_width(view));
            CHECK(lv_obj_get_y(o)>last);
            last=lv_obj_get_y(o)+lv_obj_get_height(o)-1;
            if (lv_obj_is_group_def(o)) lv_group_add_obj(g,o);
#ifdef ML_DUAL_CORE
            if (lv_obj_check_type(o,&lv_btn_class) && n%7==5) {
                lv_event_send(o,LV_EVENT_CLICKED,NULL);
                lv_tick_inc(200);
                lv_timer_handler();
                CHECK(SDL_AtomicGet(&replay_finished)==9);
                CHECK(strstr(lv_label_get_text(lv_obj_get_child(view,i+1)),"18 frames lost"));
                lv_obj_update_layout(view);
            }
#endif
            if (lv_obj_check_type(o,&lv_checkbox_class)) {
                lv_obj_add_state(o,LV_STATE_CHECKED);
                lv_event_send(o,LV_EVENT_CLICKED,NULL);
                controls++;
            } else if(lv_obj_check_type(o,&lv_dropdown_class)) {
#ifdef ML_DUAL_CORE
                if (n%7==5 && strstr(lv_dropdown_get_options(o),"Selected mode - 10 min")) {
                    lv_dropdown_set_selected(o,2);
                    lv_event_send(o,LV_EVENT_VALUE_CHANGED,NULL);
                    CHECK(config.lab.suite==3);
                    lv_dropdown_set_selected(o,3);
                    lv_event_send(o,LV_EVENT_VALUE_CHANGED,NULL);
                    CHECK(config.lab.suite==2);
                }
                if (lv_dropdown_get_option_cnt(o)==9 && n%7==0) {
                    for (int mode=5;mode<9;++mode) {
                        lv_dropdown_set_selected(o,mode);
                        lv_event_send(o,LV_EVENT_VALUE_CHANGED,NULL);
                        CHECK(config.lab.engine==mode);
                    }
                }
#endif
                lv_dropdown_set_selected(o,1);
                lv_event_send(o,LV_EVENT_VALUE_CHANGED,NULL);
                controls++;
            }
        }
        // Changing the group updates the wrapped label. Measure the new scroll extent.
        lv_obj_update_layout(container);
        lv_obj_scroll_to_y(container,lv_obj_get_scroll_bottom(container),LV_ANIM_OFF);
        lv_obj_update_layout(container);
        CHECK(lv_obj_get_scroll_bottom(container)<=1);
        CHECK(lv_group_get_obj_count(g)>0);
        lv_group_remove_all_objs(g);
        CHECK(lv_group_get_obj_count(g)==0);
        lv_fragment_del(f);
        CHECK(lv_obj_get_child_cnt(container)==0);
        lv_obj_scroll_to_y(container,0,LV_ANIM_OFF);
    }
    lv_group_del(g);
    CHECK(config.lab.engine==1 && config.lab.touch==1 && config.lab.sidebar && config.lab.dashboard);
    CHECK(config.lab.compare_1080 && config.lab.auto_test);
    CHECK(config.lab.pacing && config.lab.jitter_buffer && config.lab.fast_keyframe && config.lab.fec_drain);
    CHECK(config.lab.quiet_cpu && config.lab.smart_rate && config.lab.auto_engine);
    CHECK(stream_poll_ms(true,true,2000,0)==6 && stream_poll_ms(true,true,1999,0)==3);
    CHECK(stream_poll_ms(false,true,3000,0)==1 && stream_poll_ms(true,true,0,0)==1);
    CHECK(config.lab.idle_stream && config.lab.catchup && config.lab.trace);
    CHECK(config.lab.burst_guard && config.lab.burst_pace && config.lab.host_timing && config.lab.fec_advice);
#ifdef ML_DUAL_CORE
    CHECK(config.lab.rust_test && config.lab.rust_diagnostics && config.lab.rust_drain);
#endif
    lab_result_t runs[LAB_MODE_COUNT]={0};
    for(int i=0;i<LAB_MODE_COUNT;i++) {
        runs[i]=(lab_result_t){.fps=60,.width=1920,.height=1080,.target_kbps=20000,
            .submitted=60,.submit_us=60000+i*12000,.codec="H265",.sweep=true,.longest_us=112396,.gaps50=2};
        lab_record(&runs[i],1000,60,0,2200000,22,5);
        runs[i].tested=true;
        lab_handoff_window(&runs[i],1000,60,1,28500);
    }
    for(int j=0;j<LAB_MODE_COUNT;j++) {
        lv_obj_t *dialog=lab_result_page(runs,j);
        lv_obj_update_layout(dialog);
        lv_area_t a;
        lv_obj_get_coords(lv_msgbox_get_btns(dialog),&a);
        CHECK(a.x1>=0 && a.y1>0 && a.x2<w && a.y2<driver.ver_res);
        CHECK(lv_obj_get_scroll_right(lv_msgbox_get_content(dialog))<=1);
        CHECK(lv_msgbox_get_active_btn(dialog)==0);
        lv_msgbox_close(dialog);
    }
    runs[0].tested=true;
    runs[0].elapsed=1800000;
    lab_span_add(&runs[0].start,120000,7100,400000000,88,99345);
    lab_span_add(&runs[0].end,120000,7000,380000000,99,99445);
    runs[2].status=LAB_FAIL; runs[2].error=-304;
    lab_rank(runs);
    lv_obj_t *partial=lab_result_page(runs,0);
    lv_obj_update_layout(partial);
    CHECK(lv_obj_get_scroll_right(lv_msgbox_get_content(partial))<=1);
    CHECK(!strcmp(lv_btnmatrix_get_btn_text(lv_msgbox_get_btns(partial),1),"Apply video mode"));
    CHECK(!strcmp(lv_btnmatrix_get_btn_text(lv_msgbox_get_btns(partial),2),"Details"));
    lab_toggle_details(partial);
    lv_obj_update_layout(partial);
    CHECK(lv_obj_get_scroll_right(lv_msgbox_get_content(partial))<=1);
    lab_toggle_details(partial);
    lv_msgbox_close(partial);
    runs[1].motion_incomplete=true;
    lv_obj_t *bad=lab_result_page(runs,0);
    lv_obj_update_layout(bad);
    CHECK(!strcmp(lv_btnmatrix_get_btn_text(lv_msgbox_get_btns(bad),1),"Retest next stream"));
    lv_msgbox_close(bad);
    runs[1]=(lab_result_t){0};
    bad=lab_result_page(runs,0);
    CHECK(!strcmp(lv_btnmatrix_get_btn_text(lv_msgbox_get_btns(bad),1),"Retest next stream"));
    lv_msgbox_close(bad);
    printf("PASS 120 new page exits, %u controls at %d\n",controls,w);
    return 0;
}
