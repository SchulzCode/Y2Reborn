/* A skin made ready to draw: what the restricted worker (compile.c) writes and the app (look.c) checks and draws.
 * One block: head, nodes, text, pictures, fonts, glyphs, bytes. Colours are 0xRRGGBBAA. */
#ifndef LOOK_DATA_H
#define LOOK_DATA_H
#include <stdint.h>
#define LOOK_MAGIC 0x344b4c54u
enum { N_NONE, N_RECT, N_GRADIENT, N_IMAGE, N_TEXT, N_ICON, N_BAR, N_ART, N_LIST, N_GROUP, N_NATIVE, N_INDICATORS, N_TYPES };
enum { SCROLLS = 1, UPPER = 2, LOWER = 4, UPRIGHT = 8, NO_CAPTIONS = 16, OF_ROW = 32, OF_FOCUS = 64, OF_SHEET = 128, OF_FACTS = 256, REVEAL = 512, TILE = 1024,
       HAS_TRACK = 2048, HAS_KNOB = 4096, HAS_RAIL = 8192, RAIL_TRACK = 16384 };
typedef struct {
    float x, y, w, h, radius, stroke, line, tracking, fps, row, rail_x, rail_w;
    uint32_t paint, paint2, knob, rail, thumb;
    int32_t type, flags, when, text, font, image, track, icon, value, align, lines, frames, rows, child, children, focus, focused;
    int32_t slice[4];
} node;

/* What `when` asks. In the text: flag + 1, with 0x80 for "not"; 0x7F is "or"; 0 ends. */
#define FLAGS(X) X(never) X(playing) X(paused) X(has_track) X(has_art) X(shuffle) X(charging) X(battery_low) X(bluetooth) X(bluetooth_connected) \
    X(wifi) X(wifi_connected) X(has_clock) X(output_headphones) X(output_bluetooth) X(back) X(empty) X(has_status) X(has_title) X(has_body) \
    X(has_facts) X(interactive) X(error) X(danger) X(volume_wheel) X(screen_now_playing) X(screen_home) X(screen_list) X(screen_cover_flow) \
    X(screen_music) X(screen_artists) X(screen_albums) X(screen_songs) X(screen_album) X(screen_artist) X(screen_search) \
    X(focused) X(disabled) X(check) X(checked) X(chevron) X(has_detail) X(row_art) X(numbered) X(current) X(first) X(last) X(odd) X(scrollbar)
/* {words} in a text: 1, then the word's number + 2 (1: nothing). */
#define WORDS(X) X(title) X(artist) X(album) X(album_artist) X(genre) X(track_number) X(year) X(elapsed) X(remaining) X(duration) X(queue_index) \
    X(queue_length) X(quality) X(output) X(playback) X(screen) X(position) X(battery) X(volume) X(clock) X(date) X(flow_title) X(flow_artist) \
    X(flow_detail) X(status) X(page_title) X(page_body) X(empty_title) X(empty_body) X(message) X(sheet_title) X(sheet_body) X(skin) \
    X(label) X(detail) X(number) X(count) X(row_duration)
#define LAYOUTS(X) X(home) X(list) X(now_playing) X(sheet) X(dialog) X(toast) X(volume) X(scrub) X(keyboard) X(cover_flow) \
    X(music) X(artists) X(albums) X(songs) X(album) X(artist) X(search)
#define VALUES(X) X(progress) X(volume) X(battery) X(brightness)
#define ICONS(X) X(back) X(chevron) X(check) X(close) X(play) X(pause) X(prev) X(next) X(play_large) X(pause_large) X(prev_large) X(next_large) \
    X(shuffle) X(repeat) X(repeat_one) X(gapless) X(eq) X(normalise) X(moon) X(bluetooth) X(wifi) X(lock) X(bolt) X(folder) X(note) X(speaker) \
    X(headphones) X(sd) X(usb) X(warning) X(info) X(sun) X(drive) X(power) X(download) X(refresh) X(search) X(vinyl) X(person) X(crossfade) \
    X(heart) X(palette) X(book)
#define AS_FLAG(n) F_##n,
#define AS_WORD(n) W_##n,
#define AS_LAYOUT(n) L_##n,
#define AS_VALUE(n) V_##n,
#define AS_ICON(n) I_##n,
#define AS_NAME(n) #n,
enum { FLAGS(AS_FLAG) F_total };
enum { WORDS(AS_WORD) W_total };
enum { LAYOUTS(AS_LAYOUT) L_total };
enum { VALUES(AS_VALUE) V_total };
enum { ICONS(AS_ICON) I_total, I_play_pause = I_total, I_play_pause_large, I_repeat_mode, I_all };

typedef struct { int32_t w, h, at; } picture;               /* at: 0xAARRGGBB pixels in the bytes */
typedef struct { float size, middle, line; int32_t first, count; } font;
typedef struct { int32_t code, w, h, left, top, at; float advance; } glyph;    /* sorted by code; at: coverage */
/* The palette, by role. */
enum { P_bg, P_text, P_muted, P_dim, P_accent, P_glass, P_scrim, P_sheet, P_track, P_danger, P_success, P_warning, P_on_accent, P_count };
enum { SMALL_FONT, ROW_FONT, BIG_FONT, OWN_FONTS };          /* always there: Open Sans 13, semibold 17 and 25 */
typedef struct {
    uint32_t magic, size;
    int32_t nodes, text, pictures, fonts, glyphs, bytes;
    uint32_t palette[P_count];
    int32_t layout[L_total][2], icon[I_total], no_cover, square;
    char name[64];
} head;
/* The files, one after another: this, the name, the bytes. */
typedef struct { uint32_t name, size; } packed;
#endif
