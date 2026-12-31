#include <stdlib.h>
#include <stdio.h>
#include "input/screen_touch.h"
#include "lvgl/ui_timing.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d failed: %s\n",__LINE__, #x); exit(1); } } while (0)

int main(void) {
    screen_touch_t t = {0};
    CHECK(screen_pixel(-0.1f, 1920)==0 && screen_pixel(1, 1920)==1919);
    CHECK(screen_pixel(0.5f, 1080)==540 && screen_pixel(2, 1080)==1079);
    CHECK(screen_pixel(1, 0)==0 && screen_pixel(1, 1)==0);
    for (int n=0; n<10000; n++) {
        CHECK(screen_contact(&t,1,1,n,SCREEN_DOWN)==0);
        CHECK(screen_contact(&t,1,1,n,SCREEN_DOWN)<0);
        CHECK(screen_contact(&t,1,2,n,SCREEN_DOWN)<0);
        CHECK(screen_contact(&t,1,2,n,SCREEN_UP)<0);
        CHECK(screen_contact(&t,1,1,n,SCREEN_MOVE)==0);
        CHECK(screen_contact(&t,1,1,n,SCREEN_UP)==0);
        CHECK(screen_contact(&t,1,1,n,SCREEN_UP)<0);
    }
    for (int i=0; i<SCREEN_CONTACTS; i++)
        CHECK(screen_contact(&t,10,0,((int64_t)i<<32)+42,SCREEN_DOWN)==i);
    CHECK(screen_contact(&t,10,0,99,SCREEN_DOWN)<0);
    CHECK(screen_contact(&t,10,0,42,SCREEN_UP)==0);
    CHECK(screen_contact(&t,10,0,99,SCREEN_DOWN)==0);
    t = (screen_touch_t){0};
    CHECK(screen_contact(&t,1,0,99,SCREEN_MOVE)<0);
    ui_timing_t timings={0};
    unsigned peak;
    timings.trial_pending=true;
    timings.copy_us=34;
    ui_trial_frame(&timings,100);
    ui_trial_frame(&timings,129);
    CHECK(timings.trial_frame_ms==100 && timings.trial_render_us==34 && !timings.trial_pending);
    ui_timing_start(&timings, UINT32_MAX-5);
    ui_timing_present(&timings, 4);
    CHECK(ui_timing_average(&timings,&peak)==10 && peak==10);
    ui_timing_start(&timings, 4);
    ui_timing_present(&timings, 4000);
    CHECK(timings.count==2 && timings.late==1 && ui_timing_p95(&timings)==3996);
    ui_timing_start(&timings,4100);
    ui_timing_start(&timings,4150);
    ui_timing_present(&timings,4200);
    CHECK(timings.merged==1 && timings.samples[2]==100);
    for (unsigned i=0; i<100; i++) {
        ui_timing_start(&timings, 5000);
        ui_timing_present(&timings, 5000+i);
    }
    CHECK(timings.count==32 && ui_timing_average(&timings,&peak)==84 && peak==99 && ui_timing_p95(&timings)==98);
    puts("PASS contacts, range, cancellation, rollover, bounded timing history");
    return 0;
}
