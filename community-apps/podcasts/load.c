/* SPDX-License-Identifier: MIT */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "load.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- What is wanted ---- */

static bool add(items *to, show *of, episode *one, int64_t size) {
    item *all = realloc(to->all, (size_t)(to->count + 1) * sizeof(*all));
    if (!all) return false;
    to->all = all;
    all[to->count++] = (item){of, one};
    to->size += size;
    return true;
}
bool want_new(const app *a, show *s, items *to) {
    for (int i = 0; i < s->count; i++) {
        episode *e = &s->all[i];
        place at = place_of(a, e);
        if ((at == WANTED || (at == NEVER && i < s->keep)) && !add(to, s, e, size_of(e))) return false;
    }
    return true;
}
bool find_old(const app *a, show *s, items *to) {
    for (int i = s->keep; s->keep && i < s->count; i++) {
        episode *e = &s->all[i];
        const y2_music_file *file = e->file && !e->by_hand && !e->chosen ? held_file(a, e->file) : NULL;
        if (file && !add(to, s, e, file->size)) return false;
    }
    return true;
}

/* ---- Loading ---- */

typedef struct { load_job *job; const item *now; int done; int64_t before, all; bool stopped; } step;
static bool go_on(void *with, int64_t have, int64_t size) {
    step *at = with;
    int64_t work = size_of(at->now->one), part = size > 0 ? have * work / size : have < work ? have : work;
    if (!at->job->show(at->job->with, at->now, at->done, at->all ? (int)((at->before + part) * 1000 / at->all) : 0)) at->stopped = true;
    return !at->stopped;
}
/* A name nobody has: Reborn reads the day at its beginning. */
static char *path_for(const app *a, const item *i) {
    char *text = NULL, *name = NULL, *path = NULL;
    const episode *e = i->one;
    for (int n = 1; n < 100; n++) {
        char more[8] = "";
        if (n > 1) snprintf(more, sizeof(more), " (%d)", n);
        /* Room for the number: a long title is cut to 100 bytes. */
        if (asprintf(&text, "%s%s%.80s", e->day, *e->day ? " " : "", e->title) < 0) return NULL;
        name = y2_music_name(text);
        free(text);
        if (!name || asprintf(&path, "%s/%s/%s%s.%s", a->storage, i->of->folder, name, more, e->kind) < 0) { free(name); return NULL; }
        free(name);
        if (!held_file(a, path)) return path;
        free(path);
    }
    return NULL;
}
static const char *why_not(int status, int error) {
    if (status == 404 || status == 410) return "It is no longer on the podcast's server.";
    if (status > 0) return "The podcast's server didn't give it.";
    if (error == EFBIG) return "It is too large for this SD card.";
    return error == EBADMSG ? "The server sent no sound." : error == EIO ? "The connection broke." : "It couldn't be saved.";
}
static bool storage_is_out(int error) {
    return error == ENOSPC || error == ENODEV || error == EROFS || error == EBUSY || error == EAGAIN || error == EACCES;
}
static bool pause_for(step *at, int seconds) {
    for (int64_t until = y2_ms() + seconds * 1000; y2_ms() < until;) if (!go_on(at, 0, 0)) return false;
    return true;
}
static int load_one(app *a, step *at, const char *path, int *error) {
    static const int pauses[] = {2, 5};
    for (int again = 0;; again++) {
        int status = y2_music_load(a->p, at->now->one->url, NULL, path, go_on, at);
        *error = errno;
        if (status > 0 || *error != EIO || at->stopped || again == 2 || !pause_for(at, pauses[again])) return status;
    }
}
static int by_time(const void *a, const void *b) {
    const item *one = a, *other = b;
    if (one->one->at != other->one->at) return one->one->at < other->one->at ? -1 : 1;
    return one->of == other->of ? (one->one < other->one) - (one->one > other->one) : one->of->number - other->of->number;
}
static void loaded(app *a, const item *i, char *path) {
    episode *e = i->one;
    free(e->file);
    e->file = path;
    e->by_hand = e->chosen;
    e->chosen = false;
    save_show(a, i->of);
}
const char *load_items(app *a, items *what, load_job *job) {
    const char *why = NULL;
    const show *covered = NULL;
    int lost = 0;                        /* in a row */
    step at = {.job = job, .all = what->size};
    if (what->count) qsort(what->all, (size_t)what->count, sizeof(item), by_time);
    for (int i = 0; i < what->count && !why; i++) {
        at.now = &what->all[i]; at.done = i;
        if (!go_on(&at, 0, 0)) return "";
        char *path = path_for(a, at.now);
        if (!path) return NO_MEMORY;
        int error = 0, status = load_one(a, &at, path, &error);
        at.before += size_of(at.now->one);
        if (status == 200) {
            loaded(a, at.now, path);
            job->loaded++;
            lost = 0;
            look_at_files(a);
            if (covered != at.now->of) fetch_cover(a, at.now->of, true);
            covered = at.now->of;
            continue;
        }
        free(path);
        if (at.stopped || error == ECANCELED) return "";
        if (status < 0 && storage_is_out(error)) return y2_music_problem(error);
        if (!job->failed++) { snprintf(job->first_failed, sizeof(job->first_failed), "%s", at.now->one->title); job->why_failed = why_not(status, error); }
        lost = status < 0 && error == EIO ? lost + 1 : 0;
        if (lost == 2) why = "No answer any more. Check your Wi-Fi.";
    }
    return why;
}
