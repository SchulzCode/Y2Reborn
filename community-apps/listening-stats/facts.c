/* Pages with names and numbers. SPDX-License-Identifier: MIT */
#include "app.h"
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>

enum { ROW = 42, SHOWN = 7, FACTS = 9 };
typedef struct { const char *name; char value[96]; } fact;
typedef struct { fact all[FACTS]; int count; } facts;

/* The place for the value of a new fact. */
static char *add(facts *f, const char *name) {
    f->all[f->count].name = name;
    return f->all[f->count++].value;
}
#define VALUE sizeof(((fact *)0)->value)

static void draw_facts(const app *a, const char *title, bool has_period, const facts *f, int first) {
    draw_page(a, title, has_period);
    for (int i = first; i < f->count && i < first + SHOWN; i++) {
        int y = TOP + (i - first) * ROW, right = y2_width(a->p) - EDGE;
        int end = write_text(a, EDGE, y + 11, f->all[i].name, y2_style.dim, Y2_SMALL) + 14;
        int wide = text_width(f->all[i].value, Y2_NORMAL);
        cut_text(a, wide < right - end ? right - wide : end, y + 3, f->all[i].value, right - end, y2_style.text, Y2_NORMAL);
        y2_fill(a->p, EDGE, y + ROW - 2, width_of(a), 1, look->faint);
    }
    draw_rail(a, first, SHOWN, f->count);
    y2_present(a->p);
}

static bool facts_page(app *a, const char *title, bool has_period, facts (*collect)(const app *)) {
    facts f = collect(a);
    for (int first = 0;;) {
        draw_facts(a, title, has_period, &f, first);
        did what;
        int steps = f.count > SHOWN ? f.count - SHOWN + 1 : 1;
        while ((what = next(a, &first, steps, has_period, -1)) == DID_NOTHING || what == DID_SELECT) {}
        if (what == DID_END) return false;
        if (what == DID_BACK) return true;
        if (what == DID_PERIOD) { f = collect(a); first = 0; }
    }
}

static void days_text(int days, char *text) { snprintf(text, VALUE, "%d %s", days, days == 1 ? "day" : "days"); }

/* ---- Records ---- */

typedef struct { int with_music, most, busiest; } days;
static days count_days(span plays) {
    days d = {0};
    for (int i = 0, run = 0, before = -1; i < plays.count; i++) {
        int day = day_of(plays.all[i].at);
        if (day != before) { d.with_music++; run = 0; }
        if (++run > d.most) { d.most = run; d.busiest = day; }
        before = day;
    }
    return d;
}

static int songs_first_heard(const app *a, int since) {
    ranked *all;
    int count = rank_plays((span){a->plays.all, a->plays.count}, BY_SONG, NULL, &all), found = 0;
    for (int i = 0; i < count; i++) found += day_of(all[i].first->at) >= since;
    free(all);
    return found;
}

static facts records(const app *a) {
    facts f = {0};
    span plays = plays_now(a);
    int first = first_day(a), began = day_of(a->plays.all[0].at), longest, now;
    days d = count_days(plays);
    char day[32] = "";
    streaks_of((span){a->plays.all, a->plays.count}, today(a), &longest, &now);
    time_text(seconds_of(history_days(&a->plays, today(a), today(a))), add(&f, "Today"), VALUE);
    time_text(seconds_of(plays) / (today(a) - (first > began ? first : began) + 1), add(&f, "Average per day"), VALUE);
    day_text(d.busiest, "%a %-d %b", day, sizeof(day));
    snprintf(add(&f, "Busiest day"), VALUE, d.most ? "%s, %d %s" : "-", day, d.most, d.most == 1 ? "play" : "plays");
    days_text(d.with_music, add(&f, "Days with music"));
    snprintf(add(&f, "Songs heard for the first time"), VALUE, "%d", songs_first_heard(a, first));
    days_text(now, add(&f, "Streak now"));
    days_text(longest, add(&f, "Longest streak"));
    day_text(began, "%-d %b %Y", add(&f, "Counting since"), VALUE);
    return f;
}
bool records_page(app *a) { return facts_page(a, "Records", true, records); }

/* ---- Library ---- */

static int by_artist(const void *a, const void *b) { return strcasecmp(*(const char *const *)a, *(const char *const *)b); }

static int count_artists(const history *h, const char **most, int *songs) {
    const char **all = malloc((size_t)(h->song_count + 1) * sizeof(*all));
    int count = 0, found = 0;
    *songs = 0;
    *most = "";
    for (const song *s = h->songs; all && s < h->songs + h->song_count; s++) if (*s->path && *s->artist) all[count++] = s->artist;
    if (count) qsort(all, (size_t)count, sizeof(*all), by_artist);
    for (int i = 0, run = 0; i < count; i++) {
        if (!i || strcasecmp(all[i], all[i - 1])) { found++; run = 0; }
        if (++run > *songs) { *songs = run; *most = all[i]; }
    }
    free(all);
    return found;
}

static facts in_library(const app *a) {
    facts f = {0};
    const history *h = &a->plays;
    const char *most;
    int64_t seconds = 0;
    int songs, artists = count_artists(h, &most, &songs), heard = songs_heard(h), count = 0;
    for (const song *s = h->songs; s < h->songs + h->song_count; s++) if (*s->path) { count++; seconds += s->seconds; }
    snprintf(add(&f, "Songs"), VALUE, "%d", count);
    snprintf(add(&f, "Artists"), VALUE, "%d", artists);
    time_text(seconds, add(&f, "All songs together"), VALUE);
    snprintf(add(&f, "Most songs by"), VALUE, songs ? "%.80s, %d" : "-", most, songs);
    snprintf(add(&f, "Played so far"), VALUE, "%d", heard);
    snprintf(add(&f, "Not played yet"), VALUE, "%d", count - heard);
    return f;
}
bool library_page(app *a) { return facts_page(a, "Library", false, in_library); }
