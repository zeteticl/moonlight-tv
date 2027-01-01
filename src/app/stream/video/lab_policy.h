#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stdio.h>

enum {
    LAB_DIRECT, LAB_QUEUE, LAB_ADAPT, LAB_LOW, LAB_SMOOTH, LAB_C_COUNT,
    LAB_RUST = LAB_C_COUNT, LAB_RUST_LOW, LAB_RUST_ADAPT, LAB_RUST_RECOVERY,
#ifdef ML_DUAL_CORE
    LAB_MODE_COUNT
#else
    LAB_MODE_COUNT = LAB_C_COUNT
#endif
};
static inline int lab_test_count(bool rust) { return rust ? LAB_MODE_COUNT : LAB_C_COUNT; }
static inline const char *lab_engine_name(int mode) {
    static const char *const names[] = {"Direct", "Queued", "Adaptive", "Low delay", "Smooth",
        "Rust Standard", "Rust Low Delay", "Rust Adaptive", "Rust Recovery"};
    return names[mode >= 0 && mode < LAB_MODE_COUNT ? mode : 0];
}

typedef struct {
    uint64_t last_submit, last_arrival;
    uint32_t last_flush, early, backlog, histogram[101], intervals, peak, resets;
    int clean, poor;
    bool catchup, smart_rate, adaptive_slack, no_pacing;
    uint32_t jitter_us;
    int last_depth;
    uint64_t last_wait;
} lab_policy_t;

// Bounded slack on the decoder worker only. Receive callbacks never sleep.
// A refresh discards the dependency chain only via common-c's DR_NEED_IDR.
static inline int lab_schedule(lab_policy_t *p, int mode, int fps, int pending, uint64_t now,
                               uint64_t wait, uint32_t ticks, bool key) {
    if (mode < LAB_ADAPT || mode >= LAB_RUST || fps < 1 || fps > 240) return 0;
    int period = 1000000 / fps;
    int limit = mode == LAB_LOW ? 3 : mode == LAB_SMOOTH ? 10 : 6;
    // A burst can leave several old frames already draining at full speed.
    // Restarting the dependency chain here turns a short delay into an IDR wait.
    bool draining = p->catchup && pending < p->last_depth && wait < p->last_wait;
    p->last_depth = pending;
    p->last_wait = wait;
    if (!draining && pending >= limit && wait > (uint64_t)period * limit) p->backlog++;
    else p->backlog = 0;
    if (!key && p->backlog >= 3 && ticks - p->last_flush >= 4000) {
        p->last_flush = ticks;
        p->backlog = 0;
        p->resets++;
        return -1;
    }
    if (p->no_pacing || pending || wait > 2000 || !p->last_submit || mode == LAB_LOW || now <= p->last_submit) return 0;
    uint64_t elapsed = now - p->last_submit;
    if (elapsed >= (uint64_t)period) return 0;
    int early = (period - (int)elapsed) / 1000;
    int cap = mode == LAB_SMOOTH ? 5 : 2;
    if (mode == LAB_ADAPT && early < 3) return 0;
    if (p->adaptive_slack) {
        int budget=1+(int)(p->jitter_us/2000);
        if (cap>budget) cap=budget;
        if (key) return 0;
    }
    return early < cap ? early : cap;
}

// Estimate arrival jitter from timestamps, never decoder sleep or queue time.
static inline void lab_slack(lab_policy_t *p,uint64_t arrival,int fps) {
    if (!p->adaptive_slack || !p->last_arrival || fps<=0 || fps>240 || arrival<=p->last_arrival) return;
    uint64_t delta=arrival-p->last_arrival, period=1000000u/(unsigned)fps;
    uint64_t error=delta>period ? delta-period : period-delta;
    p->jitter_us=(p->jitter_us*7+(uint32_t)(error>32000?32000:error))/8;
}
static inline unsigned lab_watchdog_ms(bool early,bool started) {
    return early && started ? 750u : 2500u;
}
// A request in a blackout may not reach the host. Keep the original
// 2.5 s opportunity and bound retries until another frame is accepted.
static inline bool lab_request_refresh(uint32_t age,bool early,bool started,unsigned asked) {
    if (age>INT32_MAX || age>=8000) return false;
    if (!asked) return age>=lab_watchdog_ms(early,started);
    return early && started && asked==1 && age>=2500;
}
// While a stream is active, send a single early request after a sustained
// interruption. A global cooldown spans adjacent stalls. The normal
// watchdog still applies for a stall persisting beyond the first request.
static inline bool lab_burst_due(uint32_t age, bool started, bool tried,
                                 uint32_t since_request, unsigned watchdog_requests) {
    return started && !tried && !watchdog_requests && age >= 220 && age < 750 &&
           since_request >= 1200;
}
static inline void lab_interval(lab_policy_t *p, uint64_t arrival, int pending) {
    if (p->last_arrival && arrival > p->last_arrival) {
        uint64_t ms = (arrival - p->last_arrival + 500) / 1000;
        p->histogram[ms > 100 ? 100 : ms]++;
        p->intervals++;
    }
    if (arrival > p->last_arrival) p->last_arrival = arrival;
    if (pending > 0 && (uint32_t)pending > p->peak) p->peak = pending;
}
static inline unsigned lab_percentile(const lab_policy_t *p, unsigned pct) {
    if (!p->intervals) return 0;
    unsigned sum = 0;
    for (unsigned i = 0; i <= 100; i++) {
        sum += p->histogram[i];
        if (sum * 100 >= pct * p->intervals) return i;
    }
    return 100;
}

// A sequence gap can also come from a local queue flush. Require independent
// evidence before changing the host bitrate. 0=stable 1=network 2=local 3=unknown.
static inline int lab_pressure(unsigned gaps,unsigned rtt,unsigned variance,bool local,
                               unsigned missing,unsigned repaired,unsigned late) {
    if (rtt>45 && variance>12) return 1;
    if (local) return 2;
    if (gaps && (missing>repaired+late || (rtt && variance>12))) return 1;
    return gaps ? 3 : 0;
}
static inline int lab_next_rate(lab_policy_t *p, int current, int low, int high, int priority,
                                int recovery, unsigned gaps, unsigned count, unsigned rtt, unsigned variance) {
    if (high <= 0 || current <= 0 || high > 150000 || current > 150000) return current;
    if (low > high) low = high;
    int threshold = priority == 0 ? 1 : priority == 2 ? 4 : 2;
    bool bad = (count && (uint64_t)gaps * 100 >= (uint64_t)count * threshold) ||
               (rtt > 45 && variance > 12);
    p->poor = bad ? p->poor + 1 : 0;
    p->clean = !bad && !gaps && variance < 8 && rtt < 40 ? p->clean + 1 : 0;
    bool severe=count && (uint64_t)gaps*10 >= count;
    if (p->poor >= (p->smart_rate && !severe ? 3 : 2)) {
        p->poor = 0;
        int fraction = p->smart_rate && !severe ? 90 : 75 + 5 * priority;
        int next = current * fraction / 100;
        return next < low ? low : next;
    }
    if (p->clean >= (recovery == 0 ? 12 : recovery == 2 ? 4 : 8)) {
        p->clean = 0;
        int next = current + (high / 10 > 500 ? high / 10 : 500);
        return next > high ? high : next;
    }
    return current;
}

enum { LAB_COMPLETE, LAB_SKIP, LAB_FAIL, LAB_TIMEOUT, LAB_CANCEL, LAB_SHORT };
static inline const char *lab_status(int s) {
    const char *v[]={"Completed","Skipped","Failed","Timeout","Cancelled","Too few samples"};
    return v[s>=0 && s<6?s:5];
}
typedef struct {
    uint64_t ms, bytes, submitted, cpu, rss;
    unsigned cpu_n,rss_n,peak_sum,windows;
} lab_span_t;
typedef struct {
    unsigned seconds, received, gaps;
    int status, error, budget;
    unsigned cpu_n,decoder_n,rec_n,pauses,overflows,stalls;
    unsigned late, slow_windows, peak_handoff_us;
    unsigned gaps50, longest_us;
    uint64_t cpu_sum,decoder_sum,rec_sum,p99sum;
    int first_slow;
    lab_span_t start,end;
    bool tested,ranked,score_cpu,score_dec,score_rec,warmup_retried;
    int score;
    uint64_t elapsed, bytes, p95sum, rttsum;
    int width, height, fps;
    uint64_t submitted, submit_us;
    int target_kbps, audio_mode, test_count;
    char codec[24];
    bool sweep, motion_incomplete;
    float low, lowest_submit_fps;
} lab_result_t;
static inline void lab_handoff_window(lab_result_t *r, unsigned delta, unsigned sent,
                                      unsigned late, unsigned peak) {
    if (!delta || r->fps<=0) return;
    float fps=sent*1000.f/delta;
    if (r->seconds==1 || fps<r->lowest_submit_fps) r->lowest_submit_fps=fps;
    r->late += late;
    if (peak > r->peak_handoff_us) r->peak_handoff_us=peak;
    if (sent*100000ULL < 95ULL*(unsigned)r->fps*delta) r->slow_windows++;
}
static inline void lab_record(lab_result_t *r, unsigned delta, unsigned frames, unsigned gaps,
                              uint64_t bytes, unsigned p95, unsigned rtt) {
    if (!delta) return;
    float rate = frames * 1000.f / delta;
    if (!r->seconds || rate < r->low) r->low = rate;
    r->seconds++;
    r->elapsed += delta;
    r->received += frames;
    r->gaps += gaps;
    r->bytes += bytes;
    r->p95sum += p95;
    r->rttsum += rtt;
}
static inline void lab_span_add(lab_span_t *t, unsigned ms,unsigned fps_count,uint64_t bytes,int cpu,int rss) {
    t->ms+=ms;t->submitted+=fps_count;t->bytes+=bytes;
    if(cpu>=0){t->cpu+=cpu;t->cpu_n++;}
    if(rss>=0){t->rss+=rss;t->rss_n++;}
}
static inline int lab_points(double value) {
    return value<=0 ? 0 : value>=100 ? 100 : (int)(value+.5);
}
static inline int lab_component(const lab_result_t *r,int dim){
    if(r->status || !r->seconds || !r->submitted || !r->elapsed || r->fps<=0)return -1;
    double frame=1000./r->fps;
    double fps=r->submitted*1000./r->elapsed;
    double ratio=fps>=r->fps?1.:fps/r->fps;
    double tail=(r->p95sum+r->p99sum)/(2.*r->seconds);
    double wait=r->submit_us/(1000.*r->submitted);
    if(r->score_dec && r->decoder_n)wait+=r->decoder_sum/(1000.*r->decoder_n);
    switch(dim){
        case 0:return lab_points(100*ratio/(1.+(tail>frame?(tail-frame)/frame*.25:0)+r->stalls/(double)r->seconds+
                          r->slow_windows/(double)r->seconds + r->late/(double)r->submitted));
        case 1:return lab_points(100/(1.+wait/frame));
        case 2:return lab_points(100.*r->received/(r->received+5.*r->gaps+2.*r->pauses+2.*r->overflows+1e-9));
        case 3:if(r->rec_n)return lab_points(100./(1.+r->rec_sum/(200.*r->rec_n)));break;
        case 4:if(r->cpu_n){
            double growth=0;
            if(r->start.rss_n && r->end.rss_n) growth=r->end.rss/(double)r->end.rss_n-r->start.rss/(double)r->start.rss_n;
            return lab_points(100./(1.+r->cpu_sum/(100.*r->cpu_n)+(growth>0?growth/65536.:0)));
        }break;
    }
    return -1;
}
static inline int lab_weighted(const lab_result_t *r){
    static const int weights[]={30,25,20,15,10};
    int sum=0,w=0;
    for(int d=0;d<5;d++){
        if((d==3&&!r->score_rec)||(d==4&&!r->score_cpu))continue;
        int pts=lab_component(r,d);
        if(pts>=0){sum+=weights[d]*pts;w+=weights[d];}
    }
    return w?(sum+w/2)/w:0;
}
// Lab index, 0-100. Inputs are bounded to one target frame per period.
// Submit time includes common-c queue wait and feed, not screen scanout.
static inline int lab_index(const lab_result_t *r) {
    if (!r->elapsed || r->fps <= 0 || !r->submitted || !r->received) return 0;
    if(r->ranked)return r->score;
    if(r->tested)return lab_weighted(r);
    double availability = r->submitted * 1000. / (r->fps * (double)r->elapsed);
    if (availability>1) availability=1;
    double intact = r->received / ((double)r->received + r->gaps);
    double delay = (double)r->submit_us / r->submitted;
    double timing = 1. / (1. + delay * r->fps / 1000000.);
    return (int)(100. * availability * intact * timing + .5);
}
static inline bool lab_finished(const lab_result_t *r, int duration) {
    return duration > 0 && r->elapsed >= (unsigned)duration * 1000u;
}
static inline bool lab_retry_warmup(bool testing, bool preset, bool automatic_input,
                                    bool retried, bool measuring, unsigned idle_ms) {
    return testing && preset && !automatic_input && !retried && !measuring &&
           idle_ms >= 8000 && idle_ms <= INT32_MAX;
}
static inline int lab_next_engine(int mode, bool complete, bool stopped) {
    return !stopped && complete && mode >= 0 && mode+1 < LAB_MODE_COUNT ? mode+1 : -1;
}
static inline int lab_result_count(const lab_result_t *runs) {
    return runs[0].test_count==LAB_C_COUNT ? LAB_C_COUNT : LAB_MODE_COUNT;
}
typedef enum { LAB_VALID, LAB_MISSING, LAB_MOTION_STOPPED, LAB_CHANGED } lab_validity_t;
static inline void lab_rank(lab_result_t *a){
    bool dec=true,rec=true,cpu=true;
    int n=lab_result_count(a);
    for(int i=0;i<n;i++) if(!a[i].status){
        dec &= a[i].decoder_n>0;rec &= a[i].rec_n>0;cpu &= a[i].cpu_n>0;
    }
    for(int i=0;i<n;i++){
        a[i].score_dec=dec;a[i].score_cpu=cpu;a[i].score_rec=rec;
        a[i].score=lab_weighted(a+i);a[i].ranked=true;
    }
}
static inline lab_validity_t lab_validity(const lab_result_t runs[LAB_MODE_COUNT]) {
    const lab_result_t *first=NULL;
    int complete=0,expected=0;
    for (int i=0;i<lab_result_count(runs);i++) {
        const lab_result_t *r=&runs[i];
        if(r->status==LAB_SKIP)continue;
        expected++;
        if(r->status==LAB_CANCEL || r->motion_incomplete)return LAB_MOTION_STOPPED;
        if(r->status)continue;
        if (!r->elapsed || !r->submitted || !r->received || !r->seconds ||
            r->fps<=0 || r->width<=0 || r->height<=0 || !r->codec[0] || r->target_kbps<=0) return LAB_MISSING;
        if(!first)first=r;
        ++complete;
        if (r->fps!=first->fps || r->width!=first->width || r->height!=first->height ||
            strcmp(r->codec,first->codec) || r->target_kbps!=first->target_kbps ||
            r->budget!=first->budget || r->audio_mode!=first->audio_mode || r->sweep!=first->sweep) return LAB_CHANGED;
    }
    return complete>=2 || (complete==1 && expected==1) ? LAB_VALID:LAB_MISSING;
}
// Rounded scores frequently tie on a clean LAN. Use the same ordering for
// the result screen, the recommendation and the two-mode retest.
static inline bool lab_prefer(const lab_result_t *a, const lab_result_t *b) {
    int sa=lab_index(a), sb=lab_index(b);
    if (sa!=sb) return sa>sb;
    if (!a->seconds || !b->seconds || !a->submitted || !b->submitted) return false;
    uint64_t slow_a=(uint64_t)a->slow_windows*b->seconds;
    uint64_t slow_b=(uint64_t)b->slow_windows*a->seconds;
    if (slow_a!=slow_b) return slow_a<slow_b;
    if (a->late*b->submitted!=b->late*a->submitted)
        return a->late*b->submitted<b->late*a->submitted;
    return a->submit_us/(double)a->submitted < b->submit_us/(double)b->submitted;
}
static inline int lab_best(const lab_result_t runs[LAB_MODE_COUNT]) {
    int best=-1;
    for (int i=0; i<lab_result_count(runs); i++) {
        if (runs[i].status || !runs[i].elapsed || !runs[i].submitted) continue;
        if (best<0 || lab_prefer(&runs[i],&runs[best])) best=i;
    }
    return best;
}
static inline int lab_finalists(const lab_result_t *runs,int limit,int *plan) {
    if (lab_validity(runs)!=LAB_VALID) return 0;
    int count=0;
    for (int i=0;i<limit && i<lab_result_count(runs);i++) {
        if (runs[i].status || !runs[i].submitted) continue;
        if (count==0 || lab_prefer(runs+i,runs+plan[0])) {
            if(count) plan[1]=plan[0];
            plan[0]=i;
        } else if(count==1 || lab_prefer(runs+i,runs+plan[1])) plan[1]=i;
        if(count<2) count++;
    }
    return count;
}
static inline bool lab_can_apply(const lab_result_t *runs){
    int pair[2];
    return lab_finalists(runs,LAB_MODE_COUNT,pair)==2;
}
static inline void lab_recommendation(char *buf,size_t n,const lab_result_t runs[LAB_MODE_COUNT],int best) {
    const lab_result_t *r=&runs[best];
    unsigned ties=0;
    for(int i=0;i<lab_result_count(runs);i++) if(!runs[i].status && lab_index(&runs[i])>=lab_index(r)-1) ++ties;
    snprintf(buf,n,"%s %s   |   %dx%d / %d FPS   |   %s   |   %.1f Mbps target   |   %s audio\n"
            "%s   %.1f FPS submitted, %.2f ms mean submit time. Keep the tested codec and audio.",
            ties>1 ? "Similar results" : "Best tested video mode",lab_engine_name(best),r->width,r->height,r->fps,
            r->codec,r->target_kbps/1000.,r->audio_mode==0?"Direct":r->audio_mode==1?"Queued":"Trimmed",
            ties>1 ? "Similar scores within one point." : "Highest score.",
            r->elapsed ? r->submitted*1000./r->elapsed : 0.,r->submitted ? r->submit_us/(1000.*r->submitted) : 0.);
}
static inline void lab_test_line(char *buf, size_t n, int mode, const lab_result_t *r) {
    if(r->status){
        if(r->error) {
            const char *tip=r->error==-302 ? "Check Sunshine and try H.264." :
                            r->error==-304 ? "Try H.264 and stereo." :
                            r->error==-303 || r->status==LAB_TIMEOUT ? "Check the host and network." :
                            r->error==-4 ? "Check the player and the running game." :
                            mode>=LAB_RUST ? "Try C - Direct." : "Check the paired PC.";
            snprintf(buf,n,"%s   %s (%d)   %s",lab_engine_name(mode),lab_status(r->status),r->error,tip);
        }
        else snprintf(buf,n,"%s   %s",lab_engine_name(mode),lab_status(r->status));
        return;
    }
    if (!r->elapsed || !r->submitted || !r->seconds) {
        snprintf(buf,n,"%s   Run Auto Test to compare this mode.",lab_engine_name(mode));
        return;
    }
    char rtt[40]="n/a";
    if (r->rttsum) snprintf(rtt,sizeof(rtt),"%.1f ms",(double)r->rttsum/r->seconds);
    snprintf(buf,n,"%s   %d / 100   %.1f FPS   %.1f Mbps\nRTT %s   Submit %.2f ms   Gaps %u   P95/99 %.1f/%.1f ms",
             lab_engine_name(mode),lab_index(r),r->submitted*1000./r->elapsed,
             r->bytes*.008/r->elapsed,rtt,
             r->submit_us/(1000.*r->submitted),r->gaps,(double)r->p95sum/r->seconds,(double)r->p99sum/r->seconds);
    if (r->longest_us && n && strlen(buf)<n) {
        size_t written=strlen(buf);
        snprintf(buf+written,n-written,"\nLongest gap %.1f ms   Over 50 ms %u",r->longest_us/1000.,r->gaps50);
    }
}
static inline void lab_summary(char *buf, size_t n, int mode, const lab_result_t *r) {
    if (!r->seconds || !r->elapsed) {
        snprintf(buf, n, "%s   Start a stream to collect data.", lab_engine_name(mode));
        return;
    }
    snprintf(buf, n, "%s   %up%d   %.0f s   %.1f Mbps\n%.1f FPS (min %.1f)   RTT %.1f ms   Gaps %u",
             lab_engine_name(mode), r->height, r->fps, r->elapsed / 1000., r->bytes * 0.008 / r->elapsed,
             r->received * 1000. / r->elapsed, r->low, (double)r->rttsum / r->seconds, r->gaps);
}
