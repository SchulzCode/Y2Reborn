//! Fast scrolling's settings (Y2Reborn #256, #171): how quick a spin must be before a long list
//! steps by letter, how long the letter stays after the last detent, and whether the album views
//! step by letter at all.
use serde::{Deserialize, Serialize};

/// The levels of Letters Start, Easier to Harder (13 since 9.3.57; 7 before, saved as
/// `letters_start`).
pub const LETTERS_START_LEVELS: u8 = 13;
/// Letters Start's default level, Normal.
pub const LETTERS_START_NORMAL: u8 = 6;
/// Letters Stay's range and step, in milliseconds.
pub const LETTERS_STAY_MIN_MS: u16 = 500;
pub const LETTERS_STAY_MAX_MS: u16 = 2_000;
pub const LETTERS_STAY_STEP_MS: u16 = 100;

/// Per level (Easier to Harder): the median detent gap a spin must reach, microseconds, and the
/// detents of one rotation it needs. The click wheel sends detents on a 10.2 ms grid, 30.7 ms
/// apart at the fastest, so each limit sits between two grid steps (87 = at most 81.8 ms, 56 = at
/// most 51.1 ms). From spins recorded on a player (docs/ui/REBORN-WHEEL-CADENCE.md): quick spins
/// meant for rows never reach Normal; a fast spin reaches it at the sixth detent, Firm at the
/// eighth, and Hardest only on a long flat-out spin.
const GATES: [(u64, u32); LETTERS_START_LEVELS as usize] = [
    (97_000, 4),
    (87_000, 4),
    (87_000, 5),
    (77_000, 5),
    (66_000, 5),
    (66_000, 6),
    (56_000, 6),
    (56_000, 7),
    (56_000, 8),
    (46_000, 8),
    (46_000, 10),
    (46_000, 12),
    (36_000, 12),
];

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(default)]
pub struct FastScroll {
    /// Letters Start on the seven levels before 9.3.57 (0 to 6, 3 Normal): half the level, so a
    /// version from before reads a nearby level. `level` is the setting.
    pub letters_start: u8,
    /// An odd level of the thirteen, which `letters_start` cannot hold; an even one is
    /// `letters_start * 2` and leaves this empty, so equal settings are equal values.
    #[serde(skip_serializing_if = "Option::is_none")]
    pub letters_start_odd: Option<u8>,
    /// How long the letter stays after the last detent; while it shows, each detent steps a letter.
    pub letters_stay_ms: u16,
    /// Albums (Cover Flow and the list) step by letter on a fast spin; off: by row.
    pub album_views: bool,
}

impl Default for FastScroll {
    fn default() -> Self {
        Self {
            letters_start: LETTERS_START_NORMAL / 2,
            letters_start_odd: None,
            letters_stay_ms: 700,
            album_views: true,
        }
    }
}

impl FastScroll {
    /// The spin Letters Start asks for: (median detent gap at most, detents at least).
    pub fn gate(self) -> (u64, u32) {
        GATES[usize::from(self.level())]
    }

    /// Letters Start, 0 (Easiest) to `LETTERS_START_LEVELS - 1` (Hardest).
    pub fn level(self) -> u8 {
        self.letters_start_odd
            .unwrap_or(self.letters_start.saturating_mul(2))
            .min(LETTERS_START_LEVELS - 1)
    }

    /// These settings with Letters Start at `level`.
    pub fn with_level(self, level: u8) -> Self {
        let level = level.min(LETTERS_START_LEVELS - 1);
        Self {
            letters_start: level / 2,
            letters_start_odd: (level % 2 == 1).then_some(level),
            ..self
        }
    }

    /// Letters Stay as a duration, kept inside its range.
    pub fn stay(self) -> std::time::Duration {
        std::time::Duration::from_millis(u64::from(
            self.letters_stay_ms
                .clamp(LETTERS_STAY_MIN_MS, LETTERS_STAY_MAX_MS),
        ))
    }

    /// Letters Start in words: the ends and Normal by name, the levels between counted from
    /// Normal ("-2", "+3").
    pub fn start_label(self) -> String {
        let level = self.level();
        match level {
            0 => "Easiest".into(),
            LETTERS_START_NORMAL => "Normal".into(),
            l if l == LETTERS_START_LEVELS - 1 => "Hardest".into(),
            l if l < LETTERS_START_NORMAL => format!("-{}", LETTERS_START_NORMAL - l),
            l => format!("+{}", l - LETTERS_START_NORMAL),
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
    fn the_default_is_normal() {
        let d = FastScroll::default();
        assert_eq!(d.gate(), (56_000, 6));
        assert_eq!(d.stay(), std::time::Duration::from_millis(700));
        assert_eq!(
            (d.start_label().as_str(), d.stay_label().as_str()),
            ("Normal", "0.7 s")
        );
    }

    #[test]
    fn harder_levels_ask_for_a_quicker_longer_spin() {
        for pair in GATES.windows(2) {
            // Harder: a quicker spin, or as quick and longer.
            let harder = pair[1].0 < pair[0].0 || pair[1].1 > pair[0].1;
            assert!(
                harder && pair[1].0 <= pair[0].0 && pair[1].1 >= pair[0].1,
                "{pair:?}"
            );
        }
        let wild = FastScroll {
            letters_start: 200,
            letters_stay_ms: 9_000,
            ..FastScroll::default()
        };
        assert_eq!(wild.gate(), (36_000, 12));
        assert_eq!(wild.stay_label(), "2.0 s");
    }

    #[test]
    fn thirteen_levels_keep_a_nearby_level_for_older_versions() {
        let d = FastScroll::default();
        let labels: Vec<String> = (0..LETTERS_START_LEVELS)
            .map(|l| d.with_level(l).start_label())
            .collect();
        assert_eq!(
            labels,
            [
                "Easiest", "-5", "-4", "-3", "-2", "-1", "Normal", "+1", "+2", "+3", "+4", "+5",
                "Hardest"
            ]
        );
        for level in 0..LETTERS_START_LEVELS {
            let f = d.with_level(level);
            assert_eq!(f.level(), level);
            // A version from before reads the old field: half the level, 0 to 6.
            assert_eq!(f.letters_start, level / 2);
            let json = serde_json::to_string(&f).unwrap();
            let saved: FastScroll = serde_json::from_str(&json).unwrap();
            assert_eq!(saved, f);
        }
        assert_eq!(
            d.with_level(LETTERS_START_NORMAL),
            d,
            "Normal again is the default"
        );
        // Saved before 9.3.57: Firm (4 of 7) reads as +2 of 13.
        let firm: FastScroll = serde_json::from_str(r#"{"letters_start":4}"#).unwrap();
        assert_eq!(firm.start_label(), "+2");
    }

    #[test]
    fn older_settings_read_with_the_defaults() {
        let partial: FastScroll = serde_json::from_str(r#"{"letters_stay_ms":1200}"#).unwrap();
        assert_eq!(partial.letters_start, 3);
        assert!(partial.album_views);
    }
}
