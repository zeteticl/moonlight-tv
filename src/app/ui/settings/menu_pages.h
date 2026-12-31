#pragma once
#include <lvgl.h>
#include "lvgl/menu_options.h"

// One owner per fragment. Only visible controls belong to the input group.
// Release all detached fragments before the owning Settings window disappears.
typedef struct {
    lv_fragment_t *active, *recent[5];
    int count;
} menu_pages_t;

static inline void menu_pages_trim(menu_pages_t *p, int n) {
    while (p->count > n) {
        lv_fragment_t *old=p->recent[--p->count];
        p->recent[p->count]=NULL;
        lv_fragment_del(old);
    }
}

static inline void menu_pages_clear(menu_pages_t *p, lv_group_t *group) {
    if (group) lv_group_remove_all_objs(group);
    menu_pages_trim(p,0);
    if (p->active) lv_fragment_del(p->active);
    p->active=NULL;
}

static inline void menu_restore_group(lv_obj_t *view, lv_group_t *group) {
    for (unsigned i=0;i<lv_obj_get_child_cnt(view);i++) {
        lv_obj_t *child=lv_obj_get_child(view,i);
        if (lv_obj_is_group_def(child)) lv_group_add_obj(group,child);
        else if (lv_obj_get_child_cnt(child)) menu_restore_group(child,group);
    }
}

static inline bool menu_pages_show(menu_pages_t *p, lv_obj_t *container, lv_group_t *group,
                                   const lv_fragment_class_t *cls, void *args, int level, bool keep) {
    if (p->active && p->active->cls==cls) return true;
    int limit=menu_cache_limit(level);
    menu_pages_trim(p,limit);
    lv_fragment_t *hit=NULL;
    for (int i=0;i<p->count;i++) {
        if (p->recent[i]->cls!=cls) continue;
        hit=p->recent[i];
        --p->count;
        for (;i<p->count;i++) p->recent[i]=p->recent[i+1];
        p->recent[p->count]=NULL;
        break;
    }
    if (p->active) {
        lv_group_remove_all_objs(group);
        if (limit && keep) {
            menu_pages_trim(p,limit-1);
            lv_obj_add_flag(p->active->obj,LV_OBJ_FLAG_HIDDEN);
            for (int i=p->count;i>0;--i) p->recent[i]=p->recent[i-1];
            p->recent[0]=p->active;
            p->count++;
        } else lv_fragment_del(p->active);
    }
    if (hit) {
        p->active=hit;
        lv_obj_clear_flag(hit->obj,LV_OBJ_FLAG_HIDDEN);
        menu_restore_group(hit->obj,group);
    } else {
        p->active=lv_fragment_create(cls,args);
        lv_fragment_create_obj(p->active,container);
    }
    lv_obj_scroll_to_y(container,0,LV_ANIM_OFF);
    lv_obj_t *focused=lv_group_get_focused(group);
    if (focused) lv_event_send(focused,LV_EVENT_DEFOCUSED,NULL);
    return hit!=NULL;
}
