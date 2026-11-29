# Reborn settings map

<!-- knowledge-base-scope: source-contract -->
> **Source-contract scope.** Where every setting lives (since 1.0 Beta 9.2.10) and the rules for adding
> one. Code: `crates/reborn-ui/src/pages.rs` (`settings`, `system_menu`, `library`, Sound, Display),
> `crates/reborn-ui/src/customize.rs` (Customize's pages, pickers and hints).

## Before you add a setting

**First find the right place, then add the setting.** A new setting never goes "somewhere for now". Ask:

1. **Is it needed at all?** Prefer a good default to a setting (the project keeps Reborn free of feature
   creep; requests that only some people want belong to plugins later).
2. **Which question does it answer?** Pick the place below whose question it answers. If two seem to fit,
   take the one a listener would open first when looking for it.
3. **Does the page still fit one screen?** At most six rows on a page (the root holds eight). If a page
   would get a seventh, group related rows into a sub-page of their own with a name that says what is
   inside, rather than letting the page scroll.
4. **Name it by what it does, show its value.** The row's label says what changes ("Hold Time", not
   "Timing"); its value on the right says what it is now ("Normal", "2 buttons changed", not "On").
5. **Use the matching control.** On/off: a switch. Two named choices: Select steps them, the value shows
   which. Three or more: a picker page with a check mark on the current choice. A level or a time: a picker
   or a card with a slider.
6. **Give it a hint.** Customize's settings carry one line at the bottom saying what the setting in focus
   does (`customize::hint`); pickers say what each choice means.
7. **Update this map** and the previews (`app/reborn/src/bin/reborn-preview.rs`) in the same change.

A session is saved with its screen: a new page is a sub-page (an existing screen plus a navigation filter,
as `Screen::Customize` with "browsing") unless older versions can read a new `Screen` value, so that
Restore Previous System does not throw the session away.

## The places

| Place | The question it answers |
| --- | --- |
| Bluetooth | Which headphones or speakers play? |
| Wi-Fi | Which network is the player on? |
| Sound | How does the music sound, and where does it go? |
| Display | How bright is the screen, and when does it turn off? |
| Skin | How does Reborn look? |
| Customize | How does Reborn behave: Home, the lists, the wheel and the buttons? |
| Library | Where is my music, and where does my listening go? |
| System | The player itself: updates, the clock, reports, resets, about. |

## The tree

```
Settings
├ Bluetooth                  devices, Search for Devices
├ Wi-Fi                      networks, Other Network…
├ Sound                      Equalizer › · Normalize Volume · Balance › · Playback › · Output card ›
│  ├ Playback                Gapless Playback · Crossfade ›
│  └ Output                  Headphone Jack / Bluetooth devices · Speaker · Headphone Level › · DAC Filter ›
├ Display                    Brightness card · Screen Off After › · Battery Saver ›
├ Skin                       Reborn · Reborn Light · the installed skins
├ Customize                  Home Menu › · Browsing › · Buttons ›
│  ├ Home Menu               the places on Home and their order
│  ├ Browsing                Cover Flow · Sort Albums › · Artist's Albums › · Artists List
│  │                         · Lists Wrap Around › · Smooth Scrolling · Audiobook Series · FM Radio
│  └ Buttons                 Layout › · In Menus › · On Now Playing › · Screen Off › · Save/Discard
│                            (or Delete This Layout) · Hold Time › · Wheel Click · Haptics ›
│                            (each layer: the player drawn, a button's page, its command picker)
├ Library                    Scan for Music · Storage › · Wi-Fi Share › · Last.fm ›
└ System                     Software Update › · Time Zone › · Date & Time › · Error Reports ›
                             · Reset & Maintenance › · About ›
   (About › Name: the player's Bluetooth name, typed on the keyboard, #217; shown only when the platform
    tells it)
   (About › Version, tapped seven times: the service menu — codecs, Battery, Sleep, Diagnostics)
```

**Sort Albums** offers By Title (the default), By Artist and By Year. By Year shows the oldest albums first
in both the grid and Cover Flow. Albums without a year appear last.

Software Update ends with **Update Notifications** (a toggle, off by default, Y2Reborn #97): when it is on, Reborn
looks at the platform every two minutes while Wi-Fi is up, and when the platform's daily check has found a newer
version the status bar says "Software update available" once for that version (not on Software Update itself, which
shows it). The toggle is under every Software Update page that has a choice, not while a check or install runs.
Under it, **What's New** (Y2Linux #128) opens this version's release notes: the part of the GitHub release written
for the player (before `<!-- github-only -->`), fetched once over Wi-Fi and kept in `state/whats-new.json`, read
with the wheel (`Screen::WhatsNew`). **Show What's New After Updates** (off by default) opens them once on the first
start of a new version, on Home or Now Playing; anywhere else a toast says where they are.

Browsing's **Audiobook Series** (a switch, on by default, Y2Linux #144) shows a series on Audiobooks as one row
that opens its books in series order (`books::series_books`); off, every book stands on its own.

Browsing's **FM Radio** (a switch, on by default) decides whether Radio shows the player's own tuner. With it,
Radio opens as a choice of **FM Radio** and **Internet Radio** (the internet stations' menu is `Screen::Radio`
with the filter "Internet Radio"); without it, or on a player with no tuner, Radio is the internet stations'
menu itself. The first Y2 revision has the tuner but receives nothing: the page of a search that found no
station offers **Hide FM Radio**, which turns the switch off.

Library's **Wi-Fi Share** is a page of `Screen::SettingsLibrary` (filter "share"): the address of the player's
file browser as a QR code and in letters, and the six-digit code it asks for. Sharing runs exactly while that
page is on screen; **Stop Sharing** is Back ([plan](REBORN-WIFI-SHARE.md)).

Library's **Storage** page ends with **SD Card as a USB Stick** (a switch, off by default; only when the platform
reports `sd_disk`): a connected computer then gets the SD card as a USB drive instead of a second Music Transfer
storage, and Storage says "On the computer · Eject it there" while it has it (Y2Linux
`docs/planning/SD-DISK-MODE-PLAN.md`). It runs `y2-platform usb-sd-disk on|off`.

Library's hint line names the audio the last scan left out because Reborn cannot play its type ("43 files can't
be played here (WMA, DSD), so they aren't in your library.", Y2Reborn #104); without such files there is no line.

**Reborn Light** (Y2Linux #112) is Reborn's own look in light colours, not a skin folder: the theme id
`reborn-light` keeps the native drawing and `reborn_ui::light` recolours each finished frame (tokens to light
counterparts, glass to black, greys turned around, bright colours darkened to 4.5:1; covers untouched). Type on an
accent fill uses `color::ON_ACCENT`, which stays white there.

Display's **Battery Saver** (power plan 2026-11; a picker: Off, **At 15 %** by default, On) caps the screen at
30 % brightness and 15 s without a button press and stops Reborn's animation (`Ui::ui_motion`); the music and the
listener's own Brightness and Screen Off After stay as set. At 15 % turns it on while the battery is at or below
15 % with no cable, says so once in a toast, and the row then reads "On now"
(`reborn_core::saver`, `runtime/saver.rs`). The picker is `Screen::SettingsDisplay` with the filter
`battery_saver`.

Sound's **Equalizer** belongs to the output playing (Y2Reborn #222): the speaker, the headphone jack and each
Bluetooth device keep their own preset, Custom bands and headphone profile, and the title names the one it
changes ("Equalizer · AirPods Pro"). An output heard for the first time starts with the equalizer that was
playing. It needs no switch and no row: it is still set once, once per output (`reborn_core::output_eq`).

Shuffle and Repeat are on Now Playing's menu, the sleep timer on Now Playing too: things you change while
listening stay where you listen.

## The Quick Menu (hold Power)

Since 1.0 Beta 9.3.15 (Y2Linux #85), holding Power on any screen opens the Quick Menu; releasing keeps it
open, Back or a short press of Power closes it. It holds what people change on the go, without walking into
Settings, and nothing else:

```
┌ Quick Menu ─────────────────────────── Battery 72 % ┐   a centred panel; it grows in over the
│ [ Wi-Fi        network ] [ Bluetooth     device ] │   dimmed screen, the tiles one after another
│ [ ☀ ━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━○──────  60 % ] │
│ [ ☾ Sleep Timer ]  [ ↻ Restart ]  [ ⏻ Power Off ] │
└────────────────────────────────────────────────────┘
```

The wheel goes Wi-Fi → Bluetooth → Brightness → Sleep Timer → Restart → Power Off; the menu opens on
Brightness. Wi-Fi and Bluetooth: Select switches them, the tile fills with the accent while on. Brightness:
Select, turn the wheel, Select (the Display card's adjustment). Holding Select on Wi-Fi, Bluetooth or
Brightness opens Settings' Wi-Fi, Bluetooth or Display page instead, to choose a network or a device
(Y2Reborn #101); the menu closes and Back returns to the screen it was opened on. Sleep Timer opens the
timer's picker. Restart
and Power Off act at once and wait while the platform works (an update). Keep holding Power with the menu
open: after 3 s a ring fills around the Power Off tile ("Hold to Turn Off") and turns the player off 1.2 s
later, as a hold always did; the hardware resets the player after 10 s. Over the keyboard, a pairing
question or a message the full-screen ring starts at once. Skins get the same panel in their palette. Each
control is also where it always was in Settings; anything added here must be a quick control that already
has its place in the tree (six tiles fill the panel).
Code: `crates/reborn-ui/src/quick_menu.rs` (rows, actions), `views_quick.rs` (the panel).
