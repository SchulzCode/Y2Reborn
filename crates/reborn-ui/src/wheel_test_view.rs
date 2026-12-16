//! Wheel Test (Settings → System → Diagnostics): the click wheel's 15 touch pads as a ring, drawn as Classy's Wheel Test
//! draws them, with the numbers beside it.
//!
//! The runtime reads the controller (`reborn_platform::wheel`) while this screen is open and hands each frame to
//! [`View::feed`]; the pad math is `wheel_test`. The wheel and Select do nothing here (the steps the controller still
//! sends must not navigate away from the pads), Back leaves.
use crate::{
    canvas::{Canvas, Icon},
    components,
    screens::screen_title,
    text::Face,
    theme::{self, color},
    wheel_test::{self as pads, WheelTest, PADS, POSITIONS},
    Ui,
};
use reborn_core::{Action, AppModel, Effect, Screen};
use std::f32::consts::TAU;

/// Wheel Test is a Diagnostics page (`Screen::DiagnosticSection` with this filter), so a session saved on it reads in
/// older versions too.
pub const FILTER: &str = "wheel_test";

/// Wheel Test shows now.
pub fn shows(model: &AppModel) -> bool {
    model.screen == Screen::DiagnosticSection && model.navigation.filter == FILTER
}

/// The ring's centre and outer radius; the stroke is its width.
const CX: f32 = 340.;
const CY: f32 = 198.;
const OUTER: f32 = 120.;
const STROKE: f32 = 32.;
const INNER: f32 = OUTER - STROKE;
/// The middle of the pads, where the thumb's marker sits.
const MIDDLE: f32 = OUTER - STROKE / 2.;
/// The gap between two pads, along the middle of the ring.
const GAP: f32 = 3.;
/// A pad is drawn as this many pieces so that its curve is smooth.
const PIECES: usize = 3;
/// The left column: its left edge and width.
const LEFT: f32 = 16.;
const COLUMN: f32 = CX - OUTER - 12. - LEFT;
/// The distance of the stats rows.
const ROW: f32 = 40.;

/// What the screen knows of the controller.
#[derive(Debug, Default)]
pub struct View {
    test: WheelTest,
    /// The last read was a real frame.
    live: bool,
    /// The controller could not be opened.
    missing: bool,
    /// The steady clock of the last read, for the trail.
    now_ms: u64,
}

impl View {
    /// A read: the mask of the pads under the thumb, or `None` when the controller gave no frame (asleep, or the bus
    /// did not answer). No frame is no touch.
    pub fn feed(&mut self, mask: Option<u16>, now_ms: u64) {
        self.now_ms = now_ms;
        match mask {
            Some(mask) => {
                self.live = true;
                self.test.update(mask, now_ms);
            }
            None => {
                self.live = false;
                self.test.release();
            }
        }
    }

    /// The controller cannot be opened: the screen says so, with no pad data.
    pub fn set_missing(&mut self) {
        self.missing = true;
        self.live = false;
        self.test.release();
    }

    /// The last read was a real frame.
    pub fn live(&self) -> bool {
        self.live
    }

    /// The pads under the thumb now.
    pub fn mask(&self) -> u16 {
        self.test.mask
    }

    /// Something on the screen still moves with the clock: a touch, or a trail that has not faded.
    pub fn moving(&self) -> bool {
        self.test.mask != 0
            || (0..self.test.trail.len()).any(|i| self.test.trail.strength(i, self.now_ms) > 0.)
    }

    /// A new visit starts from nothing.
    pub fn reset(&mut self) {
        *self = Self::default();
    }
}

impl Ui {
    /// Open the screen (Diagnostics → Wheel Test); the runtime switches the controller's test mode on while it shows.
    pub fn open_wheel_test(&mut self, model: &mut AppModel) -> Effect {
        self.wheel_test.reset();
        Self::go(model, Screen::DiagnosticSection, FILTER);
        Effect::None
    }

    /// The thumb is this screen's to try: it shows and nothing lies over it that needs the wheel or Select.
    pub fn wheel_test_live(&self, model: &AppModel) -> bool {
        shows(model)
            && model.navigation.modal.is_none()
            && self.keyboard.is_none()
            && self.pairing.is_none()
            && self.alert.is_none()
            && !self.update_run
    }

    /// The wheel and Select are the thumb's to try here; the rest (Back, Home, the buttons) work as everywhere.
    pub(crate) fn wheel_test_action(&mut self, model: &AppModel, action: Action) -> Option<Effect> {
        if !self.wheel_test_live(model) {
            return None;
        }
        matches!(
            action,
            Action::WheelClockwise(_) | Action::WheelCounterClockwise(_) | Action::Select
        )
        .then_some(Effect::None)
    }
}

/// A point of the ring: `turns` clockwise from 12 o'clock, at radius `r`.
fn point(turns: f32, r: f32) -> [f32; 2] {
    let angle = turns * TAU;
    [CX + r * angle.sin(), CY - r * angle.cos()]
}

/// Where the middle of pad `pad` (a pad number, or between two) is, in turns clockwise from 12 o'clock. Not wrapped, so
/// that a pad's two edges stay in order across the top.
fn pad_edge(pad: f32) -> f32 {
    (pad - pads::PAD_AT_TOP as f32) / PADS as f32
}

/// The numbers of the lit pads, e.g. "3 4 5"; a dash with none.
fn lit_pads(mask: u16) -> String {
    let list: Vec<String> = (0..PADS)
        .filter(|pad| mask >> pad & 1 == 1)
        .map(|pad| pad.to_string())
        .collect();
    if list.is_empty() {
        "–".into()
    } else {
        list.join(" ")
    }
}

/// The ring: one pad at a time, lit ones in the accent.
fn ring(c: &mut Canvas, mask: u16) {
    let gap = GAP / (TAU * MIDDLE);
    for pad in 0..PADS {
        let lit = mask >> pad & 1 == 1;
        let tint = if lit { color::ACCENT } else { color::GLASS };
        let start = pad_edge(pad as f32 - 0.5) + gap / 2.;
        let end = pad_edge(pad as f32 + 0.5) - gap / 2.;
        for piece in 0..PIECES {
            let a = start + (end - start) * piece as f32 / PIECES as f32;
            let b = start + (end - start) * (piece + 1) as f32 / PIECES as f32;
            components::ribbon(
                c,
                [
                    point(a, OUTER),
                    point(b, OUTER),
                    point(b, INNER),
                    point(a, INNER),
                ],
                [tint; 4],
            );
        }
        let [x, y] = point(pad_edge(pad as f32), MIDDLE);
        let ink = if lit { color::ON_ACCENT } else { color::MUTED };
        c.text_mid_center(x, y, &pad.to_string(), Face::R11, ink);
    }
}

/// The four buttons round the ring: a tick outside each, a sign inside.
fn buttons(c: &mut Canvas) {
    let tick = color::MUTED;
    c.rect(CX - 1., CY - OUTER - 8., 2., 6., tick);
    c.rect(CX - 1., CY + OUTER + 2., 2., 6., tick);
    c.rect(CX - OUTER - 8., CY - 1., 6., 2., tick);
    c.rect(CX + OUTER + 2., CY - 1., 6., 2., tick);
    c.text_mid_center(CX, CY - INNER + 12., "MENU", Face::S10, color::MUTED);
    c.icon(Icon::Next, CX + INNER - 14., CY, 16., color::MUTED);
    c.icon(Icon::Play, CX, CY + INNER - 14., 16., color::MUTED);
    c.icon(Icon::Prev, CX - INNER + 14., CY, 16., color::MUTED);
}

/// The thumb: an open circle on the pads at the centre of the lit ones, and the fading places it left.
fn thumb(c: &mut Canvas, test: &WheelTest, now_ms: u64) {
    for i in 0..test.trail.len() {
        let strength = test.trail.strength(i, now_ms);
        if strength > 0. {
            let [x, y] = point(test.trail.turn(i) as f32, MIDDLE);
            c.disc(x, y, 3., theme::fade(color::TEXT, strength * 0.7));
        }
    }
    if let Some(centre) = test.centre {
        let [x, y] = point(centre as f32, MIDDLE);
        c.ring(x, y, 11., 3., color::TEXT);
    }
}

/// One stat: its label above, its value under it.
fn stat(c: &mut Canvas, y: f32, label: &str, value: &str, legend: bool) {
    let mut x = LEFT;
    if legend {
        c.ring(x + 5., y, 5., 2., color::DIM);
        x += 16.;
    }
    c.text_mid(x, y, COLUMN, label, Face::R11, color::DIM);
    c.text_mid(LEFT, y + 15., COLUMN, value, Face::S15, color::TEXT);
}

pub(crate) fn draw(c: &mut Canvas, ui: &Ui, m: &AppModel) {
    let view = &ui.wheel_test;
    let test = &view.test;
    components::status_bar(c, ui, m, &screen_title(m), true);
    ring(c, test.mask);
    buttons(c);
    thumb(c, test, view.now_ms);
    let degrees = test
        .centre
        .map_or_else(|| "–".into(), |t| pads::degrees(t * 360.));
    c.text_mid_center(CX, CY, &degrees, Face::S25, color::TEXT);
    if !view.live {
        let why = if view.missing {
            "The wheel controller did not open"
        } else {
            "Waiting for the wheel controller"
        };
        c.text_mid(LEFT, 120., COLUMN, "No pad data", Face::S17, color::TEXT);
        for (i, line) in crate::text::wrap(Face::R13, why, COLUMN, 3)
            .iter()
            .enumerate()
        {
            c.text_mid(
                LEFT,
                146. + i as f32 * 18.,
                COLUMN,
                line,
                Face::R13,
                color::MUTED,
            );
        }
        return;
    }
    c.text_mid(
        LEFT,
        58.,
        COLUMN,
        &format!("{PADS} pads · {POSITIONS} positions"),
        Face::R13,
        color::MUTED,
    );
    let centre = test
        .centre
        .map_or_else(|| "–".into(), |t| pads::degrees(t * 360.));
    let groups = test.groups().to_string();
    let turn = pads::turn_text(test.travel);
    let reads = test.reads.to_string();
    let mask = format!("0x{:04X}", test.mask);
    let rows: [(&str, &str, bool); 6] = [
        ("Mask", &mask, false),
        ("Pads", &lit_pads(test.mask), false),
        ("Pad centre", &centre, true),
        ("Groups", &groups, false),
        ("Turn", &turn, false),
        ("Reads", &reads, false),
    ];
    for (i, (label, value, legend)) in rows.into_iter().enumerate() {
        stat(c, 88. + i as f32 * ROW, label, value, legend);
    }
}

#[cfg(test)]
#[path = "wheel_test_view_tests.rs"]
mod tests;
