//! Jan Meier's natural crossfeed for headphones (https://www.meier-audio.de/crossfeed.html):
//! each ear also hears the other channel, softer and a little later, as from speakers.
use crate::volume::{decode, encode_into};
use reborn_core::PcmFormat;

/// The page's circuit: each channel passes a resistor with a capacitor beside it,
/// and a bridge resistor joins the two outputs.
const CHANNEL_OHM: f64 = 1_000.0;
const CAPACITOR_FARAD: f64 = 470e-9;
const BRIDGE_OHM: f64 = 2_200.0;
/// Circuit time constant (s) and DC crossfeed ratio of the passive RC bridge.
const TAU: f64 = CAPACITOR_FARAD * CHANNEL_OHM * BRIDGE_OHM / (2.0 * CHANNEL_OHM + BRIDGE_OHM);
const DC_CROSS: f64 = CHANNEL_OHM / (2.0 * CHANNEL_OHM + BRIDGE_OHM);

/// Full-scale divisor per format (exact powers of two, so scaling is lossless in `f64`).
fn full_scale(format: PcmFormat) -> f64 {
    match format {
        PcmFormat::S16LE => 32_768.0,
        PcmFormat::S24LE => 8_388_608.0,
        PcmFormat::S32LE => 2_147_483_648.0,
    }
}

#[derive(Default)]
pub(crate) struct Crossfeed {
    /// Trapezoidal integrator state of the left capacitor in normalized full-scale units;
    /// the right capacitor holds the opposite.
    state: f64,
}

impl Crossfeed {
    /// Clear the capacitor charge (new stream, speaker route or crossfeed turned off).
    pub(crate) fn reset(&mut self) {
        self.state = 0.0;
    }

    /// Apply crossfeed in place to the stream's next frames using trapezoidal (Tustin) integration.
    pub(crate) fn process(&mut self, pcm: &mut [u8], format: PcmFormat, rate: u32) {
        if rate == 0 {
            return;
        }
        let g = 1.0 / (1.0 + 2.0 * TAU * f64::from(rate));
        let scale = full_scale(format);
        let inv_scale = 1.0 / scale;
        let width = format.bytes_per_sample();
        for frame in pcm.chunks_exact_mut(format.bytes_per_frame()) {
            let left = decode(&frame[..width], format) * inv_scale;
            let right = decode(&frame[width..], format) * inv_scale;
            let voltage = self.state + g * (DC_CROSS * (left - right) - self.state);
            self.state = 2.0 * voltage - self.state;
            encode_into((left - voltage) * scale, format, &mut frame[..width]);
            encode_into((right + voltage) * scale, format, &mut frame[width..]);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::volume::encode;
    const FORMAT: PcmFormat = PcmFormat::S16LE;
    const RATE: u32 = 44_100;

    /// One second; `frame` gives the left and right samples at a time in seconds.
    fn second(format: PcmFormat, rate: u32, frame: impl Fn(f64) -> [f64; 2]) -> Vec<u8> {
        let mut pcm = vec![];
        for i in 0..rate {
            for sample in frame(f64::from(i) / f64::from(rate)) {
                encode(sample, format, &mut pcm);
            }
        }
        pcm
    }
    /// Sine tone at `freq` Hz.
    fn sine(freq: f64, time: f64) -> f64 {
        10_000.0 * (std::f64::consts::TAU * freq * time).sin()
    }
    /// 1.1 kHz, where the page has the crossed sound 6 dB below its bass.
    fn tone(time: f64) -> f64 {
        sine(1_100.0, time)
    }
    fn heard(mut pcm: Vec<u8>, rate: u32) -> Vec<[f64; 2]> {
        Crossfeed::default().process(&mut pcm, FORMAT, rate);
        pcm.as_chunks::<4>()
            .0
            .iter()
            .map(|frame| [decode(&frame[..2], FORMAT), decode(&frame[2..], FORMAT)])
            .collect()
    }
    /// Phase delay (us) from direct left to crossed right at `freq` Hz.
    fn itd_us(frames: &[[f64; 2]], freq: f64, rate: u32) -> f64 {
        let mut l = (0.0, 0.0);
        let mut r = (0.0, 0.0);
        for (i, &[left, right]) in frames.iter().enumerate() {
            let angle = std::f64::consts::TAU * freq * i as f64 / f64::from(rate);
            let (sin, cos) = angle.sin_cos();
            l.0 += left * cos;
            l.1 -= left * sin;
            r.0 += right * cos;
            r.1 -= right * sin;
        }
        let phase_diff = l.1.atan2(l.0) - r.1.atan2(r.0);
        let wrapped = (phase_diff + std::f64::consts::PI).rem_euclid(std::f64::consts::TAU)
            - std::f64::consts::PI;
        wrapped / (std::f64::consts::TAU * freq) * 1e6
    }

    #[test]
    fn mono_passes_unaltered() {
        for format in [PcmFormat::S16LE, PcmFormat::S24LE, PcmFormat::S32LE] {
            let mono = second(format, RATE, |t| [tone(t); 2]);
            let mut processed = mono.clone();
            Crossfeed::default().process(&mut processed, format, RATE);
            assert_eq!(processed, mono, "{format:?}");
        }
    }

    #[test]
    fn the_other_ear_hears_a_side_softer_duller_and_delayed() {
        let bass = heard(second(FORMAT, RATE, |_| [10_000.0, 0.0]), RATE);
        assert_eq!(bass.last(), Some(&[7_619.0, 2_381.0]));

        // At 1.1 kHz, exact analog crossfeed amplitude ratio vs DC is ~0.5067 (~-6 dB)
        // and ITD is ~166 us (down from ~319 us at 100 Hz; Meier page: 320 -> 160 us).
        let low = heard(second(FORMAT, RATE, |t| [sine(100.0, t), 0.0]), RATE);
        let low_itd = itd_us(&low[low.len() / 2..], 100.0, RATE);
        assert!((low_itd - 318.8).abs() < 1.0, "{low_itd}");

        let crossed = heard(second(FORMAT, RATE, |t| [tone(t), 0.0]), RATE);
        let settled = &crossed[crossed.len() / 2..];
        let peak = settled.iter().map(|frame| frame[1]).fold(0.0, f64::max);
        assert!((peak / 2_381.0 - 0.5067).abs() < 0.005, "{peak}");
        let mid_itd = itd_us(settled, 1_100.0, RATE);
        assert!((mid_itd - 166.4).abs() < 1.0, "{mid_itd}");
    }

    #[test]
    fn blocks_join_without_a_seam() {
        let whole = second(FORMAT, RATE, |t| [tone(t), 0.0]);
        let mut expected = whole.clone();
        Crossfeed::default().process(&mut expected, FORMAT, RATE);

        let mut split = whole;
        let mid = split.len() / 2;
        let mut crossfeed = Crossfeed::default();
        crossfeed.process(&mut split[..mid], FORMAT, RATE);
        crossfeed.process(&mut split[mid..], FORMAT, RATE);
        assert_eq!(split, expected);
    }

    #[test]
    fn zero_and_low_sample_rates_stay_stable() {
        let original = second(FORMAT, 1_000, |t| [sine(200.0, t), 0.0]);
        let mut zero_rate = original.clone();
        Crossfeed::default().process(&mut zero_rate, FORMAT, 0);
        assert_eq!(zero_rate, original);

        // Below Forward Euler's ~2031 Hz stability limit, Tustin stays bounded and settles cleanly.
        let very_low = heard(second(FORMAT, 1_000, |_| [10_000.0, 0.0]), 1_000);
        assert_eq!(very_low.last(), Some(&[7_619.0, 2_381.0]));

        // 8 kHz (podcast/radio) stays close to the analog -6 dB @ 1.1 kHz response.
        let low_rate = heard(second(FORMAT, 8_000, |t| [tone(t), 0.0]), 8_000);
        let settled = &low_rate[low_rate.len() / 2..];
        let peak = settled.iter().map(|frame| frame[1]).fold(0.0, f64::max);
        assert!((peak / 2_381.0 - 0.482).abs() < 0.01, "{peak}");
        let itd = itd_us(settled, 1_100.0, 8_000);
        assert!((itd - 169.8).abs() < 2.0, "{itd}");
    }

    #[test]
    fn state_is_normalized_across_formats_and_reset_clears_it() {
        let mut crossfeed = Crossfeed::default();
        let mut charge = second(PcmFormat::S16LE, RATE, |_| [16_384.0, 0.0]);
        crossfeed.process(&mut charge, PcmFormat::S16LE, RATE);
        // Switching to S32LE on the next block must keep the same ~0.5 * 5/21 normalized state.
        let mut silence_32 = [0i32; 2]
            .into_iter()
            .flat_map(i32::to_le_bytes)
            .collect::<Vec<_>>();
        crossfeed.process(&mut silence_32, PcmFormat::S32LE, RATE);
        let right =
            i32::from_le_bytes(silence_32[4..8].try_into().unwrap()) as f64 / 2_147_483_648.0;
        let expected = 0.5 * DC_CROSS * (1.0 - 1.0 / (1.0 + 2.0 * TAU * f64::from(RATE)));
        assert!((right - expected).abs() < 1e-3, "{right} vs {expected}");

        crossfeed.reset();
        let mut silence_16 = vec![0u8; 4];
        crossfeed.process(&mut silence_16, PcmFormat::S16LE, RATE);
        assert_eq!(silence_16, vec![0u8; 4]);
    }
}
