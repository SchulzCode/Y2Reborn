//! Wheel Test (Settings → System → Diagnostics): switches the wheel controller's test mode on while the screen is open
//! and reads the pads under the thumb into it. Nothing else in the player writes to the controller.
use crate::*;
use reborn_platform::haptics::{Motor, Player, PAD_DOWN, PAD_UP};
use reborn_platform::wheel::{WheelChip, MODE_TEST};

/// How often the controller is read while the screen shows (125 times a second: the lift click must not lag).
pub(crate) const READ_EVERY: Duration = Duration::from_millis(8);
/// A screen with nothing moving is drawn at least this often, so that the count of reads is seen to run.
const REDRAW_EVERY: Duration = Duration::from_millis(250);

/// What the thumb did.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub(crate) enum Contact {
    /// The thumb came down on the pads.
    Down,
    /// The thumb left the pads.
    Up,
}

/// Tells touch-down from lift out of the reads, one `touched` per read. The first read of no touch is the lift, so
/// that the click does not lag.
#[derive(Debug, Default)]
pub(crate) struct Touching {
    down: bool,
}

impl Touching {
    pub(crate) fn read(&mut self, touched: bool) -> Option<Contact> {
        let was = std::mem::replace(&mut self.down, touched);
        match (was, touched) {
            (false, true) => Some(Contact::Down),
            (true, false) => Some(Contact::Up),
            _ => None,
        }
    }
}

#[derive(Default)]
pub(crate) struct Controller {
    /// The controller in test mode: there only while the screen shows.
    chip: Option<WheelChip>,
    /// This visit could not open the controller or switch the mode on.
    failed: bool,
    started: Option<Instant>,
    read: Option<Instant>,
    drawn: Option<Instant>,
    touching: Touching,
    /// The motor for the feel of the pads: opened at the first touch, dropped (and so put off) with the screen.
    feel: Option<Player>,
    /// The motor did not open or failed in this visit.
    feel_failed: bool,
}

impl Controller {
    /// This visit could not open the controller, so there is nothing to read.
    pub(crate) fn failed(&self) -> bool {
        self.failed
    }

    /// One pass of the main loop: opens and reads while the screen is `live`, and puts the controller back (dropping
    /// the handle does it) as soon as it is not. Plays the haptic feel of the thumb coming down on the pads and
    /// leaving them. Returns whether the screen needs drawing.
    fn tick(
        &mut self,
        live: bool,
        view: &mut reborn_ui::wheel_test_view::View,
        log: &Observer,
    ) -> bool {
        if !live {
            *self = Self::default();
            return false;
        }
        let now = Instant::now();
        // The screen may come back after going off or under a sheet: nothing of the last visit shows.
        if self.started.is_none() {
            view.reset();
        }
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
                    return true;
                }
            }
        }
        let Some(chip) = &mut self.chip else {
            return false;
        };
        if self
            .read
            .is_some_and(|at| now.duration_since(at) < READ_EVERY)
        {
            return false;
        }
        self.read = Some(now);
        let before = (view.mask(), view.live());
        // A frame from before the test mode was written again (after a resume) has no pad mask.
        let mask = chip
            .sample()
            .filter(|s| s.valid && s.mode == MODE_TEST)
            .map(|s| s.mask);
        let millis = now.duration_since(started).as_millis();
        view.feed(mask, u64::try_from(millis).unwrap_or(u64::MAX));
        if let Some(contact) = self.touching.read(mask.is_some_and(|m| m != 0)) {
            self.feel(contact, log);
        }
        let redraw = self
            .drawn
            .is_none_or(|at| now.duration_since(at) >= REDRAW_EVERY);
        let changed = redraw || before != (view.mask(), view.live()) || view.moving();
        if changed {
            self.drawn = Some(now);
        }
        changed
    }

    /// The haptic feel of `contact`, whatever the Haptics setting says: this screen is where it is tried.
    fn feel(&mut self, contact: Contact, log: &Observer) {
        if self.feel_failed {
            return;
        }
        if self.feel.as_ref().is_some_and(Player::failed) {
            self.feel = None;
            self.feel_failed = true;
            warn_haptics(log, "the motor stopped answering");
            return;
        }
        if self.feel.is_none() {
            match Motor::open().and_then(Player::spawn) {
                Ok(player) => self.feel = Some(player),
                Err(e) => {
                    self.feel_failed = true;
                    warn_haptics(log, &e.to_string());
                    return;
                }
            }
        }
        if let Some(player) = &self.feel {
            player.play(match contact {
                Contact::Down => &PAD_DOWN,
                Contact::Up => &PAD_UP,
            });
        }
    }
}

fn warn_haptics(log: &Observer, message: &str) {
    log.emit(
        Level::Warn,
        "input",
        "haptics_failed",
        message,
        None,
        json!({}),
    );
}

impl Runtime {
    /// Wheel Test has the controller: it is lit, on top and nothing lies over it.
    pub(crate) fn wheel_test_live(&self) -> bool {
        !self.model.screen_off && self.ui.wheel_test_live(&self.model)
    }

    /// The controller is read now, so the main loop has to come round for it.
    pub(crate) fn wheel_test_polls(&self) -> bool {
        self.wheel_test_live() && !self.wheel_test.failed()
    }

    pub(crate) fn wheel_test_tick(&mut self, log: &Observer) {
        let live = self.wheel_test_live();
        if self.wheel_test.tick(live, &mut self.ui.wheel_test, log) {
            self.dirty.mark_render();
        }
        // A thumb on the pads is use: the screen does not time out under it, as it does not under a film.
        if live && self.ui.wheel_test.moving() {
            self.last_activity = Instant::now();
        }
    }
}
