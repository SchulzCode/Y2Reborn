#![forbid(unsafe_code)]
use reborn_control::{Command, PlaybackAction, Radio, RadioAction, Request, Test};
use reborn_observability::Level;
use serde_json::json;
use std::{
    io::{self, Write},
    path::PathBuf,
    time::Duration,
};
fn arg<'a>(args: &'a [String], flag: &str) -> Option<&'a str> {
    args.iter()
        .position(|s| s == flag)
        .and_then(|i| args.get(i + 1))
        .map(String::as_str)
}
/// `fast-scroll [LEVEL 0-12] [STAY_MS] [FOCUS]`: the arguments after the command, in order.
fn fast_scroll(args: &[String]) -> Result<Command, String> {
    fn at<T: std::str::FromStr>(args: &[String], index: usize) -> Result<Option<T>, String> {
        args.get(index)
            .map(|s| s.parse())
            .transpose()
            .map_err(|_| "fast-scroll [LEVEL 0-12] [STAY_MS] [FOCUS]".to_owned())
    }
    Ok(Command::FastScroll {
        level: at(args, 1)?,
        stay_ms: at(args, 2)?,
        focus: at(args, 3)?,
    })
}

fn number(args: &[String], flag: &str, default: u64) -> Result<u64, String> {
    arg(args, flag)
        .map(|s| {
            s.trim_end_matches('s')
                .parse()
                .map_err(|_| format!("invalid {flag}"))
        })
        .unwrap_or(Ok(default))
}
fn command(a: &[String]) -> Result<Command, String> {
    let first = a.first().map(String::as_str).unwrap_or("status");
    let next = a.get(1).map(String::as_str);
    if matches!(first, "wifi" | "bluetooth") {
        if a.iter().any(|s| s == "--follow") {
            return Err("Radio operations cannot use --follow; poll status instead".into());
        }
        if first == "bluetooth" && next == Some("codec") {
            let preference = match a.get(2).map(String::as_str) {
                Some("Auto") => reborn_core::CodecPreference::Auto,
                Some("SBC") => reborn_core::CodecPreference::Sbc,
                Some("SBC-XQ") => reborn_core::CodecPreference::Sbc,
                Some("AAC") => reborn_core::CodecPreference::Aac,
                Some("aptX") => reborn_core::CodecPreference::Aptx,
                Some("aptX-HD") => reborn_core::CodecPreference::AptxHd,
                Some("LDAC") => reborn_core::CodecPreference::Ldac,
                _ => {
                    return Err("Use bluetooth codec Auto|SBC|AAC|aptX|aptX-HD|LDAC ADDRESS".into())
                }
            };
            return Ok(Command::BluetoothCodec {
                address: a.get(3).ok_or("Bluetooth address required")?.clone(),
                preference,
            });
        }
        let action = match next {
            Some("scan") => RadioAction::Scan,
            Some("on") => RadioAction::On,
            Some("off") => RadioAction::Off,
            _ => return Err("Use wifi|bluetooth scan|on|off".into()),
        };
        return Ok(Command::Radio {
            radio: if first == "wifi" {
                Radio::Wifi
            } else {
                Radio::Bluetooth
            },
            action,
        });
    }
    Ok(match first{
 "jack"=>Command::Jack{plugged:match next.filter(|s|!s.starts_with("--")){Some("in")=>Some(true),Some("out")=>Some(false),None=>None,_=>return Err("jack in|out".into())}},
 "fast-scroll"=>fast_scroll(a)?,
 "theme"=>Command::Theme{id:next.filter(|s|!s.starts_with("--")).map(|s|if s=="reborn"{String::new()}else{s.to_owned()})},
 "status"=>Command::Status,"audio"=>Command::Audio,"health"=>Command::Health,"metrics"=>Command::Metrics,"snapshot"=>Command::Snapshot,"diagnose"=>Command::Diagnose,"scan"=>Command::Scan,
 "logs"=>Command::Logs{last:number(a,"--last",100)? as usize,subsystem:arg(a,"--subsystem").map(str::to_owned),level:arg(a,"--level").map(|s|Level::parse(s).ok_or("invalid log level")).transpose()?,since_ms:arg(a,"--since").map(|s|s.trim_end_matches('s').parse::<u64>().map(|n|n.saturating_mul(1000)).map_err(|_|"invalid --since")).transpose()?},
 "events"=>Command::Events{last:number(a,"--last",100)? as usize},"log-level"=>{if next==Some("reset"){Command::LogLevel{subsystem:Some("reset".into()),level:None}}else{Command::LogLevel{subsystem:next.filter(|s|!s.starts_with("--")).map(str::to_owned),level:a.get(2).filter(|_|next.is_some_and(|s|!s.starts_with("--"))).filter(|s|!s.starts_with("--")).map(|s|Level::parse(s).ok_or("invalid level")).transpose()?}}},
 "input" if next==Some("monitor")=>Command::InputMonitor{seconds:number(a,"--seconds",10)?},
 "action"=>Command::Action{action:match next.ok_or("action name required (select, back, context_menu, home, wheel_down, wheel_up, …)")?{"wheel_down"=>reborn_core::Action::WheelClockwise(1),"wheel_up"=>reborn_core::Action::WheelCounterClockwise(1),name=>serde_json::from_value(json!(name)).map_err(|_|"unknown action")?}},
 "test"=>{if next==Some("list"){Command::Tests}else{let name:Test=serde_json::from_value(json!(next.unwrap_or("baseline"))).map_err(|_|"unknown safe test")?;Command::Test{name,seconds:arg(a,"--seconds").map(|s|s.parse().map_err(|_|"invalid seconds")).transpose()?,saved:arg(a,"--saved").map(|s|s.parse().map_err(|_|"invalid saved id")).transpose()?}}},
 "play"=>Command::Playback{action:PlaybackAction::Play(next.ok_or("track id required")?.parse().map_err(|_|"invalid track id")?)},"pause"=>Command::Playback{action:PlaybackAction::Pause},"resume"=>Command::Playback{action:PlaybackAction::Resume},"stop"=>Command::Playback{action:PlaybackAction::Stop},"next"=>Command::Playback{action:PlaybackAction::Next},"previous"=>Command::Playback{action:PlaybackAction::Previous},"seek"=>Command::Playback{action:PlaybackAction::Seek(next.ok_or("milliseconds required")?.parse().map_err(|_|"invalid seek")?)},"volume"=>Command::Playback{action:PlaybackAction::Volume(next.ok_or("0..100 required")?.parse::<u8>().map_err(|_|"invalid volume")?.min(100))},"output"=>Command::Playback{action:if next==Some("wired"){PlaybackAction::Wired}else{PlaybackAction::Bluetooth(next.ok_or("wired or Bluetooth address required")?.into())}},_=>return Err("Commands: status health metrics snapshot logs events log-level diagnose test list|NAME scan incremental input monitor action NAME fast-scroll [LEVEL] [STAY_MS] [FOCUS] play ID pause resume stop next previous seek MS volume N output wired|ADDRESS theme [ID|reborn]".into())})
}
fn run() -> Result<i32, String> {
    let args = std::env::args().skip(1).collect::<Vec<_>>();
    if args.iter().any(|s| s == "--help") {
        io::stdout().write_all(b"rebornctl status|audio|health|metrics|snapshot|logs|events|log-level|diagnose|test|scan|input|play|pause|resume|stop|seek|output|jack [in|out] [--json] [--socket PATH]\nrebornctl wifi|bluetooth scan|on|off [--json]\nrebornctl bluetooth codec Auto|SBC|SBC-XQ|AAC|aptX|aptX-HD|LDAC ADDRESS (pause playback first)\nRadio scan enables that radio and reports progress through status.\n").map_err(|e|e.to_string())?;
        return Ok(0);
    }
    let path = PathBuf::from(arg(&args, "--socket").unwrap_or("/run/reborn/control.sock"));
    let cmd = command(&args)?;
    let follow = args.iter().any(|s| s == "--follow");
    let mut last = None;
    let mut last_session = String::new();
    loop {
        let response = reborn_control::call(
            &path,
            &Request {
                version: 1,
                id: 1,
                command: cmd.clone(),
            },
        )?;
        if !response.ok {
            return Err(response.error.unwrap_or("request failed".into()));
        }
        let result = &response.result;
        let mut out = io::stdout().lock();
        if follow {
            if let Some(v) = result.as_array() {
                for e in v {
                    let session = e["reborn_session_id"].as_str().unwrap_or("");
                    if session != last_session {
                        last = None;
                        last_session = session.into();
                    }
                    let n = e["sequence"].as_u64().unwrap_or(0);
                    if last.is_none_or(|p| n > p) {
                        serde_json::to_writer(&mut out, e).map_err(|e| e.to_string())?;
                        out.write_all(b"\n").map_err(|e| e.to_string())?;
                        last = Some(n);
                    }
                }
            }
        } else {
            serde_json::to_writer(&mut out, result).map_err(|e| e.to_string())?;
            out.write_all(b"\n").map_err(|e| e.to_string())?;
        }
        out.flush().map_err(|e| e.to_string())?;
        if !follow {
            return Ok(
                if result["overall"] == "failed" || result["passed"] == false {
                    2
                } else if result["overall"] == "degraded" {
                    1
                } else {
                    0
                },
            );
        }
        drop(out);
        std::thread::sleep(Duration::from_millis(250));
    }
}
fn main() {
    let code = match run() {
        Ok(c) => c,
        Err(e) => {
            let _ = serde_json::to_writer(io::stdout(), &json!({"ok":false,"error":e}));
            let _ = io::stdout().write_all(b"\n");
            2
        }
    };
    std::process::exit(code);
}
#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn every_classic_codec_uses_the_typed_preference_command() {
        for codec in ["Auto", "SBC", "AAC", "aptX", "aptX-HD", "LDAC"] {
            let cmd = command(&[
                "bluetooth".into(),
                "codec".into(),
                codec.into(),
                "11:22:33:44:55:66".into(),
            ])
            .unwrap();
            let value = serde_json::to_value(cmd).unwrap();
            assert_eq!(value["op"], "bluetooth_codec");
            assert_eq!(value["preference"], codec);
        }
        // SBC XQ is gone: its old name asks for SBC.
        let old = command(&[
            "bluetooth".into(),
            "codec".into(),
            "SBC-XQ".into(),
            "11:22:33:44:55:66".into(),
        ])
        .unwrap();
        assert_eq!(serde_json::to_value(old).unwrap()["preference"], "SBC");
        assert!(command(&[
            "bluetooth".into(),
            "codec".into(),
            "aptX-Adaptive".into(),
            "11:22:33:44:55:66".into()
        ])
        .is_err());
    }
    #[test]
    fn radio_commands_use_worker_protocol() {
        for name in ["wifi", "bluetooth"] {
            for action in ["scan", "on", "off"] {
                let cmd = command(&[name.into(), action.into(), "--json".into()]).unwrap();
                let value = serde_json::to_value(cmd).unwrap();
                assert_eq!(value["op"], "radio");
                assert_eq!(value["radio"], name);
                assert_eq!(value["action"], action);
            }
        }
        assert!(command(&["wifi".into(), "exec".into()]).is_err());
        assert!(command(&["bluetooth".into(), "pair".into()]).is_err());
        assert!(command(&["wifi".into(), "scan".into(), "--follow".into()]).is_err());
    }
}
