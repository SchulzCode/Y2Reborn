//! Wheel Test (Settings → System → Diagnostics): what the click wheel's touch pads do, as numbers.
//!
//! The pad math of the hidden screen, with no I/O. The wheel controller measures 15 touch pads; in its test mode it
//! gives the mask of the pads under the thumb. From the mask this module finds where the thumb is (30 positions a turn,
//! half a pad each), how far it travelled since it touched, and the last places it left, for the fading trail.
//!
//! A port of the pad decoding of Classy's Wheel Test (`WheelPads.kt`, `PadTrack.kt`, `WheelTrail.kt`), which reads the
//! same chip: bit `i` of the mask is pad `i`; the pads run clockwise and pad 3.75 is at 12 o'clock (Menu), so Next, Play
//! and Previous are at pads 7.5, 11.25 and 15 (0).
use std::f64::consts::PI;

/// Touch pads on the Y2 wheel.
pub const PADS: usize = 15;
/// Positions a turn: one for each half pad (12°).
pub const POSITIONS: i32 = 2 * PADS as i32;
/// The pad (fractions between pads) at 12 o'clock.
pub const PAD_AT_TOP: f64 = 3.75;
/// The bits of a mask that belong to a pad.
pub const MASK: u16 = (1 << PADS) - 1;
/// How long a point of the trail shows.
pub const TRAIL_MS: u64 = 450;
/// Places the position trail keeps.
pub const TRAIL_POINTS: usize = 8;
/// The most groups of pads one mask can hold: each group needs two empty pads after it.
const MAX_GROUPS: usize = PADS / 2 + 1;

/// `turns` into [0, 1).
pub fn wrap(turns: f64) -> f64 {
    turns - turns.floor()
}

/// Where `pad` is on the wheel: clockwise turns from 12 o'clock, in [0, 1).
pub fn pad_turns(pad: f64) -> f64 {
    wrap((pad - PAD_AT_TOP) / PADS as f64)
}

/// The circular centre of the lit pads of `mask`, as clockwise turns from 12 o'clock; `None` when no pad is lit, or the
/// pads cancel out (all of them).
pub fn turns(mask: u16) -> Option<f64> {
    let (mut x, mut y) = (0.0_f64, 0.0_f64);
    for pad in (0..PADS).filter(|pad| mask >> pad & 1 == 1) {
        let angle = 2.0 * PI * pad as f64 / PADS as f64;
        x += angle.cos();
        y += angle.sin();
    }
    if x.hypot(y) < 1e-6 {
        return None;
    }
    Some(pad_turns(y.atan2(x) / (2.0 * PI) * PADS as f64))
}

/// `turns` as a position of a ring of `per_turn`, to the nearest; a half rounds up. On the Y2 each half pad lies half
/// way between two positions (Menu is at pad 3.75): the small margin rounds all of them up, as the float error is not
/// the same for each.
pub fn position(turns: f64, per_turn: i32) -> i32 {
    ((turns * f64::from(per_turn) + 0.5 + 1e-9).floor() as i32).rem_euclid(per_turn)
}

/// The shortest way from position `from` to `to` of a ring of `per_turn`: -`per_turn`/2 + 1 up to `per_turn`/2.
pub fn shortest(from: i32, to: i32, per_turn: i32) -> i32 {
    let d = (to - from).rem_euclid(per_turn);
    if d > per_turn / 2 {
        d - per_turn
    } else {
        d
    }
}

/// The position of one group of pads (its circular centre, to the nearest position).
pub fn centre(group: u16) -> Option<i32> {
    turns(group).map(|t| position(t, POSITIONS))
}

/// A mask split into groups of neighbouring pads.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Groups {
    masks: [u16; MAX_GROUPS],
    len: usize,
}

impl Groups {
    /// The groups, each as a mask of its own pads.
    pub fn as_slice(&self) -> &[u16] {
        &self.masks[..self.len]
    }
}

/// Splits `mask` into groups of neighbouring pads. A gap of one empty pad joins (as in a press); a group ends at two
/// empty pads in a row. With no such place all pads are one group.
pub fn groups(mask: u16) -> Groups {
    let mask = mask & MASK;
    let mut out = Groups::default();
    if mask == 0 {
        return out;
    }
    let bit = |i: usize| mask >> (i % PADS) & 1;
    let Some(start) = (0..PADS).find(|&i| bit(i) == 0 && bit(i + 1) == 0) else {
        out.masks[0] = mask;
        out.len = 1;
        return out;
    };
    let (mut current, mut zeros) = (0u16, 0);
    for k in 0..PADS {
        let i = (start + 2 + k) % PADS;
        if bit(i) == 1 {
            current |= 1 << i;
            zeros = 0;
        } else {
            zeros += 1;
            if zeros >= 2 && current != 0 {
                out.push(current);
                current = 0;
            }
        }
    }
    if current != 0 {
        out.push(current);
    }
    out
}

impl Groups {
    fn push(&mut self, group: u16) {
        if self.len < MAX_GROUPS {
            self.masks[self.len] = group;
            self.len += 1;
        }
    }
}

/// Decodes masks into positions and remembers the group count of the last one.
#[derive(Clone, Copy, Debug, Default)]
pub struct Decoder {
    /// The pad groups of the last mask: 1 with one finger, 2 or more with two fingers or a resting part of the thumb,
    /// 0 with no pad (or pads that cancel out).
    pub last_groups: usize,
}

impl Decoder {
    /// The position of the finger in `mask`, or `None`. With two or more groups: the group nearest to `near` (the
    /// followed position), or the one with most pads when there is none.
    pub fn read(&mut self, mask: u16, near: Option<i32>) -> Option<i32> {
        let found = groups(mask);
        let single = found.as_slice();
        if let [only] = single {
            let place = centre(*only);
            self.last_groups = usize::from(place.is_some());
            return place;
        }
        self.last_groups = single.len();
        let score = |group: u16, place: i32| match near {
            Some(near) => shortest(near, place, POSITIONS).abs(),
            None => -(group.count_ones() as i32),
        };
        single
            .iter()
            .filter_map(|&group| centre(group).map(|place| (score(group, place), place)))
            .min_by_key(|&(score, _)| score)
            .map(|(_, place)| place)
    }
}

/// The last points of a finger on the wheel for a trail that fades in [`TRAIL_MS`]. A point is in turns, clockwise
/// from 12 o'clock. Keeps the last `N` points; no allocation.
#[derive(Clone, Copy, Debug)]
pub struct Trail<const N: usize> {
    turns: [f64; N],
    times: [u64; N],
    next: usize,
    len: usize,
}

impl<const N: usize> Default for Trail<N> {
    fn default() -> Self {
        Self {
            turns: [0.0; N],
            times: [0; N],
            next: 0,
            len: 0,
        }
    }
}

impl<const N: usize> Trail<N> {
    pub fn add(&mut self, turn: f64, time_ms: u64) {
        self.turns[self.next] = turn;
        self.times[self.next] = time_ms;
        self.next = (self.next + 1) % N;
        self.len = (self.len + 1).min(N);
    }

    pub fn clear(&mut self) {
        self.len = 0;
        self.next = 0;
    }

    /// The points kept, old and new.
    pub fn len(&self) -> usize {
        self.len
    }

    pub fn is_empty(&self) -> bool {
        self.len == 0
    }

    fn slot(&self, i: usize) -> usize {
        (self.next + N - self.len + i) % N
    }

    /// Point `i` (0 = the oldest kept), in turns.
    pub fn turn(&self, i: usize) -> f64 {
        self.turns[self.slot(i)]
    }

    /// How much of point `i` shows at `now_ms`: 1 when it is new, down to 0 after [`TRAIL_MS`] (and for a time to come).
    pub fn strength(&self, i: usize, now_ms: u64) -> f32 {
        let time = self.times[self.slot(i)];
        if time > now_ms || now_ms - time >= TRAIL_MS {
            return 0.0;
        }
        1.0 - (now_ms - time) as f32 / TRAIL_MS as f32
    }
}

/// What the screen shows: the last mask and what follows from it.
#[derive(Clone, Copy, Debug, Default)]
pub struct WheelTest {
    decoder: Decoder,
    /// The mask of the lit pads now.
    pub mask: u16,
    /// The thumb's position (30 a turn), `None` with no touch.
    pub position: Option<i32>,
    /// The exact centre of the touched pads in turns, for the drawing and the text; `None` with no touch. `position`
    /// is it rounded to 30 positions (a pad centre falls half way between two of them).
    pub centre: Option<f64>,
    /// Positions since the thumb touched (clockwise positive).
    pub travel: i32,
    /// Masks read since the screen opened.
    pub reads: u32,
    /// The places the touch left, newest last.
    pub trail: Trail<TRAIL_POINTS>,
}

impl WheelTest {
    /// One read of the controller at `now_ms` (any steady clock).
    pub fn update(&mut self, mask: u16, now_ms: u64) {
        let mask = mask & MASK;
        self.reads = self.reads.wrapping_add(1);
        let position = self.decoder.read(mask, self.position);
        self.travel = match (position, self.position) {
            (None, _) => 0,
            (Some(to), Some(from)) => self.travel + shortest(from, to, POSITIONS),
            (Some(_), None) => self.travel,
        };
        let centre = match position {
            None => None,
            Some(_) if self.decoder.last_groups <= 1 => turns(mask),
            // Two fingers: the group that the decoder chose
            Some(place) => Some(f64::from(place) / f64::from(POSITIONS)),
        };
        // The trail: each place that the touch leaves
        if let Some(old) = self.centre.filter(|&old| Some(old) != centre) {
            self.trail.add(old, now_ms);
        }
        self.mask = mask;
        self.position = position;
        self.centre = centre;
    }

    /// The groups of pads of the last mask: 0 with no touch.
    pub fn groups(&self) -> usize {
        self.decoder.last_groups
    }

    /// The screen is left: a touch after the return is a new touch.
    pub fn release(&mut self) {
        self.mask = 0;
        self.position = None;
        self.centre = None;
        self.travel = 0;
    }
}

/// Degrees with one decimal only when they are not whole.
pub fn degrees(d: f64) -> String {
    if (d - d.round()).abs() < 1e-6 {
        format!("{}°", d.round() as i64)
    } else {
        format!("{d:.1}°")
    }
}

/// The turn of the touch for the text: a signed number of turns with two decimals.
pub fn turn_text(travel: i32) -> String {
    format!("{:+.2}", f64::from(travel) / f64::from(POSITIONS))
}

#[cfg(test)]
#[path = "wheel_test_tests.rs"]
mod tests;
