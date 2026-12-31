"""Build a headless harness from the production navigation and benchmark callbacks.

The LVGL display and clocks are simulated. The host-dependent platform panes
are substituted with real Lab pages. No UI actions or files reach a PC or TV.
"""
from pathlib import Path
import re,sys
root=Path(__file__).resolve().parents[3]
test=(root/'tests/app/lab/test_lab_pages.c').read_text(encoding="utf-8")
src=root/'src/app/ui/settings'
def get(path):return (src/path).read_text(encoding="utf-8")
def body(path):return re.sub('^#include .*$', '',get(path),flags=re.M)
s=body('settings.controller.c')
h=body('settings.controller.h')
out=Path(sys.argv[1])
prefix=test[:test.index('int main(')]
prefix=prefix.replace('(void)a;(void)b;lv_disp_flush_ready(d);','(void)a;(void)b;if(lv_disp_flush_is_last(d)){ui_trial_frame(&menu_timing,lv_tick_get());}lv_disp_flush_ready(d);')
code=r'''
#include <lvgl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "ui/settings/menu_pages.h"
#include "ui/settings/menu_bench_stats.h"
#include "lvgl/ui_timing.h"
#define locstr(s) s
#include "lab_content.h"
static ui_timing_t menu_timing;
static lab_options_t *menu_trial;
#define SDL_GetTicks lv_tick_get
#define SDL_GetPerformanceCounter clock
#define SDL_GetPerformanceFrequency() ((uint64_t)CLOCKS_PER_SEC)
#define SDL_snprintf snprintf
#define SDL_strcmp strcmp
#define SDL_strlcpy(d,s,n) snprintf(d,n,"%s",s)
#define locstr(s) s
#define translatable(s) s
#define lv_theme_moonlight_get_iconfont_large lv_theme_get_font_large
#define lv_btn_set_icon_font(b,f) ((void)0)
#define lv_msgbox_create_i18n lv_msgbox_create
#define app_request_exit() ((void)0)
static bool can_save=true;
static lv_obj_t *error_box;
#undef lv_msgbox_create_i18n
#define lv_msgbox_create_i18n(...) (error_box=lv_msgbox_create(__VA_ARGS__))
#define settings_save(c) (can_save)
#define app_input_set_group(i,g) ((i)->group=(g))
#define app_input_get_group(i) ((i)->group)
#define app_input_push_modal_group(i,g) ((i)->modal=(g))
#define app_input_remove_modal_group(i,g) ((i)->modal=NULL)
typedef struct { lv_group_t *group,*modal; lv_indev_state_t pointer_state; } input_t;
typedef struct app_t {struct{lv_disp_t *disp; input_t input;} ui;void *session;} app_t;
typedef int os_info_t;
''' +prefix+r'''
static lab_options_t *menu_current(void){return menu_trial?menu_trial:&config.lab;}
'''+h[h.index('typedef struct {'):]+body('../../lvgl/ext/lv_child_group.c')+body('panes/lab.pane.c')+body('panes/performance.pane.c')+body('menu_benchmark.c')+r'''
// Hardware-dependent standard pages are represented by the real Lab controls.
#define settings_pane_basic_cls settings_pane_recover_cls
#define settings_pane_input_cls settings_pane_monitor_cls
#define settings_pane_video_cls settings_pane_layout_cls
#define settings_pane_audio_cls settings_pane_touch_cls
#define settings_pane_host_cls settings_pane_engines_cls
#define settings_pane_about_cls settings_pane_auto_test_cls
'''
s=re.sub(r'MAT_SYMBOL_[A-Z_]+','NULL',s)
code+=s[:s.index('const lv_fragment_class_t settings_controller_cls =')]+s[s.index('typedef struct {\n    const char *title;'):s.index('static bool on_event(lv_fragment_t *self, int code, void *userdata) {')]+s[s.index('static void select_entry('):]+r'''
static lv_obj_t *wrap(lv_fragment_t *f,lv_obj_t *parent) {
    settings_controller_t *c=(settings_controller_t*)f;
    lv_obj_t *view=lv_obj_create(parent);
    lv_obj_set_size(view,LV_PCT(100),LV_PCT(100));
    c->close_btn=lv_btn_create(view);
    c->header_title=lv_label_create(view);
    c->nav=lv_list_create(view);
    lv_obj_set_size(c->nav,LV_PCT(32),LV_PCT(92));
    c->detail=lv_obj_create(view);
    lv_obj_set_pos(c->detail,LV_PCT(34),LV_PCT(4));
    lv_obj_set_size(c->detail,LV_PCT(65),LV_PCT(92));
    lv_obj_set_flex_flow(c->detail,LV_FLEX_FLOW_COLUMN);
    return view;
}
static const lv_fragment_class_t wrapper={.create_obj_cb=wrap,.obj_created_cb=on_view_created,.obj_will_delete_cb=before_delete,.obj_deleted_cb=on_destroy_view,.instance_size=sizeof(settings_controller_t)};
static unsigned opens;
static void ready(lv_event_t *e){opens++;}
'''+test[test.index('int main('):test.index('    for (int mode=')]+test[test.index('    int w=atoi'):test.index('    lv_obj_t *container=')]+r'''
    setvbuf(stdout,NULL,_IONBF,0);
    app_t app={0};
    lv_obj_t *scr=lv_scr_act();
    app.ui.disp=lv_disp_get_default();
    lv_group_set_default(lv_group_create());
    menu_apply_profile(&config.lab,2);
    lv_fragment_manager_t *mgr=lv_fragment_manager_create(NULL);
    settings_controller_t *c=(settings_controller_t*)lv_fragment_create(&wrapper,NULL);
    c->app=&app;
    lv_fragment_manager_add(mgr,&c->base,&scr);
    CHECK(c->pages.active && lv_group_get_obj_count(c->detail_group)>0);
    CHECK(lv_obj_get_child_cnt(c->nav)==7);
    lv_obj_t *stream=lv_obj_get_child(c->nav,0);
    lv_obj_update_layout(c->nav);
    int y=lv_obj_get_y(stream),h=lv_obj_get_height(stream);
    for (int anim=0;anim<=1;anim++) {
        config.lab.no_scroll_anim=anim;
        lv_obj_set_height(c->nav,h*3+lv_obj_get_style_pad_top(c->nav,0)+lv_obj_get_style_pad_bottom(c->nav,0));
        lv_obj_update_layout(c->nav);
        lv_group_send_data(c->nav_group,LV_KEY_DOWN);
        lv_obj_update_layout(c->nav);
        CHECK(c->pages.active->cls==&settings_pane_host_cls);
        CHECK(lv_obj_get_scroll_y(c->nav)==0 && lv_obj_get_y(stream)==y);
        for (int j=2;j<7;j++) {
            lv_group_send_data(c->nav_group,LV_KEY_DOWN);
            lv_obj_t *row=lv_group_get_focused(c->nav_group);
            lv_area_t a,b;
            lv_obj_get_coords(row,&a);
            lv_obj_get_content_coords(c->nav,&b);
            CHECK(a.y2<=b.y2 && a.y1>=b.y1);
        }
        int bottom=lv_obj_get_scroll_y(c->nav);
        CHECK(bottom>0);
        lv_group_send_data(c->nav_group,LV_KEY_UP);
        CHECK(lv_obj_get_scroll_y(c->nav)==bottom);
        lv_group_focus_obj(stream);
        CHECK(lv_obj_get_scroll_y(c->nav)==0);
    }
    lv_obj_set_height(c->nav,LV_PCT(92));
    lv_group_send_data(c->nav_group,LV_KEY_RIGHT);
    CHECK(app.ui.input.group==c->section_group);
    lv_group_send_data(c->section_group,LV_KEY_RIGHT);
    CHECK(c->pages.active->cls==&settings_pane_video_cls);
    lv_event_send(lv_obj_get_child(c->sections,2),LV_EVENT_CLICKED,NULL);
    CHECK(c->pages.active->cls==&settings_pane_audio_cls);
    lv_group_send_data(c->section_group,LV_KEY_DOWN);
    CHECK(app.ui.input.group==c->detail_group);
    detail_defocus(c,NULL);
    settings_show_section(c,0);
    printf("PASS edge-only sidebar + grouped Settings touch and remote\n");
    for (int round=0;round<2;round++) {
        for (int row=0;row<7;row++) {
            lv_obj_t *item=lv_obj_get_child(c->nav,row);
            lv_group_focus_obj(item);
            const category_t *cat=categories+row;
            CHECK(c->selected_entry==item);
            CHECK(c->pages.active->cls==entries[cat->pages[0]].cls);
            if (!cat->labels[0]) {
                CHECK(lv_obj_has_flag(c->sections,LV_OBJ_FLAG_HIDDEN));
                continue;
            }
            lv_group_send_data(c->nav_group,LV_KEY_RIGHT);
            for (int k=0;k<4 && cat->labels[k];k++) {
                lv_obj_t *btn=lv_obj_get_child(c->sections,k);
                if (round) lv_event_send(btn,LV_EVENT_CLICKED,NULL);
                else if (k) lv_group_send_data(c->section_group,LV_KEY_RIGHT);
                lv_obj_update_layout(c->sections);
                CHECK(c->section==k && c->pages.active->cls==entries[cat->pages[k]].cls);
                CHECK(lv_group_get_focused(c->section_group)==btn);
                CHECK(!lv_obj_has_flag(btn,LV_OBJ_FLAG_HIDDEN) && lv_obj_has_state(btn,LV_STATE_CHECKED));
                CHECK(lv_obj_get_x(btn)+lv_obj_get_width(btn)<=lv_obj_get_width(c->sections));
                CHECK(!strcmp(lv_label_get_text(lv_obj_get_child(btn,0)),cat->labels[k]));
            }
            lv_event_send(lv_group_get_focused(c->section_group),LV_EVENT_CANCEL,c);
            CHECK(app.ui.input.group==c->nav_group);
        }
    }
    lv_group_focus_obj(stream);
    puts("PASS 7 categories and all 15 pages, touch, keys and Back");
    if (argc>2 && !strcmp(argv[2],"sections")) {
        lv_fragment_manager_del(mgr);
        lv_tick_inc(1200);
        lv_timer_handler();
        return 0;
    }
    lv_obj_t *first=c->pages.active->obj;
    lv_obj_t *dd=NULL;
    for(unsigned i=0;i<lv_obj_get_child_cnt(first);i++){
        lv_obj_t *o=lv_obj_get_child(first,i);
        if(lv_obj_has_class(o,&lv_dropdown_class)){dd=o;break;}
    }
    CHECK(dd);
    lv_group_focus_obj(dd);
    lv_obj_add_event_cb(dd,ready,LV_EVENT_READY,NULL);
    lv_group_send_data(c->detail_group,LV_KEY_DOWN);
    CHECK(opens==0 && lv_group_get_focused(c->detail_group)!=dd);
    lv_group_focus_obj(dd);
    lv_dropdown_open(dd);
    CHECK(opens==1 && c->active_dropdown==dd);
    lv_dropdown_close(dd);
    lv_event_send(dd,LV_EVENT_VALUE_CHANGED,NULL);
    CHECK(!c->active_dropdown);
    lv_group_send_data(c->detail_group,LV_KEY_DOWN);
    CHECK(opens==1 && lv_group_get_focused(c->detail_group)!=dd);
    printf("PASS closed dropdown and touch-close to keypad\n");
    menu_pages_trim(&c->pages,0);
    for (int cap=0;cap<4;cap++) {
        config.lab.page_cache=cap;
        for(int i=0;i<28;i++){
            lv_group_focus_obj(lv_obj_get_child(c->nav,i%7));
            CHECK(c->pages.active->obj && c->pages.count<=menu_cache_limit(cap));
            CHECK(lv_obj_get_child_cnt(c->detail)==1+c->pages.count);
        }
    }
    lv_group_focus_obj(lv_obj_get_child(c->nav,5));
    CHECK(c->pages.active->cls==&settings_pane_performance_cls);
    performance_pane_t *perf=(performance_pane_t *)c->pages.active;
    lv_obj_t *profile=lv_obj_get_child(perf->base.obj,1);
    for(int k=0;k<4;k++){
        lv_dropdown_set_selected(profile,k);
        lv_event_send(profile,LV_EVENT_VALUE_CHANGED,NULL);
        CHECK(config.lab.menu_mode==k && !menu_custom(&config.lab));
        for(int i=0;i<8;i++)CHECK(!!lv_obj_has_state(perf->switches[i],LV_STATE_CHECKED)==*perf->flags[i]);
    }
    menu_apply_profile(&config.lab,2);
    c->trial_key=true;
    lv_group_focus_obj(lv_obj_get_child(c->nav,1));
    lv_tick_inc(60);
    lv_group_focus_obj(lv_obj_get_child(c->nav,2));
    CHECK(c->pending_pane && c->pages.active->cls!=c->pending_pane);
    lv_group_send_data(c->nav_group,LV_KEY_RIGHT);
    CHECK(!c->pending_pane && c->pages.active->cls==&settings_pane_input_cls);
    c->trial_key=false;
    lv_group_focus_obj(lv_obj_get_child(c->nav,5));
    config.lab.ui_overlay=config.lab.ui_diagnostics=true;
    lab_options_t saved=config.lab;
    printf("PASS cache + profile controls\n");
    for(int what=-1;what<=3;what++){
        menu_benchmark_start(c,what<0?3:what);
        benchmark_t *b=c->benchmark;
        CHECK(b && b->modal==app.ui.input.modal);
        for(int i=0;i<18000 && !b->done;i++){
            lv_tick_inc(12);lv_timer_handler();
            if(what==-1 && b->step==10)break;
        }
        CHECK((what==-1 || b->done) && !memcmp(&config.lab,&saved,sizeof(saved)));
        if(what>=0){
            lv_obj_update_layout(b->cover);
            CHECK(lv_obj_get_y(b->progress)>=0 && b->progress->coords.y2 < b->stop->coords.y1);
            for(int i=0;i<b->rounds;i++) {
                menu_result_t *r=b->results+i;
                printf("mode %d round %d samples %u errors %u missed %u hits %u\n",what,i,r->count,r->incorrect,r->missing,r->hits);
                CHECK(!r->incorrect && !r->missing && r->count==b->nav_steps+26);
            }
        }
        lv_event_send(b->stop,what==-1?LV_EVENT_CANCEL:LV_EVENT_CLICKED,NULL);
        CHECK(!c->benchmark && !menu_trial && !app.ui.input.modal);
        CHECK(!memcmp(&config.lab,&saved,sizeof(saved)) && c->pages.active->cls==&settings_pane_performance_cls);
    }
    can_save=false;
    lv_event_send(c->close_btn,LV_EVENT_CLICKED,NULL);
    CHECK(error_box && lv_msgbox_get_active_btn(error_box)==0 && c->base.obj);
    lv_event_send(error_box,LV_EVENT_VALUE_CHANGED,NULL);
    lv_tick_inc(20);lv_timer_handler();
    CHECK(c->base.obj && !memcmp(&config.lab,&saved,sizeof(saved)));
    can_save=true;
    menu_benchmark_start(c,0);
    for (int i=0;i<160;i++){lv_tick_inc(10);lv_timer_handler();}
    lv_fragment_manager_del(mgr);
    lv_tick_inc(1200);lv_timer_handler();
    CHECK(!menu_trial && !app.ui.input.modal);
    puts("PASS test modes, cancel, save failure, unchanged settings and timer teardown");
    return 0;
}
'''
out.write_text(code.replace('CHECK(argc==2);','CHECK(argc==2 || argc==3);'),encoding='utf-8')
