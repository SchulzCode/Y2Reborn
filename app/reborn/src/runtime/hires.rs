//! The experimental 24-bit wired playback: when a song uses it, and the Wi-Fi hold that goes
//! with it (the bus load of that stream hangs the player while Wi-Fi runs, so Wi-Fi stays off
//! from before the stream opens until playback ends or moves back to the standard sink).
use crate::*;

impl Runtime {
    /// The 24-bit output may serve a song now: the listener turned it on, the platform offers it
    /// and the sound goes to the headphone jack (the speaker gains nothing from it).
    pub(crate) fn hires_allowed(&self, speaker: bool) -> bool {
        self.model.settings.hires_output
            && self.model.platform.hires_available
            && !speaker
            && matches!(self.model.output, AudioOutput::Wired)
    }

    /// How many bits the file at `path` holds per sample; 0 when it cannot say.
    pub(crate) fn source_bits(path: &std::path::Path) -> u32 {
        reborn_media::Cancel::new()
            .and_then(|cancel| reborn_media::MediaFile::open(path, cancel))
            .map_or(0, |media| media.metadata.source_bits)
    }

    /// Switch Wi-Fi off, and keep it off, before a 24-bit stream opens. False: the radio daemon
    /// did not do it, and the song plays on the standard sink instead.
    pub(crate) fn hires_hold(&mut self) -> bool {
        let restore = wifi::enabled() || self.wifi_idle_off;
        match wifi::hold_off(restore) {
            Ok(()) => {
                // The hold owns the restore now.
                self.wifi_idle_off = false;
                true
            }
            Err(error) => {
                self.log.emit(
                    Level::Warn,
                    "wifi",
                    "hires_hold_failed",
                    &error,
                    None,
                    json!({}),
                );
                false
            }
        }
    }

    /// End the hold: Wi-Fi returns if it was on before.
    pub(crate) fn hires_release(&mut self) {
        if !wifi::held() {
            return;
        }
        match wifi::release_hold() {
            Ok(()) => self.log.emit(
                Level::Info,
                "wifi",
                "hires_hold_released",
                "Wi-Fi may run again",
                None,
                json!({}),
            ),
            Err(error) => self.log.emit(
                Level::Warn,
                "wifi",
                "hires_release_failed",
                &error,
                None,
                json!({}),
            ),
        }
    }

    /// The hold ends with the 24-bit playback: nothing is loaded, or the sink is not the 24-bit
    /// one any more. A pause keeps it, because the next Play opens the 24-bit sink again.
    pub(crate) fn hires_tick(&mut self) {
        if wifi::held()
            && (!self.hires_sink
                || self.model.playback == PlaybackState::Stopped
                || !matches!(self.model.output, AudioOutput::Wired))
        {
            self.hires_sink = false;
            self.hires_release();
        }
    }

    /// `Effect::SetHiresOutput`.
    pub(crate) fn on_set_hires_output(&mut self, on: bool) -> Result<(), String> {
        let on = on && self.model.platform.hires_available;
        if self.model.settings.hires_output == on {
            return Ok(());
        }
        self.model.settings.hires_output = on;
        self.checkpoint();
        if matches!(
            self.model.playback,
            PlaybackState::Playing | PlaybackState::Buffering
        ) {
            // The song plays on the sink the new setting calls for.
            self.load()?;
        } else if !on {
            self.hires_sink = false;
            self.hires_release();
        }
        self.dirty.mark_both();
        Ok(())
    }
}
