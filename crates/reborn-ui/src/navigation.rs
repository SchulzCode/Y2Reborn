//! Moving between screens: go, back, home and the modals.
use crate::*;

/// How many lists keep their row (Y2Reborn #284): enough for every library list and a few
/// artists' and albums' pages.
const REMEMBERED_LISTS: usize = 32;

impl Ui {
    pub(crate) fn go(m: &mut AppModel, screen: Screen, filter: impl Into<String>) {
        let filter = filter.into();
        if m.screen != screen || m.navigation.filter != filter {
            if m.navigation.history.len() >= 64 {
                m.navigation.history.remove(0);
                m.navigation.stack.remove(0);
            }
            m.navigation.stack.push(m.screen);
            m.navigation.history.push(NavigationFrame {
                screen: m.screen,
                focus: m.navigation.focus,
                scroll: m.navigation.scroll,
                filter: m.navigation.filter.clone(),
            });
        }
        Self::remember(m);
        let (focus, scroll) = Self::recall(m, screen, &filter);
        m.screen = screen;
        m.navigation.focus = focus;
        m.navigation.scroll = scroll;
        m.navigation.filter = filter;
        m.navigation.opened = true;
        Self::close_modal(m);
    }

    /// The library's lists remember their row (Y2Reborn #284): Artists opened again from Home
    /// returns to the artist left, as Back already does. Settings, Search and other pages start
    /// at the top.
    fn remembers(screen: Screen) -> bool {
        matches!(
            screen,
            Screen::Music
                | Screen::Artists
                | Screen::Albums
                | Screen::Genres
                | Screen::Tracks
                | Screen::Folders
                | Screen::Album
                | Screen::Artist
                | Screen::Audiobooks
                | Screen::Book
                | Screen::Videos
                | Screen::Playlists
                | Screen::Playlist
                | Screen::Radio
                | Screen::RadioStations
                | Screen::RadioCategories
        )
    }

    /// Keep the row of the list being left.
    fn remember(m: &mut AppModel) {
        // A look at the chapters from Now Playing keeps no row: from Audiobooks the page opens on
        // Continue, not on a chapter that Select would start over.
        let look =
            m.screen == Screen::Book && m.navigation.stack.last() == Some(&Screen::NowPlaying);
        if look || !Self::remembers(m.screen) {
            return;
        }
        let nav = &mut m.navigation;
        let (screen, filter) = (m.screen, &nav.filter);
        nav.remembered
            .retain(|f| !(f.screen == screen && f.filter == *filter));
        if nav.remembered.len() >= REMEMBERED_LISTS {
            nav.remembered.remove(0);
        }
        nav.remembered.push(NavigationFrame {
            screen,
            focus: nav.focus,
            scroll: nav.scroll,
            filter: filter.clone(),
        });
    }

    /// Place the list just opened: a picker selects its current choice (the row with the check),
    /// and the selected row stands in the middle. From there the wheel scrolls it as always.
    pub(crate) fn place_opened(&self, m: &mut AppModel, tracks: &[Track]) {
        if matches!(m.screen, Screen::RadioStations | Screen::RadioCategories) {
            // Until the directory has sent the list, its page holds only Back or Try Again.
            if self.radio.loading || self.radio.error.is_some() {
                return;
            }
            let (row, _) = Self::recall(m, m.screen, &m.navigation.filter);
            m.navigation.focus = row.min(self.row_count(m, tracks).saturating_sub(1));
        }
        m.navigation.opened = false;
        let choice = |r: &Item| r.kind == RowKind::Check(true);
        if let Some(row) = pages::page(self, m, tracks).rows.iter().position(choice) {
            m.navigation.focus = row;
        }
        let (focus, count) = (m.navigation.focus, self.row_count(m, tracks));
        m.navigation.scroll = if self.native_search(m, tracks) {
            views_search::middle(&self.search_heights(m, tracks), focus)
        } else if self.native_header_page(m, tracks) {
            // The rows under the header, without its buttons.
            let lead = self.header_lead(m, tracks);
            let (row, rows) = (focus.saturating_sub(lead), count.saturating_sub(lead));
            components::list_middle(row, components::PAGE_ROWS, rows)
        } else {
            components::list_middle(focus, self.visible_count(m, tracks), count)
        };
        self.opening.set(true);
    }

    /// The row a list was left at, or its top. `normalize` keeps it inside a list that shrank.
    fn recall(m: &AppModel, screen: Screen, filter: &str) -> (usize, usize) {
        m.navigation
            .remembered
            .iter()
            .rev()
            .find(|f| f.screen == screen && f.filter == filter)
            .map_or((0, 0), |f| (f.focus, f.scroll))
    }

    pub(crate) fn close_modal(m: &mut AppModel) {
        m.navigation.modal = None;
        m.navigation.modal_focus = 0;
        m.navigation.context_target = None;
        m.navigation.context_key = None;
    }

    pub(crate) fn open_modal(m: &mut AppModel, modal: Modal) {
        m.navigation.modal = Some(modal);
        m.navigation.modal_focus = 0;
    }

    pub(crate) fn back(m: &mut AppModel) {
        if m.navigation.modal.is_some() {
            Self::close_modal(m);
            return;
        }
        if m.screen == Screen::TextEntry {
            return;
        }
        Self::remember(m);
        m.navigation.opened = false;
        if let Some(previous) = m.navigation.history.pop() {
            m.navigation.stack.pop();
            m.screen = previous.screen;
            m.navigation.focus = previous.focus;
            m.navigation.scroll = previous.scroll;
            m.navigation.filter = previous.filter;
            return;
        }
        if let Some(previous) = m.navigation.stack.pop() {
            m.screen = previous;
            m.navigation.focus = 0;
            m.navigation.scroll = 0;
            m.navigation.filter.clear();
        } else {
            // Nowhere further back: Home itself returns to its top (its first
            // place), so Back always leads somewhere in a long menu.
            Self::home(m);
        }
    }

    /// A Home Menu switch changes Home's rows while Home waits in the
    /// history: Back returns to the place that was focused, not its index.
    pub(crate) fn keep_home_focus(m: &mut AppModel, tracks: &[Track], effect: &Effect) {
        let mut after = m.settings.clone();
        match effect {
            Effect::SetHomePin(key, on) => after.pin_home(key, *on),
            Effect::SetHomeShown(key, on) => after.show_on_home(key, *on),
            Effect::SetAudiobooksOnHome(on) => after.audiobooks_on_home = *on,
            _ => return,
        }
        let Some(at) = m
            .navigation
            .history
            .iter()
            .rposition(|f| f.screen == Screen::Home)
        else {
            return;
        };
        let shelves = {
            let mut shelves = reborn_core::home::library_shelves(tracks);
            shelves.apps = m.platform.snapshot.apps.is_some();
            shelves
        };
        let before = pages::home_rows(&m.settings, shelves);
        let after = pages::home_rows(&after, shelves);
        let frame = &mut m.navigation.history[at];
        let key = before.get(frame.focus).map(|r| r.key.as_str());
        frame.focus = key
            .and_then(|k| after.iter().position(|r| r.key == k))
            .unwrap_or(frame.focus.min(after.len() - 1));
    }

    pub(crate) fn home(m: &mut AppModel) {
        Self::remember(m);
        m.navigation.stack.clear();
        m.navigation.history.clear();
        m.screen = Screen::Home;
        m.navigation.focus = 0;
        m.navigation.scroll = 0;
        m.navigation.filter.clear();
        Self::close_modal(m);
    }
}
