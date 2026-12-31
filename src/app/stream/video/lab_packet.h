#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stdatomic.h>
#include "lab_timing.h"

// One RTP receive thread. Only the bounded atomic counters are drained from
// the decoder. A sequence jump can be reordering or missing parity, not loss.
typedef struct {
    unsigned packets, holes, late, silence, repaired, repair_span;
} lab_rx_window_t;

typedef struct {
    bool enabled;
    bool expedite;
    atomic_uint expedited;
    bool have_sequence;
    uint16_t high;
    uint64_t last;
    atomic_uint packets, holes, late, silence, repaired, repair_span;
} lab_probe_t;

static inline void lab_max(atomic_uint *v, unsigned value) {
    unsigned old = atomic_load_explicit(v, memory_order_relaxed);
    while (value > old && !atomic_compare_exchange_weak_explicit(
               v, &old, value, memory_order_relaxed, memory_order_relaxed)) {}
}

static inline void lab_packet(lab_probe_t *p, uint16_t seq, uint64_t now) {
    atomic_fetch_add_explicit(&p->packets, 1, memory_order_relaxed);
    lab_max(&p->silence, lab_diff_us(now, p->last));
    p->last = now;
    uint16_t step = (uint16_t)(seq - p->high);
    if (!p->have_sequence) p->have_sequence = true;
    else if (!step || step >= 0x8000) {
        atomic_fetch_add_explicit(&p->late, 1, memory_order_relaxed);
        return;
    } else if (step > 1) atomic_fetch_add_explicit(&p->holes, step - 1u, memory_order_relaxed);
    p->high = seq;
}

static inline void lab_repaired(lab_probe_t *p, uint64_t first, uint64_t now) {
    atomic_fetch_add_explicit(&p->repaired, 1, memory_order_relaxed);
    lab_max(&p->repair_span, lab_diff_us(now, first));
}

// One writer on the receive thread, one reader on the decoder worker.
// Multiple repaired fragments in a burst coalesce into one short drain.
static inline void lab_on_repair(lab_probe_t *p,uint64_t first,uint64_t now) {
    if (p->enabled) lab_repaired(p,first,now);
    if (p->expedite) atomic_store_explicit(&p->expedited,3,memory_order_relaxed);
}
static inline bool lab_drain_repair(lab_probe_t *p) {
    if (!p->expedite || !atomic_load_explicit(&p->expedited,memory_order_relaxed)) return false;
    atomic_fetch_sub_explicit(&p->expedited,1,memory_order_relaxed);
    return true;
}
static inline lab_rx_window_t lab_take_rx(lab_probe_t *p) {
    return (lab_rx_window_t){atomic_exchange(&p->packets,0),atomic_exchange(&p->holes,0),
        atomic_exchange(&p->late,0),atomic_exchange(&p->silence,0),
        atomic_exchange(&p->repaired,0),atomic_exchange(&p->repair_span,0)};
}

extern lab_probe_t ml_rx;
static inline void lab_begin_rx(lab_probe_t *p, bool enabled) {
    (void)lab_take_rx(p);
    p->last = 0;
    p->have_sequence = false;
    p->enabled = enabled;
    p->expedite=false;
    atomic_store_explicit(&p->expedited,0,memory_order_relaxed);
}
