//! The skin picker and the skin store's pages (`skin_store`).
use crate::{
    canvas::{Canvas, Icon},
    components, motion,
    pages::Page,
    screens::wrap_lines,
    skin_store::{self, ABOUT, PICTURES},
    text::{self, Face},
    theme::{color, fade, HEIGHT, WIDTH},
    views_settings::{group_page, group_rows, hint},
    Item, RowKind, Ui,
};
use reborn_core::AppModel;
use reborn_graphics::{Quad, Tex};

pub(crate) fn screen(
    c: &mut Canvas,
    ui: &Ui,
    m: &AppModel,
    page: &Page,
    focus: usize,
    interactive: bool,
) {
    let filter = m.navigation.filter.as_str();
    if let Some(id) = filter
        .strip_prefix(PICTURES)
        .filter(|_| !page.rows.is_empty())
    {
        pictures(c, ui, page, id, focus);
    } else if let Some(id) = filter.strip_prefix(ABOUT).filter(|_| !page.rows.is_empty()) {
        about(c, ui, m, page, id, focus, interactive);
    } else if filter.is_empty() {
        gallery(c, ui, page, focus);
    } else if page.hero.is_some() {
        group_page(c, ui, m, page, focus, interactive, 38.);
    } else {
        themes(c, ui, m, page, focus, interactive);
    }
}

/// The picture in the middle of the gallery; the ones beside it are smaller.
const LARGE: [f32; 2] = [280., 210.];
const SMALL: f32 = 0.62;
const MIDDLE: f32 = 146.;
const ASIDE: f32 = 186.;

/// Skins: each look as a picture, turned through with the wheel.
fn gallery(c: &mut Canvas, ui: &Ui, page: &Page, focus: usize) {
    let at = ui.ease("skins", None, focus as f32, motion::CALM, 0.002);
    let near = at.round().max(0.) as usize;
    let last = page.rows.len().saturating_sub(1);
    // From the outside in: the one in the middle lies over its neighbours.
    let mut shown: Vec<usize> = (near.saturating_sub(2)..=(near + 2).min(last)).collect();
    shown.sort_by(|a, b| {
        let far = |i: usize| (i as f32 - at).abs();
        far(*b).total_cmp(&far(*a))
    });
    for index in shown {
        let aside = index as f32 - at;
        let part = aside.abs().min(1.);
        let size = 1. - (1. - SMALL) * part;
        let (w, h) = (LARGE[0] * size, LARGE[1] * size);
        let x = WIDTH / 2. + aside * ASIDE - w / 2.;
        let y = MIDDLE - h / 2.;
        look(c, ui, &page.rows[index], [x, y, w, h], index == focus);
        c.rect(x, y, w, h, fade(color::BG, 0.55 * part));
    }
    let Some(row) = page.rows.get(focus) else {
        return;
    };
    let name = text::fit(Face::S20, &row.label, 400.);
    c.text_mid_center(WIDTH / 2., 274., &name, Face::S20, color::TEXT);
    let (line, ink) = if row.key == skin_store::STORE {
        (store_line(ui), color::MUTED)
    } else if !row.secondary.is_empty() {
        (row.secondary.clone(), color::DANGER)
    } else if row.kind == RowKind::Check(true) {
        ("In use".to_owned(), ui.accent())
    } else {
        let id = row.key.trim_start_matches("theme_set:");
        let author = skin_store::author(ui, id);
        let by = (!author.is_empty()).then(|| format!("by {author}"));
        (by.unwrap_or_default(), color::MUTED)
    };
    c.text_mid_center(WIDTH / 2., 298., &line, Face::R13, ink);
    let hint = page.status.clone().unwrap_or_else(|| {
        let own = ["theme_set:", "theme_set:reborn-light", skin_store::STORE];
        let keys = match row.key.as_str() {
            key if key == skin_store::STORE => "Select to browse",
            key if own.contains(&key) => "Select to apply",
            _ => "Select to apply · Hold Select for options",
        };
        format!("{keys} · {} of {}", focus + 1, page.rows.len())
    });
    let hint = text::fit(Face::R11, &hint, WIDTH - 40.);
    c.text_mid_center(WIDTH / 2., 338., &hint, Face::R11, color::DIM);
}

fn store_line(ui: &Ui) -> String {
    match ui.store.skins.len() {
        0 => "Download more skins over Wi-Fi".to_owned(),
        n => components::count(n, "skin in the store", "skins in the store"),
    }
}

/// One look of the gallery.
fn look(c: &mut Canvas, ui: &Ui, row: &Item, place: [f32; 4], centre: bool) {
    let [x, y, w, h] = place;
    match row.key.strip_prefix("theme_set:") {
        Some(id) if centre => skin_picture(c, ui, id, place),
        Some(id) => small_picture(c, ui, id, place),
        None => {
            c.rect(x, y, w, h, color::SHEET);
            c.icon(Icon::Download, x + w / 2., y + h / 2., h * 0.3, ui.accent());
        }
    }
    c.rrect_outline(x, y, w, h, 2., 1., color::GLASS_STRONG);
    if let Some(quad) = c.draw.last_mut() {
        quad.focus_target = centre;
    }
}

/// A skin on the player as it looks: its large picture, until that is there the small one.
pub(crate) fn skin_picture(c: &mut Canvas, ui: &Ui, id: &str, place: [f32; 4]) {
    let ready = ui.store.picture.as_ref();
    match ready.filter(|(skin, _)| skin == id) {
        Some((_, index)) => picture(c, ui, id, *index, place),
        None => small_picture(c, ui, id, place),
    }
}

/// The small picture that came with Reborn, or the skin's colours.
fn small_picture(c: &mut Canvas, ui: &Ui, id: &str, place: [f32; 4]) {
    let [x, y, w, h] = place;
    if let Some(file) = ui.skin_pictures.get(id).and_then(|file| file.to_str()) {
        let key = reborn_core::logo_key(file);
        if ui.thumb_resident(key) {
            // Its square was squeezed out of a whole screen: here it gets its shape back.
            c.draw.push(Quad {
                tex: Tex::Thumb(key),
                ..Quad::rect(x, y, w, h, color::TEXT)
            });
            return;
        }
        ui.want_icon(key, file);
    }
    picture(c, ui, id, usize::MAX - 1, place);
}

const THEME_H: f32 = 50.;
const THEME_ROWS: usize = 6;

/// The theme picker: each look's colours as a swatch, its name and a check;
/// how to add skins follows the last one.
pub(crate) fn themes(
    c: &mut Canvas,
    ui: &Ui,
    m: &AppModel,
    page: &Page,
    focus: usize,
    interactive: bool,
) {
    let accent = ui.accent();
    let first = components::list_window(m, focus, THEME_ROWS);
    for (slot, row) in page.rows.iter().skip(first).take(THEME_ROWS).enumerate() {
        let i = first + slot;
        let y = 40. + slot as f32 * THEME_H;
        let cy = y + THEME_H / 2.;
        if interactive && i == focus && row.enabled {
            components::focus_row(c, 10., y + 1., WIDTH - 24., THEME_H - 2.);
        }
        mark(c, ui, row, cy);
        let face = if interactive && i == focus {
            Face::S15
        } else {
            Face::R15
        };
        let ink = if row.enabled { color::TEXT } else { color::DIM };
        if row.secondary.is_empty() {
            c.text_mid(66., cy, 340., &row.label, face, ink);
        } else {
            c.text_mid(66., cy - 8., 340., &row.label, face, ink);
            c.text_mid(66., cy + 10., 340., &row.secondary, Face::R11, color::MUTED);
        }
        if row.kind == RowKind::Check(true) {
            components::check(c, WIDTH - 40., cy, accent);
        } else if row.kind == RowKind::Chevron {
            c.icon(Icon::Chevron, WIDTH - 34., cy, 14., color::DIM);
        }
    }
    let shown = page.rows.len().saturating_sub(first).min(THEME_ROWS);
    let below = 40. + shown as f32 * THEME_H;
    if first + shown == page.rows.len() && below < HEIGHT - 30. {
        if let Some(status) = &page.status {
            for (n, line) in wrap_lines(status, 400., Face::R11, 2).iter().enumerate() {
                c.text_center(
                    240.,
                    below + 20. + n as f32 * 15.,
                    line,
                    Face::R11,
                    color::DIM,
                );
            }
        }
    }
    if page.rows.len() > THEME_ROWS {
        components::scroll_rail(c, 44., 286., first, page.rows.len(), THEME_ROWS, accent);
    }
}

/// A row's look as a small picture: its background with its accent.
fn mark(c: &mut Canvas, ui: &Ui, row: &Item, cy: f32) {
    let store = row.key.strip_prefix(ABOUT);
    let own = row.key.strip_prefix("theme_set:");
    let Some(id) = store.or(own) else {
        let icon = if row.key == "wifi" {
            Icon::Wifi
        } else {
            Icon::Download
        };
        c.icon(icon, 37., cy, 22., ui.accent());
        return;
    };
    let (bg, tint) = swatch(ui, id);
    c.rrect(22., cy - 15., 30., 30., 8., bg);
    c.rrect_outline(22., cy - 15., 30., 30., 8., 1., color::GLASS);
    c.rrect(28., cy + 3., 18., 5., 2.5, tint);
}

fn swatch(ui: &Ui, id: &str) -> (u32, u32) {
    // Reborn and Reborn Light show their own colours in either look (the light look recolours
    // the frame: there the dark swatch is drawn in what maps to dark, and the other way round).
    match id {
        "" if ui.light => (color::TEXT, color::ACCENT),
        "" => (color::BG, color::ACCENT),
        crate::theme::REBORN_LIGHT if ui.light => (color::BG, color::ACCENT),
        crate::theme::REBORN_LIGHT => (crate::light::BG, crate::light::ACCENT),
        _ => {
            let folder = ui.themes.iter().find(|s| s.id == id);
            folder
                .and_then(|s| s.swatch)
                .or_else(|| ui.store.skin(id)?.swatch)
                .unwrap_or((color::GLASS_STRONG, color::MUTED))
        }
    }
}

/// A skin's picture in this place, or its colours until it is there.
fn picture(c: &mut Canvas, ui: &Ui, id: &str, index: usize, [x, y, w, h]: [f32; 4]) {
    let ready = ui.store.picture.as_ref();
    if ready.is_some_and(|(skin, shown)| skin == id && *shown == index) {
        c.draw.push(Quad {
            tex: Tex::Video,
            ..Quad::rect(x, y, w, h, color::TEXT)
        });
        return;
    }
    let (bg, tint) = swatch(ui, id);
    c.rect(x, y, w, h, bg);
    c.rrect(
        x + w * 0.2,
        y + h * 0.62,
        w * 0.6,
        h * 0.05,
        h * 0.025,
        tint,
    );
}

/// What a skin is: its Now Playing and its words, what can be done below.
fn about(
    c: &mut Canvas,
    ui: &Ui,
    m: &AppModel,
    page: &Page,
    id: &str,
    focus: usize,
    interactive: bool,
) {
    const PICTURE: [f32; 4] = [24., 40., 184., 138.];
    const LEFT: f32 = 224.;
    let width = WIDTH - 24. - LEFT;
    picture(c, ui, id, 0, PICTURE);
    let Some(words) = &page.hero else { return };
    let mut y = 52.;
    for line in text::wrap(Face::S20, &words.title, width, 2) {
        c.text_mid(LEFT, y, width, &line, Face::S20, color::TEXT);
        y += 25.;
    }
    let author = skin_store::author(ui, id);
    if !author.is_empty() {
        c.text_mid(
            LEFT,
            y,
            width,
            &format!("by {author}"),
            Face::R13,
            color::MUTED,
        );
        y += 22.;
    }
    let room = ((PICTURE[1] + PICTURE[3] - y) / 15.).max(1.) as usize;
    for line in text::wrap(Face::R11, &words.body, width, room) {
        c.text_mid(LEFT, y, width, &line, Face::R11, color::DIM);
        y += 15.;
    }
    group_rows(c, ui, m, page, focus, interactive, 186.);
    hint(c, page);
}

/// One picture on the whole screen; the wheel turns to the next.
fn pictures(c: &mut Canvas, ui: &Ui, page: &Page, id: &str, focus: usize) {
    picture(c, ui, id, focus, [0., 0., WIDTH, HEIGHT]);
    let Some(row) = page.rows.get(focus) else {
        return;
    };
    let words = format!("{} · {} of {}", row.label, focus + 1, page.rows.len());
    let width = text::width(Face::S13, &words) + 28.;
    c.rrect(
        (WIDTH - width) / 2.,
        HEIGHT - 38.,
        width,
        28.,
        14.,
        0x000000C8,
    );
    c.text_mid_center(WIDTH / 2., HEIGHT - 24., &words, Face::S13, 0xFFFFFFFF);
}
