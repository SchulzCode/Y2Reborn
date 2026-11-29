//! Display clusters: what text drawing treats as one character (Y2Reborn #213).
//!
//! A cluster is a Unicode extended grapheme cluster: a letter with its
//! combining accents, an emoji with its skin tone or variation selector, a ZWJ
//! sequence (a family, a profession), a flag (two regional indicators or a
//! tag sequence), a keycap. Measuring, cutting (`text::fit`) and wrapping go
//! cluster by cluster, so a title is never cut inside one, and drawing hands a
//! cluster of several characters to the fallback fonts' shaper
//! (`glyph_cache::shape`) as one piece.
use std::borrow::Cow;
use unicode_normalization::{is_nfc_quick, IsNormalized, UnicodeNormalization};
use unicode_properties::{EmojiStatus, UnicodeEmoji};
use unicode_segmentation::{GraphemeIndices, UnicodeSegmentation};

/// Characters that are always a cluster of their own, before or after any
/// other character of this set (Grapheme_Cluster_Break "Other" or LV/LVT
/// syllables, none Prepend): Latin, Greek and Cyrillic letters, general
/// punctuation, CJK punctuation, kana, Han and Hangul syllables. A text of
/// only these takes the plain per-character walk and pays nothing for
/// segmentation (CJK widths: 0.9 instead of 1.7 us per 16 characters on the
/// host). Combining marks, ZWJ, selectors, jamo and emoji are outside.
fn always_single(c: char) -> bool {
    matches!(
        u32::from(c),
        0x0000..=0x02FF
            | 0x0370..=0x03FF
            | 0x0400..=0x0482
            | 0x048A..=0x052F
            | 0x2010..=0x2027
            | 0x2030..=0x205E
            | 0x3000..=0x3029
            | 0x3030..=0x303F
            | 0x3040..=0x3098
            | 0x309B..=0x30FF
            | 0x3400..=0x4DBF
            | 0x4E00..=0x9FFF
            | 0xAC00..=0xD7A3
            | 0xFF01..=0xFF9D
    )
}

/// The clusters of a text with their byte offsets, control characters left
/// out (they were never drawn; a CR LF pair is one cluster and goes with them).
pub struct ClusterIndices<'a> {
    inner: Inner<'a>,
}

enum Inner<'a> {
    Simple { text: &'a str, at: usize },
    Graphemes(GraphemeIndices<'a>),
}

pub fn cluster_indices(text: &str) -> ClusterIndices<'_> {
    let inner = if text.chars().all(always_single) {
        Inner::Simple { text, at: 0 }
    } else {
        Inner::Graphemes(text.grapheme_indices(true))
    };
    ClusterIndices { inner }
}

/// The clusters of a text, control characters left out.
pub fn clusters(text: &str) -> impl Iterator<Item = &str> {
    cluster_indices(text).map(|(_, cluster)| cluster)
}

impl<'a> Iterator for ClusterIndices<'a> {
    type Item = (usize, &'a str);
    fn next(&mut self) -> Option<(usize, &'a str)> {
        loop {
            let (at, cluster) = match &mut self.inner {
                Inner::Simple { text, at } => {
                    let start = *at;
                    let ch = text.get(start..)?.chars().next()?;
                    *at += ch.len_utf8();
                    (start, &text[start..*at])
                }
                Inner::Graphemes(graphemes) => graphemes.next()?,
            };
            if !cluster.starts_with(char::is_control) {
                return Some((at, cluster));
            }
        }
    }
}

/// Remove the text's last cluster (the keyboard's Delete): an emoji with its
/// skin tone or a flag goes in one press, never half of it.
pub fn pop(text: &mut String) -> bool {
    match text.grapheme_indices(true).next_back() {
        Some((at, _)) => {
            text.truncate(at);
            true
        }
        None => false,
    }
}

/// The cluster's only character, when it has just one.
pub fn single(cluster: &str) -> Option<char> {
    let mut chars = cluster.chars();
    let first = chars.next()?;
    chars.next().is_none().then_some(first)
}

/// The cluster in composed form (NFC): files tagged on macOS, and names typed
/// there, often carry "e" + U+0301 instead of "é"; composed, the accent comes
/// from the built-in pages like any other "é".
pub fn composed(cluster: &str) -> Cow<'_, str> {
    if is_nfc_quick(cluster.chars()) == IsNormalized::Yes {
        Cow::Borrowed(cluster)
    } else {
        Cow::Owned(cluster.nfc().collect())
    }
}

/// Unicode's Default_Ignorable_Code_Point (DerivedCoreProperties.txt, Unicode
/// 16.0): format characters such as ZWJ, variation selectors, soft hyphen,
/// bidi marks and tags. They draw nothing on their own and must not show as
/// U+FFFD; inside a cluster the shaper consumes them.
pub fn is_default_ignorable(c: char) -> bool {
    matches!(
        u32::from(c),
        0x00AD
            | 0x034F
            | 0x061C
            | 0x115F..=0x1160
            | 0x17B4..=0x17B5
            | 0x180B..=0x180F
            | 0x200B..=0x200F
            | 0x202A..=0x202E
            | 0x2060..=0x206F
            | 0x3164
            | 0xFE00..=0xFE0F
            | 0xFEFF
            | 0xFFA0
            | 0xFFF0..=0xFFF8
            | 0x1BCA0..=0x1BCA3
            | 0x1D173..=0x1D17A
            | 0xE0000..=0xE0FFF
    )
}

/// Whether the cluster is shown as an emoji (UTS #51): U+FE0E asks for text,
/// U+FE0F, a ZWJ sequence, a skin tone, a flag or a keycap ask for emoji, and
/// otherwise the first character's Emoji_Presentation decides (😀 yes, ☺ no).
pub fn prefers_emoji(cluster: &str) -> bool {
    if cluster.contains('\u{FE0E}') {
        return false;
    }
    let sequence = cluster.chars().any(|c| {
        matches!(
            u32::from(c),
            0xFE0F | 0x200D | 0x20E3 | 0x1F1E6..=0x1F1FF | 0x1F3FB..=0x1F3FF | 0xE0020..=0xE007F
        )
    });
    sequence || cluster.chars().next().is_some_and(presents_as_emoji)
}

/// Emoji_Presentation of one character; none is below U+231A (⌚), which
/// keeps Latin, Greek and Cyrillic off the table lookup.
pub fn presents_as_emoji(c: char) -> bool {
    u32::from(c) >= 0x231A
        && matches!(
            c.emoji_status(),
            EmojiStatus::EmojiPresentation
                | EmojiStatus::EmojiPresentationAndModifierBase
                | EmojiStatus::EmojiPresentationAndEmojiComponent
                | EmojiStatus::EmojiPresentationAndModifierAndEmojiComponent
        )
}

#[cfg(test)]
mod tests {
    use super::*;

    fn all(text: &str) -> Vec<&str> {
        clusters(text).collect()
    }

    #[test]
    fn latin_is_one_cluster_per_character_and_controls_are_dropped() {
        assert_eq!(all("Añb\tc\n"), ["A", "ñ", "b", "c"]);
        assert_eq!(all(""), Vec::<&str>::new());
        assert_eq!(all("a\r\nb"), ["a", "b"]);
    }

    #[test]
    fn emoji_sequences_flags_keycaps_and_accents_stay_whole() {
        let family = "👨\u{200D}👩\u{200D}👧";
        let thumbs = "👍\u{1F3FD}";
        let flag = "🇩🇪";
        let england = "🏴\u{E0067}\u{E0062}\u{E0065}\u{E006E}\u{E0067}\u{E007F}";
        let keycap = "1\u{FE0F}\u{20E3}";
        let heart = "❤\u{FE0F}";
        let accent = "e\u{0301}";
        let text = format!("{family}{thumbs} {flag}{england}{keycap}{heart}{accent}x");
        assert_eq!(
            all(&text),
            [family, thumbs, " ", flag, england, keycap, heart, accent, "x"]
        );
        // Two flags in a row split pairwise.
        assert_eq!(all("🇫🇷🇮🇹"), ["🇫🇷", "🇮🇹"]);
        // Offsets survive dropped control characters on both paths.
        let offsets: Vec<_> = cluster_indices("a\tb").collect();
        assert_eq!(offsets, [(0, "a"), (2, "b")]);
        let offsets: Vec<_> = cluster_indices("😀\t🇩🇪").collect();
        assert_eq!(offsets, [(0, "😀"), (5, "🇩🇪")]);
    }

    /// The fast path is only right if no character of its set ever joins its
    /// neighbour: checked against the segmenter for every one of them.
    #[test]
    fn the_fast_path_set_never_joins_a_neighbour() {
        let probes = ['a', 'Ж', 'の', '가', '漢'];
        let mut checked = 0;
        for c in (0..=0xFFFFu32)
            .filter_map(char::from_u32)
            .filter(|&c| always_single(c))
        {
            if c.is_control() {
                continue;
            }
            for p in probes {
                for pair in [format!("{c}{p}"), format!("{p}{c}")] {
                    assert_eq!(pair.graphemes(true).count(), 2, "{c:?} with {p:?}");
                }
            }
            checked += 1;
        }
        assert!(checked > 40_000, "{checked}");
        assert!(!always_single('\u{0301}') && !always_single('\u{200D}'));
        assert!(!always_single('\u{1100}') && !always_single('😀'));
    }

    #[test]
    fn delete_removes_a_whole_cluster() {
        let mut text = String::from("Chill 👍🏽🇩🇪");
        assert!(pop(&mut text));
        assert_eq!(text, "Chill 👍🏽");
        assert!(pop(&mut text));
        assert_eq!(text, "Chill ");
        let mut empty = String::new();
        assert!(!pop(&mut empty));
    }

    #[test]
    fn composition_only_allocates_for_decomposed_text() {
        assert!(matches!(composed("é"), Cow::Borrowed("é")));
        assert_eq!(composed("e\u{0301}"), "é");
        assert_eq!(composed("か\u{3099}"), "が");
        assert_eq!(composed("q\u{0301}"), "q\u{0301}", "no precomposed form");
    }

    #[test]
    fn presentation_follows_selectors_sequences_and_the_default() {
        assert!(prefers_emoji("😀"));
        assert!(!prefers_emoji("☺"));
        assert!(prefers_emoji("☺\u{FE0F}"));
        assert!(!prefers_emoji("😀\u{FE0E}"));
        assert!(prefers_emoji("🇩🇪") && prefers_emoji("1\u{FE0F}\u{20E3}"));
        assert!(prefers_emoji("👍\u{1F3FD}"));
        assert!(!prefers_emoji("★") && !prefers_emoji("a"));
        // The shortcut below U+231A agrees with the table.
        for c in (0..0x231A).filter_map(char::from_u32) {
            assert!(!matches!(
                c.emoji_status(),
                EmojiStatus::EmojiPresentation
                    | EmojiStatus::EmojiPresentationAndModifierBase
                    | EmojiStatus::EmojiPresentationAndEmojiComponent
                    | EmojiStatus::EmojiPresentationAndModifierAndEmojiComponent
            ));
        }
    }

    #[test]
    fn format_characters_are_ignorable() {
        for c in [
            '\u{200D}',
            '\u{FE0F}',
            '\u{00AD}',
            '\u{200B}',
            '\u{FEFF}',
            '\u{E0067}',
        ] {
            assert!(is_default_ignorable(c), "{c:?}");
        }
        assert!(!is_default_ignorable('a') && !is_default_ignorable('😀'));
        assert_eq!(single("a"), Some('a'));
        assert_eq!(single("e\u{0301}"), None);
        assert_eq!(single(""), None);
    }
}
