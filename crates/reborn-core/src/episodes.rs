//! Podcast episodes: the date a file's name begins with ("2026-12-17 Title.mp3"), which orders a
//! show better than the files' own dates (those are nearly one and the same for files copied
//! together), and which episode follows the one that ended.
use crate::{
    books::{self, Book},
    clock::{days_in_month, Local},
    Track,
};

/// The day `name` begins with, in seconds since 1970, and how many bytes of `name` it takes with
/// what parts it from the title: "2026-12-17", "2026_12_17", "2026.12.17", "2026 12 17" and "20261217".
pub(crate) fn date_of(name: &str) -> Option<(i64, usize)> {
    let bytes = name.as_bytes();
    let separator = bytes.get(4).filter(|b| b"-_. ".contains(b));
    let step = usize::from(separator.is_some());
    if separator.is_some() && bytes.get(7) != separator {
        return None;
    }
    let number = |from: usize, len: usize| -> Option<i32> {
        let digits = bytes.get(from..from + len)?;
        digits.iter().all(u8::is_ascii_digit).then(|| {
            digits
                .iter()
                .fold(0, |n, digit| n * 10 + i32::from(digit - b'0'))
        })
    };
    let (year, month, day) = (
        number(0, 4)?,
        number(4 + step, 2)?,
        number(6 + 2 * step, 2)?,
    );
    let end = 8 + 2 * step;
    // A longer number is something else.
    if bytes.get(end).is_some_and(u8::is_ascii_digit) || !(1990..2100).contains(&year) {
        return None;
    }
    let (month, day) = (u8::try_from(month).ok()?, u8::try_from(day).ok()?);
    if !(1..=12).contains(&month) || !(1..=days_in_month(year, month)).contains(&day) {
        return None;
    }
    let seconds = Local {
        year,
        month,
        day,
        hour: 0,
        minute: 0,
    }
    .seconds();
    let rest = name[end..].trim_start_matches([' ', '-', '_', '.', '–', '—', ':']);
    Some((seconds, name.len() - rest.len()))
}

/// An episode's title. One that begins with a date loses it, as the row shows it already; a title
/// that is nothing else keeps it.
pub(crate) fn title(track: &Track) -> String {
    let stem = std::path::Path::new(&track.filename).file_stem();
    // Without a title inside, the scan puts the file's name there.
    let title = if track.title.is_empty() || track.title == track.filename {
        stem.map(|n| n.to_string_lossy().into_owned())
            .unwrap_or_default()
    } else {
        track.title.clone()
    };
    let dated = date_of(&title).filter(|(day, at)| {
        *at < title.len() && date_of(&track.filename).is_some_and(|(of_file, _)| of_file == *day)
    });
    match dated {
        Some((_, at)) => title[at..].to_owned(),
        None => title,
    }
}

/// The episode to go on with after `key`: the next newer one of its show that is not `heard`.
pub fn next<'a>(
    all: &'a [Book],
    tracks: &[Track],
    key: &str,
    heard: impl Fn(&Book) -> bool,
) -> Option<&'a Book> {
    let show = &all.iter().find(|b| b.podcast && b.key == key)?.series;
    let newest_first = books::episodes(all, tracks, &show.as_ref()?.key);
    let at = newest_first.iter().position(|b| b.key == key)?;
    newest_first[..at]
        .iter()
        .rev()
        .copied()
        .find(|b| tracks[b.parts[0]].online && !heard(b))
}

#[cfg(test)]
mod tests {
    use super::*;

    fn episode(path: &str, mtime: i64) -> Track {
        let mut t = Track {
            path: path.into(),
            filename: path.rsplit('/').next().unwrap().into(),
            mtime,
            online: true,
            ..Default::default()
        };
        books::mark(&mut t);
        t
    }

    #[test]
    fn a_file_without_a_title_is_called_by_its_name_alone() {
        let mut t = episode("/sd/Podcasts/Show/2027-01-02 News of the Day.mp3", 1);
        t.title = t.filename.clone();
        // Twice is as good as once.
        for _ in 0..2 {
            books::mark(&mut t);
            assert_eq!(t.title, "News of the Day");
        }
        // Now Playing says it once: the one chapter is called like the episode.
        let tracks = [t];
        let all = books::books(&tracks);
        let playing = books::Listening::new(&all[0], &tracks, 1.);
        assert_eq!(playing.chapters[0].title, playing.title);
        assert_eq!(playing.author, "Show");
    }

    #[test]
    fn a_name_that_begins_with_a_day_has_a_date() {
        let day = 20_804 * 86_400;
        for name in [
            "2026-12-17 Title.mp3",
            "2026_12_17_Title.mp3",
            "2026.12.17 - Title.mp3",
            "2026 12 17 Title.mp3",
            "20261217 – Title.mp3",
            "20261217Title.mp3",
        ] {
            let (seconds, at) = date_of(name).unwrap_or_else(|| panic!("{name}"));
            assert_eq!((seconds, &name[at..]), (day, "Title.mp3"), "{name}");
        }
        for name in [
            "Title 2026-12-17.mp3",
            "2026-13-01 x.mp3",
            "2026-02-29 x.mp3",
            "2026-12_17 x.mp3",
            "2026-12-171 x.mp3",
            "12345678 x.mp3",
            "2026 Review.mp3",
            "2026",
            "",
            "ä2026-12-17",
            "2026ä12ä17",
        ] {
            assert_eq!(date_of(name), None, "{name}");
        }
    }

    #[test]
    fn a_title_says_the_date_only_when_it_is_nothing_else() {
        let mut t = episode("/m/Podcasts/Show/2026-12-17 Snow.mp3", 0);
        assert_eq!(title(&t), "Snow");
        t.title = "2026-12-17 Snow".into();
        assert_eq!(title(&t), "Snow", "the scan puts the file's name there");
        t.title = "2025-01-01 was a good day".into();
        assert_eq!(title(&t), "2025-01-01 was a good day", "another date");
        t.title = "Snow".into();
        assert_eq!(title(&t), "Snow");
        let bare = episode("/m/Podcasts/Show/2026-12-17.mp3", 0);
        assert_eq!(title(&bare), "2026-12-17");
    }

    #[test]
    fn dated_names_order_a_show_and_the_next_newer_one_follows() {
        // Copied in any order: the files' own dates say nothing.
        let tracks = [
            episode("/m/Podcasts/Show/2026-12-03 C.mp3", 1),
            episode("/m/Podcasts/Show/2026-11-26 B.mp3", 9),
            episode("/m/Podcasts/Show/2026-11-19 A.mp3", 5),
            episode("/m/Podcasts/Other/2026-11-27 X.mp3", 5),
        ];
        let all = books::books(&tracks);
        let key = |title: &str| all.iter().find(|b| b.title == title).unwrap().key.clone();
        let order: Vec<&str> = books::episodes(&all, &tracks, "show:show")
            .iter()
            .map(|b| b.title.as_str())
            .collect();
        assert_eq!(order, ["C", "B", "A"]);
        let after = |title: &str, heard: &str| {
            next(&all, &tracks, &key(title), |b| b.title == heard).map(|b| b.title.as_str())
        };
        assert_eq!(after("A", ""), Some("B"));
        assert_eq!(after("A", "B"), Some("C"), "a heard one is passed over");
        assert_eq!(after("C", ""), None, "the newest is the last");
        assert_eq!(after("X", ""), None, "another show is never gone on with");
    }
}
