/* Looking for new episodes and loading them, as the owner sees it. The work is in load.c. SPDX-License-Identifier: MIT */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "load.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct {
    app *a;
    bool stopped;
    int count;                       /* episodes to load */
    int64_t drawn, began;
} progress;

/* False when the owner wants to stop, or has to. */
static bool goes_on(progress *at) {
    for (y2_event e; !at->stopped && (e = y2_wait(at->a->p, 0)).kind != Y2_NOTHING;) {
        if (e.kind == Y2_END) at->a->end = true;             /* it comes again and again */
        if (e.kind == Y2_END || (e.kind == Y2_RELEASED && e.button == Y2_BACK) || (e.kind == Y2_PRESSED && e.button == Y2_SELECT)) at->stopped = true;
        if (e.kind == Y2_REDRAW) at->drawn = 0;
    }
    return !at->stopped;
}

/* ---- Looking ---- */

typedef struct { char text[300]; int bad; } trouble;         /* shows whose feed didn't come, and why */
static bool reading(void *with) { return goes_on(with); }
/* False when it was stopped. */
static bool read_feeds(progress *at, show *const *shows, int count, trouble *t) {
    char text[200];
    for (int i = 0; i < count; i++) {
        show *s = shows[i];
        feed f;
        snprintf(text, sizeof(text), count > 1 ? "%.80s: %d of %d" : "Checking %.80s…", s->title, i + 1, count);
        y2_working(at->a->p, text, count > 1 ? i * 100 / count : -1);
        if (!goes_on(at)) return false;
        const char *problem = feed_read(at->a->p, s->url, reading, at, &f);
        if (problem && !*problem) return false;
        if (problem) { if (!t->bad++) snprintf(t->text, sizeof(t->text), "%.110s: %s", s->title, problem); continue; }
        s->checked = time(NULL);
        if (f.count) take_feed(at->a, s, &f);
        feed_free(&f);
    }
    return true;
}

/* ---- While it loads ---- */

/* `part` of 1000 is done. Nothing until it can be told. */
static void time_left(const progress *at, int part, char *text, size_t size) {
    int64_t took = y2_ms() - at->began;
    *text = 0;
    if (took < 8000 || part < 20) return;
    int minutes = (int)(took * (1000 - part) / part / 60000);
    if (minutes < 1) snprintf(text, size, "Less than a minute left");
    else if (minutes < 100) snprintf(text, size, "About %d min left", minutes + 1);
    else snprintf(text, size, "About %d h left", (minutes + 30) / 60);
}
static bool draw_load(void *with, const item *now, int done, int part) {
    progress *at = with;
    y2_program *p = at->a->p;
    char count[40], left[40], line[60];
    enum { Y = 92 };
    if (!goes_on(at)) return false;
    if (!y2_lit(p) || y2_ms() - at->drawn < 400) return true;
    at->drawn = y2_ms();
    snprintf(count, sizeof(count), "%d of %d", done + 1, at->count);
    time_left(at, part, left, sizeof(left));
    episode_line(now->one, line, sizeof(line));
    y2_page(p, "Loading", false);
    if (now->of->art) y2_round_image(p, 24, Y, ART, ART, now->of->art, 12);
    else y2_tile(p, Y2_ICON_PODCAST, 24, Y, ART, 12, Y2_TILE_PURPLE);
    y2_write(p, 156, Y - 2, 300, now->of->title, Y2_R13, Y2_MUTED, Y2_LEFT);
    y2_write(p, 156, Y + 18, 300, now->one->title, Y2_S20, Y2_TEXT, Y2_LEFT);
    y2_write(p, 156, Y + 46, 300, line, Y2_R13, Y2_MUTED, Y2_LEFT);
    y2_bar(p, 156, Y + 76, 300, 8, part);
    y2_write(p, 156, Y + 92, 120, count, Y2_S13, Y2_TEXT, Y2_LEFT);
    y2_write(p, 276, Y + 92, 180, left, Y2_R13, Y2_MUTED, Y2_RIGHT);
    y2_button(p, 16, 312, 92, "Stop", true);
    y2_write(p, 124, 320, 340, "The screen can turn off. Keep the app open.", Y2_R11, Y2_DIM, Y2_LEFT);
    y2_present(p);
    return true;
}

/* ---- Questions ---- */

/* False to stop here. */
static bool clear_old(app *a, show *const *shows, int count) {
    items old = {0};
    char title[60], text[300], size[24];
    bool good = true;
    for (int i = 0; i < count && good; i++) good = find_old(a, shows[i], &old);
    if (!old.count) { free(old.all); return good; }
    y2_size_text(old.size, size, sizeof(size));
    snprintf(title, sizeof(title), "Remove %d Older Episode%s?", old.count, plural(old.count));
    if (old.count == 1) snprintf(text, sizeof(text), "%.100s (%s) is older than the newest ones you keep.", old.all->one->title, size);
    else snprintf(text, sizeof(text), "%s. They are older than the newest ones you keep. Some of them may not be heard yet.", size);
    int answer = y2_question(a->p, title, text, "Keep", "Remove");
    good = answered(a, answer);
    for (int i = 0; i < old.count && good; i++) {
        /* Kept once is kept for good: it isn't asked about again. */
        if (!answer) { old.all[i].one->by_hand = true; save_show(a, old.all[i].of); }
        else if (!remove_episode(a, old.all[i].of, old.all[i].one)) { good = false; say(a, "Not Removed", y2_music_problem(errno)); }
    }
    free(old.all);
    return good;
}
static bool room_for(app *a, const items *new) {
    y2_storage there;
    char text[200], need[24], left[24];
    if (!new->count || !storage_of(a, &there) || there.free >= new->size) return true;
    y2_size_text(new->size, need, sizeof(need)); y2_size_text(there.free, left, sizeof(left));
    snprintf(text, sizeof(text), "This needs about %s. %s has %s free.", need, there.name, left);
    return says_yes(a, "Not Enough Space", text, "Cancel", "Load What Fits");
}
#define LOW 20                       /* percent */
static bool battery_lasts(app *a) {
    bool charging;
    char text[100];
    int full = y2_battery(a->p, &charging);
    if (full < 0 || full >= LOW || charging) return true;
    snprintf(text, sizeof(text), "%d%% left. Connect the charger to load many episodes.", full);
    return says_yes(a, "Low Battery", text, "Cancel", "Load Anyway");
}

/* ---- After it ---- */

typedef struct { load_job job; trouble bad; const char *why; bool stopped; } outcome;
static bool draw_result(app *a, const outcome *o) {
    char title[80], text[400];
    const load_job *j = &o->job;
    bool good = !o->stopped && !o->why && !j->failed && !o->bad.bad;
    if (o->stopped) snprintf(title, sizeof(title), "Stopped");
    else if (j->loaded) snprintf(title, sizeof(title), "%d New Episode%s", j->loaded, plural(j->loaded));
    else snprintf(title, sizeof(title), good ? "Nothing New" : "Not Complete");
    if (o->stopped) snprintf(text, sizeof(text), "%d episode%s came. The others come next time.", j->loaded, plural(j->loaded));
    else if (o->why) snprintf(text, sizeof(text), "%s", o->why);
    else if (j->failed > 1) snprintf(text, sizeof(text), "%d episodes didn't come, such as %s: %s", j->failed, j->first_failed, j->why_failed);
    else if (j->failed) snprintf(text, sizeof(text), "%s: %s", j->first_failed, j->why_failed);
    else if (o->bad.bad > 1) snprintf(text, sizeof(text), "%d shows couldn't be checked. %s", o->bad.bad, o->bad.text);
    else if (o->bad.bad) snprintf(text, sizeof(text), "%s", o->bad.text);
    else snprintf(text, sizeof(text), j->loaded ? "To listen, open Podcasts in Reborn." : "You have all the episodes you want.");
    y2_program *p = a->p;
    y2_page(p, "", false);
    y2_disc(p, 240, 96, 30, good ? Y2_BLUE : Y2_TILE_GREY);
    y2_draw_icon(p, good ? Y2_ICON_CHECK : o->stopped ? Y2_ICON_SYNC : Y2_ICON_WARNING, 222, 78, 36, 0xFFFFFF);
    y2_write(p, 24, 142, 432, title, Y2_S20, Y2_TEXT, Y2_MIDDLE);
    y2_write_lines(p, 50, 176, 380, 5, text, Y2_R13, Y2_MUTED, Y2_MIDDLE);
    y2_button(p, 180, 302, 120, "Done", true);
    y2_present(p);
    return good;
}
static void result_page(app *a, const outcome *o) {
    for (bool draw = true;;) {
        if (draw) draw_result(a, o);
        y2_event e = y2_wait(a->p, -1);
        draw = e.kind == Y2_REDRAW;
        if (e.kind == Y2_END) a->end = true;
        if (e.kind == Y2_END || (e.kind == Y2_RELEASED && e.button == Y2_BACK) || (e.kind == Y2_PRESSED && e.button == Y2_SELECT)) return;
    }
}

/* ---- All of it ---- */

static void work(progress *at, show *const *shows, int count, bool just_read, outcome *o) {
    app *a = at->a;
    items new = {0};
    look_at_files(a);
    if (!just_read && !read_feeds(at, shows, count, &o->bad)) { o->stopped = true; return; }
    if (!clear_old(a, shows, count)) { o->stopped = true; return; }
    for (int i = 0; i < count; i++) if (!want_new(a, shows[i], &new)) o->why = NO_MEMORY;
    if (!o->why && !room_for(a, &new)) o->stopped = true;
    else if (!o->why) {
        at->count = new.count;
        at->began = y2_ms();
        o->job.show = draw_load; o->job.with = at;
        o->why = load_items(a, &new, &o->job);
        if (o->why && !*o->why) { o->stopped = true; o->why = NULL; }
    }
    free(new.all);
}
void check_page(app *a, show *only, bool just_read) {
    progress at = {.a = a};
    outcome o = {0};
    show *shows[SHOWS];
    int count = 0;
    for (int i = 0; i < a->count; i++) if (!only || a->all[i] == only) shows[count++] = a->all[i];
    if (!*a->storage) {
        if (!answered(a, y2_choose_storage(a->p, "Save To", a->storage))) return;
        save_settings(a);
    }
    if (!battery_lasts(a)) return;
    y2_keep_awake(a->p, true);           /* the screen may go dark meanwhile */
    work(&at, shows, count, just_read, &o);
    y2_keep_awake(a->p, false);
    look_at_files(a);
    if (!a->end) result_page(a, &o);
}
