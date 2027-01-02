Breeze Plasma Dark
==================

A KDE Breeze Plasma Dark skin for the Y2Reborn music player firmware.

Uses the Breeze Dark palette, Noto Sans text and Reborn's own icons.

Warning: this skin is vibe coded. Most of it was written with an AI coding
tool and has had light manual review. It was checked with the Reborn preview
tool and tested on a real player, but not every page has been tested on the
device. Expect possible bugs or rough edges.


What you get
------------

Colours: exact Breeze Dark greys. #1B1E20 for the view, #232629 for the
window and panes, #31363B for buttons and headers. Text and titles are light,
subtitles and hints are grey. Highlights, menus, dialogs, bars, switches and
check boxes use the KDE Breeze blue #3DAEE9, and selected rows use white text
on that blue.

Fonts: Noto Sans Regular and SemiBold at five sizes. The top bar uses
Reborn's built-in SemiBold faces at the same sizes as Reborn's stock bar.

Top bar: 32 px high, in Reborn's own style. Back arrow at the left, title
after it, and Reborn's stock status row at the right (clock, Wi-Fi,
Bluetooth, USB, charge, battery number and battery). Home has a small vinyl
icon where other pages have the back arrow.

Lists: music, folder, Radio, Audiobooks and Book lists use a Dolphin style
Details view. Name and Details header, 36 px rows, a thin grey scrollbar and
a small position bar at the bottom.

Highlight: the selected row is an inset rounded blue block with white text.
Check boxes and off switches gain a thin white ring when focused.

Icons: all icons come from Reborn itself, tinted by the skin. The battery
icon shows the real charge level and turns red when low.

Now Playing: the cover is on the left, with title, artist, album, year and
quality on the right. A VU meter card under them has three rows, BASS, MID
and HIGH, with segmented bars that follow the music while it plays. The lit
blocks are green for low level, yellow near the top and red near the full
mark. When nothing plays or playback is paused, the three rows show grey off
blocks. The option icons (EQ, normalise, crossfade, gapless, shuffle, repeat
and the sleep moon) sit in a row under the cover, packed left to right with
no gaps. The sleep moon shows the timer is set, with no time text.

Pages covered: Home, Now Playing, Up Next, library lists (artists, albums,
songs, genres, folders), Radio, Audiobooks, Book, Album, Search, Cover Flow,
track scrub, Settings and its parts (including Display and Battery Saver),
Equalizer, menus, dialogs, toasts, volume overlay and the on-screen keyboard.
The Artist page keeps Reborn's own simple layout.


Install
-------

1. Copy this whole folder into the Skins folder on Internal Storage or on the
   SD card.
2. On the player, open Settings, then Skins, and pick Breeze Plasma Dark.

After you change any file inside the skin, copy the folder again and pick the
skin again. Reborn reads the files when the skin is selected.


Tips and limits
---------------

Smooth Scrolling: turn Settings, Customize, Smooth Scrolling off. With it on,
scrolled rows glide for about 190 ms behind the highlight, which looks like a
bounce. This motion comes from Reborn itself, not from the skin.

Status row: the clock, icons and battery use fixed places taken from Reborn's
stock bar. Stock moves the icons with the width of the battery number. A skin
cannot do that, so at lower numbers the icons stay left of where stock puts
them.

The Artist page keeps Reborn's own layout. Reborn's own pages (Apps, Software
Update, Storage Usage, the skin store) cannot be drawn by a skin, so they use
Reborn's layout with the skin colours.

Tested on a real player, but not every page. Please report if a screen looks
wrong on your player.


Credits and licence
-------------------

Breeze Dark colours come from the KDE Breeze project.
Icons and pictures come from Reborn itself, except the VU meter blocks
(images/meter_off.png and images/meter_on.png). These are adapted from the
meter textures of the CoverGlow skin by Frostie6ix and Codex (CC-BY-4.0),
cut to 24 blocks and recoloured. See LICENSE.txt for the details.
The skin ships no Breeze images.
Fonts are Noto Sans, licensed under the SIL Open Font License 1.1. See
fonts/OFL.txt.
The skin files are released under CC0 1.0. See LICENSE.txt.

Made by remlap, with help from an AI coding tool.
