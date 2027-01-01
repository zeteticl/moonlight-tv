#include "lab_log.h"
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"line %d: %s\n",__LINE__,#x); exit(1); } } while (0)

#ifdef _WIN32
#include <direct.h>
#include <process.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

static const char *path = "lab-stream.log";
static char buf[LAB_LOG_CAP + 1];

static void read_log(void) {
    FILE *f = fopen(path, "rb");
    CHECK(f);
    size_t size = fread(buf, 1, sizeof(buf), f);
    CHECK(size && size <= LAB_LOG_CAP && !ferror(f) && feof(f));
    buf[size] = 0;
    CHECK(!fclose(f));
#ifndef _WIN32
    struct stat st;
    CHECK(stat(path, &st) == 0 && (st.st_mode & 0777) == 0600);
#endif
}

static void send_one(lab_log_t *log, lab_window_t *w) {
    lab_log_sample(log, w, 1000, 2, 59, 900, 7300, -1, 5, 1);
}

int main(void) {
    // Never overwrite a pre-existing real log, even if run outside CTest.
#ifdef _WIN32
    char folder[64];
    snprintf(folder, sizeof(folder), "metrics-%d", _getpid());
    CHECK(!_mkdir(folder) && !_chdir(folder));
#else
    char folder[] = "metrics-XXXXXX";
    CHECK(mkdtemp(folder) && !chdir(folder));
#endif
    lab_log_t log = {0};
    lab_window_t w = {.arrivals=60, .bytes=3000000, .feed_us=900, .copy_us=240, .pauses=1, .retries=2,
                      .queued=true, .max_queue_us=4500, .cpu_pct=124, .rss_kib=56789, .temp_c=-1, .mhz=700};
    CHECK(lab_mbps(w.bytes,1000)==24 && lab_mbps(w.bytes,2000)==12 && !lab_mbps(1,0));
    char report[512];
    w.rust_details=true;
    w.assembly_max=1190;
    w.video_skipped=w.total[1]=2;
    w.driver_us=41800;
    w.pressure=2;
    w.target_fps=60; w.guard_60=true; w.received=60;
    w.fast_frames=45; w.over_budget=3; w.peak_handoff_us=17800;
    for (int mask = 0; mask < 8; ++mask) {
        lab_log_open(&log, ".", mask & 1, mask & 2, mask & 4, false, 1);
        CHECK(lab_log_active(&log) == !!mask && !log.file);
        send_one(&log,&w);
        CHECK(!log.file && !log.written);
        for (int i=1; i<20; ++i) {
            lab_log_pump(&log);
            send_one(&log,&w);
        }
        lab_log_close(&log);
        CHECK(!log.summary.failed && !lab_log_active(&log));
        if (!mask) {
            CHECK(!fopen(path, "rb"));
            continue;
        }
        read_log();
        CHECK(strstr(buf,"ML_END_V1 run=1 samples=20 skipped=0 drops=0"));
        CHECK(!!strstr(buf,"ML_BENCH_V1 duration_ms=1000 total=62 received=60 submitted=59 dropped=2") == !!(mask&1));
        CHECK(!!strstr(buf,"queued=1 max_wait_us=4500") == !!(mask&2));
        CHECK(!!strstr(buf,"mbps=24.000") == !!(mask&2));
        CHECK(!!strstr(buf,"ML_RUST_V1 assembly_max_us=1190 queue_full=0 skipped_video=2") == !!(mask&3));
        CHECK(!!strstr(buf,"ML_RUST_V2 driver_max_us=41800") == !!(mask&3));
        CHECK(!!strstr(buf,"ML_MEDIA_V1 client_formats=") == !!(mask&3));
        CHECK(!!strstr(buf,"ML_DIAG_V1 pressure=local") == !!(mask&3));
        CHECK(!!strstr(buf,"ML_FLOW_V1 guard=1 fps_target=60 duration_ms=1000 received=60 accepted=59 "
                           "borrowed=45 late=3 peak_handoff_us=17800") == !!(mask&3));
        CHECK(!!strstr(buf,"ML_PROCESS_V1 duration_ms=1000 cpu_pct=124.0 rss_kib=56789") == !!(mask&4));
        CHECK(!!strstr(buf,"ML_SENSOR_V1 zone0_c=-1 cpu0_mhz=700") == !!(mask&4));
    }
    lab_log_open(&log,".",true,true,true, false, 1);
    lab_log_close(&log);
    read_log();
    CHECK(strstr(buf,"ML_END_V1 run=1 samples=20"));
    lab_log_open(&log,".",false,true,false, false, 2);
    w.mode = 1;
    w.warmup = true;
    send_one(&log,&w);
    w.warmup = false;
    w.bytes = 250000;
    send_one(&log,&w);
    w.bytes = 175000;
    send_one(&log,&w);
    w.bytes = 25000;
    send_one(&log,&w);
    lab_log_close(&log);
    read_log();
    CHECK(strstr(buf,"ML_END_V1 run=1") && strstr(buf,"ML_SAMPLE_V1 run=2 mode=1 seq=1 elapsed_ms=1000 warmup=1"));
    CHECK(strstr(buf,"ML_DROP_V1 before_mbps=2.000 after_mbps=1.400"));
    CHECK(log.summary.drops==1 && log.summary.last_drop_ms==3000);
    lab_log_describe(&log.summary,"Queued",report,sizeof(report));
    CHECK(strstr(report,"Last at 3.0 s") && strstr(report,"Frame gaps: 2"));
    CHECK(!strstr(report,"App CPU") && !strstr(report,"RTT") && !strstr(report,"Zone 0"));
    lab_log_open(&log,".",true,true,true, false, 3);
    w.temp_c = 56;
    w.bytes = 3000000;
    send_one(&log,&w);
    w.bytes = 2100000;
    send_one(&log,&w);
    lab_log_close(&log);
    lab_log_describe(&log.summary,"Queued",report,sizeof(report));
    CHECK(strstr(report,"RTT 5 ms. App CPU 124%. Zone 0 56 C.") && strstr(report,"24.00 to 16.80"));
    lab_log_open(&log,".",true,true,true, false, 1);
    w.bytes = 3000000;
    for (unsigned i=0;i<LAB_LOG_QUEUE+4;++i) send_one(&log,&w);
    lab_log_pump(&log);
    w.bytes = 1000000;
    send_one(&log,&w);
    lab_log_close(&log);
    read_log();
    CHECK(log.summary.samples==LAB_LOG_QUEUE+1 && log.summary.skipped==4 && !log.summary.drops);
    CHECK(strstr(buf,"skipped=4") && !strstr(buf,"run=2"));
    lab_log_open(&log,".",true,true,true, false, 1);
    for (int i=0;i<4100;i++) {
        send_one(&log,&w);
        lab_log_pump(&log);
    }
    lab_log_close(&log);
    CHECK(!log.summary.failed && log.summary.rotations>=2);
    read_log();
    CHECK(!strncmp(buf,"ML_SAMPLE_V1 ",13) && !strstr(buf," seq=1 "));
    CHECK(strstr(buf,"seq=4100 ") && strstr(buf,"ML_END_V1 run=1 samples=4100"));
    lab_probe_t probe={0};
    lab_begin_rx(&probe,true);
    lab_packet(&probe,65535,1000);
    lab_packet(&probe,0,1100);
    lab_packet(&probe,2,30100);
    lab_packet(&probe,1,30200);
    lab_packet(&probe,2,30230);
    probe.expedite=true;
    lab_on_repair(&probe,1100,30130);
    for(int i=0;i<3;i++) CHECK(lab_drain_repair(&probe));
    CHECK(!lab_drain_repair(&probe));
    lab_rx_window_t rx=lab_take_rx(&probe);
    CHECK(rx.packets==5 && rx.holes==1 && rx.late==2);
    CHECK(rx.repaired==1 && rx.repair_span==29030 && rx.silence==29000);
    CHECK(lab_take_rx(&probe).packets==0);
    lab_begin_rx(&probe,true);
    lab_packet(&probe,101,500000);
    CHECK(!lab_take_rx(&probe).silence);
    lab_kernel_stamp(&probe,1000,1400);
    lab_kernel_stamp(&probe,934000,934180);
    lab_socket_drops(&probe,4);
    lab_rx_window_t stamped=lab_take_rx(&probe);
    CHECK(stamped.stamps==2 && stamped.kernel_gap==933000 && stamped.read_lag==400 && stamped.overflows==4);
    lab_kernel_stamp(&probe,935000,934001);
    lab_kernel_stamp(&probe,1245000,1245200);
    lab_socket_drops(&probe,4);
    stamped=lab_take_rx(&probe);
    CHECK(stamped.stamps==1 && !stamped.kernel_gap && !stamped.overflows);
    lab_clock_t burst={.last_ok=100000};
    for(unsigned i=0;i<4;i++) {
        CHECK(lab_resume_burst(&burst,1000000+i*100,60));
        burst.last_ok=1000000+i*100;
    }
    CHECK(!lab_resume_burst(&burst,1000500,60));
    lab_clock_t clock={0};
    lab_timing_t t={0};
    lab_accepted(&clock,&t,1,1000,2000,2200,2400,2700,0,500,60,UINT32_MAX-749);
    CHECK(!t.peak.gap);
    // Reset only the sample while retaining the last successful acceptance.
    t=(lab_timing_t){0};
    lab_accepted(&clock,&t,2,110000,114000,114800,114913,115096,44,400,60,750);
    CHECK(t.gaps33==1 && t.gaps50==1 && t.gaps100==1 && t.peak.gap==112396);
    CHECK(t.peak.frame_step==1 && t.peak.media_us==16667);
    CHECK(t.peak.arrival==109000 && t.peak.feed==183 && t.peak.queue==800);
    CHECK(t.peak.assembly==4000 && t.peak.prepare==113 && t.accepted_bytes==400);
    const unsigned intervals[]={33333,33334,50000,50001,100000,100001};
    for (unsigned i=0;i<6;i++)
        lab_accepted(&clock,&t,i+3,0,0,0,0,clock.last_ok+intervals[i],0,400,60,750);
    CHECK(t.gaps33==6 && t.gaps50==4 && t.gaps100==2 && t.saved==LAB_EVENTS);
    CHECK(t.peak.frame==2 && t.jitter_n==1);
    lab_log_open(&log,".",false,false,false,true,1);
    CHECK(lab_fec_candidate(5,1,2,1,80000));
    CHECK(!lab_fec_candidate(3,1,2,1,80000));
    CHECK(!lab_fec_candidate(5,1,2,0,80000));
    CHECK(!lab_fec_candidate(5,1,2,1,180000));
    CHECK(!lab_fec_candidate(UINT32_MAX,UINT32_MAX,5,1,0));
    lab_log_summary_t advice={.fec_advice=true,.valid_rx=5,.loss_windows=2};
    CHECK(lab_fec_target(&advice)==25);
    advice.blackouts=1;
    CHECK(lab_fec_target(&advice)==0);
    CHECK(t.late_arrivals==1);
    w.host_timing=w.fec_advice=true;
    w.trace=w.have_rx=true;
    w.rx=rx;
    w.timing=t;
    send_one(&log,&w);
    lab_log_close(&log);
    read_log();
    CHECK(strstr(buf,"ML_INGRESS_V1 packets=5") && strstr(buf,"peak_step=1 peak_media_us=16667"));
    CHECK(strstr(buf,"ML_PACKET_V1 packets=5 holes=1 late_or_repeat=2 silence_us=29000"));
    CHECK(strstr(buf,"ML_PATH_V1 last_frame=") && strstr(buf,"ML_FEC_V1 holes="));
    CHECK(strstr(buf,"ML_FRAME_V1 peak=1 frame=2 gap_us=112396"));
    CHECK(!strstr(buf,"ML_BENCH_V1") && !strstr(buf,"ML_PROCESS_V1"));
    lab_log_describe(&log.summary,"Queued",report,sizeof(report));
    CHECK(strstr(report,"Longest gap 112.4 ms") && strstr(report,"above 100 ms 2"));
    w.trace=w.have_rx=false;
    w.timing=(lab_timing_t){0};
    lab_log_open(&log,"./missing",true,true,true, false, 1);
    send_one(&log,&w);
    lab_log_pump(&log);
    CHECK(log.summary.failed && !lab_log_active(&log));
    lab_log_close(&log);
    lab_log_describe(&log.summary,"Direct",report,sizeof(report));
    CHECK(strstr(report,"incomplete"));
    CHECK(!remove(path));
#ifdef _WIN32
    CHECK(!_chdir("..") && !_rmdir(folder));
#else
    CHECK(!symlink("unrelated",path));
    lab_log_open(&log,".",true,true,true, false, 1);
    send_one(&log,&w);
    lab_log_close(&log);
    CHECK(log.summary.failed && access("unrelated",F_OK)!=0 && !unlink(path));
    CHECK(!chdir("..") && !rmdir(folder));
#endif
    return 0;
}
