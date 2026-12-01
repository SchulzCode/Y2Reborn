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
use std::time::{Duration, Instant};

use reborn_core::Haptics;

const DEVICE_NAME: &str = "regulator-haptic";
const EV_FF: u16 = 0x15;
const FF_RUMBLE: u16 = 0x50;
/// One tick: the stock firmware's key press (framework-res
/// `config_virtualKeyVibePattern` = 60 ms at the stock 2.8 V). Shorter
/// wheel-step ticks felt buzzy on the owner's player (2026-10-27).
pub const TICK_MS: u16 = 60;
/// The tick of a thumb touching the wheel pads (Wheel Test): a light one, 40 ms at about 1.86 V, picked by feel on the
/// owner's player (2026-12-01). It does not follow the Haptics setting: the screen is a test.
pub const TOUCH_MAGNITUDE: u16 = 0x1000;
pub const TOUCH_MS: u16 = 40;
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

    /// Play the light tick of a thumb touching the wheel pads, whatever the Haptics setting says.
    pub fn touch(&mut self, now: Instant) -> io::Result<bool> {
        self.play(TOUCH_MAGNITUDE, TOUCH_MS, now)
    }

    /// One rumble of `mag` for `ms`, unless one is still running.
    fn play(&mut self, mag: u16, ms: u16, now: Instant) -> io::Result<bool> {
        if !due(self.last, now) {
            return Ok(false);
        }
        let id = match self.effect {
            Some((id, m, l)) if (m, l) == (mag, ms) => id,
            other => self.upload(other.map(|(id, _, _)| id), mag, ms)?,
        };
        // SAFETY: input_event is plain data; all-zero is a valid value.
        let mut event: libc::input_event = unsafe { std::mem::zeroed() };
        event.type_ = EV_FF;
        event.code = id as u16;
        event.value = 1;
        // SAFETY: the bytes of a fully initialized repr(C) struct.
        let bytes = unsafe {
            std::slice::from_raw_parts(
                (&event as *const libc::input_event).cast::<u8>(),
                std::mem::size_of::<libc::input_event>(),
            )
        };
        self.file.write_all(bytes)?;
        self.last = Some(now);
        Ok(true)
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
    fn the_touch_tick_is_a_short_light_one() {
        let volts = |m: u16| 1.8 + f64::from(m) / 65536.0;
        assert!(volts(TOUCH_MAGNITUDE) > 1.8 && volts(TOUCH_MAGNITUDE) < 2.0);
        const { assert!(TOUCH_MS < TICK_MS) };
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
