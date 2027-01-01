//! Home and Now Playing show the same cover, title, artist and progress wave: between the two
//! these travel to their new places instead of one screen sliding over the other. Each screen
//! notes where it drew them (`Canvas::part`, `Canvas::wave`); what only one screen has fades.
use crate::{
    canvas::Canvas,
    components, motion,
    text::Face,
    theme::{self, HEIGHT, WIDTH},
    Levels,
};
use reborn_graphics::Quad;
use std::{
    hash::{DefaultHasher, Hash, Hasher},
    ops::Range,
};

/// How long the shared elements take, as Cover Flow's flight to an album page.
pub(crate) const MORPH_S: f32 = 0.3;
/// How far Home's own things move left as they leave.
const LEAVE: f32 = 80.;
/// How far below their place Now Playing's own things start.
const RISE: f32 = 24.;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub(crate) enum Part {
    /// The cover's colour behind the screen.
    Glow,
    /// Now Playing's second glow and dark foot: they only fade.
    Backdrop,
    /// The cover's shadow (Now Playing); it travels with the cover.
    Shadow,
    Cover,
    Title,
    Artist,
}

/// Where a part is laid out: its centre and size (a text: its first line and type size).
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub(crate) struct Place {
    cx: f32,
    cy: f32,
    w: f32,
    h: f32,
    /// A text's words: different words do not travel.
    words: u64,
}

impl Place {
    pub fn new(cx: f32, cy: f32, w: f32, h: f32) -> Self {
        Self {
            cx,
            cy,
            w,
            h,
            words: 0,
        }
    }
    pub fn square(x: f32, y: f32, size: f32) -> Self {
        Self::new(x + size / 2., y + size / 2., size, size)
    }
    pub fn text(cx: f32, cy: f32, face: Face, words: &str) -> Self {
        let mut hasher = DefaultHasher::new();
        words.hash(&mut hasher);
        Self {
            words: hasher.finish(),
            ..Self::new(cx, cy, face.px(), face.px())
        }
    }
    fn between(a: Self, b: Self, t: f32) -> Self {
        Self::new(
            lerp(a.cx, b.cx, t),
            lerp(a.cy, b.cy, t),
            lerp(a.w, b.w, t),
            lerp(a.h, b.h, t),
        )
    }
}

/// The progress wave as `components::wave_progress` takes it: drawn anew on the way, so it
/// widens without being stretched.
#[derive(Clone, Copy, Debug)]
pub(crate) struct Wave {
    pub x: f32,
    pub cy: f32,
    pub w: f32,
    pub value: f32,
    pub color: u32,
    pub phase: f32,
    pub amp: f32,
    /// How much of the knob there is, 0 to 1.
    pub knob: f32,
    pub levels: Option<Levels>,
}

/// The parts of one frame, as runs of its quads.
#[derive(Clone, Debug, Default)]
pub(crate) struct Parts {
    marks: Vec<(Part, Range<usize>, Place)>,
    wave: Option<(Range<usize>, Wave)>,
    /// The frame's last quads lie over the screen: a toast, the volume line, Power's ring.
    pub over: usize,
}

impl Parts {
    /// The frame has what travels: a screen with a song.
    pub fn complete(&self) -> bool {
        self.wave.is_some() && self.place(Part::Cover).is_some()
    }
    fn place(&self, part: Part) -> Option<Place> {
        self.marks.iter().find(|m| m.0 == part).map(|m| m.2)
    }
    /// The quads of `frame` that belong to no part.
    fn rest<'a>(&'a self, frame: &'a [Quad]) -> impl Iterator<Item = &'a Quad> {
        let wave = self.wave.as_ref().map(|w| &w.0);
        frame.iter().enumerate().filter_map(move |(i, q)| {
            let marked =
                self.marks.iter().any(|m| m.1.contains(&i)) || wave.is_some_and(|r| r.contains(&i));
            (!marked).then_some(q)
        })
    }
}

impl Canvas {
    /// Note what was drawn since `since` as `part`.
    pub(crate) fn part(&mut self, part: Part, since: usize, place: Place) {
        let range = since..self.draw.len();
        self.parts.marks.push((part, range, place));
    }
    /// Draw the progress wave and note it.
    pub(crate) fn wave(&mut self, wave: Wave) {
        let from = self.draw.len();
        draw_wave(self, wave);
        self.parts.wave = Some((from..self.draw.len(), wave));
    }
}

fn draw_wave(c: &mut Canvas, w: Wave) {
    components::wave_progress(
        c, w.x, w.cy, w.w, w.value, w.color, w.phase, w.amp, w.knob, w.levels,
    );
}

fn lerp(a: f32, b: f32, t: f32) -> f32 {
    a + (b - a) * t
}

/// A frame and its parts.
pub(crate) type Side<'a> = (&'a [Quad], &'a Parts);

/// A frame's screen, and what lies over it.
fn split<'a>((q, p): Side<'a>) -> (&'a [Quad], &'a [Quad]) {
    q.split_at(q.len().saturating_sub(p.over))
}

/// The frame `h` of the way from Home (0) to Now Playing (1). Everything follows from `h`, so a
/// way back taken half way goes over the same frames. `to_playing` says which side is current:
/// its wave keeps moving.
pub(crate) fn morph(home: Side, playing: Side, h: f32, to_playing: bool, light: bool) -> Vec<Quad> {
    let mut out = Vec::with_capacity(home.0.len() + playing.0.len());
    // What lies over a screen does not travel: the current screen's stays on top.
    let ((home_screen, home_over), (playing_screen, playing_over)) = (split(home), split(playing));
    let (home, playing) = ((home_screen, home.1), (playing_screen, playing.1));
    let twin = |a: &Quad, b: &Quad| {
        (a.x, a.y, a.w, a.h, a.color, a.tex, a.src) == (b.x, b.y, b.w, b.h, b.color, b.tex, b.src)
    };
    // What both screens have at the same place stays: the background, the status icons.
    let still: Vec<&Quad> = playing
        .1
        .rest(playing.0)
        .filter(|a| home.1.rest(home.0).any(|b| twin(a, b)))
        .collect();
    let background = |q: &Quad| q.w >= WIDTH && q.h >= HEIGHT;
    out.extend(still.iter().filter(|q| background(q)).map(|q| (*q).clone()));
    // The tinted page lies under the halo; an untinted page's dark foot over its glow.
    let page = |(part, range, _): &(Part, std::ops::Range<usize>, Place)| {
        let quads = playing.0.get(range.clone()).unwrap_or_default();
        *part == Part::Backdrop && quads.iter().any(background)
    };
    if !playing.1.marks.iter().any(page) {
        travel(&mut out, Part::Glow, home, playing, h, (1. - h, h));
        travel(&mut out, Part::Backdrop, home, playing, h, (0., h));
    } else {
        travel(&mut out, Part::Backdrop, home, playing, h, (0., h));
        travel(&mut out, Part::Glow, home, playing, h, (1. - h, h));
    }
    let moving = |q: &&Quad| !still.iter().any(|s| twin(q, s));
    // Home's menu is gone before the cover arrives over its place; Now Playing's controls come
    // once it has left.
    let from = out.len();
    out.extend(home.1.rest(home.0).filter(moving).cloned());
    motion::shift(&mut out[from..], -LEAVE * h);
    motion::fade_all(&mut out[from..], leaving(h));
    let from = out.len();
    out.extend(playing.1.rest(playing.0).filter(moving).cloned());
    for q in &mut out[from..] {
        motion::shift_y(q, RISE * (1. - h));
    }
    motion::fade_all(&mut out[from..], entering(h));
    // Over what comes and goes: a gliding Home list brings a band for its status bar.
    out.extend(
        still
            .iter()
            .filter(|q| !background(q))
            .map(|q| (*q).clone()),
    );
    travel(&mut out, Part::Shadow, home, playing, h, (0., h));
    // The covers are opaque: the new one over the old is a cross-fade without a dip.
    travel(&mut out, Part::Cover, home, playing, h, (1., h));
    travel(&mut out, Part::Title, home, playing, h, (1. - h, h));
    travel(&mut out, Part::Artist, home, playing, h, (1. - h, h));
    if let (Some((_, a)), Some((_, b))) = (&home.1.wave, &playing.1.wave) {
        wave_between(&mut out, a, b, h, to_playing, light);
    }
    out.extend_from_slice(if to_playing { playing_over } else { home_over });
    out
}

/// How much Home's own things still show.
fn leaving(h: f32) -> f32 {
    (1. - 2. * h).max(0.)
}

/// How much Now Playing's own things show: faint until the title and artist have nearly
/// passed their places.
fn entering(h: f32) -> f32 {
    (2. * h - 1.).max(0.).powi(2)
}

/// Both screens' `part`, each at the alpha given, on its way between their places.
fn travel(out: &mut Vec<Quad>, part: Part, home: Side, playing: Side, h: f32, alpha: (f32, f32)) {
    // The shadow is Now Playing's alone and goes where the cover goes.
    let by = if part == Part::Shadow {
        Part::Cover
    } else {
        part
    };
    let way = home.1.place(by).zip(playing.1.place(by));
    // Other words (a station's song, a book's chapter, a title on two lines) stay where they
    // are: one goes, then the other comes.
    let other = way.is_some_and(|(a, b)| a.words != b.words);
    let alpha = if other {
        (leaving(h), entering(h))
    } else {
        alpha
    };
    for (side, alpha) in [(home, alpha.0), (playing, alpha.1)] {
        for (_, range, _) in side.1.marks.iter().filter(|m| m.0 == part) {
            let from = out.len();
            out.extend_from_slice(side.0.get(range.clone()).unwrap_or_default());
            if part == Part::Glow {
                out[from..].iter_mut().for_each(Canvas::whole_glow);
            }
            if let (Some((a, b)), Some(own)) = (way, side.1.place(by)) {
                if part != Part::Backdrop && !other {
                    place(&mut out[from..], own, Place::between(a, b, h));
                }
            }
            motion::fade_all(&mut out[from..], alpha);
        }
    }
}

/// Move and scale quads laid out at `own` to `at`.
fn place(quads: &mut [Quad], own: Place, at: Place) {
    let (sx, sy) = (at.w / own.w, at.h / own.h);
    let x = |v: f32| at.cx + (v - own.cx) * sx;
    let y = |v: f32| at.cy + (v - own.cy) * sy;
    for q in quads {
        (q.x, q.y) = (x(q.x), y(q.y));
        (q.w, q.h) = (q.w * sx, q.h * sy);
        if let Some(w) = q.warp.as_mut() {
            for corner in &mut w.corners {
                *corner = [x(corner[0]), y(corner[1])];
            }
        }
    }
}

fn wave_between(out: &mut Vec<Quad>, a: &Wave, b: &Wave, h: f32, to_playing: bool, light: bool) {
    let now = if to_playing { b } else { a };
    let w = Wave {
        x: lerp(a.x, b.x, h),
        cy: lerp(a.cy, b.cy, h),
        w: lerp(a.w, b.w, h),
        value: lerp(a.value, b.value, h),
        color: theme::mix_rgba(a.color, b.color, h),
        amp: lerp(a.amp, b.amp, h),
        // The knob, and the wave's full height beside it, grow in with their screen.
        knob: lerp(a.knob, b.knob, h),
        ..*now
    };
    let mut c = Canvas::new();
    draw_wave(&mut c, w);
    let mut quads = c.finish();
    if light {
        crate::light::apply(&mut quads);
    }
    out.append(&mut quads);
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::theme::color;

    /// A screen with nothing but a title at `x`.
    fn title(x: f32, words: &str) -> (Vec<Quad>, Parts) {
        let mut c = Canvas::new();
        c.rect(x, 10., 10., 10., color::TEXT);
        c.part(Part::Title, 0, Place::text(x + 5., 15., Face::S15, words));
        (c.draw, c.parts)
    }

    /// Where the title shows a quarter of the way from Home.
    fn shown(a: &str, b: &str) -> Vec<f32> {
        let ((a, ap), (b, bp)) = (title(300., a), title(20., b));
        let frame = morph((&a, &ap), (&b, &bp), 0.25, true, false);
        let visible = frame.iter().filter(|q| q.color & 0xFF != 0);
        visible.map(|q| q.x).collect()
    }

    #[test]
    fn what_stays_is_drawn_over_a_leaving_band() {
        let (mut home, mut playing) = (Canvas::new(), Canvas::new());
        home.rect(400., 10., 10., 10., color::TEXT);
        home.rect(0., 0., WIDTH, 50., color::BG);
        playing.rect(400., 10., 10., 10., color::TEXT);
        let sides = (
            (&home.draw[..], &home.parts),
            (&playing.draw[..], &playing.parts),
        );
        let frame = morph(sides.0, sides.1, 0.25, true, false);
        assert_eq!(frame.last().map(|q| q.x), Some(400.), "the icon is on top");
    }

    #[test]
    fn the_same_words_travel_and_other_words_stay_where_they_are() {
        assert_eq!(shown("Dune", "Dune"), [230., 230.]);
        assert_eq!(shown("Dune", "Arrakis"), [300.]);
    }

    #[test]
    fn the_wave_arrives_as_now_playing_draws_it() {
        let wave = |x, w, knob| Wave {
            x,
            cy: 263.,
            w,
            value: 0.5,
            color: 0xFFB0_4AFF,
            phase: 1.3,
            amp: 3.6,
            knob,
            levels: None,
        };
        let (home, playing) = (wave(272., 168., 0.), wave(26., 428., 1.));
        let mut arrived = vec![];
        wave_between(&mut arrived, &home, &playing, 1., true, false);
        let mut c = Canvas::new();
        draw_wave(&mut c, playing);
        let boxes = |quads: &[Quad]| {
            (quads.iter())
                .map(|q| (q.x, q.y, q.w, q.h))
                .collect::<Vec<_>>()
        };
        assert_eq!(boxes(&arrived), boxes(&c.finish()));
    }
}
