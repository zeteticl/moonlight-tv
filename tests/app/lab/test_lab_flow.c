#include "lab_options.h"
#include "stream/video/lab_policy.h"
#include <stdlib.h>
#define CHECK(x) do { if (!(x)) {fprintf(stderr,"FAIL line %d %s\n",__LINE__,#x);exit(1);} } while (0)
#define SDL_AtomicLock(p) CHECK(++*(p)==1)
#define SDL_AtomicUnlock(p) CHECK(--*(p)==0)
enum { STREAMING_INTERRUPT_WATCHDOG=4097 };
static int previous_lock;
static lab_result_t comparisons[LAB_MODE_COUNT];
static bool report_pending, comparison_finished;
static uint32_t comparison_host;
static int comparison_game;
#include "comparison.inc"

int main(void) {
    lab_options_t opts={.rust_test=true,.test_seconds=15};
    lab_result_t runs[LAB_MODE_COUNT];
    lab_test_start(&opts,123,7);
    CHECK(opts.plan_len==9 && opts.plan[8]==8 && !lab_test_ready());
    for(int i=0;i<5;i++){
        lab_result_t *row=&comparisons[i];
        *row=(lab_result_t){.tested=true,.test_count=9,.fps=60,.width=1920,.height=1080,
             .target_kbps=20000,.submitted=900,.submit_us=900000+i*2000000,.codec="H264"};
        for(int j=0;j<15;j++) lab_record(row,1000,60,0,2400000,17,3);
    }
    lab_test_finish(LAB_RUST,-302,false);
    CHECK(lab_test_ready() && lab_test_completed(runs)==0 && !lab_test_ready());
    CHECK(lab_can_apply(runs) && runs[5].status==LAB_FAIL && runs[5].error==-302);
    CHECK(runs[6].status==LAB_SKIP && runs[4].submitted==900 && lab_test_completed(runs)<0);
    int audio=3;
    CHECK(lab_auto_engine(123,7,1920,1080,60,20000,0,3,true,&audio)==-1);
    lab_test_finish(4,0,false);
    CHECK(lab_auto_engine(123,7,1920,1080,60,20000,0,3,true,&audio)==0 && audio==0);
    CHECK(lab_auto_engine(125,7,1920,1080,60,20000,0,3,true,&audio)==-1);
    CHECK(lab_auto_engine(123,8,1920,1080,60,20000,0,3,true,&audio)==-1);
    CHECK(lab_auto_engine(123,7,1280,720,60,20000,0,3,true,&audio)==-1);
    CHECK(lab_auto_engine(123,7,1920,1080,60,10000,0,3,true,&audio)==-1);
    CHECK(lab_auto_engine(123,7,1920,1080,60,20000,0,1,true,&audio)==-1);
    opts.suite=1;
    lab_test_start(&opts,123,7);
    CHECK(opts.plan_len==2 && opts.plan[0]==0 && opts.plan[1]==1 && opts.test_seconds==900);
    lab_test_mark(0,LAB_FAIL,-304);
    lab_test_finish(1,STREAMING_INTERRUPT_WATCHDOG,true);
    CHECK(lab_test_completed(runs)==0 && !lab_can_apply(runs));
    CHECK(runs[1].status==LAB_TIMEOUT && runs[0].status==LAB_FAIL);
    lab_test_start(&opts,123,7);
    CHECK(!opts.plan_len && comparisons[1].status==LAB_TIMEOUT);
    opts.suite=2;opts.engine=LAB_RUST_ADAPT;opts.rust_test=false;
    lab_test_start(&opts,123,7);
    CHECK(opts.plan_len==1 && opts.plan[0]==7 && opts.test_seconds==1800);
    lab_test_finish(7,0,true);
    CHECK(lab_test_completed(runs)==0 && runs[7].status==LAB_CANCEL && !lab_can_apply(runs));
    opts.suite=3; opts.engine=LAB_LOW;
    lab_test_start(&opts,123,7);
    CHECK(opts.plan_len==1 && opts.plan[0]==LAB_LOW && opts.test_seconds==600);
    CHECK(!previous_lock);
    puts("PASS retained five C scores after Rust failure, finalists, timeout, cancel and stress plan");
    return 0;
}
