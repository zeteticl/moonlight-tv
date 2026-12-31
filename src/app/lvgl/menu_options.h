#pragma once
#include "lab_options.h"
#include <stdint.h>

static inline const char *menu_profile_name(int i) {
    static const char *const names[]={"Original","Balanced","Performance","Ultra Performance"};
    return i>=0 && i<4 ? names[i] : "Custom";
}

static inline int menu_cache_limit(int level) {
    static const int sizes[]={0,1,3,5};
    return level>=0 && level<4 ? sizes[level] : 0;
}

// UI presets never change stream profiles, saved PCs, or diagnostic consent.
static inline void menu_apply_profile(lab_options_t *l, int mode) {
    if (mode<0 || mode>3) return;
    l->menu_mode=mode;
    l->fast_ui=mode>=2;
    l->instant_dropdown=mode>0;
    l->stall_recovery=mode>0;
    l->no_scroll_anim=mode>=2;
    l->reduce_text=mode>0;
    l->dynamic_poll=mode>0;
    l->merge_updates=mode>0;
    l->lightweight=mode>=2;
    l->page_cache=mode==3 ? 2 : (mode>0 ? 1 : 0);
}

static inline bool menu_custom(const lab_options_t *l) {
    lab_options_t p=*l;
    menu_apply_profile(&p,l->menu_mode);
    return p.fast_ui!=l->fast_ui || p.instant_dropdown!=l->instant_dropdown ||
           p.stall_recovery!=l->stall_recovery || p.no_scroll_anim!=l->no_scroll_anim ||
           p.reduce_text!=l->reduce_text || p.dynamic_poll!=l->dynamic_poll ||
           p.merge_updates!=l->merge_updates || p.lightweight!=l->lightweight ||
           p.page_cache!=l->page_cache;
}

static inline bool menu_old_repeat(uint32_t now, uint32_t timestamp, bool repeat) {
    return repeat && (int32_t)(now-timestamp)>100;
}
