//! The platform's audio policy for the wired output's 24-bit path (experimental): its own PCM on the `Y2Audio` card, which the
//! platform lists in `audio-enabled.json` when the kernel has it. The standard 16-bit path
//! (`hw:CARD=Y2Audio,DEV=0`) is untouched; this one is used only for a source deeper than
//! 16 bits and only while the listener has turned it on.
/// The platform's audio policy, where the 24-bit output is offered.
const POLICY: &str = "/etc/y2linux/audio-enabled.json";
/// The only card the 24-bit device may be on.
const DEVICE_PREFIX: &str = "hw:CARD=Y2Audio,DEV=";

/// What the platform offers: the PCM to open (always S24_LE, stereo) and its rates.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Profile {
    pub device: String,
    pub rates: Vec<u32>,
}

/// The offer in `audio-enabled.json` (`"hires_24bit": {"device", "format", "rates"}`); None
/// when the file has none or it is not usable. Anything else on this card is never opened.
fn parse(json: &str) -> Option<Profile> {
    let value: serde_json::Value = serde_json::from_str(json).ok()?;
    let offer = value.get("hires_24bit")?;
    if offer.get("format")?.as_str()? != "S24_LE" {
        return None;
    }
    let device = offer.get("device")?.as_str()?;
    let number = device.strip_prefix(DEVICE_PREFIX)?;
    if number.is_empty() || !number.bytes().all(|b| b.is_ascii_digit()) {
        return None;
    }
    let rates: Vec<u32> = offer
        .get("rates")?
        .as_array()?
        .iter()
        .filter_map(|rate| rate.as_u64().and_then(|rate| u32::try_from(rate).ok()))
        .collect();
    (!rates.is_empty()).then(|| Profile {
        device: device.into(),
        rates,
    })
}

/// The platform's offer, read from its policy file.
pub fn profile() -> Option<Profile> {
    parse(&std::fs::read_to_string(POLICY).ok()?)
}

/// Whether the 24-bit output can be offered in Settings: the platform lists it.
pub fn available() -> bool {
    profile().is_some()
}

#[cfg(test)]
mod tests {
    use super::*;

    const GOOD: &str = r#"{"enabled_formats":["S16_LE"],"hires_24bit":
        {"device":"hw:CARD=Y2Audio,DEV=3","format":"S24_LE","rates":[44100,48000]}}"#;

    #[test]
    fn the_platforms_offer_is_read() {
        let offer = parse(GOOD).unwrap();
        assert_eq!(offer.device, "hw:CARD=Y2Audio,DEV=3");
        assert_eq!(offer.rates, [44_100, 48_000]);
    }

    #[test]
    fn no_offer_or_a_wrong_one_means_no_24_bit_output() {
        assert_eq!(parse(r#"{"enabled_formats":["S16_LE"]}"#), None);
        assert_eq!(parse("not json"), None);
        for bad in [
            // another format, another card, a device with options, no rates, no number
            GOOD.replace("S24_LE", "S32_LE"),
            GOOD.replace("Y2Audio", "Other"),
            GOOD.replace("DEV=3", "DEV=3,extra=1"),
            GOOD.replace("DEV=3", "DEV="),
            GOOD.replace("[44100,48000]", "[]"),
        ] {
            assert_eq!(parse(&bad), None, "{bad}");
        }
    }
}
