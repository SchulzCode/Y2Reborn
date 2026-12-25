#![forbid(unsafe_code)]
//! BlueZ's registered MPRIS player projects the existing model; it owns no playback state.
use dbus::{
    arg::{PropMap, Variant},
    blocking::{stdintf::org_freedesktop_dbus::ObjectManager, Connection},
    channel::{BusType, Channel, MatchingReceiver, Sender},
    message::MatchRule,
    Message, Path,
};
use reborn_core::{Action, AppModel, PlaybackState};
use reborn_observability::{HealthState, Observer};
use std::{
    collections::HashMap,
    io::{Read, Write},
    os::{fd::AsRawFd, unix::net::UnixStream},
    sync::{
        atomic::{AtomicBool, Ordering},
        mpsc::{sync_channel, Receiver},
        Arc, Mutex,
    },
    thread,
    time::{Duration, Instant},
};

const PLAYER: &str = "/org/reborn/player";
const IFACE: &str = "org.mpris.MediaPlayer2.Player";
/// A position this far from the one BlueZ works out itself was a seek.
const SEEK_US: u64 = 2_000_000;
/// While a book plays at another speed it drifts from BlueZ's clock all the time, so it is
/// corrected only this far off (and at a pause).
const PACED_SEEK_US: u64 = 10_000_000;
/// While playing the main loop passes twice a second at least. After a gap this long it stood
/// still and has not read its position reports yet.
const STALL: Duration = Duration::from_secs(2);

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum RemoteAction {
    Play,
    Pause,
    Toggle,
    Next,
    Previous,
}
impl RemoteAction {
    pub fn semantic(self, model: &AppModel) -> Option<Action> {
        let active = matches!(
            model.playback,
            PlaybackState::Playing | PlaybackState::Buffering
        );
        match self {
            Self::Play if active => None,
            Self::Pause if !active => None,
            Self::Play | Self::Pause | Self::Toggle => Some(Action::PlayPause),
            Self::Next => Some(Action::NextTrack),
            Self::Previous => Some(Action::PreviousTrack),
        }
    }
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct View {
    status: String,
    track: Option<i64>,
    title: String,
    artist: String,
    album: String,
    length_us: i64,
    position_us: i64,
    can_play: bool,
    can_next: bool,
    can_previous: bool,
    /// Playing at another speed than 1x.
    paced: bool,
}
impl Default for View {
    fn default() -> Self {
        Self::model(&AppModel::default())
    }
}
impl View {
    pub fn model(model: &AppModel) -> Self {
        let track = model.current();
        let bounded = |s: &str| s.chars().take(256).collect::<String>();
        let mut view = Self::track(model, track, bounded);
        // An audiobook: the chapter is the title, the book the album, its
        // author the artist; length and position are the chapter's.
        if let Some((book, part)) = model.book_part() {
            if let Some(at) = book.chapter_at(part, model.position_ms) {
                let (start, length) = book.chapter_span(at).unwrap_or((0, 0));
                view.title = bounded(&book.chapters[at].title);
                view.album = bounded(&book.title);
                if !book.author.is_empty() {
                    view.artist = bounded(&book.author);
                }
                if length > 0 {
                    view.length_us = length.saturating_mul(1000).min(i64::MAX as u64) as i64;
                    view.position_us = model
                        .position_ms
                        .saturating_sub(start)
                        .saturating_mul(1000)
                        .min(i64::MAX as u64) as i64;
                }
                // A new chapter is a new item for the remote.
                view.track = track.map(|t| t.id.saturating_mul(4096) + at as i64);
            }
        }
        view.paced = model
            .book_part()
            .is_some_and(|(book, _)| (book.speed - 1.0).abs() > 0.001);
        view
    }
    fn track(
        model: &AppModel,
        track: Option<&reborn_core::Track>,
        bounded: impl Fn(&str) -> String,
    ) -> Self {
        Self {
            status: match model.playback {
                PlaybackState::Playing => "Playing",
                PlaybackState::Paused | PlaybackState::Buffering => "Paused",
                _ => "Stopped",
            }
            .into(),
            track: track.map(|t| t.id),
            title: track.map(|t| bounded(&t.title)).unwrap_or_default(),
            artist: track.map(|t| bounded(&t.artist)).unwrap_or_default(),
            album: track.map(|t| bounded(&t.album)).unwrap_or_default(),
            length_us: track
                .map(|t| t.duration_ms.saturating_mul(1000).min(i64::MAX as u64) as i64)
                .unwrap_or(0),
            position_us: model.position_ms.saturating_mul(1000).min(i64::MAX as u64) as i64,
            can_play: track.is_some_and(|t| t.online),
            can_next: !model.queue.is_empty(),
            can_previous: !model.queue.is_empty(),
            paced: false,
        }
    }
    fn properties(&self) -> PropMap {
        let mut metadata = PropMap::new();
        let id = self
            .track
            .map(|id| format!("/org/reborn/track/t{}", id.unsigned_abs()))
            .unwrap_or_else(|| "/org/mpris/MediaPlayer2/TrackList/NoTrack".into());
        metadata.insert("mpris:trackid".into(), Variant(Box::new(Path::from(id))));
        metadata.insert("mpris:length".into(), Variant(Box::new(self.length_us)));
        metadata.insert("xesam:title".into(), Variant(Box::new(self.title.clone())));
        metadata.insert(
            "xesam:artist".into(),
            Variant(Box::new(vec![self.artist.clone()])),
        );
        metadata.insert("xesam:album".into(), Variant(Box::new(self.album.clone())));
        let mut p = PropMap::new();
        p.insert("Metadata".into(), Variant(Box::new(metadata)));
        p.insert(
            "PlaybackStatus".into(),
            Variant(Box::new(self.status.clone())),
        );
        p.insert("Position".into(), Variant(Box::new(self.position_us)));
        for (name, value) in [
            ("CanControl", true),
            ("CanPlay", self.can_play),
            ("CanPause", self.can_play),
            ("CanGoNext", self.can_next),
            ("CanGoPrevious", self.can_previous),
            ("CanSeek", false),
        ] {
            p.insert(name.into(), Variant(Box::new(value)));
        }
        p
    }
    /// The same song or chapter, described the same way.
    fn same_item(&self, other: &Self) -> bool {
        (self.track, self.length_us) == (other.track, other.length_us)
            && (&self.title, &self.artist, &self.album)
                == (&other.title, &other.artist, &other.album)
    }
    /// The properties that differ from `last`. BlueZ takes every `Metadata` for a new track (the
    /// position goes back to 0 and the remote is told), so it goes only with a new item.
    fn changes(&self, last: &Self) -> PropMap {
        let mut changed = self.properties();
        changed.retain(|name, _| match name.as_str() {
            "Metadata" => !self.same_item(last),
            "PlaybackStatus" => self.status != last.status,
            "CanPlay" | "CanPause" => self.can_play != last.can_play,
            "CanGoNext" => self.can_next != last.can_next,
            "CanGoPrevious" => self.can_previous != last.can_previous,
            _ => false,
        });
        changed
    }
}

/// What BlueZ last heard. It moves the position on by itself while playing.
struct Told {
    view: View,
    at: Instant,
    /// The position and time of the last reading, sent or not.
    read: (i64, Instant),
}
/// What to tell BlueZ: the changed properties, and the position after a seek.
struct Update {
    changed: PropMap,
    seeked: Option<i64>,
}
impl Told {
    /// Just registered. BlueZ reads the properties in no fixed order and new metadata resets the
    /// position, so take it for 0: the first update then reports where playback really is.
    fn registered(mut view: View, at: Instant) -> Self {
        view.position_us = 0;
        let read = (0, at);
        Self { view, at, read }
    }
    /// Where BlueZ puts the position now.
    fn position_us(&self, now: Instant) -> i64 {
        let ran = if self.view.status == "Playing" {
            now.saturating_duration_since(self.at).as_micros()
        } else {
            0
        };
        self.view
            .position_us
            .saturating_add(i64::try_from(ran).unwrap_or(i64::MAX))
    }
    /// `at`: when `value` was read from the model.
    fn update(&mut self, mut value: View, at: Instant) -> Option<Update> {
        let changed = value.changes(&self.view);
        let expected = if changed.contains_key("Metadata") {
            0
        } else {
            self.position_us(at)
        };
        let playing_on = value.status == "Playing" && self.view.status == "Playing";
        let slack = if value.paced && playing_on {
            PACED_SEEK_US
        } else {
            SEEK_US
        };
        // A book never goes back or runs over 2x: such a jump is a seek within the drift too.
        let ran = at.saturating_duration_since(self.read.1).as_micros() as i64;
        let (ahead, slop) = (value.position_us - self.read.0, SEEK_US as i64);
        let jumped =
            !changed.contains_key("Metadata") && !(-slop..=2 * ran + slop).contains(&ahead);
        self.read = (value.position_us, at);
        // A station has no length and no position: BlueZ would take any for its end.
        let far = jumped || value.position_us.abs_diff(expected) > slack;
        let seeked = (value.length_us > 0 && far)
            // BlueZ tells the remote of 0 only as "reached the start", which not every remote
            // listens for: one millisecond makes it ask for the position again.
            .then_some(value.position_us.max(1_000));
        if changed.is_empty() && seeked.is_none() {
            return None;
        }
        value.position_us = seeked.unwrap_or(expected);
        (self.view, self.at) = (value, at);
        Some(Update { changed, seeked })
    }
}

impl Update {
    /// The properties first: new metadata resets the position that `Seeked` then gives.
    fn send(self, c: &Connection) {
        if !self.changed.is_empty() {
            if let Ok(signal) = Message::new_signal(
                PLAYER,
                "org.freedesktop.DBus.Properties",
                "PropertiesChanged",
            ) {
                let _ = c.send(signal.append3(IFACE, self.changed, Vec::<String>::new()));
            }
        }
        if let Some(position) = self.seeked {
            if let Ok(signal) = Message::new_signal(PLAYER, IFACE, "Seeked") {
                let _ = c.send(signal.append1(position));
            }
        }
    }
}

/// The model's view as `publish` takes it for the thread.
struct Reading {
    view: View,
    /// When `view` was read from the model.
    at: Instant,
    /// When `publish` was last called.
    called: Instant,
}
impl Reading {
    fn new(at: Instant) -> Self {
        Self {
            view: View::default(),
            at,
            called: at,
        }
    }
    /// Whether the thread has something new to look at.
    fn take(&mut self, value: View, now: Instant) -> bool {
        let stalled = now.saturating_duration_since(self.called) > STALL
            && self.view.status == "Playing"
            && value.status == "Playing";
        self.called = now;
        // The first reading after a stall is behind, which would look like a seek back.
        if stalled {
            return false;
        }
        // Stamped also when nothing changed: playback that stands still has to be told.
        self.at = now;
        if self.view == value {
            return false;
        }
        self.view = value;
        true
    }
}

pub struct Player {
    pub actions: Receiver<RemoteAction>,
    view: Arc<Mutex<Reading>>,
    stop: Arc<AtomicBool>,
    wake: UnixStream,
}
impl Player {
    pub fn spawn(log: Observer) -> std::io::Result<Self> {
        Self::spawn_with(log, || Channel::get_private(BusType::System))
    }
    pub fn spawn_notified(
        log: Observer,
        notify: impl Fn() + Send + Sync + 'static,
    ) -> std::io::Result<Self> {
        Self::spawn_inner(
            log,
            || Channel::get_private(BusType::System),
            Arc::new(notify),
        )
    }
    fn spawn_with(
        log: Observer,
        connect: impl Fn() -> Result<Channel, dbus::Error> + Send + 'static,
    ) -> std::io::Result<Self> {
        Self::spawn_inner(log, connect, Arc::new(|| {}))
    }
    fn spawn_inner(
        log: Observer,
        connect: impl Fn() -> Result<Channel, dbus::Error> + Send + 'static,
        notify: Arc<dyn Fn() + Send + Sync>,
    ) -> std::io::Result<Self> {
        let (mut wake_reader, wake) = UnixStream::pair()?;
        wake_reader.set_nonblocking(true)?;
        wake.set_nonblocking(true)?;
        let (sender, actions) = sync_channel(8);
        let view = Arc::new(Mutex::new(Reading::new(Instant::now())));
        let shared = view.clone();
        let stop = Arc::new(AtomicBool::new(false));
        let ending = stop.clone();
        thread::Builder::new().name("avrcp".into()).spawn(move || {
            while !ending.load(Ordering::Relaxed) {
                let mut channel = match connect() {
                    Ok(c) => c,
                    Err(_) => {
                        thread::sleep(Duration::from_secs(1));
                        continue;
                    }
                };
                channel.set_watch_enabled(true);
                let c: Connection = channel.into();
                let authorized = Arc::new(Mutex::new(String::new()));
                let auth = authorized.clone();
                let current = shared.clone();
                let commands = sender.clone();
                let notify = notify.clone();
                let mut rule = MatchRule::new_method_call();
                rule.path = Some(PLAYER.into());
                c.start_receive(
                    rule,
                    Box::new(move |msg, c| {
                        let owner = auth.lock().map(|s| s.clone()).unwrap_or_default();
                        let reject = || {
                            msg.error(
                                &"org.bluez.Error.Rejected".into(),
                                c"Player unavailable or request queue full",
                            )
                        };
                        if owner.is_empty()
                            || msg.sender().map(|s| s.to_string()).as_deref()
                                != Some(owner.as_str())
                        {
                            let _ = c.send(reject());
                            return true;
                        }
                        let interface = msg.interface().map(|v| v.to_string()).unwrap_or_default();
                        let member = msg.member().map(|v| v.to_string()).unwrap_or_default();
                        let mut response = None;
                        if interface == IFACE {
                            let action = match member.as_str() {
                                "Play" => Some(RemoteAction::Play),
                                "Pause" | "Stop" => Some(RemoteAction::Pause),
                                "PlayPause" => Some(RemoteAction::Toggle),
                                "Next" => Some(RemoteAction::Next),
                                "Previous" => Some(RemoteAction::Previous),
                                _ => None,
                            };
                            if let Some(action) = action {
                                if commands.try_send(action).is_ok() {
                                    notify();
                                    response = Some(msg.method_return());
                                }
                            }
                        } else if interface == "org.freedesktop.DBus.Properties" {
                            if let Ok(shared) = current.lock() {
                                let view = &shared.view;
                                if member == "GetAll"
                                    && msg.read1::<String>().is_ok_and(|v| v == IFACE)
                                {
                                    response = Some(msg.method_return().append1(view.properties()));
                                } else if member == "Get" {
                                    if let Ok((interface, name)) = msg.read2::<String, String>() {
                                        if interface == IFACE {
                                            if let Some(value) = view.properties().remove(&name) {
                                                response = Some(msg.method_return().append1(value));
                                            }
                                        }
                                    }
                                }
                            }
                        }
                        answer(c, &msg, response.unwrap_or_else(reject));
                        true
                    }),
                );
                let mut registered = String::new();
                let mut told = Told::registered(View::default(), Instant::now());
                let mut refresh = Instant::now() - Duration::from_secs(5);
                while !ending.load(Ordering::Relaxed) {
                    if refresh.elapsed() >= Duration::from_secs(3) {
                        refresh = Instant::now();
                        let result: Result<(String,), _> = c
                            .with_proxy(
                                "org.freedesktop.DBus",
                                "/org/freedesktop/DBus",
                                Duration::from_secs(1),
                            )
                            .method_call("org.freedesktop.DBus", "GetNameOwner", ("org.bluez",));
                        let owner = result.map(|v| v.0).unwrap_or_default();
                        if let Ok(mut a) = authorized.lock() {
                            *a = owner.clone();
                        }
                        if owner != registered && !owner.is_empty() {
                            type Objects = HashMap<Path<'static>, HashMap<String, PropMap>>;
                            let objects: Result<Objects, _> = c
                                .with_proxy(owner.as_str(), "/", Duration::from_secs(1))
                                .get_managed_objects();
                            if let Ok(objects) = objects {
                                if let Some((path, _)) = objects
                                    .iter()
                                    .find(|(_, i)| i.contains_key("org.bluez.Media1"))
                                {
                                    let (view, at) = latest(&shared);
                                    let result: Result<(), _> = c
                                        .with_proxy(
                                            owner.as_str(),
                                            path.clone(),
                                            Duration::from_secs(1),
                                        )
                                        .method_call(
                                            "org.bluez.Media1",
                                            "RegisterPlayer",
                                            (Path::from(PLAYER), view.properties()),
                                        );
                                    if result.is_ok() {
                                        registered = owner.clone();
                                        told = Told::registered(view, at);
                                    }
                                }
                            }
                        }
                        if owner.is_empty() {
                            registered.clear();
                        }
                        log.health_set(
                            "avrcp",
                            if registered.is_empty() {
                                HealthState::Unavailable
                            } else {
                                HealthState::Ok
                            },
                            false,
                            if registered.is_empty() {
                                "BlueZ player unavailable"
                            } else {
                                "BlueZ player registered"
                            },
                        );
                    }
                    let watch = c.channel().watch();
                    // Bus commands, projection changes and shutdown wake immediately.
                    // The existing bounded registration retry/health deadline remains.
                    if crate::native::bluetooth_wait(
                        watch.fd,
                        watch.read,
                        watch.write,
                        wake_reader.as_raw_fd(),
                        Duration::from_secs(1),
                    )
                    .is_err()
                    {
                        break;
                    }
                    let mut bytes = [0; 64];
                    while let Ok(n) = wake_reader.read(&mut bytes) {
                        if n == 0 {
                            break;
                        }
                    }
                    let mut failed = false;
                    for _ in 0..64 {
                        match c.process(Duration::ZERO) {
                            Ok(true) => {}
                            Ok(false) => break,
                            Err(_) => {
                                failed = true;
                                break;
                            }
                        }
                    }
                    if failed {
                        break;
                    }
                    let (value, at) = latest(&shared);
                    if !registered.is_empty() {
                        if let Some(update) = told.update(value, at) {
                            update.send(&c);
                        }
                    }
                    log.heartbeat("avrcp", 10);
                }
                // Closing the connection unregisters exactly this player.
            }
        })?;
        Ok(Self {
            actions,
            view,
            stop,
            wake,
        })
    }
    pub fn publish(&self, model: &AppModel) {
        if let Ok(mut shared) = self.view.lock() {
            if shared.take(View::model(model), Instant::now()) {
                let _ = (&self.wake).write(&[1]);
            }
        }
    }
}
impl Drop for Player {
    fn drop(&mut self) {
        self.stop.store(true, Ordering::Relaxed);
        let _ = (&self.wake).write(&[1]);
    }
}

/// The model's view and when it was read.
fn latest(shared: &Mutex<Reading>) -> (View, Instant) {
    shared
        .lock()
        .map(|s| (s.view.clone(), s.at))
        .unwrap_or_else(|_| (View::default(), Instant::now()))
}

/// Answer a call from BlueZ, unless it asked for no answer: it marks remote button presses so, and
/// an answer sent anyway only makes dbus-daemon log a rejected message.
fn answer(c: &dbus::blocking::Connection, msg: &Message, reply: Message) {
    if !msg.get_no_reply() {
        let _ = c.send(reply);
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn remote_play_pause_are_idempotent_and_metadata_is_only_a_projection() {
        let mut model = AppModel::default();
        assert_eq!(RemoteAction::Play.semantic(&model), Some(Action::PlayPause));
        model.playback = PlaybackState::Playing;
        assert_eq!(RemoteAction::Play.semantic(&model), None);
        assert_eq!(
            RemoteAction::Pause.semantic(&model),
            Some(Action::PlayPause)
        );
        assert_eq!(RemoteAction::Next.semantic(&model), Some(Action::NextTrack));
        assert_eq!(View::model(&model).status, "Playing");
        model.playback = PlaybackState::Paused;
        assert_eq!(RemoteAction::Pause.semantic(&model), None);
        assert_eq!(View::model(&model).status, "Paused");
    }

    #[test]
    fn metadata_goes_with_a_new_item_and_a_position_jump_is_a_seek() {
        use reborn_core::Track;
        let song = |id| Track {
            id,
            title: format!("Song {id}"),
            duration_ms: 200_000,
            online: true,
            ..Default::default()
        };
        let mut model = AppModel::default();
        model.replace_queue(vec![song(1), song(2)], 0).unwrap();
        model.playback = PlaybackState::Playing;
        model.position_ms = 30_000;
        let start = Instant::now();
        let at = |s| start + Duration::from_secs(s);
        let mut told = Told::registered(View::model(&model), start);
        let mut tell = |model: &AppModel, now| {
            told.update(View::model(model), now).map(|u| {
                let mut names: Vec<String> = u.changed.into_keys().collect();
                names.sort();
                (names.join(" "), u.seeked)
            })
        };
        // The position BlueZ may have dropped at registration.
        assert_eq!(tell(&model, at(0)), Some((String::new(), Some(30_000_000))));
        // Playing on is no news.
        model.position_ms = 40_000;
        assert_eq!(tell(&model, at(10)), None);
        model.playback = PlaybackState::Paused;
        assert_eq!(
            tell(&model, at(10)),
            Some(("PlaybackStatus".into(), None)),
            "a pause is not a new track"
        );
        assert_eq!(tell(&model, at(60)), None, "paused, the position rests");
        model.position_ms = 90_000;
        assert_eq!(
            tell(&model, at(61)),
            Some((String::new(), Some(90_000_000)))
        );
        model.position_ms = 0;
        assert_eq!(
            tell(&model, at(62)),
            Some((String::new(), Some(1_000))),
            "back to the start"
        );
        model.queue_position = 1;
        assert_eq!(tell(&model, at(63)), Some(("Metadata".into(), None)));
    }

    #[test]
    fn a_stalled_main_loop_is_no_seek() {
        let mut view = View::model(&AppModel::default());
        view.status = "Playing".into();
        view.length_us = 200_000_000;
        view.position_us = 30_000_000;
        let start = Instant::now();
        let at = |ms| start + Duration::from_millis(ms);
        let mut reading = Reading::new(start);
        reading.take(view.clone(), start);
        let mut told = Told::registered(view.clone(), start);
        (told.view.position_us, told.read.0) = (view.position_us, view.position_us);
        // Five seconds without a pass: the model still has a position from before.
        view.position_us = 30_200_000;
        assert!(!reading.take(view.clone(), at(5_000)));
        assert!(told.update(reading.view.clone(), reading.at).is_none());
        // The next pass has read the reports.
        view.position_us = 35_300_000;
        assert!(reading.take(view.clone(), at(5_300)));
        assert!(told.update(reading.view.clone(), reading.at).is_none());
        // Playback that stands still while the loop runs is still told.
        reading.take(view.clone(), at(6_800));
        reading.take(view.clone(), at(8_300));
        assert!(told.update(reading.view.clone(), reading.at).is_some());
    }

    #[test]
    fn a_station_and_a_book_at_speed_are_no_seeks() {
        let station = reborn_core::Track {
            id: -1,
            title: "ALPHA".into(),
            online: true,
            ..Default::default()
        };
        let mut model = AppModel::default();
        model.replace_queue(vec![station], 0).unwrap();
        model.playback = PlaybackState::Playing;
        let start = Instant::now();
        let at = |s| start + Duration::from_secs(s);
        let mut told = Told::registered(View::model(&model), start);
        // Stalled for a minute, and playing on from somewhere else.
        assert!(told.update(View::model(&model), at(60)).is_none());
        model.position_ms = 600_000;
        assert!(told.update(View::model(&model), at(61)).is_none());

        // A book at 1.5x: 30 s of playing are 45 s of the book.
        let mut view = View::model(&AppModel::default());
        view.status = "Playing".into();
        view.length_us = 600_000_000;
        view.paced = true;
        let mut told = Told::registered(view.clone(), start);
        view.position_us = 9_000_000;
        assert!(told.update(view.clone(), at(6)).is_none(), "drift waits");
        view.position_us = 33_000_000;
        let seeked = told.update(view.clone(), at(22)).and_then(|u| u.seeked);
        assert_eq!(seeked, Some(33_000_000), "until it is far off");
        view.position_us = 40_000_000;
        view.status = "Paused".into();
        let seeked = told.update(view.clone(), at(26)).and_then(|u| u.seeked);
        assert_eq!(seeked, Some(40_000_000), "a pause puts it right");
        // Paused, nothing drifts: a short jump back is a seek.
        view.position_us = 32_000_000;
        let seeked = told.update(view.clone(), at(30)).and_then(|u| u.seeked);
        assert_eq!(seeked, Some(32_000_000));
        // Nor does a jump back wait while it plays.
        view.status = "Playing".into();
        told.update(view.clone(), at(31));
        view.position_us = 26_000_000;
        let seeked = told.update(view, at(32)).and_then(|u| u.seeked);
        assert_eq!(seeked, Some(26_000_000));
    }

    #[test]
    fn an_audiobook_shows_its_chapter_book_and_author() {
        use reborn_core::{books, Track};
        let part = Track {
            id: 7,
            title: "Momo 01".into(),
            artist: "Reader".into(),
            album: "Momo".into(),
            path: "/m/Audiobooks/Momo/01.m4b".into(),
            duration_ms: 120_000,
            online: true,
            ..Default::default()
        };
        let mut model = AppModel::default();
        model.replace_queue(vec![part.clone()], 0).unwrap();
        let mut listening = books::Listening {
            key: "k".into(),
            title: "Momo".into(),
            author: "Michael Ende".into(),
            parts: vec![part.path.clone()],
            part_ms: vec![120_000],
            ..Default::default()
        };
        listening.chapters = books::spans(
            &[&part],
            &[vec![
                books::ChapterMark {
                    start_ms: 0,
                    end_ms: 50_000,
                    title: "Die Stadt".into(),
                },
                books::ChapterMark {
                    start_ms: 50_000,
                    end_ms: 120_000,
                    title: "Die Zeit".into(),
                },
            ]],
        );
        model.book = Some(listening);
        model.position_ms = 60_000;
        let v = View::model(&model);
        assert_eq!(
            (v.title.as_str(), v.album.as_str(), v.artist.as_str()),
            ("Die Zeit", "Momo", "Michael Ende")
        );
        assert_eq!((v.length_us, v.position_us), (70_000_000, 10_000_000));
        model.position_ms = 1_000;
        assert_ne!(
            View::model(&model).track,
            v.track,
            "a new chapter is a new item"
        );
        // Music is unchanged.
        model.book = None;
        assert_eq!(View::model(&model).title, "Momo 01");
    }

    #[test]
    fn private_bus_registration_controls_properties_and_sender_authority() {
        use dbus::{arg::RefArg, channel::Channel};
        use std::{
            io::{BufRead, BufReader},
            process::{Command, Stdio},
        };
        fn connect(address: &str) -> Result<Connection, dbus::Error> {
            let mut channel = Channel::open_private(address.trim())?;
            channel.register()?;
            Ok(channel.into())
        }
        struct Bus(std::process::Child);
        impl Drop for Bus {
            fn drop(&mut self) {
                let _ = self.0.kill();
                let _ = self.0.wait();
            }
        }
        let mut bus = Bus(Command::new("dbus-daemon")
            .args(["--session", "--nofork", "--nopidfile", "--print-address=1"])
            .stdout(Stdio::piped())
            .spawn()
            .unwrap());
        let mut address = String::new();
        BufReader::new(bus.0.stdout.take().unwrap())
            .read_line(&mut address)
            .unwrap();
        let service = connect(&address).unwrap();
        service
            .request_name("org.bluez", false, true, false)
            .unwrap();
        let (registered, registration) = sync_channel::<String>(1);
        service.start_receive(
            MatchRule::new_method_call(),
            Box::new(move |msg, c| {
                let member = msg.member().map(|s| s.to_string()).unwrap_or_default();
                let reply = if member == "GetManagedObjects" {
                    let objects: HashMap<Path<'static>, HashMap<String, PropMap>> =
                        HashMap::from([(
                            Path::from("/org/bluez/hci0"),
                            HashMap::from([("org.bluez.Media1".into(), PropMap::new())]),
                        )]);
                    msg.method_return().append1(objects)
                } else if member == "RegisterPlayer" {
                    let (path, props) = msg.read2::<Path, PropMap>().unwrap();
                    assert_eq!(path.to_string(), PLAYER);
                    assert!(props.contains_key("Metadata"));
                    registered
                        .try_send(msg.sender().unwrap().to_string())
                        .unwrap();
                    msg.method_return()
                } else {
                    msg.method_return()
                };
                c.send(reply).unwrap();
                true
            }),
        );
        let (signal_tx, signals) = sync_channel::<(String, Vec<String>)>(64);
        let mut rule = MatchRule::new();
        rule.msg_type = Some(dbus::MessageType::Signal);
        rule.path = Some(PLAYER.into());
        service.add_match_no_cb(&rule.match_str()).unwrap();
        service.start_receive(
            rule,
            Box::new(move |msg, _| {
                let member = msg.member().map(|s| s.to_string()).unwrap_or_default();
                let names = if member == "PropertiesChanged" {
                    let (_, changed) = msg.read2::<String, PropMap>().unwrap();
                    changed.into_keys().collect()
                } else {
                    Vec::new()
                };
                let _ = signal_tx.try_send((member, names));
                true
            }),
        );
        let (requests, commands) = sync_channel::<(String, String)>(16);
        let (results, answers) = sync_channel::<Result<String, String>>(16);
        let end = Arc::new(AtomicBool::new(false));
        let ending = end.clone();
        let worker = thread::spawn(move || {
            while !ending.load(Ordering::Relaxed) {
                service.process(Duration::from_millis(10)).unwrap();
                if let Ok((owner, method)) = commands.try_recv() {
                    let proxy = service.with_proxy(owner, PLAYER, Duration::from_secs(2));
                    let response = if method == "GetAll" {
                        let value: Result<(PropMap,), _> = proxy.method_call(
                            "org.freedesktop.DBus.Properties",
                            "GetAll",
                            (IFACE,),
                        );
                        value
                            .map(|(p,)| p["PlaybackStatus"].0.as_str().unwrap().to_owned())
                            .map_err(|e| e.to_string())
                    } else {
                        let value: Result<(), _> = proxy.method_call(IFACE, method, ());
                        value.map(|()| "ok".into()).map_err(|e| e.to_string())
                    };
                    results.try_send(response).unwrap();
                }
            }
        });
        let root = std::env::temp_dir().join(format!("reborn-avrcp-test-{}", std::process::id()));
        std::fs::create_dir_all(&root).unwrap();
        let log = Observer::new(&root).unwrap();
        let copy = address.clone();
        let (wake_tx, wake_rx) = sync_channel(8);
        let player = Player::spawn_inner(
            log,
            move || {
                let mut channel = Channel::open_private(copy.trim())?;
                channel.register()?;
                Ok(channel)
            },
            Arc::new(move || {
                let _ = wake_tx.try_send(());
            }),
        )
        .unwrap();
        let mut model = AppModel {
            playback: PlaybackState::Playing,
            ..Default::default()
        };
        player.publish(&model);
        let owner = registration.recv_timeout(Duration::from_secs(5)).unwrap();
        requests.send((owner.clone(), "Pause".into())).unwrap();
        assert!(answers
            .recv_timeout(Duration::from_secs(3))
            .unwrap()
            .is_ok());
        assert_eq!(
            player.actions.recv_timeout(Duration::from_secs(1)).unwrap(),
            RemoteAction::Pause
        );
        wake_rx.recv_timeout(Duration::from_millis(100)).unwrap();
        requests.send((owner.clone(), "GetAll".into())).unwrap();
        assert_eq!(
            answers
                .recv_timeout(Duration::from_secs(3))
                .unwrap()
                .unwrap(),
            "Playing"
        );
        // A request never mutates metadata; only the actual runtime model does.
        model.playback = PlaybackState::Paused;
        player.publish(&model);
        requests.send((owner.clone(), "GetAll".into())).unwrap();
        assert_eq!(
            answers
                .recv_timeout(Duration::from_secs(3))
                .unwrap()
                .unwrap(),
            "Paused"
        );
        // A pause sends the status alone; a jump in the position is a seek.
        model
            .replace_queue(
                vec![reborn_core::Track {
                    id: 1,
                    duration_ms: 200_000,
                    online: true,
                    ..Default::default()
                }],
                0,
            )
            .unwrap();
        model.playback = PlaybackState::Playing;
        player.publish(&model);
        let quiet = Duration::from_millis(500);
        while signals.recv_timeout(quiet).is_ok() {}
        model.playback = PlaybackState::Paused;
        player.publish(&model);
        assert_eq!(
            signals.recv_timeout(Duration::from_secs(3)).unwrap(),
            (
                "PropertiesChanged".to_owned(),
                vec!["PlaybackStatus".to_owned()]
            )
        );
        model.position_ms = 60_000;
        player.publish(&model);
        assert_eq!(
            signals.recv_timeout(Duration::from_secs(3)).unwrap().0,
            "Seeked"
        );
        let unauthorized = connect(&address).unwrap();
        let denied: Result<(), _> = unauthorized
            .with_proxy(owner, PLAYER, Duration::from_secs(2))
            .method_call(IFACE, "Next", ());
        assert!(denied.is_err());
        assert!(player.actions.try_recv().is_err());
        drop(player);
        end.store(true, Ordering::Relaxed);
        worker.join().unwrap();
    }
}
