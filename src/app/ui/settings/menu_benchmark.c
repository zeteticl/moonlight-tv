#include "settings.controller.h"
#include "lvgl/lv_disp_drv_app.h"
#include "menu_bench_stats.h"
#include <stdio.h>
#include <time.h>
#ifdef TARGET_WEBOS
#include <unistd.h>
#endif

// Simulated focus, key and tap callbacks on the live Settings view. No SDL
// input injection. Only the disposable copy of the Lab grid is clicked.
typedef struct menu_benchmark {
    settings_controller_t *c;
    lv_timer_t *timer;
    lv_group_t *modal;
    lv_obj_t *cover, *progress, *stop, *button, *start_row;
    lab_options_t options;
    ui_timing_t saved;
    menu_result_t results[4];
    uint32_t start_ms, idle_ms;
    clock_t cpu_start;
    int test, run, rounds, step, nav_steps, baseline;
    unsigned built, hits;
    bool waiting, done;
} benchmark_t;

static int memory_kib(void) {
#ifdef TARGET_WEBOS
    FILE *file=fopen("/proc/self/statm","r");
    if (!file) return -1;
    unsigned long pages=0;
    int n=fscanf(file,"%*u %lu",&pages);
    fclose(file);
    if (n==1) return (int)(pages*(unsigned long)sysconf(_SC_PAGESIZE)/1024);
#endif
    return -1;
}

static uint64_t micros(void) {
    uint64_t t=SDL_GetPerformanceCounter(),hz=SDL_GetPerformanceFrequency();
    return (t/hz)*1000000ULL+(t%hz)*1000000ULL/hz;
}

static lv_obj_t *row_for(benchmark_t *b,const lv_fragment_class_t *cls) {
    lv_obj_t *nav=b->c->nav;
    for (unsigned i=0;i<lv_obj_get_child_cnt(nav);i++) {
        lv_obj_t *row=lv_obj_get_child(nav,i);
        if (row->user_data==cls) return row;
    }
    return NULL;
}

static void select_row(benchmark_t *b,lv_obj_t *row,bool repeat) {
    settings_controller_t *c=b->c;
    if (!row) { ++b->results[b->run].incorrect; return; }
    if (!repeat) c->navigation.started=false;
    c->trial_key=repeat;
    lv_group_focus_obj(row);
    c->trial_key=false;
    if (lv_group_get_focused(c->nav_group)!=row ||
        (!repeat && (!c->pages.active || c->pages.active->cls!=row->user_data))) ++b->results[b->run].incorrect;
}

static void nav_style(settings_controller_t *c) {
    for (unsigned i=0;i<lv_obj_get_child_cnt(c->nav);i++) {
        lv_obj_t *row=lv_obj_get_child(c->nav,i);
        if (menu_current()->no_scroll_anim) {
            lv_anim_del(row,NULL);
            lv_obj_clear_flag(row,LV_OBJ_FLAG_SCROLL_ON_FOCUS);
        } else lv_obj_add_flag(row,LV_OBJ_FLAG_SCROLL_ON_FOCUS);
    }
}

static void restore(benchmark_t *b) {
    settings_controller_t *c=b->c;
    menu_trial=NULL;
    nav_style(c);
    c->trial_key=false;
    c->navigation.started=false;
    c->invalidate_pages=true;
    if (c->preview) lv_timer_pause(c->preview);
    c->pending_pane=NULL;
    // Release trial widgets while their local bindings are still valid.
    menu_pages_clear(&c->pages,c->detail_group);
    if (b->start_row) lv_group_focus_obj(b->start_row);
    lv_obj_t *first=lv_group_get_focused(c->detail_group);
    if (first) lv_group_focus_obj(first);
    app_input_set_group(&c->app->ui.input,c->detail_group);
    menu_timing=b->saved;
    menu_timing.pending=false;
}

void menu_benchmark_destroy(settings_controller_t *c) {
    benchmark_t *b=c->benchmark;
    if (!b) return;
    if (b->timer) lv_timer_del(b->timer);
    if (menu_trial==&b->options) {
        menu_trial=NULL;
        menu_timing=b->saved;
        menu_timing.pending=false;
    }
    app_input_remove_modal_group(&c->app->ui.input,b->modal);
    lv_group_remove_all_objs(b->modal);
    if (b->cover) lv_obj_del(b->cover);
    lv_group_del(b->modal);
    c->benchmark=NULL;
    lv_mem_free(b);
}

static void close_test(lv_event_t *e) {
    benchmark_t *b=lv_event_get_user_data(e);
    if (!b->done) restore(b);
    menu_benchmark_destroy(b->c);
}

static void finish(benchmark_t *b) {
    lv_timer_del(b->timer);
    b->timer=NULL;
    restore(b);
    b->done=true;
    lv_obj_set_style_bg_opa(b->cover,LV_OPA_COVER,0);
    lv_obj_align(b->progress,LV_ALIGN_CENTER,0,-LV_DPX(30));
    lv_label_set_text_static(b->button,"Close");
    char report[1600];
    int winner=menu_winner(b->results,b->rounds);
    int pos=SDL_snprintf(report,sizeof(report),"UI Benchmark   |   %s%s\n\n",
        winner>=0 ? "Suggested profile: " : "",
        winner>=0 ? menu_profile_name(winner) : b->rounds==1 ? "Current settings" :
        winner==-2 ? "Similar results" : "Incomplete comparison. Repeat this test.");
    for (int i=0;i<b->rounds;i++) {
        menu_result_t *r=&b->results[i];
        double n=r->count ? r->count : 1;
        char rss[32]="n/a";
        if (r->rss_change!=INT32_MIN) SDL_snprintf(rss,sizeof(rss),"%+.1f MiB",r->rss_change/1024.);
        pos+=SDL_snprintf(report+pos,sizeof(report)-pos,
            "%s    Avg %.1f    P95 %u    Max %u ms    |    %u frames    %u missed    %u errors\n"
            "Idle CPU %.1f%%    RSS %s    |    Work %.1f    Layout %.1f    Present path %.1f ms    |    %u cache hits\n\n",
            b->rounds==1 ? "Current" : menu_profile_name(i), r->total/n,menu_p95(r),r->peak,
            r->count,r->missing,r->incorrect,r->idle_cpu,rss,r->work_us/(1000*n),r->layout_us/(1000*n),
            r->render_us/(1000*n),r->hits);
    }
    SDL_snprintf(report+pos,sizeof(report)-pos,
        "Simulated action to frame submission. Lowest P95 wins, then lowest mean. Panel and remote delay excluded.\n"
        "Idle CPU uses one core as 100%%. RSS is memory change during the run. Your profile has not changed.");
    lv_label_set_text(b->progress,report);
}

static void begin_round(benchmark_t *b) {
    settings_controller_t *c=b->c;
    b->options=app_configuration->lab;
    if (b->rounds==4) menu_apply_profile(&b->options,b->run);
    menu_trial=&b->options;
    nav_style(c);
    b->step=0;
    b->waiting=false;
    c->invalidate_pages=true;
    c->navigation.started=false;
    menu_pages_clear(&c->pages,c->detail_group);
    select_row(b,lv_obj_get_child(c->nav,0),false);
    b->hits=menu_timing.hits;
    b->built=menu_timing.builds;
    lv_label_set_text_fmt(b->progress,"UI Benchmark   %d / %d    %s   |   Measuring idle CPU",
                          b->run+1,b->rounds,b->rounds==4?menu_profile_name(b->run):"Current");
    b->idle_ms=SDL_GetTicks();
    b->cpu_start=clock();
    b->baseline=memory_kib();
    lv_timer_set_period(b->timer,1100);
}

// Walk every Settings row, revisit the same two pages, simulate a held
// arrow, then alternate Lab focus/taps and open/close a real dropdown.
static void perform(benchmark_t *b) {
    settings_controller_t *c=b->c;
    int step=b->step, rows=(int)lv_obj_get_child_cnt(c->nav);
    menu_result_t *r=&b->results[b->run];
    if (step<b->nav_steps) {
        int k=step%32;
        if (k<rows) select_row(b,lv_obj_get_child(c->nav,k),false);
        else if (k<20) select_row(b,lv_obj_get_child(c->nav,k%2 ? 0:2),false);
        else select_row(b,lv_obj_get_child(c->nav,(k-20)%rows),true);
    } else {
        int k=step-b->nav_steps;
        if (k==0) select_row(b,row_for(b,&settings_pane_lab_cls),false);
        else if (k<=16) {
            lv_fragment_t *pane=c->pages.active;
            if (!pane || pane->cls!=&settings_pane_lab_cls) { r->incorrect++; return; }
            lv_obj_t *tile=lv_group_get_focused(c->detail_group);
            if (!tile || !lv_obj_has_class(tile,&lv_btn_class)) { r->incorrect++; return; }
            if (k<=8) {
                static const uint32_t keys[]={LV_KEY_DOWN,LV_KEY_DOWN,LV_KEY_DOWN,LV_KEY_RIGHT,
                    LV_KEY_UP,LV_KEY_UP,LV_KEY_UP,LV_KEY_LEFT};
                if (!settings_lab_move(pane,tile,keys[k-1]) || tile==lv_group_get_focused(c->detail_group))
                    r->incorrect++;
            } else {
                // Only point at detached UI settings in menu_trial. Never
                // click a real host control or send a touchscreen event.
                if (k%2) lv_group_focus_next(c->detail_group);
                tile=lv_group_get_focused(c->detail_group);
                if (tile && lv_obj_has_class(tile,&lv_btn_class)) lv_event_send(tile,LV_EVENT_CLICKED,NULL);
                else r->incorrect++;
            }
        } else if (k==17) select_row(b,row_for(b,&settings_pane_recover_cls),false);
        else {
            lv_obj_t *view=c->pages.active ? c->pages.active->obj : NULL;
            lv_obj_t *dd=NULL;
            for (unsigned i=0;view && i<lv_obj_get_child_cnt(view);i++) {
                lv_obj_t *o=lv_obj_get_child(view,i);
                if (lv_obj_has_class(o,&lv_dropdown_class)) {dd=o;break;}
            }
            if (!dd) { r->incorrect++; return; }
            if (k==18 || k==22) {
                lv_group_focus_obj(dd);
                lv_group_send_data(c->detail_group,LV_KEY_DOWN);
                if (lv_dropdown_is_open(dd) || lv_group_get_focused(c->detail_group)==dd) ++r->incorrect;
                return;
            }
            if (k==19 || k==23) {
                lv_group_focus_obj(dd);
                return;
            }
            if (k%2==0) { lv_group_focus_obj(dd); lv_dropdown_open(dd); }
            else lv_dropdown_close(dd);
            if (lv_dropdown_is_open(dd)!=(k%2==0)) ++r->incorrect;
        }
    }
}

static void tick(lv_timer_t *timer) {
    benchmark_t *b=timer->user_data;
    settings_controller_t *c=b->c;
    if (!c->base.obj || c->app->session || c->mini) {
        restore(b);
        menu_benchmark_destroy(c);
        return;
    }
    if (!menu_trial) { begin_round(b); return; }
    menu_result_t *r=&b->results[b->run];
    if (b->waiting) {
        if (menu_timing.trial_pending) {
            if (SDL_GetTicks()-b->start_ms<500) return;
            r->missing++;
        } else {
            menu_sample(r,menu_timing.trial_frame_ms-b->start_ms);
            r->render_us+=menu_timing.trial_render_us;
        }
        b->waiting=false;
    }
    if (b->step==0) {
        unsigned dt=SDL_GetTicks()-b->idle_ms;
        r->idle_cpu=dt ? 100000.*(clock()-b->cpu_start)/(CLOCKS_PER_SEC*(double)dt) : 0;
    }
    if (b->step==b->nav_steps+26) {
        r->hits=menu_timing.hits-b->hits;
        r->built=menu_timing.builds-b->built;
        int mem=memory_kib();
        r->rss_change=mem<0 || b->baseline<0 ? INT32_MIN : mem-b->baseline;
        if (b->run+1>=b->rounds) {finish(b);return;}
        ++b->run;
        begin_round(b);
        return;
    }
    lv_timer_set_period(timer,b->step<b->nav_steps && b->step%32>=20 ? 100:42);
    lv_label_set_text_fmt(b->progress,"UI Benchmark   %d / %d    %s   |   Step %d / %d",
        b->run+1,b->rounds,b->rounds==4?menu_profile_name(b->run):"Current",b->step+1,b->nav_steps+26);
    lv_disp_trig_activity(c->app->ui.disp);
    menu_timing.trial_pending=true;
    b->start_ms=SDL_GetTicks();
    uint64_t t=micros();
    perform(b);
    uint64_t draw=micros();
    lv_obj_update_layout(c->base.obj);
    r->work_us+=draw-t;
    r->layout_us+=micros()-draw;
    b->waiting=true;
    b->step++;
    if (c->app->ui.disp->refr_timer) lv_timer_ready(c->app->ui.disp->refr_timer);
}

void menu_benchmark_start(settings_controller_t *c,int test) {
    if (test<0 || test>3 || c->app->session || c->mini || c->benchmark || menu_trial) return;
    benchmark_t *b=lv_mem_alloc(sizeof(*b));
    if (!b) return;
    lv_memset_00(b,sizeof(*b));
    c->benchmark=b;
    b->c=c;
    b->test=test;
    b->saved=menu_timing;
    b->start_row=row_for(b,&settings_pane_performance_cls);
    b->rounds=test==3 ? 4:1;
    b->nav_steps=test==0 ? 24:test==2 ? 320:100;
    b->cover=lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(b->cover);
    lv_obj_set_size(b->cover,LV_PCT(100),LV_PCT(100));
    lv_obj_set_style_bg_color(b->cover,lv_color_hex(0x0a232c),0);
    lv_obj_set_style_bg_opa(b->cover,LV_OPA_20,0);
    lv_obj_clear_flag(b->cover,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(b->cover,LV_OBJ_FLAG_CLICKABLE);
    b->progress=lv_label_create(b->cover);
    lv_obj_set_width(b->progress,LV_PCT(96));
    lv_obj_set_style_text_align(b->progress,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_set_style_text_color(b->progress,lv_color_white(),0);
    lv_obj_set_style_text_font(b->progress,lv_theme_get_font_small(b->cover),0);
    lv_obj_set_style_bg_color(b->progress,lv_color_hex(0x0a232c),0);
    lv_obj_set_style_bg_opa(b->progress,LV_OPA_COVER,0);
    lv_obj_align(b->progress,LV_ALIGN_TOP_MID,0,LV_DPX(5));
    lv_label_set_text_static(b->progress,"Starting UI benchmark...");
    b->stop=lv_btn_create(b->cover);
    lv_obj_set_size(b->stop,LV_DPX(130),LV_DPX(42));
    lv_obj_align(b->stop,LV_ALIGN_BOTTOM_MID,0,-LV_DPX(8));
    b->button=lv_label_create(b->stop);
    lv_label_set_text_static(b->button,"Stop");
    lv_obj_center(b->button);
    b->modal=lv_group_create();
    lv_group_add_obj(b->modal,b->stop);
    app_input_set_group(&c->app->ui.input,c->nav_group);
    app_input_push_modal_group(&c->app->ui.input,b->modal);
    lv_obj_add_event_cb(b->stop,close_test,LV_EVENT_CANCEL,b);
    lv_obj_add_event_cb(b->stop,close_test,LV_EVENT_CLICKED,b);
    b->timer=lv_timer_create(tick,150,b);
    if (!b->timer) {
        app_input_set_group(&c->app->ui.input,c->detail_group);
        menu_benchmark_destroy(c);
    }
}
