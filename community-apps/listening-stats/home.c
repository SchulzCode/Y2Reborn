/* The first page: the period in a few numbers, and the way to the others. SPDX-License-Identifier: MIT */
#include "app.h"
#include <stdio.h>
#include <stdlib.h>

enum { LISTENED, HOURS, SONGS, ARTISTS, ALBUMS, GENRES, RECENT, RECORDS, LIBRARY, SETTINGS, ROWS };
static const char *const names[ROWS] = {"Time Listened", "When You Listen", "Top Songs", "Top Artists", "Top Albums", "Top Genres",
                                        "Recently Played", "Records", "Library", "Settings"};
enum { LIST = 140, ROW = 43, SHOWN = 5 };

typedef struct { char time[24], counts[120], notes[ROWS][64]; } numbers;

static int top_of(span plays, rank_by by, char note[64]) {
    ranked *all;
    int count = rank_plays(plays, by, NULL, &all);
    snprintf(note, 64, "%.63s", count ? all[0].name : "");
    free(all);
    return count;
}

/* Against the same number of days before, once those were written down in full. */
static void compare(const app *a, int64_t seconds, char *text, size_t size) {
    int days = periods[a->period].days, first = first_day(a);
    *text = 0;
    if (!days || day_of(a->plays.all[0].at) > first - days) return;
    int64_t before = seconds_of(history_days(&a->plays, first - days, first - 1));
    int change = before ? (int)((seconds - before) * 100 / before) : 0;
    if (change) snprintf(text, size, ", %d%% %s than before", abs(change), change > 0 ? "more" : "less");
}

static void count(const app *a, numbers *n) {
    span plays = plays_now(a);
    int64_t seconds = seconds_of(plays);
    char change[40];
    *n = (numbers){0};
    int songs = top_of(plays, BY_SONG, n->notes[SONGS]);
    top_of(plays, BY_ARTIST, n->notes[ARTISTS]);
    top_of(plays, BY_ALBUM, n->notes[ALBUMS]);
    top_of(plays, BY_GENRE, n->notes[GENRES]);
    snprintf(n->notes[RECENT], sizeof(n->notes[RECENT]), "%.63s", a->plays.all[a->plays.count - 1].song->title);
    compare(a, seconds, change, sizeof(change));
    time_text(seconds, n->time, sizeof(n->time));
    snprintf(n->counts, sizeof(n->counts), "%d %s of %d %s%s", plays.count, plays.count == 1 ? "play" : "plays",
             songs, songs == 1 ? "song" : "songs", change);
}

static void draw(const app *a, const numbers *n, int at, int first) {
    draw_page(a, "Listening Stats", true);
    strong_text(a, EDGE, look->style == CUT_OUT ? 51 : 48, n->time, look->strong, Y2_LARGE);
    write_text(a, EDGE, 104, n->counts, y2_style.dim, Y2_SMALL);
    for (int i = first; i < ROWS && i < first + SHOWN; i++) {
        int y = LIST + (i - first) * ROW, right = y2_width(a->p) - EDGE;
        uint32_t ink = i == at ? y2_style.on_accent : y2_style.text, quiet = i == at ? y2_style.on_accent : y2_style.dim;
        if (i == at) draw_chosen(a, y, ROW - 2, y2_style.accent);
        int end = strong_text(a, EDGE, y + 4, names[i], ink, Y2_NORMAL) + 16, room = right - end;
        int wide = text_width(n->notes[i], Y2_SMALL);
        cut_text(a, wide < room ? right - wide : end, y + 12, n->notes[i], room, quiet, Y2_SMALL);
    }
    y2_fill(a->p, y2_width(a->p) - 6, LIST + first * (SHOWN * ROW) / ROWS, 3, SHOWN * SHOWN * ROW / ROWS, look->rail);
    y2_present(a->p);
}

static bool open_page(app *a, int which) {
    switch (which) {
    case LISTENED: return listened_page(a);
    case HOURS: return hours_page(a);
    case SONGS: return ranking_page(a, names[SONGS], BY_SONG);
    case ARTISTS: return ranking_page(a, names[ARTISTS], BY_ARTIST);
    case ALBUMS: return ranking_page(a, names[ALBUMS], BY_ALBUM);
    case GENRES: return ranking_page(a, names[GENRES], BY_GENRE);
    case RECENT: return recent_page(a);
    case RECORDS: return records_page(a);
    case LIBRARY: return library_page(a);
    default: return settings_page(a);
    }
}

bool home_page(app *a) {
    numbers n;
    count(a, &n);
    for (int at = 0, first = 0;;) {
        if (at < first) first = at;
        if (at >= first + SHOWN) first = at - SHOWN + 1;
        draw(a, &n, at, first);
        did what;
        while ((what = next(a, &at, ROWS, true, -1)) == DID_NOTHING) {}
        if (what == DID_END) return false;
        if (what == DID_BACK) return true;
        if (what == DID_SELECT && !open_page(a, at)) return false;
        if (what == DID_SELECT || what == DID_PERIOD) count(a, &n);
    }
}
