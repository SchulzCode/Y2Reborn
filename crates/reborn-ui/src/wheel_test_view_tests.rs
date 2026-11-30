use super::*;

fn page(mask: Option<u16>) -> (Ui, AppModel) {
    let mut ui = Ui::default();
    let mut m = AppModel::default();
    ui.open_wheel_test(&mut m);
    ui.wheel_test.feed(mask, 100);
    (ui, m)
}

fn draw_quads(ui: &Ui, m: &AppModel) -> usize {
    let mut c = Canvas::new();
    draw(&mut c, ui, m);
    let quads = c.finish();
    for q in &quads {
        assert!(q.x.is_finite() && q.y.is_finite() && q.w >= 0. && q.h >= 0.);
    }
    quads.len()
}

#[test]
fn opening_the_screen_starts_from_nothing() {
    let mut ui = Ui::default();
    let mut m = AppModel::default();
    ui.wheel_test.feed(Some(0b11), 10);
    ui.open_wheel_test(&mut m);
    assert!(shows(&m));
    assert_eq!(ui.wheel_test.mask(), 0);
}

#[test]
fn it_draws_with_no_chip_no_touch_one_touch_and_two_fingers() {
    let (mut ui, m) = page(None);
    assert!(draw_quads(&ui, &m) > 0);
    ui.wheel_test.set_missing();
    assert!(draw_quads(&ui, &m) > 0);
    let quads = |mask| {
        let (ui, m) = page(Some(mask));
        draw_quads(&ui, &m)
    };
    let (none, one, two) = (quads(0), quads(0b100), quads(0b11_0000_0000_0110));
    assert!(none > 0 && one > 0 && two > 0);
    // A thumb adds its marker over the empty ring
    assert!(one > none);
}

#[test]
fn a_lit_pad_is_drawn_in_the_accent_and_an_unlit_one_is_not() {
    let (ui, m) = page(Some(1 << 4));
    let mut c = Canvas::new();
    draw(&mut c, &ui, &m);
    let accent = c
        .finish()
        .iter()
        .filter(|q| q.color == color::ACCENT)
        .count();
    // One pad is PIECES ribbons
    assert_eq!(accent, PIECES);
}

#[test]
fn the_wheel_and_select_stay_on_the_screen_and_back_does_not() {
    let (mut ui, m) = page(Some(0));
    for action in [
        Action::WheelClockwise(1),
        Action::WheelCounterClockwise(3),
        Action::Select,
    ] {
        assert!(ui.wheel_test_action(&m, action).is_some(), "{action:?}");
    }
    assert!(ui.wheel_test_action(&m, Action::Back).is_none());
    let other = AppModel::default();
    assert!(ui.wheel_test_action(&other, Action::Select).is_none());
}

#[test]
fn back_leaves_to_diagnostics() {
    let mut ui = Ui::default();
    let mut m = AppModel {
        screen: Screen::Diagnostics,
        ..AppModel::default()
    };
    ui.open_wheel_test(&mut m);
    assert!(shows(&m));
    ui.model_action(&mut m, Action::WheelClockwise(2));
    ui.model_action(&mut m, Action::Select);
    assert!(shows(&m));
    ui.model_action(&mut m, Action::Back);
    assert_eq!(m.screen, Screen::Diagnostics);
}

#[test]
fn the_diagnostics_row_opens_it() {
    let mut ui = Ui::default();
    let mut m = AppModel {
        screen: Screen::Diagnostics,
        ..AppModel::default()
    };
    let rows = ui.rows(&m, &[]);
    let at = rows
        .iter()
        .position(|r| r.key == "diag:wheel_test")
        .expect("the row");
    m.navigation.focus = at;
    ui.model_action(&mut m, Action::Select);
    assert!(shows(&m));
}

#[test]
fn a_touch_keeps_the_screen_moving_until_its_trail_fades() {
    let mut view = View::default();
    assert!(!view.moving());
    view.feed(Some(1 << 2), 0);
    assert!(view.moving());
    view.feed(Some(1 << 3), 20);
    view.feed(Some(0), 40);
    assert_eq!(view.mask(), 0);
    assert!(view.moving(), "the trail still shows");
    view.feed(Some(0), 40 + pads::TRAIL_MS + 1);
    assert!(!view.moving());
}

#[test]
fn no_frame_is_no_touch() {
    let mut view = View::default();
    view.feed(Some(0b111), 0);
    view.feed(None, 20);
    assert_eq!(view.mask(), 0);
    assert!(!view.live);
}

#[test]
fn the_lit_pads_are_listed_by_number() {
    assert_eq!(lit_pads(0), "–");
    assert_eq!(lit_pads(0b111000), "3 4 5");
    assert_eq!(lit_pads(1 << 14 | 1), "0 14");
}

#[test]
fn the_four_buttons_sit_at_12_3_6_and_9_oclock() {
    let at = |pad: f32| point(pad_edge(pad), OUTER);
    let [x, y] = at(3.75);
    assert!((x - CX).abs() < 0.01 && (y - (CY - OUTER)).abs() < 0.01);
    let [x, y] = at(7.5);
    assert!((x - (CX + OUTER)).abs() < 0.01 && (y - CY).abs() < 0.01);
    let [x, y] = at(11.25);
    assert!((x - CX).abs() < 0.01 && (y - (CY + OUTER)).abs() < 0.01);
    let [x, y] = at(15.);
    assert!((x - (CX - OUTER)).abs() < 0.01 && (y - CY).abs() < 0.01);
}

#[test]
fn a_pairing_request_or_an_alert_over_the_screen_takes_the_wheel_and_select() {
    let (mut ui, m) = page(Some(0));
    ui.pairing = Some("Speaker".into());
    assert!(ui.wheel_test_action(&m, Action::Select).is_none());
    ui.pairing = None;
    ui.alert = Some(crate::Alert::BatteryLow);
    assert!(ui.wheel_test_action(&m, Action::Select).is_none());
}

#[test]
fn a_custom_button_layout_does_not_apply_on_the_screen() {
    let (ui, m) = page(Some(0));
    assert!(ui.button_context(&m).protected);
}
