#![forbid(unsafe_code)]
//! The click wheel's touch pads, read straight from the controller (the hidden Wheel Test screen only).
//!
//! The wheel controller (APT32F, I2C address 0x51) measures 15 touch pads. Its kernel driver turns them into step
//! keys. In the controller's test mode (register 5 = 2) the status frame also carries the mask of the pads under the
//! thumb, in registers 7 and 8, which tells a half pad apart and a touch from a lift. The mode is switched on only
//! while the Wheel Test screen is open: the normal player never writes to the controller.
//!
//! Reborn talks to the chip itself through `/dev/i2c-N`. A read is ONE transaction (write register 0, read the frame),
//! never a separate write and read: those would move the chip's register pointer under the driver's own interrupt
//! read. The kernel driver puts the mode back to 1 on suspend and to 0 on resume, so while the screen is open the
//! mode is written again whenever a frame shows another one.
use std::fs::{self, File, OpenOptions};
use std::io;
use std::path::{Path, PathBuf};

/// The controller's address on its bus.
const ADDRESS: u16 = 0x51;
/// Where the I2C buses list their devices (`<bus>-0051`); the bus number depends on the probe order.
const DEVICES: &str = "/sys/bus/i2c/devices";
/// Exists while the test mode is on: a crash leaves it, and the next start puts the mode back.
const MARKER: &str = "/run/reborn/wheel-test";
/// Register 5: the mode. 0 normal, 2 test (the pad mask in registers 7 and 8).
const REG_MODE: u8 = 5;
const MODE_NORMAL: u8 = 0;
pub const MODE_TEST: u8 = 2;
/// The frame: registers 0 to 8.
const FRAME: usize = 9;

/// One status frame of the controller.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct WheelSample {
    /// The pads under the thumb: bit `i` is pad `i` (0 to 14). 0 with no touch.
    pub mask: u16,
    /// The controller's mode (register 5).
    pub mode: u8,
    /// A real frame (it starts 0xAA 0x55). False when the chip is asleep (it reads 0xFF) or does not answer.
    pub valid: bool,
}

/// The sample of a frame (registers 0 to 8).
pub fn parse_frame(frame: &[u8; FRAME]) -> WheelSample {
    WheelSample {
        mask: u16::from(frame[7]) | u16::from(frame[8]) << 8,
        mode: frame[REG_MODE as usize],
        valid: frame[0] == 0xAA && frame[1] == 0x55,
    }
}

/// What the screen needs of the bus: a write then a read in one transaction, or a write alone.
pub trait Bus {
    /// Writes `out` and reads `into` in one transaction; false when it failed.
    fn transfer(&mut self, out: &[u8], into: &mut [u8]) -> bool;
}

/// `/dev/i2c-N`, talking to the controller.
pub struct I2cBus(File);

impl Bus for I2cBus {
    fn transfer(&mut self, out: &[u8], into: &mut [u8]) -> bool {
        crate::native::i2c_transfer(&self.0, ADDRESS, out, into)
    }
}

/// The `/dev/i2c-N` of the bus the controller is on, from the device list `devices`.
fn bus_path(devices: &Path) -> Option<PathBuf> {
    let mut found = fs::read_dir(devices)
        .ok()?
        .filter_map(Result::ok)
        .filter_map(|e| {
            let name = e.file_name().to_str()?.to_owned();
            let bus = name.strip_suffix("-0051")?;
            bus.parse::<u32>().ok()
        })
        .collect::<Vec<_>>();
    found.sort_unstable();
    found
        .first()
        .map(|bus| PathBuf::from(format!("/dev/i2c-{bus}")))
}

/// The controller in test mode, for as long as this is alive. Dropping it puts the mode back.
pub struct Wheel<B: Bus> {
    bus: B,
    marker: PathBuf,
    on: bool,
}

/// The controller on its real bus.
pub type WheelChip = Wheel<I2cBus>;

impl I2cBus {
    fn open() -> io::Result<Self> {
        let path =
            bus_path(Path::new(DEVICES)).ok_or_else(|| io::Error::from(io::ErrorKind::NotFound))?;
        Ok(Self(OpenOptions::new().read(true).write(true).open(path)?))
    }
}

impl WheelChip {
    /// Opens the controller's bus; the mode is not touched until [`Wheel::enter`].
    pub fn open() -> io::Result<Self> {
        Ok(Wheel::new(I2cBus::open()?, PathBuf::from(MARKER)))
    }

    /// At the start of the player: puts the mode back to normal if a crash left the test mode on (the marker is
    /// there). Does nothing, and does not touch the controller, otherwise.
    pub fn recover() {
        if Path::new(MARKER).exists() {
            if let Ok(bus) = I2cBus::open() {
                recover_with(bus, Path::new(MARKER));
            }
        }
    }
}

/// Puts the mode back to normal on `bus` when `marker` exists.
fn recover_with<B: Bus>(bus: B, marker: &Path) {
    if marker.exists() {
        let mut wheel = Wheel::new(bus, marker.to_path_buf());
        wheel.on = true;
        wheel.leave();
    }
}

impl<B: Bus> Wheel<B> {
    fn new(bus: B, marker: PathBuf) -> Self {
        Self {
            bus,
            marker,
            on: false,
        }
    }

    fn set_mode(&mut self, mode: u8) -> bool {
        self.bus.transfer(&[REG_MODE, mode], &mut [])
    }

    /// Switches the test mode on (and leaves the marker for a crash). False when the controller did not take it.
    pub fn enter(&mut self) -> bool {
        if let Some(dir) = self.marker.parent() {
            let _ = fs::create_dir_all(dir);
        }
        let _ = fs::write(&self.marker, b"2\n");
        self.on = true;
        self.set_mode(MODE_TEST)
    }

    /// The controller's frame now, `None` when the bus did not answer. While the mode is on, a frame that shows
    /// another mode (a suspend and resume in between) writes the test mode again.
    pub fn sample(&mut self) -> Option<WheelSample> {
        let mut frame = [0u8; FRAME];
        if !self.bus.transfer(&[0], &mut frame) {
            return None;
        }
        let sample = parse_frame(&frame);
        if self.on && sample.valid && sample.mode != MODE_TEST {
            self.set_mode(MODE_TEST);
        }
        Some(sample)
    }

    /// Switches the test mode off and removes the marker; the normal mode is back. Does nothing when it is not on.
    /// When the controller does not take it, the mode counts as still on and the marker stays, so the drop or the
    /// next start tries again.
    pub fn leave(&mut self) {
        if !self.on || !self.set_mode(MODE_NORMAL) {
            return;
        }
        self.on = false;
        let _ = fs::remove_file(&self.marker);
    }

    /// Whether the test mode is on.
    pub fn is_on(&self) -> bool {
        self.on
    }
}

impl<B: Bus> Drop for Wheel<B> {
    fn drop(&mut self) {
        self.leave();
    }
}

#[cfg(test)]
#[path = "wheel_tests.rs"]
mod tests;
