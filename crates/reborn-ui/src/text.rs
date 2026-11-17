//! Text metrics over the exact-size Open Sans glyph sets (`fontdata`).
//!
//! Every `Face` is one weight at one pixel size, rendered once at build time,
//! so glyphs are drawn 1:1 on the pixel grid. Characters a face lacks fall back
//! to the 24 px page, scaled; then to the fallback fonts (CJK, symbols, emoji),
//! rasterised at the face's size at runtime (`glyph_cache`); characters nobody
//! has become U+FFFD.
//!
//! Text is measured, cut and drawn by display cluster (`clusters`): a
//! cluster of several characters (an emoji sequence, a flag, an accent the
//! pages have no composed form for) is shaped as one piece.
use crate::{
    clusters,
    fontdata::{self, Glyph, SetData},
    glyph_cache::{self, Runtime, Shaped},
};
use std::sync::Arc;

#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub enum Face {
    R11,
    R13,
    R15,
    R17,
    L23,
    L44,
    S10,
    S13,
    S15,
    S17,
    S20,
    S25,
    S28,
    S36,
}

pub const FALLBACK_PX: f32 = 24.;
pub const FALLBACK_CELL: f32 = 32.;
pub const FALLBACK_PAD: f32 = 2.;
pub const FALLBACK_ASCENT: f32 = 25.;

impl Face {
    pub fn set(self) -> &'static SetData {
        use fontdata::*;
        match self {
            Self::R11 => &R11,
            Self::R13 => &R13,
            Self::R15 => &R15,
            Self::R17 => &R17,
            Self::L23 => &L23,
            Self::L44 => &L44,
            Self::S10 => &S10,
            Self::S13 => &S13,
            Self::S15 => &S15,
            Self::S17 => &S17,
            Self::S20 => &S20,
            Self::S25 => &S25,
            Self::S28 => &S28,
            Self::S36 => &S36,
        }
    }
    pub fn px(self) -> f32 {
        f32::from(self.set().size)
    }
    /// Pixels from the baseline to the vertical middle of a line of this
    /// face (the midpoint of the ascender and descender, as the design
    /// mock-ups centre text).
    pub fn mid_offset(self) -> f32 {
        (self.px() * 0.388).round()
    }
}

/// Where a character or cluster is drawn from.
#[derive(Clone, Debug)]
pub enum Source {
    /// An exact-size glyph in `face`'s page.
    Exact(&'static Glyph),
    /// A scaled 24 px glyph from the fallback page.
    Fallback(&'static Glyph),
    /// A fallback-font glyph at the face's pixel size, rasterised on first draw.
    Runtime(Runtime),
    /// A cluster shaped by one fallback font: one or more glyphs.
    Shaped(Arc<Shaped>),
    /// A format character (ZWJ, variation selector, soft hyphen): nothing.
    Blank,
}

fn find(glyphs: &'static [Glyph], ch: char) -> Option<&'static Glyph> {
    glyphs
        .binary_search_by_key(&(ch as u32), |g| g.0)
        .ok()
        .map(|i| &glyphs[i])
}

pub fn lookup(face: Face, ch: char) -> Option<Source> {
    // Format characters draw nothing, not even where a page has a glyph for
    // them (the soft hyphen is invisible unless a line breaks there).
    if clusters::is_default_ignorable(ch) {
        return Some(Source::Blank);
    }
    if let Some(g) = find(face.set().glyphs, ch) {
        return Some(Source::Exact(g));
    }
    if let Some(g) = find(fontdata::FALLBACK, ch) {
        return Some(Source::Fallback(g));
    }
    if let Some(g) = glyph_cache::lookup(ch, face.set().size) {
        return Some(Source::Runtime(g));
    }
    find(fontdata::FALLBACK, '\u{FFFD}').map(Source::Fallback)
}

/// Where a display cluster is drawn from. A single character takes the
/// character chain (`lookup`); a decomposed accent is composed first, so
/// "e" + U+0301 is the pages' "é"; what is still several characters is
/// shaped by a fallback font, and when no font has all of them the cluster
/// shows its first character (its base) alone.
pub fn lookup_cluster(face: Face, cluster: &str) -> Option<Source> {
    if let Some(ch) = clusters::single(cluster) {
        return lookup(face, ch);
    }
    let composed = clusters::composed(cluster);
    if let Some(ch) = clusters::single(&composed) {
        return lookup(face, ch);
    }
    if let Some(shaped) = glyph_cache::shape(&composed) {
        return Some(Source::Shaped(shaped));
    }
    let base = composed
        .chars()
        .find(|&c| !clusters::is_default_ignorable(c))?;
    lookup(face, base)
}

/// Pen advance of `ch` in pixels.
pub fn advance(face: Face, ch: char) -> f32 {
    source_advance(face, lookup(face, ch))
}

/// Pen advance of a display cluster in pixels.
pub fn advance_cluster(face: Face, cluster: &str) -> f32 {
    source_advance(face, lookup_cluster(face, cluster))
}

fn source_advance(face: Face, source: Option<Source>) -> f32 {
    match source {
        Some(Source::Exact(g)) => f32::from(g.3) / 64.,
        Some(Source::Fallback(g)) => f32::from(g.3) / 64. * face.px() / FALLBACK_PX,
        Some(Source::Runtime(g)) => g.advance,
        Some(Source::Shaped(s)) => s.advance(face.set().size),
        Some(Source::Blank) | None => 0.,
    }
}

pub fn width_tracked(face: Face, text: &str, tracking: f32) -> f32 {
    let mut total = 0f32;
    let mut count = 0f32;
    for cluster in clusters::clusters(text) {
        total += advance_cluster(face, cluster);
        count += 1.;
    }
    total + tracking * (count - 1.).max(0.)
}

pub fn width(face: Face, text: &str) -> f32 {
    width_tracked(face, text, 0.)
}

/// `text` cut to `max_width` with a trailing ellipsis when it does not fit.
pub fn fit(face: Face, text: &str, max_width: f32) -> String {
    let clean: String = text
        .chars()
        .filter(|c| !c.is_control())
        .take(1024)
        .collect();
    if width(face, &clean) <= max_width {
        return clean;
    }
    let ellipsis = advance(face, '…');
    let mut out = String::new();
    let mut used = ellipsis;
    for cluster in clusters::clusters(&clean) {
        used += advance_cluster(face, cluster);
        if used > max_width {
            break;
        }
        out.push_str(cluster);
    }
    if max_width >= ellipsis {
        out.push('…');
    }
    out
}

/// Split `text` into at most `lines` lines of at most `max_width`; the last
/// line is cut with an ellipsis when text remains.
pub fn wrap(face: Face, text: &str, max_width: f32, lines: usize) -> Vec<String> {
    let mut out = vec![];
    let mut remaining = text.trim();
    while !remaining.is_empty() && out.len() < lines {
        if out.len() == lines - 1 || width(face, remaining) <= max_width {
            out.push(fit(face, remaining, max_width));
            break;
        }
        let mut split = remaining.len();
        let mut last_space = 0;
        let mut used = 0.;
        for (i, cluster) in clusters::cluster_indices(remaining) {
            used += advance_cluster(face, cluster);
            if cluster == " " {
                last_space = i;
            }
            if used > max_width {
                split = if last_space > 0 { last_space } else { i };
                break;
            }
        }
        if split == 0 {
            break;
        }
        out.push(remaining[..split].trim_end().to_owned());
        remaining = remaining[split..].trim_start();
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_title_faces_draw_the_czech_alphabet_in_their_own_weight() {
        // Song, album and artist names use S25 (Now Playing), S20 and S10. A letter they lack
        // is drawn from the lighter 24 px fallback page, scaled, and looks blurred.
        for face in [Face::S10, Face::S20, Face::S25, Face::R15, Face::S15] {
            // Every letter Czech adds to ASCII, and the acute vowels.
            for ch in "ČčĎďĚěŇňŘřŠšŤťŮůŽž".chars().chain("ÁáÉéÍíÓóÚúÝý".chars())
            {
                assert!(
                    matches!(lookup(face, ch), Some(Source::Exact(_))),
                    "{ch} in {face:?}"
                );
            }
        }
    }

    #[test]
    fn exact_sets_cover_latin_greek_and_cyrillic_and_fall_back_for_the_rest() {
        assert!(matches!(lookup(Face::R15, 'a'), Some(Source::Exact(_))));
        assert!(matches!(lookup(Face::R15, 'é'), Some(Source::Exact(_))));
        assert!(matches!(lookup(Face::R15, 'ł'), Some(Source::Exact(_))));
        // Y2Reborn #221: Greek and Cyrillic at the exact size in both weights, so they are
        // sharp and bold where Latin is; the rarer Cyrillic letters stay on the 24 px page.
        for ch in ['Ж', 'я', 'ї', 'Ґ', 'Ω', 'ά'] {
            assert!(
                matches!(lookup(Face::R15, ch), Some(Source::Exact(_))),
                "{ch}"
            );
            assert!(
                matches!(lookup(Face::S17, ch), Some(Source::Exact(_))),
                "{ch}"
            );
            assert!(
                matches!(lookup(Face::S25, ch), Some(Source::Exact(_))),
                "{ch}"
            );
        }
        assert!(matches!(lookup(Face::R15, 'Ҙ'), Some(Source::Fallback(_))));
        assert!(matches!(lookup(Face::S36, 'a'), Some(Source::Fallback(_))));
        // CJK comes from the CJK font at the face's size; only without the
        // font (host, older image) does it show the replacement glyph.
        if glyph_cache::available() {
            assert!(matches!(lookup(Face::R15, '音'), Some(Source::Runtime(g)) if g.px == 15));
        } else {
            assert!(matches!(lookup(Face::R15, '音'), Some(Source::Fallback(g)) if g.0 == 0xFFFD));
        }
        // Characters no font has still show the replacement glyph.
        assert!(
            matches!(lookup(Face::R15, '\u{10FFFD}'), Some(Source::Fallback(g)) if g.0 == 0xFFFD)
        );
    }

    #[test]
    fn cjk_widths_fit_and_wrap_with_the_font() {
        if !glyph_cache::available() {
            eprintln!("CJK font not available; skipped");
            return;
        }
        // Ideographs and kana advance one em; Hangul 0.92 em.
        assert!((width(Face::R15, "宇多田ヒカル") - 90.).abs() < 0.1);
        assert!((width(Face::S20, "아이유") - 3. * 18.4).abs() < 0.1);
        let mixed = width(Face::R15, "残酷な天使のテーゼ (Director's Edit)");
        assert!(mixed > width(Face::R15, "残酷な天使のテーゼ") + width(Face::R15, "(Director's"));
        let cut = fit(
            Face::R15,
            "「残酷な天使のテーゼ」とても長いタイトルの曲です",
            120.,
        );
        assert!(
            cut.ends_with('…') && width(Face::R15, &cut) <= 120.,
            "{cut}"
        );
        assert_eq!(cut.chars().count(), 8, "{cut}");
        // No spaces: lines break between characters, each within the box.
        let lines = wrap(Face::S25, "残酷な天使のテーゼ魂のルフラン", 150., 2);
        assert_eq!(lines.len(), 2);
        assert!(
            lines.iter().all(|l| width(Face::S25, l) <= 150.),
            "{lines:?}"
        );
        assert_eq!(lines[0], "残酷な天使の");
    }

    #[test]
    fn format_characters_and_decomposed_accents_need_no_font() {
        assert!(matches!(lookup(Face::R15, '\u{200D}'), Some(Source::Blank)));
        assert!(matches!(lookup(Face::R15, '\u{00AD}'), Some(Source::Blank)));
        // macOS-style "e" + U+0301 is the pages' "é", same width.
        let Some(Source::Exact(composed)) = lookup_cluster(Face::R15, "e\u{0301}") else {
            panic!("composed accent");
        };
        assert_eq!(composed.0, u32::from('é'));
        assert_eq!(
            width(Face::R15, "Beyonce\u{0301}"),
            width(Face::R15, "Beyoncé")
        );
        // A letter whose accent has no composed form is shaped by a font
        // with both (CJK has Latin and U+0301); without one, the base shows.
        assert!(match lookup_cluster(Face::R15, "q\u{0301}") {
            Some(Source::Shaped(s)) => s.placements(15).count() == 2,
            Some(Source::Exact(g)) => g.0 == u32::from('q') && !glyph_cache::available(),
            _ => false,
        });
    }

    fn emoji_fonts() -> bool {
        use reborn_graphics::FallbackFont::*;
        let all = [Emoji, Symbols, Symbols2]
            .into_iter()
            .all(glyph_cache::has_font);
        if !all {
            eprintln!("emoji/symbol fonts not available; skipped");
        }
        all
    }

    fn shaped(face: Face, cluster: &str) -> Arc<Shaped> {
        match lookup_cluster(face, cluster) {
            Some(Source::Shaped(s)) => s,
            other => panic!("{cluster:?} was not shaped: {other:?}"),
        }
    }

    /// Y2Reborn #213 with the image's fonts: point `REBORN_EMOJI_FONT`,
    /// `REBORN_SYMBOLS_FONT` and `REBORN_SYMBOLS2_FONT` at them.
    #[test]
    fn emoji_and_symbols_come_from_their_fonts() {
        use reborn_graphics::FallbackFont::{Emoji, Symbols, Symbols2};
        if !emoji_fonts() {
            return;
        }
        let from = |ch| match lookup(Face::R15, ch) {
            Some(Source::Runtime(g)) => Some(g.font),
            _ => None,
        };
        assert_eq!(from('🎧'), Some(Emoji));
        assert_eq!(from('⌬'), Some(Symbols));
        assert_eq!(from('🜁'), Some(Symbols));
        assert_eq!(from('⏻'), Some(Symbols2));
        assert_eq!(from('✗'), Some(Symbols2));
        // Emoji with a text default stay text unless asked (U+FE0F).
        assert_ne!(from('☀'), Some(Emoji));
        // The selector stays in the run as an invisible zero-width glyph.
        let advancing = |s: &Shaped| s.placements(15).filter(|p| p.glyph.advance > 0.).count();
        let sun = shaped(Face::R15, "☀\u{FE0F}");
        assert_eq!(advancing(&sun), 1);
        // Sequences are one glyph from the font's ligatures, about an em wide.
        for sequence in [
            "❤\u{FE0F}",
            "👨\u{200D}👩\u{200D}👧",
            "👍\u{1F3FD}",
            "🇩🇪",
            "🏴\u{E0067}\u{E0062}\u{E0065}\u{E006E}\u{E0067}\u{E007F}",
            "1\u{FE0F}\u{20E3}",
            "🏳\u{FE0F}\u{200D}🌈",
        ] {
            let s = shaped(Face::R15, sequence);
            assert_eq!(advancing(&s), 1, "{sequence:?} gave {s:?}");
            let w = s.advance(15);
            assert!((12. ..=20.).contains(&w), "{sequence:?} is {w} px");
            assert!((w - width(Face::R15, sequence)).abs() < 0.01);
        }
        // A ZWJ sequence the font does not know falls apart into its emoji.
        let unknown = shaped(Face::R15, "🎧\u{200D}🦕");
        assert_eq!(advancing(&unknown), 2);
        // Drawn glyphs have ink in the runtime page.
        let g = sun.placements(20).next().expect("one glyph").glyph;
        let placed = glyph_cache::place(g).expect("placed");
        assert!(placed.src[2] >= 12 && placed.src[3] >= 12, "{placed:?}");
    }

    #[test]
    fn fit_and_wrap_never_split_an_emoji() {
        if !emoji_fonts() {
            return;
        }
        let name = "Road trip 👨\u{200D}👩\u{200D}👧🇮🇹🇫🇷👍\u{1F3FD}🚗 summer";
        let whole: Vec<&str> = clusters::clusters(name).collect();
        for max in (40..200).step_by(7) {
            let cut = fit(Face::R15, name, max as f32);
            assert!(width(Face::R15, &cut) <= max as f32, "{cut}");
            let body = cut.strip_suffix('…').unwrap_or(&cut);
            let parts: Vec<&str> = clusters::clusters(body).collect();
            assert_eq!(parts, whole[..parts.len()], "{max}: {cut}");
        }
        let lines = wrap(Face::S20, "🎉🎉🎉🎉🎉🎉🎉🎉🎉🎉🎉🎉🎉🎉🎉🎉", 100., 3);
        assert!(lines.len() >= 2, "{lines:?}");
        assert!(lines.iter().all(|l| width(Face::S20, l) <= 100.));
        assert!(lines[0].chars().all(|c| c == '🎉'));
    }

    #[test]
    fn widths_grow_with_size_and_tracking() {
        assert!(width(Face::R11, "Reborn") < width(Face::R15, "Reborn"));
        assert!(width_tracked(Face::S10, "ARTISTS", 1.5) > width(Face::S10, "ARTISTS"));
        assert_eq!(width(Face::R13, ""), 0.);
    }

    #[test]
    fn fit_and_wrap_respect_the_box() {
        let long = "A very long title that extends well beyond the edge of a small player";
        let cut = fit(Face::R15, long, 200.);
        assert!(cut.ends_with('…') && width(Face::R15, &cut) <= 200.);
        let lines = wrap(Face::S25, long, 220., 2);
        assert_eq!(lines.len(), 2);
        assert!(lines.iter().all(|l| width(Face::S25, l) <= 220.));
        assert_eq!(fit(Face::R15, "Short", 200.), "Short");
    }
}
