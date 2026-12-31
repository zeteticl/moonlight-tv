//! All delays are microseconds. Never discard a dependent frame and then
//! feed the rest of its chain to the decoder. Reopen only on a keyframe.
#[derive(Clone, Copy)]
pub struct Policy {
    mode: u32,
    period: u32,
    jitter: u32,
}
impl Policy {
    pub fn new(mode: u32, fps: u32) -> Self {
        Self {
            mode,
            period: 1_000_000 / fps.max(1),
            jitter: 0,
        }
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
        let Some(interval) = interval else {
            return 0;
        };
        self.jitter = (self.jitter * 7 + interval.abs_diff(self.period).min(32000)) / 8;
        if depth != 0 || wait > 2500 {
            return 0;
        }
        let budget = match self.mode {
            7 => (500 + self.jitter / 2).min(3500),
            8 => 4500,
            _ => 0,
        };
        self.period
            .saturating_sub(interval)
            .min(budget)
            .saturating_sub(wait)
    }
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
