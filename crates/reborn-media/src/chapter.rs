//! Bounded Nero `chpl` chapter fallback for MP4/M4B files.
//!
//! FFmpeg remains the primary demuxer. This parser is deliberately limited to
//! the Nero chapter atom at moov/udta/chpl; it does not rewrite media or parse
//! QuickTime text tracks. All atom sizes and allocations are bounded.

use crate::native::Chapter;
use std::fs::File;
use std::io::{Read, Seek, SeekFrom};
use std::path::Path;

const MAX_MOOV_BYTES: u64 = 64 * 1024 * 1024;
const MAX_CHPL_BYTES: usize = 1024 * 1024;
const MAX_CHAPTERS: usize = 2048;

#[derive(Clone, Copy)]
struct Atom {
    kind: [u8; 4],
    payload: u64,
    end: u64,
}

fn atom_at<R: Read + Seek>(r: &mut R, pos: u64, parent_end: u64) -> Result<Option<Atom>, String> {
    if pos.checked_add(8).filter(|v| *v <= parent_end).is_none() {
        return Ok(None);
    }
    r.seek(SeekFrom::Start(pos)).map_err(|e| e.to_string())?;
    let mut head = [0u8; 8];
    r.read_exact(&mut head).map_err(|e| e.to_string())?;
    let size32 = u32::from_be_bytes(head[..4].try_into().unwrap()) as u64;
    let kind: [u8; 4] = head[4..8].try_into().unwrap();
    let (header, size) = match size32 {
        0 => (8u64, parent_end.saturating_sub(pos)),
        1 => {
            if pos.checked_add(16).filter(|v| *v <= parent_end).is_none() {
                return Err("truncated extended MP4 atom header".into());
            }
            let mut ext = [0u8; 8];
            r.read_exact(&mut ext).map_err(|e| e.to_string())?;
            (16, u64::from_be_bytes(ext))
        }
        n => (8, n),
    };
    if size < header {
        return Err("invalid MP4 atom size smaller than its header".into());
    }
    let end = pos.checked_add(size).ok_or("MP4 atom size overflow")?;
    if end > parent_end {
        return Err("MP4 atom extends beyond its parent".into());
    }
    Ok(Some(Atom { kind, payload: pos + header, end }))
}

fn child<R: Read + Seek>(
    r: &mut R,
    mut pos: u64,
    end: u64,
    wanted: [u8; 4],
) -> Result<Option<Atom>, String> {
    while pos < end {
        let Some(atom) = atom_at(r, pos, end)? else { break };
        if atom.kind == wanted {
            return Ok(Some(atom));
        }
        if atom.end <= pos {
            return Err("non-advancing MP4 atom".into());
        }
        pos = atom.end;
    }
    Ok(None)
}

fn parse_chpl(data: &[u8], duration_ms: u64) -> Result<Vec<Chapter>, String> {
    if data.len() < 9 {
        return Err("Nero chpl payload is too short".into());
    }
    let version = data[0];
    if version > 1 {
        return Err(format!("unsupported Nero chpl version {version}"));
    }
    let mut pos = 8usize; // version/flags and reserved bytes
    let count = if version == 1 {
        let end = pos.checked_add(4).ok_or("chpl count overflow")?;
        if end > data.len() {
            return Err("truncated Nero chpl count".into());
        }
        let n = u32::from_be_bytes(data[pos..end].try_into().unwrap()) as usize;
        pos = end;
        n
    } else {
        let n = *data.get(pos).ok_or("truncated Nero chpl count")? as usize;
        pos += 1;
        n
    };
    if count > MAX_CHAPTERS {
        return Err(format!("Nero chpl chapter count {count} exceeds limit"));
    }

    let mut marks = Vec::with_capacity(count);
    for _ in 0..count {
        let fixed_end = pos.checked_add(9).ok_or("chpl entry overflow")?;
        if fixed_end > data.len() {
            return Err("truncated Nero chpl entry".into());
        }
        let timestamp = u64::from_be_bytes(data[pos..pos + 8].try_into().unwrap());
        let title_len = data[pos + 8] as usize;
        pos = fixed_end;
        let title_end = pos.checked_add(title_len).ok_or("chpl title overflow")?;
        if title_end > data.len() {
            return Err("truncated Nero chpl title".into());
        }
        let title = String::from_utf8_lossy(&data[pos..title_end]).trim().to_string();
        pos = title_end;
        let start_ms = timestamp / 10_000;
        if start_ms > duration_ms {
            return Err("Nero chpl timestamp exceeds media duration".into());
        }
        if marks
            .last()
            .is_some_and(|(last, _): &(u64, String)| start_ms <= *last)
        {
            return Err("Nero chpl timestamps are not strictly increasing".into());
        }
        let title = if title.is_empty() {
            format!("Chapter {}", marks.len() + 1)
        } else {
            title
        };
        marks.push((start_ms, title));
    }

    let mut chapters = Vec::with_capacity(marks.len());
    for (i, (start_ms, title)) in marks.iter().enumerate() {
        let end_ms = marks.get(i + 1).map_or(duration_ms, |next| next.0);
        if end_ms <= *start_ms {
            return Err("Nero chpl chapter has no positive duration".into());
        }
        chapters.push(Chapter {
            start_ms: *start_ms,
            end_ms,
            title: title.clone(),
        });
    }
    Ok(chapters)
}

/// Read the Nero chapter list without demuxing or modifying the audio file.
/// Returns an empty list when no moov/udta/chpl atom is present.
fn movie_duration_ms<R: Read + Seek>(r: &mut R, moov: Atom) -> Result<u64, String> {
    let Some(mvhd) = child(r, moov.payload, moov.end, *b"mvhd")? else {
        return Ok(0);
    };
    let mut head = [0u8; 32];
    let available = (mvhd.end - mvhd.payload).min(head.len() as u64) as usize;
    if available < 20 {
        return Err("truncated MP4 mvhd atom".into());
    }
    r.seek(SeekFrom::Start(mvhd.payload)).map_err(|e| e.to_string())?;
    r.read_exact(&mut head[..available]).map_err(|e| e.to_string())?;
    let (timescale, duration) = if head[0] == 1 {
        if available < 32 {
            return Err("truncated version-1 MP4 mvhd atom".into());
        }
        (
            u32::from_be_bytes(head[20..24].try_into().unwrap()) as u64,
            u64::from_be_bytes(head[24..32].try_into().unwrap()),
        )
    } else {
        (
            u32::from_be_bytes(head[12..16].try_into().unwrap()) as u64,
            u32::from_be_bytes(head[16..20].try_into().unwrap()) as u64,
        )
    };
    if timescale == 0 {
        return Err("MP4 mvhd has a zero timescale".into());
    }
    Ok(
        ((duration as u128 * 1000) / timescale as u128).min(u64::MAX as u128) as u64,
    )
}

/// Read Nero chapters independently of FFmpeg, including when FFmpeg cannot
/// finish opening a large M4B. The movie header supplies the final chapter end.
pub fn nero_chapters(path: &Path) -> Result<Vec<Chapter>, String> {
    let is_mp4 = path.extension().and_then(|s| s.to_str()).is_some_and(|s| {
        ["m4b", "m4a", "mp4"]
            .iter()
            .any(|ext| s.eq_ignore_ascii_case(ext))
    });
    if !is_mp4 {
        return Ok(Vec::new());
    }
    let mut file = File::open(path).map_err(|e| e.to_string())?;
    let file_size = file.seek(SeekFrom::End(0)).map_err(|e| e.to_string())?;
    let Some(moov) = child(&mut file, 0, file_size, *b"moov")? else {
        return Ok(Vec::new());
    };
    if moov.end - moov.payload > MAX_MOOV_BYTES {
        return Err("MP4 moov atom exceeds chapter-parser limit".into());
    }
    let duration_ms = movie_duration_ms(&mut file, moov)?;
    let udta = match child(&mut file, moov.payload, moov.end, *b"udta")? {
        Some(a) => a,
        None => return Ok(Vec::new()),
    };
    let chpl = match child(&mut file, udta.payload, udta.end, *b"chpl")? {
        Some(a) => a,
        None => return Ok(Vec::new()),
    };
    let length = usize::try_from(chpl.end - chpl.payload).map_err(|_| "chpl size overflow")?;
    if length > MAX_CHPL_BYTES {
        return Err("Nero chpl payload exceeds chapter-parser limit".into());
    }
    let mut data = vec![0u8; length];
    file.seek(SeekFrom::Start(chpl.payload)).map_err(|e| e.to_string())?;
    file.read_exact(&mut data).map_err(|e| e.to_string())?;
    parse_chpl(&data, duration_ms)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn atom(kind: &[u8; 4], payload: &[u8]) -> Vec<u8> {
        let mut out = Vec::new();
        out.extend_from_slice(&((payload.len() + 8) as u32).to_be_bytes());
        out.extend_from_slice(kind);
        out.extend_from_slice(payload);
        out
    }

    fn chpl(entries: &[(u64, &str)]) -> Vec<u8> {
        let mut p = vec![1, 0, 0, 0, 0, 0, 0, 0];
        p.extend_from_slice(&(entries.len() as u32).to_be_bytes());
        for (time, title) in entries {
            p.extend_from_slice(&time.to_be_bytes());
            p.push(title.len() as u8);
            p.extend_from_slice(title.as_bytes());
        }
        atom(b"chpl", &p)
    }

    fn fixture(entries: &[(u64, &str)]) -> Vec<u8> {
        let chpl = chpl(entries);
        let udta = atom(b"udta", &chpl);
        atom(b"moov", &udta)
    }

    #[test]
    fn reads_chpl_from_a_file_and_uses_mvhd_for_the_final_end() {
        use std::io::Write;
        let mut mvhd = vec![0u8; 12]; // version/flags, creation and modification times
        mvhd.extend_from_slice(&1_000u32.to_be_bytes());
        mvhd.extend_from_slice(&20_000u32.to_be_bytes());
        let mvhd = atom(b"mvhd", &mvhd);
        let udta = atom(b"udta", &chpl(&[(0, "Opening"), (5_000_000, "Second")]));
        let mut moov_payload = mvhd;
        moov_payload.extend_from_slice(&udta);
        let bytes = atom(b"moov", &moov_payload);
        let path = std::env::temp_dir().join(format!("reborn-chpl-{}.m4b", std::process::id()));
        let mut file = File::create(&path).unwrap();
        file.write_all(&bytes).unwrap();
        drop(file);
        let chapters = nero_chapters(&path).unwrap();
        let _ = std::fs::remove_file(&path);
        assert_eq!(chapters.len(), 2);
        assert_eq!(chapters[0].end_ms, 500);
        assert_eq!(chapters[1].end_ms, 20_000);
    }

    #[test]
    fn reads_v1_nero_chapters_and_derives_end_times() {
        let bytes = fixture(&[(0, "Opening"), (12_340_000, "Second")]);
        let chapters = parse_file(&bytes, 20_000).unwrap();
        assert_eq!(chapters.len(), 2);
        assert_eq!(
            chapters[0],
            Chapter {
                start_ms: 0,
                end_ms: 1234,
                title: "Opening".into()
            }
        );
        assert_eq!(
            chapters[1],
            Chapter {
                start_ms: 1234,
                end_ms: 20_000,
                title: "Second".into()
            }
        );
    }

    #[test]
    fn rejects_non_monotonic_timestamps() {
        let bytes = fixture(&[(10_000_000, "A"), (5_000_000, "B")]);
        assert!(parse_file(&bytes, 20_000).is_err());
    }

    #[test]
    fn rejects_atom_extending_past_parent() {
        let bytes = atom(b"moov", &[0, 0, 0, 100, b'u', b'd', b't', b'a']);
        assert!(parse_file(&bytes, 20_000).is_err());
    }

    #[test]
    fn rejects_truncated_title() {
        let mut bytes = fixture(&[(0, "A")]);
        bytes[44] = 10; // declared title length exceeds the atom payload
        assert!(parse_file(&bytes, 20_000).is_err());
    }

    fn parse_file(bytes: &[u8], duration: u64) -> Result<Vec<Chapter>, String> {
        let mut reader = std::io::Cursor::new(bytes);
        let file_size = bytes.len() as u64;
        let moov = child(&mut reader, 0, file_size, *b"moov")?
            .ok_or_else(|| "missing moov".to_string())?;
        let udta = child(&mut reader, moov.payload, moov.end, *b"udta")?
            .ok_or_else(|| "missing udta".to_string())?;
        let chpl = child(&mut reader, udta.payload, udta.end, *b"chpl")?
            .ok_or_else(|| "missing chpl".to_string())?;
        let len = (chpl.end - chpl.payload) as usize;
        let data = &bytes[chpl.payload as usize..chpl.payload as usize + len];
        parse_chpl(data, duration)
    }
}
