#include <stdlib.h>
#include "lvgl/menu_options.h"
#include "ui/settings/menu_bench_stats.h"
#include "stream/video/lab_policy.h"
#include "stream/video/lab_timing.h"
#include "input/lab_touch.h"
#include "lab_profiles.h"
#include "stream_preset.h"
#include "input/lab_motion.h"
#define CHECK(x) do {if (!(x)) {fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);return 1;}} while(0)

int main(void) {
    CHECK(!lab_burst_due(219,true,false,1200,0));
    CHECK(lab_burst_due(220,true,false,1200,0));
    CHECK(!lab_burst_due(400,false,false,1300,0));
    CHECK(!lab_burst_due(749,true,true,1400,0));
    CHECK(!lab_burst_due(500,true,false,1199,0));
    CHECK(!lab_burst_due(500,true,false,1500,1));
    CHECK(!lab_burst_due(750,true,false,1600,0));
    CHECK(!lab_burst_due(UINT32_MAX,true,false,1500,0));
    lab_clock_t gap_clock={.last_ok=100000};
    CHECK(!lab_burst_drain(&gap_clock,200000,60));
    CHECK(lab_burst_drain(&gap_clock,200001,60));
    gap_clock.last_ok=200001;
    for(int k=1;k<8;k++) CHECK(lab_burst_drain(&gap_clock,201000+k*1000,60));
    CHECK(!lab_burst_drain(&gap_clock,210000,60));
    CHECK(!lab_burst_drain(&gap_clock,910000,0));
    lab_options_t manual={.recommended=true,.auto_engine=true,.profile=4};
    lab_select_manual(&manual,LAB_ADAPT);
    CHECK(!manual.auto_engine && !manual.recommended && !manual.profile && manual.engine==LAB_ADAPT);
    lab_policy_t tuned={.last_submit=100000,.last_arrival=100000,.adaptive_slack=true,.smart_rate=true};
    lab_slack(&tuned,116667,60);
    CHECK(lab_schedule(&tuned,LAB_SMOOTH,60,0,110000,0,9000,false)==1);
    lab_slack(&tuned,133000,60);
    CHECK(lab_schedule(&tuned,LAB_SMOOTH,60,0,110000,0,9000,false)==2);
    CHECK(lab_schedule(&tuned,LAB_SMOOTH,60,0,110000,0,9000,true)==0);
    tuned.no_pacing=true;
    CHECK(lab_schedule(&tuned,LAB_SMOOTH,60,0,110000,0,9000,false)==0);
    CHECK(lab_watchdog_ms(true,false)==2500 && lab_watchdog_ms(true,true)==750);
    CHECK(lab_watchdog_ms(false,true)==2500);
    CHECK(!lab_request_refresh(749,true,true,0) && lab_request_refresh(750,true,true,0));
    CHECK(!lab_request_refresh(2400,true,true,1) && lab_request_refresh(2500,true,true,1));
    CHECK(!lab_request_refresh(2700,true,true,2) && !lab_request_refresh(2600,false,true,1));
    CHECK(!lab_request_refresh(1000,true,false,0) && !lab_request_refresh(UINT32_MAX,true,true,0));
    for(int i=0;i<3;i++) CHECK(lab_next_rate(&tuned,20000,5000,20000,1,1,2,60,5,2)==(i==2?18000:20000));
    for(int i=0;i<2;i++) CHECK(lab_next_rate(&tuned,20000,5000,20000,1,1,6,60,5,2)==(i==1?16000:20000));
    // Drain a burst instead of invalidating an intact reference chain.
    lab_policy_t burst={.catchup=true};
    for (int i=0;i<6;i++)
        CHECK(lab_schedule(&burst,LAB_LOW,60,9-i,700000,160000-i*15000,8000,false)==0);
    CHECK(!burst.resets);
    for (int i=0;i<3;i++)
        CHECK(lab_schedule(&burst,LAB_LOW,60,5,900000,90000,9000,false)==(i==2?-1:0));
    lab_clock_t clock={.last_ok=1000};
    CHECK(lab_catchup(&clock,2,60,92000,0,0,true)==0);
    clock.last_ok=92000;
    CHECK(lab_catchup(&clock,2,60,95000,0,0,true)==0);
    CHECK(lab_catchup(&clock,2,60,108000,0,0,true)==2);
    CHECK(lab_catchup(&clock,2,60,192000,0,0,false)==2);
    lab_options_t saved = {.engine=LAB_SMOOTH, .profile=2, .rate_mode=2, .cap_mbps=15, .guard_60=false};
    ml_stream_defaults(&saved);
    CHECK(saved.stream_preset == ML_HIGH_QUALITY && saved.recommended);
    lab_options_t active = saved;
    ml_connection_apply(&active);
    CHECK(active.engine == LAB_LOW && active.guard_60 && !active.rate_mode && !active.profile);
    CHECK(active.cap_mbps == 15 && saved.engine == LAB_SMOOTH && !saved.guard_60);
    active = saved;
    active.auto_test = true;
    ml_connection_apply(&active);
    CHECK(active.engine == LAB_SMOOTH && active.profile == 2 && active.rate_mode == 2 && !active.guard_60);
    saved.recommended = false;
    ml_connection_apply(&saved);
    CHECK(saved.engine == LAB_SMOOTH && !saved.guard_60 && saved.profile == 2 && saved.rate_mode == 2);
    for (int id=0; id<ML_PRESET_COUNT; ++id) CHECK(ml_preset_parse(ml_preset_key(id)) == id);
    CHECK(ml_preset_parse("unknown") == ML_CUSTOM && ml_preset_parse(NULL) == ML_CUSTOM);
    CHECK(!ml_picture(-1,false) && !ml_picture(4,false) && !ml_picture(ML_CUSTOM,false));
    const ml_picture_t *high=ml_picture(ML_HIGH_QUALITY,false), *bal=ml_picture(ML_BALANCED,false);
    const ml_picture_t *low=ml_picture(ML_720P60,false);
    CHECK(ml_picture(ML_CUSTOM,true)==high && ml_picture(ML_720P60,true)==high);
    CHECK(high->width==1920 && high->height==1080 && high->fps==60 && high->kbps==20000 && high->hevc);
    CHECK(bal->width==1920 && bal->height==1080 && bal->fps==60 && bal->kbps==10000 && bal->hevc);
    CHECK(low->width==1280 && low->height==720 && low->fps==60 && low->kbps==10000 && !low->hevc);
    ml_picture_t capped=ml_limit_picture(*high,1280,720,30,8500);
    CHECK(capped.width==1280 && capped.height==720 && capped.fps==30 && capped.kbps==8500);
    capped=ml_limit_picture(*high,0,0,0,0);
    CHECK(capped.width==1920 && capped.height==1080 && capped.fps==60 && capped.kbps==20000);
    CHECK(!lab_retry_warmup(true,true,false,false,false,7999));
    CHECK(lab_retry_warmup(true,true,false,false,false,8000));
    CHECK(!lab_retry_warmup(false,true,false,false,false,8000));
    CHECK(!lab_retry_warmup(true,false,false,false,false,8000));
    CHECK(!lab_retry_warmup(true,true,true,false,false,8000));
    CHECK(!lab_retry_warmup(true,true,false,true,false,8000));
    CHECK(!lab_retry_warmup(true,true,false,false,true,8000));
    CHECK(!lab_retry_warmup(true,true,false,false,false,UINT32_MAX));
    lab_result_t paced={.fps=60,.submitted=600,.received=600,.seconds=10,.elapsed=10000};
    int smooth=lab_component(&paced,0);
    lab_handoff_window(&paced,1000,57,0,300);
    CHECK(!paced.slow_windows && paced.peak_handoff_us==300);
    lab_handoff_window(&paced,1010,57,2,22000);
    lab_handoff_window(&paced,0,0,1,45000);
    CHECK(paced.slow_windows==1 && paced.late==2 && paced.peak_handoff_us==22000);
    CHECK(lab_component(&paced,0)<smooth);
    CHECK(lab_component(&paced,2)==100);
    lab_result_t window={.fps=60};
    lab_record(&window,1000,60,0,1,17,1);
    lab_handoff_window(&window,1000,60,0,20);
    CHECK(window.lowest_submit_fps==60.f);
    lab_record(&window,1000,60,0,1,17,1);
    lab_handoff_window(&window,1000,0,0,0);
    lab_record(&window,1000,60,0,1,17,1);
    lab_handoff_window(&window,1000,60,0,20);
    CHECK(window.lowest_submit_fps==0 && window.slow_windows==1 && window.low==60.f);
    for (int mask=0;mask<4;mask++) {
        lab_axes_t a=lab_sweep(0,15,mask&1,mask&2,50,750,false);
        lab_axes_t b=lab_sweep(750,15,mask&1,mask&2,50,750,false);
        lab_axes_t c=lab_sweep(0,15,mask&1,mask&2,50,750,true);
        CHECK(a.left==((mask&1)?-16383:0) && a.right==((mask&2)?-16383:0));
        CHECK(a.left==-b.left && a.right==-b.right && c.left==b.left && c.right==b.right);
        CHECK(!lab_sweep(15000,15,true,true,75,750,false).left);
        CHECK(!lab_sweep(14000,15,true,true,75,1000,false).right);
    }
    lab_policy_t p={.last_submit=100000};
    int expect[LAB_MODE_COUNT]={0,0,2,0,5};
    for(int i=0;i<LAB_MODE_COUNT;i++) {
        CHECK(lab_schedule(&p,i,60,0,110000,150,9000,false)==expect[i]);
        CHECK(lab_schedule(&p,i,60,1,110000,150,9000,false)==0);
    }
    for(int i=0;i<3;i++)
        CHECK(lab_schedule(&p,LAB_LOW,60,3,130000,60000,9000,false)==(i==2?-1:0));
    for(int i=0;i<20;i++) CHECK(lab_schedule(&p,LAB_LOW,60,4,140000,75000,9100,false)==0);
    CHECK(lab_schedule(&p,LAB_LOW,60,4,150000,80000,14000,true)==0);
    CHECK(p.resets==1);
    uint64_t us=1234;
    lab_interval(&p,us,0);
    for (unsigned i=1;i<=100;i++) lab_interval(&p,us+=i*1000,5);
    CHECK(lab_percentile(&p,95)==95 && lab_percentile(&p,99)==99 && p.peak==5);
    lab_interval(&p,us+1000000,2);
    CHECK(lab_percentile(&p,100)==100);
    int rate=20000;
    for(int i=0;i<2;i++) rate=lab_next_rate(&p,rate,5000,20000,1,1,2,60,5,2);
    CHECK(rate==16000);
    for(int i=0;i<8;i++) rate=lab_next_rate(&p,rate,5000,20000,1,1,0,60,5,2);
    CHECK(rate==18000);
    for(int i=0;i<150;i++) rate=lab_next_rate(&p,rate,5000,20000,0,2,6,60,50,20);
    CHECK(rate==5000);
    for(int i=0;i<150;i++) rate=lab_next_rate(&p,rate,5000,20000,0,2,0,60,6,1);
    CHECK(rate==20000);
    lab_result_t run={.fps=60,.height=1080};
    lab_record(&run,1000,60,0,2500000,20,4);
    lab_record(&run,1000,56,4,2000000,28,8);
    char line[200];lab_summary(line,sizeof(line),LAB_ADAPT,&run);
    CHECK(strstr(line,"18.0 Mbps") && strstr(line,"58.0 FPS") && strstr(line,"RTT 6.0 ms"));
    lab_result_t suite[LAB_MODE_COUNT]={0};
    CHECK(lab_best(suite)==-1);
    for(int i=LAB_DIRECT;i>=0;i=lab_next_engine(i,true,false)) {
        CHECK(lab_next_engine(i,false,false)==-1 && lab_next_engine(i,true,true)==-1);
        lab_result_t *r=&suite[i];
        r->fps=60;
        for(int j=0;j<30;j++) {
            CHECK(!lab_finished(r,30));
            lab_record(r,1000,60,0,2200000,22,6);
            r->submitted+=60;
            r->submit_us+=60*1000*i;
        }
        CHECK(lab_finished(r,30));
        lab_test_line(line,sizeof(line),i,r);
        CHECK(strstr(line,"60.0 FPS"));
    }
    CHECK(lab_best(suite)==0 && lab_index(&suite[0])==100);
    suite[0].submitted=900;
    CHECK(lab_index(&suite[0])==50 && lab_best(suite)==1);
    for(int i=0;i<LAB_MODE_COUNT;i++) {
        suite[i].width=1920; suite[i].height=1080; suite[i].target_kbps=20000;
        strcpy(suite[i].codec,"HEVC");
    }
    CHECK(lab_validity(suite)==LAB_VALID);
    suite[3].motion_incomplete=true; CHECK(lab_validity(suite)==LAB_MOTION_STOPPED);
    suite[3].motion_incomplete=false; suite[3].target_kbps=15000;
    CHECK(lab_validity(suite)==LAB_CHANGED);
    suite[3].target_kbps=20000; suite[3].received=0;
    CHECK(lab_validity(suite)==LAB_MISSING);
    CHECK(lab_pressure(2,5,1,true,3,0,0)==2);
    CHECK(lab_pressure(2,5,1,false,3,2,1)==3);
    CHECK(lab_pressure(2,5,1,false,4,2,1)==1);
    CHECK(lab_pressure(0,65,14,true,0,0,0)==1);
    CHECK(lab_pressure(0,5,1,false,0,0,0)==0);
    lab_result_t partial[LAB_MODE_COUNT];
    for (int i=0;i<LAB_MODE_COUNT;i++) partial[i]=suite[1];
    for (int i=2;i<LAB_MODE_COUNT;i++) partial[i].status=LAB_SKIP;
    partial[2].status=LAB_TIMEOUT;
    partial[1].cpu_n=1; partial[1].cpu_sum=75;
    partial[0].decoder_n=1;partial[0].decoder_sum=5000;
    partial[1].rec_n=1;partial[1].rec_sum=300;
    partial[1].gaps=5;
    lab_rank(partial);
    CHECK(!partial[1].score_cpu && !partial[0].score_dec && !partial[1].score_rec);
    CHECK(lab_can_apply(partial) && lab_best(partial)==0);
    lab_result_t tied[LAB_MODE_COUNT];
    memcpy(tied,partial,sizeof(tied));
    tied[1]=tied[0];
    tied[0].slow_windows=1;
    int finalists[2];
    CHECK(lab_best(tied)==1 && lab_finalists(tied,LAB_MODE_COUNT,finalists)==2 &&
          finalists[0]==1 && finalists[1]==0);
    tied[0].slow_windows=0;
    tied[0].late=1;
    CHECK(lab_best(tied)==1);
    tied[0].late=0;
    tied[0].submit_us++;
    CHECK(lab_best(tied)==1);
    tied[0].submit_us--;
    CHECK(lab_best(tied)==0);
    partial[1].status=LAB_FAIL;
    CHECK(!lab_can_apply(partial));
    partial[1].status=LAB_SKIP;partial[2].status=LAB_SKIP;
    CHECK(lab_validity(partial)==LAB_VALID && !lab_can_apply(partial));
    partial[0].status=LAB_CANCEL;
    CHECK(lab_validity(partial)==LAB_MOTION_STOPPED);
    lab_options_t ui={.profile=3,.engine=2,.ui_overlay=true};
    menu_result_t reports[4]={0};
    for(int i=0;i<4;i++) {
        menu_apply_profile(&ui,i);
        CHECK(!menu_custom(&ui) && ui.engine==2 && ui.profile==3 && ui.ui_overlay);
        ui.fast_ui=!ui.fast_ui;
        CHECK(menu_custom(&ui));
        for(int j=99;j>=0;--j) menu_sample(reports+i,j+i*2);
    }
    CHECK(menu_cache_limit(3)==5 && menu_cache_limit(4)==0);
    CHECK(menu_old_repeat(50,UINT32_MAX-100,true) && !menu_old_repeat(80,0,true));
    CHECK(menu_p95(reports)==94 && menu_winner(reports,4)==0);
    reports[1]=reports[0]; CHECK(menu_winner(reports,4)==-2);
    reports[2].missing=1; CHECK(menu_winner(reports,4)==-1);
    CHECK(lab_next_engine(LAB_MODE_COUNT-1,true,false)==-1);
#ifdef ML_DUAL_CORE
    CHECK(lab_next_engine(LAB_SMOOTH,true,false)==LAB_RUST);
    CHECK(lab_test_count(true)==9 && lab_test_count(false)==5);
    CHECK(strcmp(lab_engine_name(8),"Rust Recovery")==0);
    suite[0].test_count=LAB_C_COUNT;
    CHECK(lab_result_count(suite)==5 && lab_best(suite)<LAB_RUST);
#endif
    CHECK(lab_index(&suite[4])<lab_index(&suite[1]));
    lab_slot_t slots[LAB_SLOTS]={0};
    for(int i=1;i<=20;i++) lab_remember(slots,1,i,2);
    CHECK(!lab_lookup(slots,1,8) && lab_lookup(slots,1,9)==2);
    lab_remember(slots,1,10,1);
    CHECK(lab_lookup(slots,1,10)==1 && slots[0].game==10 && !lab_lookup(slots,2,10));
    CHECK(lab_host_key("A-b")==lab_host_key("a-B"));
    for(int k=0;k<2;k++) for(int top=0;top<2;top++) for(int scale=0;scale<3;scale++) {
        int w=k?1080:1920,h=k?1920:1080;
        for(int i=0;i<9;i++) {
            lab_pad_t b=lab_pad(i,w,h,scale,top);
            CHECK(b.x>=0 && b.y>=0 && b.x+b.size<=w && b.y+b.size<=h);
            CHECK(lab_pad_hit(b.x+b.size/2,b.y+b.size/2,w,h,scale,top)==i);
        }
    }
    printf("PASS %d modes / benchmark scoring and cancellation / refresh limit / rates / percentiles / presets / pad\n", LAB_MODE_COUNT);
    return 0;
}
