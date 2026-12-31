#include "ui/settings/settings.controller.h"
#include "lvgl/lv_disp_drv_app.h"
#include "pref_obj.h"

typedef struct {
    lv_fragment_t base;
    settings_controller_t *owner;
    lv_obj_t *switches[8], *cache, *summary, *stats, *run[4];
    bool *flags[8];
    lv_obj_t *advanced[6];
} performance_pane_t;

static void init(lv_fragment_t *f,void *args) {
    ((performance_pane_t *)f)->owner=args;
}

static void status(performance_pane_t *p) {
    lab_options_t *l=&app_configuration->lab;
    for(int i=0;i<6;i++) if(p->advanced[i]) {
        if(l->ui_diagnostics) lv_obj_clear_flag(p->advanced[i],LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(p->advanced[i],LV_OBJ_FLAG_HIDDEN);
    }
    char text[512];
    SDL_snprintf(text,sizeof(text),"%s%s. %s Reopen Settings to refresh existing controls.",
        menu_profile_name(l->menu_mode),menu_custom(l) ? " (customized)" : "",
        l->menu_mode==3 ? "Cover downloads are off." : "Cover downloads are on.");
    lv_label_set_text(p->summary,text);
    unsigned peak,mean=ui_timing_average(&menu_timing,&peak);
    if (l->ui_diagnostics && !menu_timing.count) {
        lv_label_set_text_static(p->stats,"Press a direction key, then select Refresh readings to see response time.");
        return;
    }
    if (!l->ui_diagnostics) {
        lv_label_set_text_static(p->stats,"Turn on advanced diagnostics for page, input and rendering times.");
        return;
    }
    SDL_snprintf(text,sizeof(text),
        "UI avg / P95 / max   %u / %u / %u ms (%u samples)\n"
        "Held-key stalls %u   Shared frames %u   Discarded %u   Over 2 s %u\n"
        "Pages built %u   Cache hits %u   Last switch %.2f ms\n"
        "Last render %.2f ms (copy %.2f ms, present %.2f ms)   Merged redraws %u",
        mean,ui_timing_p95(&menu_timing),peak,menu_timing.count,menu_timing.stalls,
        menu_timing.merged,menu_timing.discarded,menu_timing.late,menu_timing.builds,
        menu_timing.hits,menu_timing.build_us/1000.,(menu_timing.copy_us+menu_timing.present_us)/1000.,menu_timing.copy_us/1000.,
        menu_timing.present_us/1000.,menu_timing.frames);
    lv_label_set_text(p->stats,text);
}

static void refresh(lv_event_t *e) {
    status(lv_event_get_user_data(e));
}

static void apply_profile(lv_event_t *e) {
    performance_pane_t *p=lv_event_get_user_data(e);
    lab_options_t *l=&app_configuration->lab;
    menu_apply_profile(l,l->menu_mode);
    for (int i=0;i<8;i++) {
        if (*p->flags[i]) lv_obj_add_state(p->switches[i],LV_STATE_CHECKED);
        else lv_obj_clear_state(p->switches[i],LV_STATE_CHECKED);
    }
    lv_dropdown_set_selected(p->cache,l->page_cache);
    status(p);
}

static lv_obj_t *action(lv_obj_t *view, const char *name,lv_event_cb_t cb,performance_pane_t *p) {
    lv_obj_t *btn=lv_btn_create(view);
    lv_obj_set_width(btn,LV_PCT(100));
    lv_obj_t *label=lv_label_create(btn);
    lv_label_set_text_static(label,name);
    lv_obj_center(label);
    lv_obj_add_event_cb(btn,cb,LV_EVENT_CLICKED,p);
    return btn;
}

static void run(lv_event_t *e) {
    performance_pane_t *p=lv_event_get_user_data(e);
    for (int i=0;i<4;i++) if (p->run[i]==lv_event_get_current_target(e)) {
        menu_benchmark_start(p->owner,i);
        return;
    }
}

static void reset(lv_event_t *e) {
    menu_timing=(ui_timing_t){0};
    status(lv_event_get_user_data(e));
}

static lv_obj_t *create(lv_fragment_t *f,lv_obj_t *parent) {
    performance_pane_t *p=(performance_pane_t *)f;
    lab_options_t *l=&app_configuration->lab;
    lv_obj_t *view=pref_pane_container(parent);
    lv_obj_set_flex_flow(view,LV_FLEX_FLOW_ROW_WRAP);
    pref_title_label(view,"UI profile");
    static const pref_dropdown_int_entry_t profiles[]={
        {"Original",0},{"Balanced",1},{"Performance",2},{"Ultra Performance",3}};
    lv_obj_t *profile=pref_dropdown_int(view,profiles,4,&l->menu_mode,NULL);
    lv_obj_set_width(profile,LV_PCT(100));
    lv_obj_add_event_cb(profile,apply_profile,LV_EVENT_VALUE_CHANGED,p);
    p->summary=pref_desc_label(view,"",false);
    pref_desc_label(view,"Choosing a profile resets the menu switches and cache below. Streaming settings stay unchanged. Ultra skips cover downloads.",false);
    pref_header(view,"UI Benchmark");
    if (!p->owner->mini) {
        static const char *names[]={"Quick test","Full test","Stress test","Compare four profiles"};
        for (int i=0;i<4;i++) p->run[i]=action(view,names[i],run,p);
        pref_desc_label(view,"Quick runs 50 steps, Full 126 and Stress 346. Compare runs 126 steps per profile.",false);
        pref_desc_label(view,"Watch the menu move on its own. Press Back or Stop to cancel. No PC input is sent. Compare tests each profile once without saving it.",false);
    } else pref_desc_label(view,"Use the wide Settings layout to run a UI benchmark.",false);
    pref_header(view,"Menu switches");
    static const char *labels[]={"Fast navigation","Instant dropdown navigation","Recover held arrows after a stall",
        "Disable focus scroll animations","Reduce repeated text updates","Dynamic input polling",
        "Merge redraws in the same loop","Lightweight game covers"};
    bool *flags[]={&l->fast_ui,&l->instant_dropdown,&l->stall_recovery,&l->no_scroll_anim,
                   &l->reduce_text,&l->dynamic_poll,&l->merge_updates,&l->lightweight};
    for (int i=0;i<8;i++) {
        p->flags[i]=flags[i];
        p->switches[i]=pref_checkbox(view,labels[i],flags[i],false);
        lv_obj_add_event_cb(p->switches[i],refresh,LV_EVENT_VALUE_CHANGED,p);
    }
    pref_title_label(view,"Settings page cache");
    static const pref_dropdown_int_entry_t levels[]={
        {"Off",0},{"Light - 1 previous page",1},{"Balanced - 3 previous pages",2},{"Aggressive - 5 previous pages",3}};
    p->cache=pref_dropdown_int(view,levels,4,&l->page_cache,NULL);
    lv_obj_set_width(p->cache,LV_PCT(100));
    lv_obj_add_event_cb(p->cache,refresh,LV_EVENT_VALUE_CHANGED,p);
    pref_desc_label(view,"Reuses recent pages until you change a setting or close Settings. Dynamic reports are rebuilt.",false);
    pref_header(view,"UI diagnostics");
    lv_obj_t *diag=pref_checkbox(view,"Advanced UI diagnostics",&l->ui_diagnostics,false);
    lv_obj_add_event_cb(diag,refresh,LV_EVENT_CLICKED,p);
    p->advanced[0]=pref_checkbox(view,"Show timing in the Settings header",&l->ui_overlay,false);
    p->advanced[1]=action(view,"Refresh readings",refresh,p);
    p->advanced[2]=action(view,"Reset readings",reset,p);
    p->advanced[3]=p->stats=pref_desc_label(view,"",true);
    p->advanced[4]=pref_desc_label(view,"Shared frames count extra inputs before the same frame. Discarded counts stale repeats and invalid timestamps. Times exclude the physical display.",true);
    p->advanced[5]=pref_desc_label(view,"The last 32 samples measure the first pending input to frame submission. P95 covers 95% of those samples. Panel delay is excluded. A held-key stall lasts at least 100 ms.",true);
    status(p);
    return view;
}

const lv_fragment_class_t settings_pane_performance_cls={
    .constructor_cb=init, .create_obj_cb=create, .instance_size=sizeof(performance_pane_t)
};
