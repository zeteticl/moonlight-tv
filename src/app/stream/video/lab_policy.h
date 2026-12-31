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
} lab_policy_t;

// Bounded slack on the decoder worker only. Receive callbacks never sleep.
// A refresh discards the dependency chain only via common-c's DR_NEED_IDR.
static inline int lab_schedule(lab_policy_t *p, int mode, int fps, int pending, uint64_t now,
                               uint64_t wait, uint32_t ticks, bool key) {
    if (mode < LAB_ADAPT || mode >= LAB_RUST || fps < 1 || fps > 240) return 0;
    int period = 1000000 / fps;
    int limit = mode == LAB_LOW ? 3 : mode == LAB_SMOOTH ? 10 : 6;
    if (pending >= limit && wait > (uint64_t)period * limit) p->backlog++;
    else p->backlog = 0;
    if (!key && p->backlog >= 3 && ticks - p->last_flush >= 4000) {
        p->last_flush = ticks;
        p->backlog = 0;
        p->resets++;
        return -1;
    }
    if (pending || wait > 2000 || !p->last_submit || mode == LAB_LOW || now <= p->last_submit) return 0;
    uint64_t elapsed = now - p->last_submit;
    if (elapsed >= (uint64_t)period) return 0;
    int early = (period - (int)elapsed) / 1000;
    int cap = mode == LAB_SMOOTH ? 5 : 2;
    if (mode == LAB_ADAPT && early < 3) return 0;
    return early < cap ? early : cap;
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

static inline int lab_next_rate(lab_policy_t *p, int current, int low, int high, int priority,
                                int recovery, unsigned gaps, unsigned count, unsigned rtt, unsigned variance) {
    if (high <= 0 || current <= 0 || high > 150000 || current > 150000) return current;
    if (low > high) low = high;
    int threshold = priority == 0 ? 1 : priority == 2 ? 4 : 2;
    bool bad = (count && (uint64_t)gaps * 100 >= (uint64_t)count * threshold) ||
               (rtt > 45 && variance > 12);
    p->poor = bad ? p->poor + 1 : 0;
    p->clean = !bad && !gaps && variance < 8 && rtt < 40 ? p->clean + 1 : 0;
    if (p->poor >= 2) {
        p->poor = 0;
        int next = current * (75 + 5 * priority) / 100;
        return next < low ? low : next;
    }
    if (p->clean >= (recovery == 0 ? 12 : recovery == 2 ? 4 : 8)) {
        p->clean = 0;
        int next = current + (high / 10 > 500 ? high / 10 : 500);
        return next > high ? high : next;
    }
    return current;
}

typedef struct {
    unsigned seconds, received, gaps;
    uint64_t elapsed, bytes, p95sum, rttsum;
    int width, height, fps;
    uint64_t submitted, submit_us;
    int target_kbps, audio_mode, test_count;
    char codec[24];
    bool sweep, motion_incomplete;
    float low;
} lab_result_t;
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
// Lab index, 0-100. Inputs are bounded to one target frame per period.
// Submit time includes common-c queue wait and feed, not screen scanout.
static inline int lab_index(const lab_result_t *r) {
    if (!r->elapsed || r->fps <= 0 || !r->submitted || !r->received) return 0;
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
static inline int lab_next_engine(int mode, bool complete, bool stopped) {
    return !stopped && complete && mode >= 0 && mode+1 < LAB_MODE_COUNT ? mode+1 : -1;
}
static inline int lab_result_count(const lab_result_t *runs) {
    return runs[0].test_count==LAB_C_COUNT ? LAB_C_COUNT : LAB_MODE_COUNT;
}
typedef enum { LAB_VALID, LAB_MISSING, LAB_MOTION_STOPPED, LAB_CHANGED } lab_validity_t;
static inline lab_validity_t lab_validity(const lab_result_t runs[LAB_MODE_COUNT]) {
    const lab_result_t *first=&runs[0];
    for (int i=0;i<lab_result_count(runs);i++) {
        const lab_result_t *r=&runs[i];
        if (!r->elapsed || !r->submitted || !r->received || !r->seconds ||
            r->fps<=0 || r->width<=0 || r->height<=0 || !r->codec[0] || r->target_kbps<=0) return LAB_MISSING;
        if (r->motion_incomplete) return LAB_MOTION_STOPPED;
        if (r->fps!=first->fps || r->width!=first->width || r->height!=first->height ||
            strcmp(r->codec,first->codec) || r->target_kbps!=first->target_kbps ||
            r->audio_mode!=first->audio_mode || r->sweep!=first->sweep) return LAB_CHANGED;
    }
    return LAB_VALID;
}
static inline int lab_best(const lab_result_t runs[LAB_MODE_COUNT]) {
    int best=-1;
    for (int i=0; i<lab_result_count(runs); i++) {
        if (!runs[i].elapsed || !runs[i].submitted) continue;
        if (best<0 || lab_index(&runs[i])>lab_index(&runs[best])) best=i;
    }
    return best;
}
static inline void lab_recommendation(char *buf,size_t n,const lab_result_t runs[LAB_MODE_COUNT],int best) {
    const lab_result_t *r=&runs[best];
    unsigned ties=0;
    for(int i=0;i<lab_result_count(runs);i++) if(lab_index(&runs[i])>=lab_index(r)-1) ++ties;
    snprintf(buf,n,"%s %s   |   %dx%d / %d FPS   |   %s   |   %.1f Mbps target   |   %s audio\n"
            "%s   %.1f FPS submitted, %.2f ms mean submit time. Keep the tested codec and audio.",
            ties>1 ? "Similar results" : "Best tested video mode",lab_engine_name(best),r->width,r->height,r->fps,
            r->codec,r->target_kbps/1000.,r->audio_mode==0?"Direct":r->audio_mode==1?"Queued":"Trimmed",
            ties>1 ? "Similar scores within one point." : "Highest score.",
            r->elapsed ? r->submitted*1000./r->elapsed : 0.,r->submitted ? r->submit_us/(1000.*r->submitted) : 0.);
}
static inline void lab_test_line(char *buf, size_t n, int mode, const lab_result_t *r) {
    if (!r->elapsed || !r->submitted) {
        snprintf(buf,n,"%s   Run Auto Test to compare this mode.",lab_engine_name(mode));
        return;
    }
    snprintf(buf,n,"%s   %d / 100   %.1f FPS   %.1f Mbps\nRTT %.1f ms   Submit %.2f ms   Gaps %u   P95 %.1f ms",
             lab_engine_name(mode),lab_index(r),r->submitted*1000./r->elapsed,
             r->bytes*.008/r->elapsed,(double)r->rttsum/r->seconds,
             r->submit_us/(1000.*r->submitted),r->gaps,(double)r->p95sum/r->seconds);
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
