/* The covers of shows: one thread loads that of the search result in focus; a show's own is loaded when it is added.
 * SPDX-License-Identifier: MIT */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "app.h"
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The middle of the picture, as a square. */
static uint32_t *square(uint32_t *pixels, int w, int h, int side) {
    int edge = w < h ? w : h, left = (w - edge) / 2, top = (h - edge) / 2;
    for (int row = 0; row < edge; row++)
        memmove(pixels + (size_t)row * (size_t)edge, pixels + (size_t)(top + row) * (size_t)w + left, (size_t)edge * sizeof(*pixels));
    return y2_resize(pixels, edge, edge, side, side);
}
/* Some makers have covers of 10 MB. */
#define FILE_MAX (20u << 20)
typedef struct { char *at; size_t size, room; } file;
static bool take(void *with, const char *data, size_t size) {
    file *f = with;
    if (f->size + size > FILE_MAX) return false;
    if (f->size + size > f->room) {
        size_t room = (f->size + size) * 2;
        char *more = realloc(f->at, room);
        if (!more) return false;
        f->at = more; f->room = room;
    }
    memcpy(f->at + f->size, data, size);
    f->size += size;
    return true;
}
/* ART x ART, or NULL. `f` is the file as it came, to free(). */
static uint32_t *load(y2_program *p, const char *url, file *f) {
    int w, h;
    *f = (file){0};
    uint32_t *pixels = y2_fetch_pieces(p, url, take, f) == 200 && f->size ? y2_picture(f->at, f->size, &w, &h) : NULL;
    uint32_t *out = pixels ? square(pixels, w, h, ART) : NULL;
    free(pixels);
    return out;
}

/* ---- A show's own ---- */

static void keep_beside(app *a, const show *s, const char *body, size_t size) {
    char path[160];
    for (int i = 0; i < 2; i++) {
        snprintf(path, sizeof(path), "%s/%s/cover.%s", a->storage, s->folder, i ? "png" : "jpg");
        if (held_file(a, path)) return;
    }
    snprintf(path, sizeof(path), "%s/%s/cover.%s", a->storage, s->folder, (unsigned char)*body == 0x89 ? "png" : "jpg");
    y2_music *file = y2_music_add(a->p, path, (int64_t)size);
    if (!file) return;                   /* the show has a sign in place of a cover then */
    if (y2_music_write(file, body, size)) y2_music_drop(file); else y2_music_keep(file);
}
void save_art(const app *a, const show *s) {
    char name[40];
    snprintf(name, sizeof(name), "art-%d", s->number);
    if (s->art) y2_save(a->p, name, s->art, ART * ART * sizeof(*s->art));
}
bool fetch_cover(app *a, show *s, bool to_storage) {
    file f = {0};
    uint32_t *art = *s->image ? load(a->p, s->image, &f) : NULL;
    if (art) {
        free(s->art); free(s->art_row);
        s->art = art;
        s->art_row = y2_resize(art, ART, ART, ART_ROW, ART_ROW);
        if (s->number >= 0) save_art(a, s);
        if (to_storage) keep_beside(a, s, f.at, f.size);
    }
    free(f.at);
    return art;
}

/* ---- Of shows that are looked at, beside everything else ---- */

#define KEPT 48
typedef struct {
    enum { EMPTY, ASKED, LOADING, READY, NONE } state;
    char url[1000];
    uint32_t *pixels, *small;
    unsigned used;                   /* when it was asked for last */
} cover;
static cover all[KEPT];              /* shared, under `lock` */
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t asked = PTHREAD_COND_INITIALIZER;
static bool came;
static unsigned now;

static cover *find(const char *url) {
    for (cover *c = all; c < all + KEPT; c++) if (c->state != EMPTY && !strcmp(c->url, url)) return c;
    return NULL;
}
static cover *next_one(void) {
    for (cover *c = all; c < all + KEPT; c++) if (c->state == ASKED) return c;
    return NULL;
}
static void *work(void *with) {
    for (;;) {
        cover *next;
        char url[sizeof(all->url)];
        pthread_mutex_lock(&lock);
        while (!next_one()) pthread_cond_wait(&asked, &lock);
        unsigned then = now;
        pthread_mutex_unlock(&lock);
        poll(NULL, 0, 300);              /* the wheel may still be turning */
        pthread_mutex_lock(&lock);
        next = then == now ? next_one() : NULL;
        if (next) { next->state = LOADING; snprintf(url, sizeof(url), "%s", next->url); }
        pthread_mutex_unlock(&lock);
        if (!next) continue;
        file f;
        uint32_t *pixels = load(with, url, &f), *small = pixels ? y2_resize(pixels, ART, ART, ART_ROW, ART_ROW) : NULL;
        free(f.at);
        pthread_mutex_lock(&lock);
        next->pixels = pixels; next->small = small;
        next->state = pixels ? READY : NONE;
        came = true;
        pthread_mutex_unlock(&lock);
    }
    return NULL;
}
static bool started(y2_program *p) {
    static bool tried, good;
    pthread_t thread;
    if (!tried) good = !pthread_create(&thread, NULL, work, p);          /* it ends with the app */
    tried = true;
    return good;
}
const uint32_t *cover_get(y2_program *p, const char *url) {
    if (!*url || strlen(url) >= sizeof(all->url) || !started(p)) return NULL;
    pthread_mutex_lock(&lock);
    cover *c = find(url);
    if (!c) {
        for (cover *one = all; one < all + KEPT; one++) {
            if (one->state == ASKED) *one = (cover){0};                  /* nobody looks at it any more */
            if (one->state != LOADING && (!c || one->used < c->used)) c = one;
        }
        free(c->pixels); free(c->small);                                 /* there is always one: only one is loading */
        *c = (cover){.state = ASKED, .used = ++now};
        snprintf(c->url, sizeof(c->url), "%s", url);
        pthread_cond_signal(&asked);
    }
    const uint32_t *pixels = c->pixels;
    pthread_mutex_unlock(&lock);
    return pixels;
}
const uint32_t *cover_small(const char *url) {
    pthread_mutex_lock(&lock);
    const cover *c = *url ? find(url) : NULL;
    const uint32_t *pixels = c ? c->small : NULL;
    pthread_mutex_unlock(&lock);
    return pixels;
}
bool cover_came(void) {
    pthread_mutex_lock(&lock);
    bool one = came;
    came = false;
    pthread_mutex_unlock(&lock);
    return one;
}
