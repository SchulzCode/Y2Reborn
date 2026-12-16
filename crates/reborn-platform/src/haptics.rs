//! The vibration motor (#28): the kernel's `regulator-haptic` force-feedback
//! input on the MT6323 VIBR rail. One rumble effect is uploaded and replayed
//! for every tick; the kernel's memless timer ends it.
//!
//! The driver turns the magnitude into the rail voltage between 1.8 and
//! 2.8 V, and the regulator rounds up to its next step: Light is 2.0 V,
//! Strong is the stock vibrator's fixed 2.8 V.
use std::fs::{self, File, OpenOptions};
use std::io::{self, Write};
use std::os::unix::fs::OpenOptionsExt;
use std::os::unix::io::AsRawFd;
use std::path::PathBuf;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::mpsc::{self, Receiver, RecvTimeoutError, Sender};
use std::sync::Arc;
use std::thread;
use std::time::{Duration, Instant};

use reborn_core::Haptics;

const DEVICE_NAME: &str = "regulator-haptic";
const EV_FF: u16 = 0x15;
const FF_RUMBLE: u16 = 0x50;
/// One tick: the stock firmware's key press (framework-res
/// `config_virtualKeyVibePattern` = 60 ms at the stock 2.8 V). Shorter
/// wheel-step ticks felt buzzy on the owner's player (2026-10-27).
pub const TICK_MS: u16 = 60;
/// A press during a running tick is dropped instead of extending it.
pub const MIN_GAP: Duration = Duration::from_millis(TICK_MS as u64);

/// `_IOW('E', 0x80, struct ff_effect)`.
const EVIOCSFF: u64 = (1 << 30)
    | ((std::mem::size_of::<libc::ff_effect>() as u64) << 16)
    | ((b'E' as u64) << 8)
    | 0x80;

/// The rumble magnitude for a strength; `None` is off.
pub fn magnitude(strength: Haptics) -> Option<u16> {
    match strength {
        Haptics::Off => None,
        // Any magnitude up to a fifth of the range lands on the 2.0 V step.
        Haptics::Light => Some(0x2000),
        Haptics::Strong => Some(0xffff),
    }
}

/// Whether a tick at `now` would play after the one at `last`.
pub fn due(last: Option<Instant>, now: Instant) -> bool {
    last.is_none_or(|last| now.saturating_duration_since(last) >= MIN_GAP)
}

/// The `/dev/input/eventN` of the motor, when the kernel has one.
pub fn device() -> Option<PathBuf> {
    fs::read_dir("/sys/class/input")
        .ok()?
        .filter_map(Result::ok)
        .filter(|e| e.file_name().to_string_lossy().starts_with("event"))
        .find(|e| {
            fs::read_to_string(e.path().join("device/name"))
                .is_ok_and(|name| name.trim() == DEVICE_NAME)
        })
        .map(|e| PathBuf::from("/dev/input").join(e.file_name()))
}

pub struct Motor {
    file: File,
    /// The uploaded effect: its id, magnitude and length in ms.
    effect: Option<(i16, u16, u16)>,
    last: Option<Instant>,
}

impl Motor {
    pub fn open() -> io::Result<Self> {
        let path = device().ok_or_else(|| io::Error::from(io::ErrorKind::NotFound))?;
        let file = OpenOptions::new()
            .read(true)
            .write(true)
            .custom_flags(libc::O_NONBLOCK | libc::O_CLOEXEC)
            .open(path)?;
        Ok(Self {
            file,
            effect: None,
            last: None,
        })
    }

    /// Play one tick at `strength`. Returns whether it played: off, or too
    /// soon after the previous tick, plays nothing.
    pub fn tick(&mut self, strength: Haptics, now: Instant) -> io::Result<bool> {
        match magnitude(strength) {
            Some(mag) => self.play(mag, TICK_MS, now),
            None => Ok(false),
        }
    }

    /// One rumble of `mag` for `ms`, unless one is still running.
    fn play(&mut self, mag: u16, ms: u16, now: Instant) -> io::Result<bool> {
        if !due(self.last, now) {
            return Ok(false);
        }
        self.fire(mag, ms)?;
        self.last = Some(now);
        Ok(true)
    }

    /// Start a rumble of `mag` that the kernel ends after `ms` at the latest (no check of the gap since the last one).
    fn fire(&mut self, mag: u16, ms: u16) -> io::Result<()> {
        let id = match self.effect {
            Some((id, m, l)) if (m, l) == (mag, ms) => id,
            other => self.upload(other.map(|(id, _, _)| id), mag, ms)?,
        };
        self.write_event(id, 1)
    }

    /// End the running rumble now; nothing plays, nothing to end.
    fn stop(&mut self) -> io::Result<()> {
        match self.effect {
            Some((id, _, _)) => self.write_event(id, 0),
            None => Ok(()),
        }
    }

    /// The force-feedback event `value` (1 plays, 0 stops) for effect `id`.
    fn write_event(&mut self, id: i16, value: i32) -> io::Result<()> {
        // SAFETY: input_event is plain data; all-zero is a valid value.
        let mut event: libc::input_event = unsafe { std::mem::zeroed() };
        event.type_ = EV_FF;
        event.code = id as u16;
        event.value = value;
        // SAFETY: the bytes of a fully initialized repr(C) struct.
        let bytes = unsafe {
            std::slice::from_raw_parts(
                (&event as *const libc::input_event).cast::<u8>(),
                std::mem::size_of::<libc::input_event>(),
            )
        };
        self.file.write_all(bytes)
    }

    /// Upload the rumble (a new one, or replace `id`) and return its id.
    fn upload(&mut self, id: Option<i16>, strong: u16, ms: u16) -> io::Result<i16> {
        // SAFETY: ff_effect is plain data; all-zero is a valid value.
        let mut effect: libc::ff_effect = unsafe { std::mem::zeroed() };
        effect.type_ = FF_RUMBLE;
        effect.id = id.unwrap_or(-1);
        effect.replay.length = ms;
        // ff_rumble_effect { strong_magnitude, weak_magnitude } opens the union.
        effect.u[0] = u32::from(strong) as _;
        // SAFETY: EVIOCSFF reads and updates exactly one ff_effect.
        let ret = unsafe {
            libc::ioctl(
                self.file.as_raw_fd(),
                EVIOCSFF as _,
                &mut effect as *mut libc::ff_effect,
            )
        };
        if ret < 0 {
            self.effect = None;
            return Err(io::Error::last_os_error());
        }
        self.effect = Some((effect.id, strong, ms));
        Ok(effect.id)
    }
}

/// One step of a feel: the motor at `mag` for `ms`; a magnitude of 0 is a pause.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Segment {
    pub mag: u16,
    pub ms: u16,
}

/// The kernel ends a rumble this long after its segment at the latest, in case the player thread is held up.
const FIRE_MARGIN_MS: u16 = 100;

/// A thumb coming down on the wheel pads (Wheel Test): 2.8 V for 55 ms. Picked by feel on the owner's player
/// (2026-12-01). The kernel timer runs at 100 Hz, so the motor is ended from a thread, not by the effect's length.
pub const PAD_DOWN: [Segment; 1] = [Segment {
    mag: 0xffff,
    ms: 55,
}];
/// A thumb leaving the pads: a short burst, 2.8 V for 22 ms, so that it is felt as soon as the motor can spin up.
pub const PAD_UP: [Segment; 1] = [Segment {
    mag: 0xffff,
    ms: 22,
}];

enum Command {
    Play(&'static [Segment]),
}

/// How a pattern ended.
enum Ended {
    /// It ran out (or hit the cap).
    Done,
    /// A new command cut it short.
    Cut(Command),
    /// The player was dropped.
    Closed,
    /// The motor failed.
    Failed,
}

/// Plays patterns on the motor from a thread of its own, so a slow frame in the main loop cannot smear a pulse of a few
/// milliseconds. Dropping it stops the motor.
pub struct Player {
    commands: Sender<Command>,
    failed: Arc<AtomicBool>,
}

impl Player {
    pub fn spawn(motor: Motor) -> io::Result<Self> {
        let (commands, inbox) = mpsc::channel();
        let failed = Arc::new(AtomicBool::new(false));
        let flag = Arc::clone(&failed);
        thread::Builder::new()
            .name("haptics".into())
            .spawn(move || run(motor, &inbox, &flag))?;
        Ok(Self { commands, failed })
    }

    /// Plays `steps` now; what played before stops.
    pub fn play(&self, steps: &'static [Segment]) {
        let _ = self.commands.send(Command::Play(steps));
    }

    /// The motor failed (the thread has ended): drop this player.
    pub fn failed(&self) -> bool {
        self.failed.load(Ordering::Relaxed)
    }
}

/// The player's thread: waits for a command, plays it, and puts the motor off whatever happens.
fn run(mut motor: Motor, inbox: &Receiver<Command>, failed: &AtomicBool) {
    let mut next = None;
    loop {
        let command = match next.take() {
            Some(command) => command,
            None => match inbox.recv() {
                Ok(command) => command,
                Err(_) => break,
            },
        };
        let Command::Play(steps) = command;
        match play_steps(&mut motor, steps, inbox) {
            Ended::Done => {}
            Ended::Cut(command) => next = Some(command),
            Ended::Closed => break,
            Ended::Failed => {
                failed.store(true, Ordering::Relaxed);
                break;
            }
        }
    }
    let _ = motor.stop();
}

/// One feel: each segment switches the motor on and, after its time, off again; a command that arrives in the
/// meantime ends it.
fn play_steps(motor: &mut Motor, steps: &[Segment], inbox: &Receiver<Command>) -> Ended {
    for segment in steps {
        if segment.mag > 0
            && motor
                .fire(segment.mag, segment.ms.saturating_add(FIRE_MARGIN_MS))
                .is_err()
        {
            return Ended::Failed;
        }
        let waited = inbox.recv_timeout(Duration::from_millis(u64::from(segment.ms)));
        if segment.mag > 0 && motor.stop().is_err() {
            return Ended::Failed;
        }
        match waited {
            Err(RecvTimeoutError::Timeout) => {}
            Ok(command) => return Ended::Cut(command),
            Err(RecvTimeoutError::Disconnected) => return Ended::Closed,
        }
    }
    Ended::Done
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn strengths_map_to_the_rail_steps() {
        assert_eq!(magnitude(Haptics::Off), None);
        // regulator-haptic: 1.8 V + 1.0 V * magnitude / 65536.
        let volts = |m: u16| 1.8 + f64::from(m) / 65536.0;
        assert!(volts(magnitude(Haptics::Light).unwrap()) <= 2.0);
        assert!(volts(magnitude(Haptics::Light).unwrap()) > 1.8);
        assert!(volts(magnitude(Haptics::Strong).unwrap()) > 2.0);
    }

    #[test]
    fn the_pad_feel_is_short_and_ends_before_the_next_touch_could() {
        for steps in [&PAD_DOWN[..], &PAD_UP[..]] {
            let total: u32 = steps.iter().map(|s| u32::from(s.ms)).sum();
            assert!(total > 0 && total <= u32::from(TICK_MS));
            assert!(steps.iter().all(|s| s.mag > 0));
        }
        // The lift is the shorter of the two: it must be felt close to the finger leaving.
        assert!(PAD_UP[0].ms < PAD_DOWN[0].ms);
    }

    #[test]
    fn close_ticks_are_dropped() {
        let t = Instant::now();
        assert!(due(None, t));
        assert!(!due(Some(t), t + Duration::from_millis(20)));
        assert!(due(Some(t), t + MIN_GAP));
        assert_eq!(TICK_MS, 60); // stock key press
        assert!(TICK_MS <= MIN_GAP.as_millis() as u16);
    }

    #[test]
    fn ioctl_matches_the_kernel_struct() {
        // ARM: 14 header bytes, padding, then the 28-byte union.
        #[cfg(target_pointer_width = "32")]
        assert_eq!(std::mem::size_of::<libc::ff_effect>(), 44);
        #[cfg(target_pointer_width = "64")]
        assert_eq!(std::mem::size_of::<libc::ff_effect>(), 48);
        assert_eq!(EVIOCSFF & 0xffff, 0x4580);
    }
}
