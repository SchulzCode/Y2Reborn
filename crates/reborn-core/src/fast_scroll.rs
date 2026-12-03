//! Fast scrolling's settings (Y2Reborn #256, #171): how quick a spin must be before a long list
//! steps by letter, how long the letter stays after the last detent, and whether the album views
//! step by letter at all. The defaults are the behaviour before the settings existed.
use serde::{Deserialize, Serialize};

/// The levels of Letters Start, Easier to Harder.
pub const LETTERS_START_LEVELS: u8 = 7;
/// Letters Stay's range and step, in milliseconds.
pub const LETTERS_STAY_MIN_MS: u16 = 500;
pub const LETTERS_STAY_MAX_MS: u16 = 2_000;
pub const LETTERS_STAY_STEP_MS: u16 = 100;

/// Per level (Easier to Harder): the smoothed detent interval a spin must reach, microseconds,
/// and the detents of one rotation it needs. Level 3 is the wheel before the setting (six
/// detents under 70 ms); level 6 is the old fastest step (ten under 45 ms), which two users
/// could not reach (Y2Linux #64), so it stays the far end.
const GATES: [(u64, u32); LETTERS_START_LEVELS as usize] = [
    (110_000, 4),
    (95_000, 5),
    (80_000, 5),
    (70_000, 6),
    (60_000, 7),
    (52_000, 8),
    (45_000, 10),
];

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(default)]
pub struct FastScroll {
    /// 0 (Easier) to `LETTERS_START_LEVELS - 1` (Harder); 3 as it came.
    pub letters_start: u8,
    /// How long the letter stays after the last detent; while it shows, each detent steps a letter.
    pub letters_stay_ms: u16,
    /// Albums (Cover Flow and the list) step by letter on a fast spin; off: by row.
    pub album_views: bool,
}

impl Default for FastScroll {
    fn default() -> Self {
        Self {
            letters_start: 3,
            letters_stay_ms: 700,
            album_views: true,
        }
    }
}

impl FastScroll {
    /// The spin Letters Start asks for: (smoothed interval at most, detents at least).
    pub fn gate(self) -> (u64, u32) {
        GATES[usize::from(self.letters_start.min(LETTERS_START_LEVELS - 1))]
    }

    /// Letters Stay as a duration, kept inside its range.
    pub fn stay(self) -> std::time::Duration {
        std::time::Duration::from_millis(u64::from(
            self.letters_stay_ms
                .clamp(LETTERS_STAY_MIN_MS, LETTERS_STAY_MAX_MS),
        ))
    }

    /// Letters Start in words.
    pub fn start_label(self) -> &'static str {
        match self.letters_start {
            0 => "Easiest",
            1 => "Easier",
            2 => "Easy",
            3 => "Normal",
            4 => "Firm",
            5 => "Harder",
            _ => "Hardest",
        }
    }

    /// Letters Stay in words: "0.7 s".
    pub fn stay_label(self) -> String {
        let ms = self.stay().as_millis();
        format!("{}.{} s", ms / 1000, ms % 1000 / 100)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_default_is_the_wheel_before_the_setting() {
        let d = FastScroll::default();
        assert_eq!(d.gate(), (70_000, 6));
        assert_eq!(d.stay(), std::time::Duration::from_millis(700));
        assert_eq!(
            (d.start_label(), d.stay_label().as_str()),
            ("Normal", "0.7 s")
        );
    }

    #[test]
    fn harder_levels_ask_for_a_quicker_longer_spin() {
        for pair in GATES.windows(2) {
            assert!(pair[1].0 < pair[0].0 && pair[1].1 >= pair[0].1, "{pair:?}");
        }
        let wild = FastScroll {
            letters_start: 200,
            letters_stay_ms: 9_000,
            album_views: true,
        };
        assert_eq!(wild.gate(), (45_000, 10));
        assert_eq!(wild.stay_label(), "2.0 s");
    }

    #[test]
    fn older_settings_read_with_the_defaults() {
        let partial: FastScroll = serde_json::from_str(r#"{"letters_stay_ms":1200}"#).unwrap();
        assert_eq!(partial.letters_start, 3);
        assert!(partial.album_views);
    }
}
