/* One song, over all time. SPDX-License-Identifier: MIT */
#include "app.h"
#include "cutout.h"
#include <stdio.h>
#include <strings.h>

enum { RIGHT = EDGE + COVER_LARGE + 18, ROW = 42 };

typedef struct { int plays; int64_t seconds; const play *first, *last; } history_of_song;

static history_of_song count_song(const app *a, const play *p) {
    history_of_song h = {.first = p, .last = p};
    for (const play *other = a->plays.all + a->plays.count; other-- > a->plays.all;) {
        if (strcasecmp(other->song->title, p->song->title) || strcasecmp(other->song->artist, p->song->artist)) continue;
        if (!h.plays++) h.last = other;
        h.first = other;
        h.seconds += other->seconds;
    }
    return h;
}

/* Up to two lines. */
static void draw_album(const app *a, int y, const char *album) {
    int width = y2_width(a->p) - EDGE - RIGHT;
    size_t length = text_fit(album, width, Y2_SMALL);
    char line[256];
    snprintf(line, sizeof(line), "%.*s", (int)length, album);
    write_text(a, RIGHT, y, line, y2_style.dim, Y2_SMALL);
    album += length;
    cut_text(a, RIGHT, y + y2_line_height(Y2_SMALL), album + (*album == ' '), width, y2_style.dim, Y2_SMALL);
}

static void draw_fact(const app *a, int row, const char *name, const char *value) {
    int y = TOP + COVER_LARGE + 14 + row * ROW;
    write_text(a, EDGE, y + 11, name, y2_style.dim, Y2_SMALL);
    right_text(a, y2_width(a->p) - EDGE, y + 3, value, y2_style.text, Y2_NORMAL);
    y2_fill(a->p, EDGE, y + ROW - 2, width_of(a), 1, look->faint);
}

static void draw(const app *a, const play *p, const history_of_song *h) {
    char text[48];
    draw_page(a, p->song->title, false);
    draw_cover(a, EDGE, TOP + 4, p, true);
    if (look->style == CUT_OUT) cutout_photo(a->p, EDGE, TOP + 4, COVER_LARGE);
    cut_text(a, RIGHT, TOP + 2, p->song->artist, y2_width(a->p) - EDGE - RIGHT, y2_style.text, Y2_NORMAL);
    draw_album(a, TOP + 40, p->song->album);
    snprintf(text, sizeof(text), "%d %s", h->plays, h->plays == 1 ? "play" : "plays");
    strong_text(a, RIGHT, TOP + 4 + COVER_LARGE - y2_line_height(Y2_LARGE), text, look->strong, Y2_LARGE);
    time_text(h->seconds, text, sizeof(text));
    draw_fact(a, 0, "Time in all", text);
    day_text(day_of(h->first->at), "%-d %b %Y", text, sizeof(text));
    draw_fact(a, 1, "First played", text);
    day_text(day_of(h->last->at), "%-d %b %Y", text, sizeof(text));
    draw_fact(a, 2, "Last played", text);
    y2_present(a->p);
}

bool song_page(app *a, const play *p) {
    history_of_song h = count_song(a, p);
    for (int at = 0;;) {
        draw(a, p, &h);
        if (cover_missing(a, p, true)) {                          /* the page is there already; the cover follows */
            cover_read(a, p, true);
            continue;
        }
        did what;
        while ((what = next(a, &at, 1, false, -1)) != DID_REDRAW && what != DID_BACK && what != DID_END) {}
        if (what != DID_REDRAW) return what == DID_BACK;
    }
}
