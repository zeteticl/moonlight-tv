//! Opt-in counters for one Moonlight Lab stream. Sequence gaps may be
//! resolved by late arrivals. Never label them as confirmed packet loss.
use std::sync::atomic::{AtomicU32, Ordering::Relaxed};

// Replay runs on another thread and must never change live statistics.
thread_local! {static ENABLED: std::cell::Cell<bool> = const {std::cell::Cell::new(false)};}
static LAST: AtomicU32 = AtomicU32::new(65536);
static COUNTS: [AtomicU32; 4] = [const { AtomicU32::new(0) }; 4];

pub fn reset(enabled: bool) {
    LAST.store(65536, Relaxed);
    for c in &COUNTS {
        c.store(0, Relaxed);
    }
    ENABLED.set(enabled);
}
pub fn count(which: usize) -> u32 {
    COUNTS.get(which).map_or(0, |c| c.load(Relaxed))
}
pub fn packet(seq: u16) {
    if !ENABLED.get() {
        return;
    }
    COUNTS[0].fetch_add(1, Relaxed);
    let last = LAST.load(Relaxed);
    if last != 65536 {
        let delta = seq.wrapping_sub(last as u16);
        if delta == 0 || delta >= 32768 {
            COUNTS[2].fetch_add(1, Relaxed);
            return;
        }
        COUNTS[1].fetch_add((delta - 1) as u32, Relaxed);
    }
    LAST.store(seq as u32, Relaxed);
}
pub fn repair(shards: usize) {
    if ENABLED.get() {
        COUNTS[3].fetch_add(shards as u32, Relaxed);
    }
}
