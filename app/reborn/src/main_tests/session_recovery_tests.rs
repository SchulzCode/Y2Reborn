use super::recover_settings;
use reborn_core::{AppModel, CodecPreference, SESSION_SCHEMA_VERSION};
use serde_json::json;
use std::fs;

#[test]
fn settings_survive_a_session_from_a_newer_reborn() {
    let path = std::env::temp_dir().join(format!("reborn-newer-{}.json", std::process::id()));
    let mut model = AppModel::default();
    model.settings.volume = 62;
    model.settings.theme = "classic".into();
    let mut value = serde_json::to_value(&model).unwrap();
    value["settings"]["codec_preference"] = "Opus-Future".into();
    value["settings"]["a_later_setting"] = true.into();
    fs::write(
        &path,
        serde_json::to_vec(&json!({"schema": SESSION_SCHEMA_VERSION + 1, "model": value})).unwrap(),
    )
    .unwrap();
    assert!(AppModel::restore(&path).is_err());
    let settings = recover_settings(&path).unwrap();
    assert_eq!(settings.volume, 62);
    assert_eq!(settings.theme, "classic");
    assert_eq!(settings.codec_preference, CodecPreference::Auto);
    fs::remove_file(path).unwrap();
}

#[test]
fn every_output_equalizer_survives_a_newer_session_and_is_checked() {
    use reborn_core::EqOutput;
    let path = std::env::temp_dir().join(format!("reborn-newer-eq-{}.json", std::process::id()));
    let mut model = AppModel::default();
    model.settings.follow_output_eq(EqOutput::Speaker);
    model.settings.eq_enabled = true;
    model.settings.eq_bands = reborn_core::flat_eq_bands();
    model.settings.eq_bands[4].gain_db = 6.;
    model.settings.follow_output_eq(EqOutput::Jack);
    model.settings.eq_bands[4].gain_db = 0.;
    let mut value = serde_json::to_value(&model).unwrap();
    let speaker = &mut value["settings"]["output_eqs"][0];
    let bands = speaker["eq_bands"].as_array().unwrap().clone();
    speaker["eq_bands"] = bands.iter().chain(&bands).cloned().collect();
    fs::write(
        &path,
        serde_json::to_vec(&json!({"schema": SESSION_SCHEMA_VERSION + 1, "model": value})).unwrap(),
    )
    .unwrap();
    assert!(AppModel::restore(&path).is_err());
    let mut settings = recover_settings(&path).unwrap();
    fs::remove_file(&path).unwrap();
    assert!(matches!(settings.eq_output, Some(EqOutput::Jack)));
    // Checked like the equalizer in use: at most the bands the editor takes.
    assert_eq!(settings.output_eqs[0].eq_bands.len(), 8);
    settings.follow_output_eq(EqOutput::Speaker);
    assert_eq!(settings.eq_bands[4].gain_db, 6.);

    // A list an older or newer build wrote in another shape is dropped alone: the equalizer in
    // use and its output stay.
    value["settings"]["output_eqs"] = json!([{"output": "speaker"}]);
    fs::write(
        &path,
        serde_json::to_vec(&json!({"schema": SESSION_SCHEMA_VERSION + 1, "model": value})).unwrap(),
    )
    .unwrap();
    let settings = recover_settings(&path).unwrap();
    fs::remove_file(&path).unwrap();
    assert!(settings.output_eqs.is_empty());
    assert!(matches!(settings.eq_output, Some(EqOutput::Jack)));
    assert!(settings.eq_enabled);
}
