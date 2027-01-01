//! Opt-in counters for one Moonlight Lab stream. Sequence gaps may be
//! resolved by late arrivals. Never label them as confirmed packet loss.
use std::sync::atomic::{AtomicU32, Ordering::Relaxed};

// Replay runs on another thread and must never change live statistics.
thread_local! {static ENABLED: std::cell::Cell<bool> = const {std::cell::Cell::new(false)};}
static LAST: AtomicU32 = AtomicU32::new(65536);
static COUNTS: [AtomicU32; 5] = [const { AtomicU32::new(0) }; 5];
static EPOCH: std::sync::OnceLock<Instant> = std::sync::OnceLock::new();
static PACKET_GAP: AtomicU32 = AtomicU32::new(0);
thread_local! {static LAST_PACKET: Cell<Option<Instant>> = const {Cell::new(None)};}
pub fn take_packet_gap() -> u32 {
    PACKET_GAP.swap(0, Relaxed)
}
static LAST_DONE: AtomicU32 = AtomicU32::new(0);
static KEY_SENT: AtomicU32 = AtomicU32::new(0);
fn now_ms() -> u32 {
    (EPOCH.get_or_init(Instant::now).elapsed().as_millis() as u32).max(1)
}
pub fn key_sent() {
    let _ = KEY_SENT.compare_exchange(0, now_ms(), Relaxed, Relaxed);
}
pub fn key_delay() -> u32 {
    let t = KEY_SENT.swap(0, Relaxed);
    if t == 0 {
        u32::MAX
    } else {
        now_ms().wrapping_sub(t)
    }
}
pub fn last_age() -> u32 {
    let t = LAST_DONE.load(Relaxed);
    if t == 0 {
        u32::MAX
    } else {
        now_ms().wrapping_sub(t)
    }
}

pub fn reset(enabled: bool) {
    LAST_DONE.store(0, Relaxed);
    KEY_SENT.store(0, Relaxed);
    LAST.store(65536, Relaxed);
    LAST_PACKET.set(None);
    PACKET_GAP.store(0, Relaxed);
    for c in &COUNTS {
        c.store(0, Relaxed);
    }
    ENABLED.set(enabled);
}
pub fn count(which: usize) -> u32 {
    COUNTS.get(which).map_or(0, |c| c.load(Relaxed))
}
pub fn packet(seq: u16, bytes: usize) {
    if !ENABLED.get() {
        return;
    }
    let now = Instant::now();
    if let Some(last) = LAST_PACKET.replace(Some(now)) {
        let us = now.saturating_duration_since(last).as_micros().min(u32::MAX as u128) as u32;
        PACKET_GAP.fetch_max(us, Relaxed);
    }
    COUNTS[4].fetch_add(bytes as u32, Relaxed);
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

// One current-thread Tokio runtime per stream. Stamp a frame before the
// transport channel can block. Offline replays never enter the live ring.
use std::{
    cell::{Cell, RefCell},
    time::Instant,
};
thread_local! {
    static MODE:Cell<u32>=const{Cell::new(0)};
    static RATE:Cell<u32>=const{Cell::new(0)};
    static STAMPS:RefCell<std::collections::VecDeque<(u32,Instant)>>=const{RefCell::new(std::collections::VecDeque::new())};
}
static PEAK: AtomicU32 = AtomicU32::new(0);
static INCOMPLETE: AtomicU32 = AtomicU32::new(0);
static OLDEST: AtomicU32 = AtomicU32::new(0);
static LAST_FRAME: AtomicU32 = AtomicU32::new(0);
pub fn configure(mode: u32, rate: u32) {
    MODE.set(mode);
    RATE.set(rate);
    STAMPS.with_borrow_mut(|s| s.clear());
    for a in [&PEAK, &INCOMPLETE, &OLDEST, &LAST_FRAME] {
        a.store(0, Relaxed);
    }
}
pub fn capacity() -> usize {
    match MODE.get() {
        6 => 1,
        7 => 3,
        8 => 4,
        _ => 2,
    }
}
pub fn fixed() -> bool {
    RATE.get() == 2
}
pub fn budget(kbps: u32, remote: bool) -> u32 {
    if RATE.get() == 1 || fixed() {
        return kbps;
    }
    let v = (kbps as f64 * 0.8) as u32;
    (if remote && v > 500 { v - 500 } else { v }).min(100000)
}
pub fn assembled(index: u32) {
    if MODE.get() == 0 {
        return;
    }
    STAMPS.with_borrow_mut(|s| {
        if s.len() == 32 {
            s.pop_front();
        }
        s.push_back((index, Instant::now()));
        PEAK.fetch_max(s.len() as u32, Relaxed);
    });
    LAST_DONE.store(now_ms(), Relaxed);
    LAST_FRAME.store(index, Relaxed);
}
pub fn dequeue(index: u32) -> Option<Instant> {
    STAMPS.with_borrow_mut(|s| {
        while let Some((id, t)) = s.pop_front() {
            if id == index {
                return Some(t);
            }
        }
        None
    })
}
pub fn pending(synced: bool, frames: usize, age: u32) -> bool {
    if MODE.get() == 0 {
        return false;
    }
    INCOMPLETE.fetch_max(frames as u32, Relaxed);
    OLDEST.fetch_max(age, Relaxed);
    // Wait for FEC or reordering first. Limit early recovery to one request
    // per loss episode. The receiver unsynchronises after this request.
    MODE.get() == 8 && synced && frames >= 2 && age >= 55
}
pub fn drain(i: u32) -> u32 {
    match i {
        0 => PEAK.swap(0, Relaxed),
        1 => INCOMPLETE.swap(0, Relaxed),
        2 => OLDEST.swap(0, Relaxed),
        _ => LAST_FRAME.load(Relaxed),
    }
}
