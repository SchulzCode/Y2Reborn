//! Wheel Test (Settings → System → Diagnostics): switches the wheel controller's test mode on while the screen is open
//! and reads the pads under the thumb into it. Nothing else in the player writes to the controller.
use crate::*;
use reborn_platform::wheel::WheelChip;

/// How often the controller is read while the screen shows (50 times a second).
pub(crate) const READ_EVERY: Duration = Duration::from_millis(20);
/// A screen with nothing moving is drawn at least this often, so that the count of reads is seen to run.
const REDRAW_EVERY: Duration = Duration::from_millis(250);

#[derive(Default)]
pub(crate) struct Controller {
    /// The controller in test mode: there only while the screen shows.
    chip: Option<WheelChip>,
    /// This visit could not open the controller or switch the mode on.
    failed: bool,
    started: Option<Instant>,
    read: Option<Instant>,
    drawn: Option<Instant>,
}

impl Controller {
    /// The screen shows now, so the controller is read.
    pub(crate) fn active(model: &AppModel) -> bool {
        reborn_ui::wheel_test_view::shows(model) && !model.screen_off
    }

    /// One pass of the main loop: opens and reads while the screen shows, and puts the controller back (dropping the
    /// handle does it) as soon as it does not. Returns whether the screen needs drawing and whether a thumb
    /// just touched the pads.
    fn tick(
        &mut self,
        model: &AppModel,
        view: &mut reborn_ui::wheel_test_view::View,
    ) -> (bool, bool) {
        if !Self::active(model) {
            *self = Self::default();
            return (false, false);
        }
        let now = Instant::now();
        let started = *self.started.get_or_insert(now);
        if self.chip.is_none() && !self.failed {
            let ready = WheelChip::open().ok().and_then(|mut chip| {
                let on = chip.enter();
                on.then_some(chip)
            });
            match ready {
                Some(chip) => self.chip = Some(chip),
                None => {
                    self.failed = true;
                    view.set_missing();
                    return (true, false);
                }
            }
        }
        let Some(chip) = &mut self.chip else {
            return (false, false);
        };
        if self
            .read
            .is_some_and(|at| now.duration_since(at) < READ_EVERY)
        {
            return (false, false);
        }
        self.read = Some(now);
        let before = (view.mask(), view.live());
        let mask = chip.sample().filter(|s| s.valid).map(|s| s.mask);
        let millis = now.duration_since(started).as_millis();
        view.feed(mask, u64::try_from(millis).unwrap_or(u64::MAX));
        let redraw = self
            .drawn
            .is_none_or(|at| now.duration_since(at) >= REDRAW_EVERY);
        let changed = redraw || before != (view.mask(), view.live()) || view.moving();
        if changed {
            self.drawn = Some(now);
        }
        (changed, before.0 == 0 && view.mask() != 0)
    }
}

impl Runtime {
    /// True when a thumb just touched the pads (the screen's haptic tick).
    pub(crate) fn wheel_test_tick(&mut self) -> bool {
        let (draw, touched) = self.wheel_test.tick(&self.model, &mut self.ui.wheel_test);
        if draw {
            self.dirty.mark_render();
        }
        // A thumb on the pads is use: the screen does not time out under it, as it does not under a film.
        if Controller::active(&self.model) && self.ui.wheel_test.moving() {
            self.last_activity = Instant::now();
        }
        touched
    }
}
