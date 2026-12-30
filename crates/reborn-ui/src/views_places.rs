//! Settings in two halves: the rows on the left, and beside them what there is to know about the one
//! in focus. On the first page that is what stands inside a place and how it is set; on the pages
//! under it, how the setting stands and what it does.
use crate::{
    canvas::{Canvas, Icon, Moving},
    components, pages,
    pages::Page,
    settings_help,
    text::{self, Face},
    theme::{alpha, color, fade, HEIGHT},
    views_store::skin_picture,
    Item, RowKind, Ui,
};
use reborn_core::{AppModel, Screen, Track};

const TOP: f32 = 38.;
const ROW: f32 = 45.;
/// Rows that stand whole; the next one runs off the screen's edge, as on Home.
const SHOWN: usize = 6;
/// Where the list ends and the panel stands.
const LIST_END: f32 = 254.;
const PANEL: [f32; 4] = [268., 42., 202., 308.];
const PANEL_ROW: f32 = 26.;

pub(crate) fn root(
    c: &mut Canvas,
    ui: &Ui,
    m: &AppModel,
    tracks: &[Track],
    page: &Page,
    interactive: bool,
) {
    let focus = list(c, ui, m, page, interactive, place);
    if let Some(row) = page.rows.get(focus) {
        let hint = page.status.as_deref().unwrap_or_default();
        panel(c, ui, m, tracks, row, hint);
    }
}

/// The left half: `draw` puts each row at its place. Returns the row in focus.
fn list(
    c: &mut Canvas,
    ui: &Ui,
    m: &AppModel,
    page: &Page,
    interactive: bool,
    draw: impl Fn(&mut Canvas, &Item, f32, bool),
) -> usize {
    let count = page.rows.len();
    let focus = m.navigation.focus.min(count.saturating_sub(1));
    // One more than on Home's kind of window fits when it is the last one.
    let shown = if count == SHOWN + 1 { count } else { SHOWN };
    let first = ui.group_window(m, focus, shown, count);
    let start = c.draw.len();
    for (slot, row) in page.rows.iter().skip(first).take(shown + 1).enumerate() {
        let y = TOP + slot as f32 * ROW;
        draw(c, row, y, interactive && first + slot == focus);
    }
    c.mark_moving(Moving::List {
        start,
        end: c.draw.len(),
        top: TOP,
        bottom: HEIGHT,
        row_h: ROW,
        first,
    });
    // More below: the last row fades into the page instead of a scroll bar between the halves.
    let below = f32::from(u8::from(first + shown < count));
    let more = ui.ease("settings:more", None, below, crate::motion::CALM, 0.02);
    if more > 0. {
        let edge = TOP + shown as f32 * ROW;
        let veil = fade(alpha(color::BG, 0xF0), more);
        c.fade_from_bottom(0., edge, LIST_END, HEIGHT - edge, veil);
    }
    focus
}

/// The settings pages drawn in two halves: the ones whose rows are settings or a setting's
/// choices. Devices, networks, the equalizer, the buttons and the like have pages of their own.
pub(crate) fn in_halves(m: &AppModel, page: &Page) -> bool {
    let choices = matches!(
        m.screen,
        Screen::Crossfade | Screen::ScreenTimeout | Screen::HeadphoneLevel | Screen::DacFilter
    );
    let own = match m.screen {
        Screen::Customize => crate::buttons_page::face(m).is_some(),
        Screen::SettingsLibrary => m.navigation.filter == crate::list_actions::UNREAD,
        _ => false,
    };
    (choices || settings_help::explained(m))
        && !own
        && page.hero.is_none()
        && page.facts.is_empty()
        && !page.rows.is_empty()
}

/// A page of settings: its rows, and the one in focus explained beside them.
pub(crate) fn halves(c: &mut Canvas, ui: &Ui, m: &AppModel, page: &Page, interactive: bool) {
    let accent = ui.accent();
    let focus = list(c, ui, m, page, interactive, |c, row, y, focused| {
        setting(c, row, y, focused, accent);
    });
    if let Some(row) = page.rows.get(focus) {
        explained(c, ui, m, row, page.status.as_deref().unwrap_or_default());
    }
}

/// A setting on the left: its name, under it how it is set, or its switch or check.
fn setting(c: &mut Canvas, row: &Item, y: f32, focused: bool, accent: u32) {
    const X: f32 = 24.;
    let mid = y + ROW / 2.;
    if focused && row.enabled {
        components::focus_row(c, 10., y + 1., LIST_END - 10., ROW - 2.);
    }
    let right = LIST_END - 12.;
    let end = match row.kind {
        RowKind::Toggle(on) => {
            components::toggle(c, right, mid, on);
            right - 52.
        }
        RowKind::Check(true) => {
            components::check(c, right - 10., mid, accent);
            right - 26.
        }
        RowKind::Chevron => {
            components::chevron(c, right - 6., mid);
            right - 18.
        }
        _ => right,
    };
    let tint = if row.enabled { color::TEXT } else { color::DIM };
    let face = if focused { Face::S15 } else { Face::R15 };
    let room = end - X;
    if !row.secondary.is_empty() {
        c.text_mid(X, mid - 8., room, &row.label, face, tint);
        c.text_mid(X, mid + 11., room, &row.secondary, Face::R11, color::MUTED);
    } else if text::width(face, &row.label) <= room {
        c.text_mid(X, mid, room, &row.label, face, tint);
    } else {
        let face = if focused { Face::S13 } else { Face::R13 };
        for (n, line) in text::wrap(face, &row.label, room, 2).iter().enumerate() {
            c.text_mid(X, mid - 9. + n as f32 * 18., room, line, face, tint);
        }
    }
}

/// The panel beside a setting: its name, how it is set, and what it does.
fn explained(c: &mut Canvas, ui: &Ui, m: &AppModel, row: &Item, status: &str) {
    let [x, y, w, h] = PANEL;
    components::card(c, x, y, w, h);
    let (left, width) = (x + 14., w - 28.);
    let mut at = y + 22.;
    for line in text::wrap(Face::S15, &row.label, width, 2) {
        c.text_mid(left, at, width, &line, Face::S15, color::TEXT);
        at += 20.;
    }
    let level = level(ui, m, &row.key);
    let adjusting = level.is_some_and(|(_, adjusting)| adjusting);
    let ink = if adjusting { ui.accent() } else { color::TEXT };
    let value = match row.kind {
        RowKind::Toggle(true) => "On",
        RowKind::Toggle(false) => "Off",
        RowKind::Check(true) => "In use",
        // What a reset does stands under its name; it is no value.
        _ if row.key.starts_with("confirm:") => "",
        _ => row.secondary.as_str(),
    };
    let inside = pages::inside(ui, m, &row.key);
    if !inside.is_empty() {
        let hint = settings_help::hint(&row.key).unwrap_or_default();
        facts(c, &inside, hint, at);
        return;
    }
    if !value.is_empty() {
        at += 6.;
        for line in text::wrap(Face::S20, value, width, 2) {
            c.text_mid(left, at + 2., width, &line, Face::S20, ink);
            at += 26.;
        }
    }
    if let Some((fraction, _)) = level {
        let bar = if adjusting { ui.accent() } else { color::TEXT };
        components::slider(c, left + 6., at + 8., width - 12., fraction, bar, true);
        at += 24.;
    }
    at += 8.;
    // How it came, while it is set otherwise.
    let mut bottom = y + h - 12.;
    if settings_help::restore(m, &row.key).is_some() {
        if let Some(default) = settings_help::default_label(&row.key) {
            let words = format!("Default: {default}. Hold Select for options.");
            let lines = text::wrap(Face::R11, &words, width, 3);
            bottom -= lines.len() as f32 * 15.;
            small(c, &lines, Face::R11, (left, bottom + 7., 15.), color::DIM);
            bottom -= 10.;
        }
    }
    // The longer text where all of it fits; a page's own line comes before both.
    let short = settings_help::hint(&row.key);
    let own = Some(status).filter(|s| !s.is_empty() && Some(*s) != short);
    // A choice says what it means, or else what its setting does.
    let setting = match m.screen {
        Screen::Crossfade => "crossfade",
        Screen::HeadphoneLevel => "hp_level",
        Screen::DacFilter => "dac_filter",
        Screen::ScreenTimeout => "screen_timeout",
        _ => row.key.as_str(),
    };
    let long = settings_help::longer(setting);
    let room = ((bottom - at) / 18.).max(1.) as usize;
    let fits = |words: &&str| text::wrap(Face::R13, words, width, room + 1).len() <= room;
    let words = own.or(long.filter(fits)).or(short).unwrap_or(status);
    let lines = text::wrap(Face::R13, words, width, room);
    small(c, &lines, Face::R13, (left, at + 9., 18.), color::MUTED);
}

/// Lines of text from the middle of the first one down.
fn small(c: &mut Canvas, lines: &[String], face: Face, (x, mid, step): (f32, f32, f32), tint: u32) {
    for (n, line) in lines.iter().enumerate() {
        c.text_mid(x, mid + n as f32 * step, PANEL[2] - 28., line, face, tint);
    }
}

/// Where the slider of a setting with one stands (0 to 1), and whether the wheel moves it now.
fn level(ui: &Ui, m: &AppModel, key: &str) -> Option<(f32, bool)> {
    if key == "brightness" {
        let level = f32::from(m.settings.brightness) / 100.;
        return Some((level, ui.adjusting_brightness));
    }
    crate::fast_scrolling::level(ui, m, key)
}

fn place(c: &mut Canvas, row: &Item, y: f32, focused: bool) {
    let mid = y + ROW / 2.;
    if focused {
        components::focus_row(c, 10., y + 1., LIST_END - 10., ROW - 2.);
    }
    let (tint, icon) = match row.key.as_str() {
        "bluetooth" => (0x3E82FFFF, Icon::Bluetooth),
        "wifi" => (0x3CBE78FF, Icon::Wifi),
        "audio" => (0xFF6E5AFF, Icon::Speaker),
        "theme" => (0xB45AF0FF, Icon::Palette),
        "customize:browsing" => (0x5A78F0FF, Icon::Vinyl),
        "library" => (0xFF7A59FF, Icon::Drive),
        "display" => (0xFFBE3CFF, Icon::Sun),
        "customize" => (0x2EB8C8FF, Icon::Sliders),
        _ => (0x828CA0FF, Icon::Info),
    };
    c.rrect(22., mid - 14., 28., 28., 8., tint);
    c.icon(icon, 36., mid, 17., color::TEXT);
    let face = if focused { Face::S17 } else { Face::R17 };
    c.text_mid(64., mid, LIST_END - 68., &row.label, face, color::TEXT);
}

fn panel(c: &mut Canvas, ui: &Ui, m: &AppModel, tracks: &[Track], place: &Item, hint: &str) {
    let [x, y, w, h] = PANEL;
    components::card(c, x, y, w, h);
    let (left, width) = (x + 14., w - 28.);
    c.text_mid(left, y + 22., width, &place.label, Face::S15, color::TEXT);
    let mut at = y + 42.;
    let mut rows = vec![];
    if place.key == "theme" {
        let picture = [left, at, width, width * 0.75];
        skin_picture(c, ui, &m.settings.theme, picture);
        at += width * 0.75 + 8.;
        rows.push(Item::new("In use", "").with_secondary(&place.secondary));
        let own = (ui.themes.len() + 2).to_string();
        rows.push(Item::new("On this player", "").with_secondary(own));
        if !ui.store.skins.is_empty() {
            let more = ui.store.skins.len().to_string();
            rows.push(Item::new("In the store", "").with_secondary(more));
        }
    } else {
        let inside = pages::place(ui, m, tracks, &place.key);
        rows.extend(inside.rows);
        if let (true, Some(words)) = (rows.is_empty(), inside.hero) {
            rows.push(Item::new(words.title, ""));
        }
    }
    facts(c, &rows, hint, at);
}

/// The panel from `at` down: rows and how they are set, and at the bottom what the place is for.
fn facts(c: &mut Canvas, rows: &[Item], hint: &str, mut at: f32) {
    let [x, y, w, h] = PANEL;
    let (left, width) = (x + 14., w - 28.);
    let lines = text::wrap(Face::R11, hint, width, 4);
    let hint_top = y + h - 10. - lines.len() as f32 * 15.;
    let room = ((hint_top - 6. - at) / PANEL_ROW).max(0.) as usize;
    for row in rows.iter().take(room) {
        fact(c, row, left, at + PANEL_ROW / 2., width);
        at += PANEL_ROW;
    }
    small(c, &lines, Face::R11, (left, hint_top + 7., 15.), color::DIM);
}

/// A row of the place and how it is set.
fn fact(c: &mut Canvas, row: &Item, x: f32, mid: f32, width: f32) {
    let value = match row.kind {
        RowKind::Toggle(true) => "On",
        RowKind::Toggle(false) => "Off",
        RowKind::Check(true) => "In use",
        _ => row.secondary.as_str(),
    };
    let label = text::width(Face::R13, &row.label).min(width);
    c.text_mid(x, mid, width, &row.label, Face::R13, color::MUTED);
    // Whole or not at all: the page itself has the room for a long one.
    let room = width - label - 8.;
    let faces = [Face::S13, Face::R11];
    if let Some(face) = faces.into_iter().find(|f| text::width(*f, value) <= room) {
        c.text_mid_right(x + width, mid, value, face, color::TEXT);
    }
}
