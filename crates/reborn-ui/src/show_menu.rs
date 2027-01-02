//! A podcast show's hold menu: mark its episodes finished, delete the finished ones.
use crate::{shelves, views_books, Item, Ui};
use reborn_core::{
    books::{self, Book},
    platform::human_bytes,
    AppModel, ConfirmAction, Effect, Modal, PlaybackState, Track,
};

/// The show a row opens, by its key.
fn show_of(key: &str) -> Option<&str> {
    let page = key.strip_prefix(shelves::PAGE)?;
    let page = page.strip_prefix(shelves::PODCASTS)?.strip_prefix(':')?;
    views_books::parse_series(page).map(|(show, _)| show)
}

/// Whether the player has this episode's file in hand.
fn in_use(m: &AppModel, file: &Track) -> bool {
    m.playback != PlaybackState::Stopped && m.current().is_some_and(|t| t.path == file.path)
}

impl Ui {
    /// The show's episodes that are heard already (`true`) or not, without the one that plays.
    fn episodes_of<'a>(
        &self,
        m: &AppModel,
        tracks: &'a [Track],
        show: &str,
        heard: bool,
    ) -> Vec<(String, &'a Track)> {
        self.with_books(tracks, |all| {
            let wanted = |b: &&Book| {
                !in_use(m, &tracks[b.parts[0]])
                    && (views_books::standing(m, tracks, b).0 == 2) == heard
            };
            books::episodes(all, tracks, show)
                .into_iter()
                .filter(wanted)
                .map(|b| (b.key.clone(), &tracks[b.parts[0]]))
                .collect()
        })
    }

    fn finished_files<'a>(&self, m: &AppModel, tracks: &'a [Track], show: &str) -> Vec<&'a Track> {
        let heard = self.episodes_of(m, tracks, show, true);
        // One on a card that is out can't be deleted.
        heard
            .into_iter()
            .map(|(_, file)| file)
            .filter(|t| t.online)
            .collect()
    }

    /// The menu of a show's row, only with what there is to do; `None`: another row.
    pub(crate) fn show_menu(&self, m: &AppModel, tracks: &[Track], key: &str) -> Option<Vec<Item>> {
        let show = show_of(key)?;
        let mut rows = vec![];
        if !self.episodes_of(m, tracks, show, false).is_empty() {
            rows.push(Item::new("Mark All as Finished", "show_finish"));
        }
        if !self.finished_files(m, tracks, show).is_empty() {
            rows.push(Item::new("Delete Finished…", "show_delete"));
        }
        Some(rows)
    }

    /// A row of that menu; `None`: another's.
    pub(crate) fn show_action(
        &mut self,
        m: &mut AppModel,
        tracks: &[Track],
        source_key: &str,
        menu_key: &str,
    ) -> Option<Effect> {
        let show = show_of(source_key)?;
        match menu_key {
            "show_finish" => {
                let left = self.episodes_of(m, tracks, show, false);
                Self::close_modal(m);
                let keys = left.into_iter().map(|(key, _)| key).collect();
                Some(Effect::FinishEpisodes(keys))
            }
            "show_delete" => {
                let files = self.finished_files(m, tracks, show);
                self.delete_size = files.iter().map(|t| t.size).sum();
                self.delete_targets = files.into_iter().map(|t| t.path.clone()).collect();
                Self::open_modal(m, Modal::Confirm(ConfirmAction::DeleteFinished));
                Some(Effect::None)
            }
            _ => None,
        }
    }

    /// What Delete Finished… is about: "3 episodes (162 MB)".
    pub(crate) fn finished_size(&self) -> String {
        let n = self.delete_targets.len();
        let s = if n == 1 { "" } else { "s" };
        format!("{n} episode{s} ({})", human_bytes(self.delete_size))
    }
}
