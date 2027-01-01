//! What the cover worker is asked to decode for a song: a list thumbnail, Cover Flow's centre cover
//! and Now Playing's picture.
use super::*;
use crate::runtime::{art_owner_of, ArtOwner};

/// The worker's job for `track`'s picture, filed under the renderer's `thumb` key.
pub(super) fn job(model: &AppModel, track: &Track, thumb: u64, cache: PathBuf) -> artwork::Job {
    let mount = model
        .sources
        .iter()
        .find(|s| s.id == track.source_id)
        .and_then(|s| s.mount_id);
    artwork::Job {
        thumb,
        art: cover::Key::new(track, mount, &model.settings.music_directory).into(),
        cache,
    }
}

/// What Now Playing's request for `owner`'s picture is filed under: the queue entry and its song,
/// not the album, whose songs can each carry a picture of their own.
pub(super) fn playing_key((entry, track): ArtOwner) -> u64 {
    entry.0.rotate_left(32) ^ track as u64
}

/// The job for Now Playing's picture, once per song: on every start, at every song change and for
/// the song a restart brings back. `shown`: whose cover is on screen; `asked` keeps the key, so a
/// song without a cover is not asked for again.
///
/// Not while the song is still opening (`Buffering`): its first audio is read from the same card
/// and comes first (reports 2026-11-06, F69). Not while it is still the session's reference
/// (`current_is_stub`): asked then, its file did not match the reference's empty size and time,
/// and the cover never came (Y2Linux #181).
pub(super) fn playing_job(
    model: &AppModel,
    shown: Option<ArtOwner>,
    asked: &mut Option<u64>,
    cache: &Path,
) -> Option<artwork::Job> {
    let track = model.current().filter(|t| !t.is_radio())?;
    let owner = art_owner_of(model)?;
    let key = playing_key(owner);
    if shown == Some(owner)
        || *asked == Some(key)
        || model.playback == PlaybackState::Buffering
        || model.current_is_stub()
    {
        return None;
    }
    *asked = Some(key);
    Some(job(model, track, key, cache.to_path_buf()))
}

/// Whose picture a reply is: the current song's, or nobody's any more.
pub(super) fn answered(model: &AppModel, thumb: u64) -> Option<ArtOwner> {
    model.current().filter(|t| !t.is_radio())?;
    art_owner_of(model).filter(|owner| playing_key(*owner) == thumb)
}

impl Runtime {
    /// Asks for the current song's picture when it is not on screen (`playing_job`), also with the
    /// screen off: it is there when the screen comes on.
    pub(super) fn ask_playing_picture(&mut self) {
        if self.sleep_prepared || self.graphics.is_none() {
            return;
        }
        let Some(worker) = &mut self.thumbs else {
            return;
        };
        let shown = self.art_owner.filter(|_| self.art);
        let cache = self.root.join("cache");
        if let Some(job) = playing_job(&self.model, shown, &mut self.asked_art, &cache) {
            worker.want_playing(job);
        }
    }

    /// The worker's answer for Now Playing: the station's logo, the song's cover, or none.
    pub(super) fn playing_picture(&mut self, reply: artwork::Reply) {
        let logo = self.radio_art == Some(reply.thumb);
        let owner = answered(&self.model, reply.thumb);
        if logo && reply.rgba.is_some() {
            self.radio_art_pending = None;
        }
        match (reply.rgba, owner) {
            // Playback moved on while it was decoded.
            (_, None) if !logo => {}
            (Some(rgba), _) if self.graphics.is_some() => {
                self.ui.coverless = None;
                self.ui.accent = reborn_ui::art::accent_from_rgba(&rgba);
                self.show_art(rgba, owner);
            }
            // The last song's cover, held on screen for this one, goes at once (Y2Linux #181).
            (None, Some(owner)) => {
                // No colour of the song before either.
                (self.ui.coverless, self.ui.accent) = (Some(owner.1), 0);
                self.dirty.mark_render();
                self.no_art(owner);
            }
            _ => {}
        }
    }
}

#[cfg(test)]
#[path = "../main_tests/track_art_tests.rs"]
mod tests;
