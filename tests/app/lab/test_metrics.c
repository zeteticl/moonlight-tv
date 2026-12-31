#include "lab_log.h"
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"line %d: %s\n",__LINE__,#x); exit(1); } } while (0)
int main(void) {
    lab_log_t log = {0};
    lab_window_t w = {.arrivals=60, .bytes=3000000, .feed_us=900, .copy_us=240, .pauses=1, .retries=2};
    w.queued = true;
    w.max_queue_us = 4500;
    CHECK(lab_mbps(w.bytes,1000)==24 && lab_mbps(w.bytes,2000)==12 && !lab_mbps(1,0));
    for (int mask = 0; mask < 8; ++mask) {
        lab_log_open(&log, ".", mask & 1, mask & 2, mask & 4);
        CHECK(!!log.file == !!mask);
        for (int i=0; i<20; ++i) lab_log_sample(&log,&w,1000,2,59,900,7300,-1,5,1);
        if (mask) {
            CHECK(log.written > 0 && log.written < 16384);
            log.written = 1024 * 1024 - 1;
            lab_log_sample(&log,&w,1000,2,59,900,7300,-1,5,1);
            CHECK(!log.file);
        }
        lab_log_close(&log);
        if (!mask) continue;
        FILE *f = fopen("lab-stream.log","rb");
        CHECK(f);
        char buf[16384] = {0};
        CHECK(fread(buf,1,sizeof(buf)-1,f)>0);
        fclose(f);
        CHECK(!!strstr(buf,"ML_BENCH_V1 duration_ms=1000 total=62 received=60 submitted=59 dropped=2") == !!(mask&1));
        CHECK(!!strstr(buf,"queued=1 max_wait_us=4500") == !!(mask&2));
        CHECK(!!strstr(buf,"mbps=24.000") == !!(mask&2));
        CHECK(!!strstr(buf,"ML_PROCESS_V1") == !!(mask&4));
    }
    return 0;
}
