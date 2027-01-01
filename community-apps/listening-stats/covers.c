/* SPDX-License-Identifier: MIT */
#include "app.h"
#include "tags.h"
#include <stdlib.h>
#include <string.h>

#define SAVED "covers"                           /* the small ones as they are in memory */
enum { KEPT = 600, DROPPED = 100 };              /* 10 KB each */

/* A name for the song's file (FNV-1a), never 0; 0 when the song isn't on the player. */
static uint64_t song_of(const play *p) {
    uint64_t hash = 0xcbf29ce484222325;
    for (const char *at = p->song->path; *at; at++) hash = (hash ^ (unsigned char)*at) * 0x100000001b3;
    return *p->song->path ? hash | 1 : 0;
}

void covers_load(app *a) {
    size_t size = 0;
    char *saved = y2_load(a->p, SAVED, &size);
    if (!saved || size % sizeof(small_cover) || size / sizeof(small_cover) > KEPT) { free(saved); return; }
    a->covers.all = (small_cover *)(void *)saved;
    a->covers.count = a->covers.room = (int)(size / sizeof(small_cover));
}
void covers_save(app *a) {
    if (a->covers.changed) y2_save(a->p, SAVED, a->covers.all, (size_t)a->covers.count * sizeof(small_cover));
    a->covers.changed = false;
}
void covers_forget(app *a) {
    a->covers.count = 0;
    a->covers.large_song = 0;
    a->covers.changed = true;
}

static const small_cover *find(const covers *c, uint64_t song) {
    for (int i = c->count - 1; i >= 0; i--) if (c->all[i].song == song) return &c->all[i];
    return NULL;
}
static small_cover *new_cover(covers *c) {
    if (c->count == KEPT) {
        memmove(c->all, c->all + DROPPED, (KEPT - DROPPED) * sizeof(small_cover));
        c->count -= DROPPED;
    }
    if (c->count == c->room) {
        small_cover *more = realloc(c->all, (size_t)(c->room + 50) * sizeof(small_cover));
        if (!more) return NULL;
        c->all = more;
        c->room += 50;
    }
    return &c->all[c->count++];
}

/* The middle of a picture as a square of `size` pixels; clear when there's no picture. */
static void square(const uint32_t *pixels, int w, int h, uint32_t *to, int size) {
    int side = w < h ? w : h;
    uint32_t *middle = pixels ? malloc((size_t)side * (size_t)side * sizeof(*middle)) : NULL, *small = NULL;
    for (int y = 0; middle && y < side; y++)
        memcpy(middle + (size_t)y * (size_t)side, pixels + (size_t)(y + (h - side) / 2) * (size_t)w + (w - side) / 2,
               (size_t)side * sizeof(*middle));
    if (middle) small = y2_resize(middle, side, side, size, size);
    if (small) memcpy(to, small, (size_t)size * (size_t)size * sizeof(*to));
    else memset(to, 0, (size_t)size * (size_t)size * sizeof(*to));
    free(small);
    free(middle);
}

bool cover_missing(const app *a, const play *p, bool large) {
    uint64_t song = song_of(p);
    return song && (large ? a->covers.large_song != song : !find(&a->covers, song));
}

void cover_read(app *a, const play *p, bool large) {
    uint64_t song = song_of(p);
    size_t size = 0;
    int w = 0, h = 0, fd = y2_open_file(a->p, p->song->path);
    char *file = fd < 0 ? NULL : tags_cover(fd, &size);
    uint32_t *pixels = file ? y2_picture(file, size, &w, &h) : NULL;
    free(file);
    if (large) {
        square(pixels, w, h, a->covers.large, COVER_LARGE);
        a->covers.large_song = song;
    }
    small_cover *c = find(&a->covers, song) ? NULL : new_cover(&a->covers);
    if (c) {
        c->song = song;
        square(pixels, w, h, c->pixels, COVER);
        a->covers.changed = true;
    }
    free(pixels);
}

void draw_cover(const app *a, int x, int y, const play *p, bool large) {
    int size = large ? COVER_LARGE : COVER;
    uint64_t song = song_of(p);
    const small_cover *c = large || !song ? NULL : find(&a->covers, song);
    const uint32_t *pixels = c ? c->pixels : large && song && a->covers.large_song == song ? a->covers.large : NULL;
    y2_size note = large ? Y2_LARGE : Y2_NORMAL;
    if (pixels && *pixels >> 24) { y2_image(a->p, x, y, size, size, pixels); return; }
    y2_fill(a->p, x, y, size, size, look->faint);
    write_text(a, x + (size - text_width("♪", note)) / 2, y + (size - y2_line_height(note)) / 2, "♪", y2_style.dim, note);
}
