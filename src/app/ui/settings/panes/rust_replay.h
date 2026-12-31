#pragma once
#include <lvgl.h>
#include "pref_obj.h"

// Worker and UI never share an LVGL pointer. Only one replay can run at
// once. Closing Settings removes the poll timer and cancels remaining cases.
extern int ml_rs_replay(uint32_t scenario,uint32_t out[4]);

#ifdef LAB_REPLAY_TEST
#define REPLAY_WORKER(name) static int name(void *unused)
#else
#include <SDL.h>
#define REPLAY_WORKER(name) static int SDLCALL name(void *unused)
#endif

static SDL_atomic_t replay_running;
static SDL_atomic_t replay_abort;
static SDL_atomic_t replay_finished;
static SDL_atomic_t replay_error;
static uint32_t replay_cases[9][4];
static uint32_t replay_modes[9][3];
#ifndef LAB_REPLAY_TEST
extern int ml_rs_compare(uint32_t scenario,uint32_t out[4],uint32_t timeline[120][2],uint32_t rows[4][3]);
#endif

static bool replay_case(int i) {
    uint32_t times[120][2]={0},rows[4][3]={0};
    uint32_t *r=replay_cases[i];
#ifdef LAB_REPLAY_TEST
    if (ml_rs_replay(i,r)) return false;
    for(unsigned k=0;k<r[2];k++){times[k][0]=k*16667;times[k][1]=k%30==0;}
#else
    if (ml_rs_compare(i,r,times,rows)) return false;
#endif
    if (r[2]>120 || !r[2]) return false;
    for (int m=0;m<4;m++) for (int k=0;k<3;k++) replay_modes[5+m][k]+=rows[m][k];
    for (int m=0;m<5;m++) {
        lab_policy_t policy={0};
        uint32_t ready=0,*row=replay_modes[m];
        bool sync=false;
        for (unsigned j=0;j<r[2];j++) {
            uint32_t arrival=times[j][0];
            bool key=times[j][1]!=0;
            if (sync && !key) continue;
            sync=false;
            uint32_t now=ready>arrival?ready:arrival;
            unsigned pending=0;
            if (m!=LAB_DIRECT)
                while(j+pending+1<r[2] && times[j+pending+1][0]<=now) pending++;
            int delay=lab_schedule(&policy,m,60,pending,now,now-arrival,5000+now/1000,key);
            if(delay<0){sync=true;row[2]++;continue;}
            policy.last_submit=now+delay*1000;
            row[0]++;row[1]+=(uint32_t)policy.last_submit-arrival;
            ready=(uint32_t)policy.last_submit+(j==59?85000:3000);
        }
    }
    return true;
}

REPLAY_WORKER(replay_worker) {
    (void)unused;
    memset(replay_modes,0,sizeof(replay_modes));
    for (int i=0;i<9 && !SDL_AtomicGet(&replay_abort);i++) {
        if (!replay_case(i)) {
            SDL_AtomicSet(&replay_error,1);
            break;
        }
        SDL_AtomicSet(&replay_finished,i+1);
    }
    SDL_AtomicSet(&replay_running,0);
    return 0;
}

static void replay_poll(lv_timer_t *timer) {
    lv_obj_t *label=timer->user_data;
    if (SDL_AtomicGet(&replay_running)) return;
    lv_timer_pause(timer);
    if (SDL_AtomicGet(&replay_error) || SDL_AtomicGet(&replay_finished)!=9) {
        lv_label_set_text(label,"Replay did not finish. Press Run again. No PC settings changed.");
        return;
    }
    static const char *names[]={"Clean","1% loss","3% loss","5% loss","5 ms jitter",
                                "20 ms jitter","Reordered","3 frames lost","18 frames lost"};
    char text[1760];
    size_t n=0;
    for(int i=0;i<9;i++) {
        uint32_t *v=replay_modes[i];
        int len=snprintf(text+n,sizeof(text)-n,"%s   %u/1080 sent   %.2f ms mean wait   %u resets\n",
                         lab_engine_name(i),v[0],v[0]?v[1]/(1000.*v[0]):0.,v[2]);
        if(len<0 || (size_t)len>=sizeof(text)-n) break;
        n+=(size_t)len;
    }
    for (int i=0;i<9;i++) {
        const uint32_t *r=replay_cases[i];
        int len=snprintf(text+n,sizeof(text)-n,"%s   %u/120 frames, %u/%u packets removed, %u refreshes%s",
                         names[i],r[2],r[1],r[0],r[3],i==8?"":"\n");
        if (len<0 || (size_t)len>=sizeof(text)-n) break;
        n+=(size_t)len;
    }
    lv_label_set_text(label,text);
}

static void replay_clicked(lv_event_t *e) {
    lv_timer_t *timer=lv_event_get_user_data(e);
    if (!SDL_AtomicCAS(&replay_running,0,1)) return;
    SDL_AtomicSet(&replay_finished,0);
    SDL_AtomicSet(&replay_abort,0);
    SDL_AtomicSet(&replay_error,0);
    lv_label_set_text(timer->user_data,"Testing nine simulated packet traces...");
    lv_timer_resume(timer);
    lv_timer_reset(timer);
#ifdef LAB_REPLAY_TEST
    replay_worker(NULL);
#else
    SDL_Thread *thread=SDL_CreateThread(replay_worker,"RustReplay",NULL);
    if (thread) SDL_DetachThread(thread);
    else {
        SDL_AtomicSet(&replay_error,1);
        SDL_AtomicSet(&replay_running,0);
    }
#endif
}
static void replay_delete(lv_event_t *e) {
    lv_timer_t *timer=lv_event_get_user_data(e);
    SDL_AtomicSet(&replay_abort,1);
    lv_timer_del(timer);
}
static void replay_controls(lv_obj_t *view) {
    pref_header(view,"Offline mode comparison");
    pref_desc_label(view,"All nine video policies use the same Rust receiver traces. This simulates queues. It cannot measure Wi-Fi, either live connection or display lag.",false);
    lv_obj_t *btn=lv_btn_create(view);
    lv_obj_set_width(btn,LV_PCT(100));
    lv_obj_t *caption=lv_label_create(btn);
    lv_label_set_text_static(caption,"Run offline network test");
    lv_obj_center(caption);
    lv_obj_t *label=pref_desc_label(view,"Nine cases of 120 frames at 60 FPS. Simulated feed takes 3 ms, rising to 85 ms on frame 60. Resets wait for the next keyframe.",true);
    lv_timer_t *timer=lv_timer_create(replay_poll,125,label);
    if (!timer) {
        lv_obj_add_state(btn,LV_STATE_DISABLED);
        lv_label_set_text(label,"Close Settings and try again to free memory.");
        return;
    }
    lv_timer_pause(timer);
    lv_obj_add_event_cb(btn,replay_clicked,LV_EVENT_CLICKED,timer);
    lv_obj_add_event_cb(label,replay_delete,LV_EVENT_DELETE,timer);
}
#undef REPLAY_WORKER
