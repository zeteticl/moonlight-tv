//! All delays are microseconds. Never discard a dependent frame and then
//! feed the rest of its chain to the decoder. Reopen only on a keyframe.
#[derive(Clone, Copy)]
pub struct Policy {
    mode: u32,
    period: u32,
    jitter: u32,
    guard: bool,
    hold: u8,
    tuning: u32,
    drain: u8,
    burst_left: u8,
}
impl Policy {
    pub fn new(mode: u32, fps: u32) -> Self {
        Self {
            mode,
            period: 1_000_000 / fps.max(1),
            jitter: 0,
            guard: false,
            hold: 0,
            tuning: 0,
            drain: 0,
            burst_left: 0,
        }
    }
    pub fn set_guard(&mut self, enabled: bool) {
        self.guard = enabled && self.period == 1_000_000 / 60;
        self.hold = 0;
    }
    // Flags above bit zero are opt-in. A v2 caller passing 0 or 1
    // retains the original queue and timing rules.
    pub fn tune(&mut self, flags: u32) {
        self.tuning = flags;
        self.drain = 0;
        self.burst_left = 0;
    }
    pub fn resume(&mut self) {
        if self.tuning & 8 != 0 {
            self.jitter = 0;
            self.drain = 2;
        }
    }
    pub fn guarded(&self) -> bool {
        self.guard
    }
    pub fn handoff(&mut self, duration_us: u32) {
        self.hold = if duration_us >= 8000 { 8 } else { self.hold.saturating_sub(1) };
    }
    pub fn limit(self) -> usize {
        match self.mode {
            6 => 2,
            7 => 5,
            8 => 8,
            _ => 4,
        }
    }
    pub fn recovery(self) -> bool {
        self.mode == 8
    }
    pub fn idr_ms(self, limit: bool) -> u64 {
        if !limit {
            0
        } else if self.recovery() {
            200
        } else {
            300
        }
    }
    pub fn stale(self, wait: u32, key: bool) -> bool {
        !key && match self.mode {
            6 => wait > self.period * 2,
            7 => wait > self.period * 4,
            8 => wait > self.period * 7,
            _ => false,
        }
    }
    pub fn delay(&mut self, interval: Option<u32>, wait: u32, depth: u32) -> u32 {
        if self.tuning & 2 != 0 {
            return 0;
        }
        if self.tuning & 16 != 0 {
            if interval.is_some_and(|us| us > self.period.saturating_mul(6)) {
                self.burst_left = 8;
                self.jitter = 0;
                self.drain = 0;
            }
            if self.burst_left > 0 {
                self.burst_left -= 1;
                return 0;
            }
        }
        if self.tuning & 8 != 0 {
            if interval.is_some_and(|us| us > self.period.saturating_mul(3)) {
                // After a long silence, let the first burst drain. Its
                // spacing is a poor estimate of normal arrival jitter.
                self.jitter = 0;
                self.drain = 3;
                return 0;
            }
            if depth > 0 || wait >= 2500 {
                self.drain = 3;
            } else if self.drain > 0 {
                self.drain -= 1;
                return 0;
            }
        }
        let Some(interval) = interval else {
            return 0;
        };
        self.jitter = (self.jitter * 7 + interval.abs_diff(self.period).min(32000)) / 8;
        if depth != 0 || wait > 2500 || (self.guard && (self.hold != 0 || wait >= 1000)) {
            return 0;
        }
        let budget = match self.mode {
            7 => (500 + self.jitter / 2).min(3500),
            8 => 4500,
            _ => 0,
        };
        // Spend less of the latency budget when arrivals settle.
        let budget = if self.tuning & 4 != 0 {
            budget.min(250 + self.jitter / 2)
        } else {
            budget
        };
        let budget = if self.guard { budget.min(1000) } else { budget };
        self.period
            .saturating_sub(interval)
            .min(budget)
            .saturating_sub(wait)
    }
}
#[test]
fn long_interruptions_have_a_bounded_drain() {
    let mut p = Policy::new(8, 60);
    p.tune(16);
    assert_eq!(p.delay(Some(410_000), 0, 0), 0);
    for _ in 1..8 {
        assert_eq!(p.delay(Some(3_000), 0, 0), 0);
    }
    assert!(p.delay(Some(3_000), 0, 0) > 0);
    p.tune(0);
    p.delay(Some(410_000), 0, 0);
    assert!(p.delay(Some(3_000), 0, 0) > 0);
}

#[test]
fn burst_tuning_never_delays_a_refresh_or_a_backlog() {
    let mut p = Policy::new(8, 60);
    p.tune(2);
    assert_eq!(p.delay(Some(8000), 0, 0), 0);
    p.tune(4 | 8);
    assert!((1..1000).contains(&p.delay(Some(8000), 0, 0)));
    assert_eq!(p.delay(Some(8000), 0, 2), 0);
    for _ in 0..3 {
        assert_eq!(p.delay(Some(8000), 0, 0), 0);
    }
    assert!(p.delay(Some(8000), 0, 0) > 0);
    assert_eq!(p.delay(Some(933_000), 0, 0), 0);
    for _ in 0..3 {
        assert_eq!(p.delay(Some(2_000), 0, 0), 0);
    }
    assert!(p.delay(Some(8_000), 0, 0) > 0);
    p.resume();
    assert_eq!(p.delay(Some(8000), 0, 0), 0);
    assert_eq!(p.delay(Some(8000), 0, 0), 0);
    assert_eq!(p.limit(), 8);
}
#[test]
fn protect_60_without_changing_recovery() {
    let mut mode = Policy::new(8, 60);
    assert_eq!(mode.delay(Some(8_000), 0, 0), 4500);
    mode.set_guard(true);
    assert_eq!(mode.delay(Some(8_000), 0, 0), 1000);
    assert_eq!(mode.delay(Some(8_000), 1000, 0), 0);
    mode.handoff(8000);
    for _ in 0..8 {
        assert_eq!(mode.delay(Some(8_000), 0, 0), 0);
        mode.handoff(100);
    }
    assert_eq!(mode.delay(Some(8_000), 0, 0), 1000);
    assert!(mode.stale(130000, false));
    assert!(!mode.stale(130000, true));
    let mut other = Policy::new(8, 30);
    other.set_guard(true);
    assert_eq!(other.delay(Some(8_000), 0, 0), 4500);
}

#[test]
fn distinct_modes() {
    let mut modes = [5, 6, 7, 8].map(|n| Policy::new(n, 60));
    assert_eq!(modes.map(Policy::limit), [4, 2, 5, 8]);
    assert!(modes[1].stale(35000, false));
    assert!(!modes[1].stale(35000, true));
    assert_eq!(modes[0].delay(Some(10000), 0, 0), 0);
    assert!(modes[2].delay(Some(10000), 0, 0) > 0);
    assert_eq!(modes[3].delay(Some(10000), 0, 0), 4500);
    for p in &mut modes {
        assert_eq!(p.delay(Some(12000), 0, 1), 0);
    }
}
