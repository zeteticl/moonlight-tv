#pragma once
#include <stdint.h>
#include <stdbool.h>

enum { MENU_SAMPLES=512 };
typedef struct {
    uint32_t samples[MENU_SAMPLES], peak;
    uint64_t total, work_us, layout_us, render_us;
    unsigned count, missing, incorrect, built, hits;
    int rss_change;
    double idle_cpu;
} menu_result_t;

static inline void menu_sample(menu_result_t *r, uint32_t elapsed) {
    if (r->count>=MENU_SAMPLES) { r->missing++; return; }
    unsigned i=r->count++;
    while (i && r->samples[i-1]>elapsed) {
        r->samples[i]=r->samples[i-1];
        --i;
    }
    r->samples[i]=elapsed;
    r->total+=elapsed;
    if (r->peak<elapsed) r->peak=elapsed;
}

static inline uint32_t menu_p95(const menu_result_t *r) {
    return r->count ? r->samples[(r->count*95+99)/100-1] : 0;
}

static inline int menu_winner(const menu_result_t *r, int n) {
    if (n!=4) return -1;
    int best=0;
    for (int i=0;i<n;i++) {
        if (!r[i].count || r[i].count!=r[0].count || r[i].missing || r[i].incorrect) return -1;
        if (menu_p95(r+i)<menu_p95(r+best) ||
            (menu_p95(r+i)==menu_p95(r+best) && r[i].total<r[best].total)) best=i;
    }
    for (int i=0;i<n;i++) if (i!=best && menu_p95(r+i)==menu_p95(r+best) &&
        r[i].total-r[best].total<r[i].count) return -2;
    return best;
}
