/* The shows, their episodes and the settings in the app's own files, and which episodes are on the player.
 * SPDX-License-Identifier: MIT */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "app.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* The lines of "show-3": "s", "a" (about) and then one "e" for each episode, with a tab between the parts. */
#define PARTS_MAX 12
#define OR_LINE(text) (*(text) ? (text) : "-")

void save_settings(const app *a) {
    if (y2_save(a->p, "settings", a->storage, strlen(a->storage))) perror("save settings");
}
static void save_list(const app *a) {
    char text[SHOWS * 12 + 1] = "";
    size_t size = 0;
    for (int i = 0; i < a->count; i++) size += (size_t)snprintf(text + size, sizeof(text) - size, "%d\n", a->all[i]->number);
    if (y2_save(a->p, "shows", text, size)) perror("save shows");
}
static char *file_of(const show *s, const char *what, char name[40]) {
    snprintf(name, 40, "%s-%d", what, s->number);
    return name;
}
void save_show(const app *a, const show *s) {
    char *text = NULL, name[40];
    size_t size = 0;
    FILE *to = open_memstream(&text, &size);
    if (!to) return;
    fprintf(to, "s\t%d\t%lld\t%s\t%s\t%s\t%s\t%s\n", s->keep, (long long)s->checked, s->folder, s->title, OR_LINE(s->author), s->url,
            OR_LINE(s->image));
    fprintf(to, "a\t%s\n", s->about);
    for (int i = 0; i < s->count; i++) {
        const episode *e = &s->all[i];
        fprintf(to, "e\t%s\t%lld\t%s\t%d\t%lld\t%s\t%s%s\t%s\t%s\t%s\t%s\n", e->id, (long long)e->at, OR_LINE(e->day), e->seconds, (long long)e->size,
                e->kind, e->chosen ? "c" : "-", e->by_hand ? "h" : "", e->file ? e->file : "-", e->url, e->title, e->about);
    }
    if (!fclose(to) && y2_save(a->p, file_of(s, "show", name), text, size)) perror("save a show");
    free(text);
}

/* ---- Reading them ---- */

static int parts_of(char *line, char *part[PARTS_MAX]) {
    int count = 0;
    while (line && count < PARTS_MAX) part[count++] = strsep(&line, "\t");
    return count;
}
static const char *or_none(const char *text) { return strcmp(text, "-") ? text : ""; }
static bool read_episode(show *s, char **part) {
    episode *e = &s->all[s->count];
    *e = (episode){.at = atoll(part[2]), .seconds = atoi(part[4]), .size = atoll(part[5]), .chosen = *part[7] == 'c', .by_hand = strchr(part[7], 'h'),
                   .url = strdup(part[9]), .title = strdup(part[10]), .about = strdup(part[11]), .file = strcmp(part[8], "-") ? strdup(part[8]) : NULL};
    snprintf(e->id, sizeof(e->id), "%s", part[1]);
    snprintf(e->day, sizeof(e->day), "%s", or_none(part[3]));
    snprintf(e->kind, sizeof(e->kind), "%s", part[6]);
    s->count++;
    return e->url && e->title && e->about;
}
static void free_show(show *s) {
    for (int i = 0; i < s->count; i++) episode_free(&s->all[i]);
    free(s->all); free(s->about); free(s->art); free(s->art_row);
    free(s);
}
static show *read_show(const app *a, int number) {
    char name[40], *part[PARTS_MAX];
    show *s = calloc(1, sizeof(*s));
    if (!s) return NULL;
    s->number = number;
    char *text = y2_load(a->p, file_of(s, "show", name), NULL), *rest = text;
    size_t lines = 0;
    for (const char *at = text; at && *at; at++) lines += *at == '\n';
    s->all = calloc(lines + 1, sizeof(episode));
    for (char *line; s->all && (line = strsep(&rest, "\n"));) {
        int count = parts_of(line, part);
        if (*part[0] == 's' && count == 8) {
            s->keep = atoi(part[1]); s->checked = atoll(part[2]);
            snprintf(s->folder, sizeof(s->folder), "%s", part[3]);
            snprintf(s->title, sizeof(s->title), "%s", part[4]);
            snprintf(s->author, sizeof(s->author), "%s", or_none(part[5]));
            snprintf(s->url, sizeof(s->url), "%s", part[6]);
            snprintf(s->image, sizeof(s->image), "%s", or_none(part[7]));
        } else if (*part[0] == 'a' && count == 2 && !s->about) s->about = strdup(part[1]);
        else if (*part[0] == 'e' && count == PARTS_MAX && !read_episode(s, part)) break;
    }
    free(text);
    if (!s->about) s->about = strdup("");
    if (!*s->url || !*s->folder || !s->about) { free_show(s); return NULL; }
    size_t size = 0;
    s->art = (uint32_t *)(void *)y2_load(a->p, file_of(s, "art", name), &size);
    if (s->art && size != ART * ART * sizeof(uint32_t)) { free(s->art); s->art = NULL; }
    if (s->art) s->art_row = y2_resize(s->art, ART, ART, ART_ROW, ART_ROW);
    return s;
}
static int by_title(const void *a, const void *b) { return strcasecmp((*(show *const *)a)->title, (*(show *const *)b)->title); }
static void sort(app *a) { if (a->count) qsort(a->all, (size_t)a->count, sizeof(*a->all), by_title); }
bool load_all(app *a) {
    char *text = y2_load(a->p, "settings", NULL);
    if (text && (!strcmp(text, "sd") || !strcmp(text, "internal"))) snprintf(a->storage, sizeof(a->storage), "%s", text);
    free(text);
    errno = 0;
    text = y2_load(a->p, "shows", NULL);
    if (!text) return errno == ENOENT;
    for (char *line, *rest = text; a->count < SHOWS && (line = strsep(&rest, "\n"));) {
        show *s = *line ? read_show(a, atoi(line)) : NULL;
        if (s) a->all[a->count++] = s;
    }
    free(text);
    sort(a);
    return true;
}

/* ---- Changes ---- */

static bool folder_taken(const app *a, const char *folder) {
    for (int i = 0; i < a->count; i++) if (!strcasecmp(a->all[i]->folder, folder)) return true;
    return false;
}
/* Another show of this name gets a number. What a show left behind when it was unsubscribed is its own again. */
static void name_folder(const app *a, show *s) {
    char *name = y2_music_name(s->title);
    snprintf(s->folder, sizeof(s->folder), "%.100s", name ? name : "Podcast");
    free(name);
    for (int i = 2; folder_taken(a, s->folder); i++) {
        char *end = strstr(s->folder, " (") && i > 2 ? strrchr(s->folder, '(') - 1 : s->folder + strlen(s->folder);
        snprintf(end, sizeof(s->folder) - (size_t)(end - s->folder), " (%d)", i);
    }
}
static void describe(show *s, const feed *f, const char *url) {
    snprintf(s->url, sizeof(s->url), "%s", url);
    snprintf(s->title, sizeof(s->title), "%s", *f->title ? f->title : "Podcast");
    snprintf(s->author, sizeof(s->author), "%s", f->author);
    snprintf(s->image, sizeof(s->image), "%s", f->image);
}
show *add_show(app *a, const char *url, feed *f) {
    show *s = a->count < SHOWS ? calloc(1, sizeof(*s)) : NULL;
    if (!s) return NULL;
    describe(s, f, url);
    s->checked = time(NULL);
    for (int i = 0; i < a->count; i++) if (a->all[i]->number >= s->number) s->number = a->all[i]->number + 1;
    name_folder(a, s);
    a->all[a->count++] = s;
    take_feed(a, s, f);
    sort(a);
    save_list(a);
    return s;
}
/* The same episode, also when its makers moved and count anew. */
static episode *known(const show *s, const episode *e) {
    for (int i = 0; i < s->count; i++) if (!strcmp(s->all[i].id, e->id)) return &s->all[i];
    for (int i = 0; i < s->count; i++) if (*e->day && !strcmp(s->all[i].day, e->day) && !strcmp(s->all[i].title, e->title)) return &s->all[i];
    return NULL;
}
void take_feed(app *a, show *s, feed *f) {
    episode *all = realloc(f->all, (size_t)(f->count + s->count + 1) * sizeof(*all));
    if (!all) return;
    f->all = all;
    for (int i = 0; i < f->count; i++) {
        episode *old = known(s, &all[i]);
        if (!old) continue;
        all[i].chosen = old->chosen; all[i].by_hand = old->by_hand;
        all[i].file = old->file;
        old->file = NULL; old->chosen = false;
    }
    /* Older ones than the feed's newest stay while they are on the player, or wanted. */
    int count = f->count;
    for (int i = 0; i < s->count; i++) {
        episode *old = &s->all[i];
        place at = place_of(a, old);
        if (at != WANTED && at != THERE && at != AWAY) { episode_free(old); continue; }
        int to = count++;
        while (to > f->count && all[to - 1].at < old->at) { all[to] = all[to - 1]; to--; }
        all[to] = *old;
    }
    free(s->all);
    s->all = all; s->count = count;
    char *about = f->about;
    f->about = s->about; s->about = about;
    if (*f->image) snprintf(s->image, sizeof(s->image), "%s", f->image);
    f->all = NULL; f->count = 0;
    save_show(a, s);
}
void drop_show(app *a, show *s) {
    char name[40];
    int at = 0;
    while (a->all[at] != s) at++;
    memmove(&a->all[at], &a->all[at + 1], (size_t)(--a->count - at) * sizeof(*a->all));
    save_list(a);
    y2_save(a->p, file_of(s, "show", name), "", 0);
    y2_save(a->p, file_of(s, "art", name), "", 0);
    free_show(s);
}

/* ---- What is on the player ---- */

void look_at_files(app *a) {
    y2_storage there[2];
    int count = y2_music_storages(a->p, there);
    for (int i = 0; i < 2; i++) {
        free(a->held[i]);
        a->held[i] = NULL; a->held_count[i] = 0; *a->held_on[i] = 0;
        int files = i < count ? y2_music_list(a->p, there[i].id, &a->held[i]) : -1;
        if (files < 0) continue;
        a->held_count[i] = files;
        snprintf(a->held_on[i], sizeof(a->held_on[i]), "%s", there[i].id);
    }
}
const y2_music_file *held_file(const app *a, const char *path) {
    for (int i = 0; i < 2; i++)
        for (int k = 0; k < a->held_count[i]; k++) if (!strcasecmp(a->held[i][k].path, path)) return &a->held[i][k];
    return NULL;
}
place place_of(const app *a, const episode *e) {
    if (e->chosen) return WANTED;
    if (!e->file) return NEVER;
    if (held_file(a, e->file)) return THERE;
    size_t storage = strcspn(e->file, "/");
    for (int i = 0; i < 2; i++) if (strlen(a->held_on[i]) == storage && !strncmp(a->held_on[i], e->file, storage)) return GONE;
    return AWAY;
}
int there_count(const app *a, const show *s) {
    int count = 0;
    for (int i = 0; i < s->count; i++) count += place_of(a, &s->all[i]) == THERE;
    return count;
}
int chosen_count(const show *s) {
    int count = 0;
    for (int i = 0; i < s->count; i++) count += s->all[i].chosen;
    return count;
}
static bool in_folder(const show *s, const char *path) {
    const char *at = strchr(path, '/');
    size_t length = strlen(s->folder);
    return at && !strncasecmp(at + 1, s->folder, length) && at[1 + length] == '/';
}
static bool remove_file(app *a, const char *path) { return !y2_music_remove(a->p, path) || errno == ENOENT; }
bool remove_files(app *a, const show *s) {
    bool good = true;
    int error = 0;
    for (int i = 0; i < 2; i++)
        for (int k = 0; k < a->held_count[i]; k++)
            if (in_folder(s, a->held[i][k].path) && !remove_file(a, a->held[i][k].path)) { good = false; error = errno; }
    look_at_files(a);
    errno = error;
    return good;
}
bool remove_episode(app *a, show *s, episode *e) {
    if (!remove_file(a, e->file)) return false;
    e->by_hand = false;
    look_at_files(a);
    save_show(a, s);
    /* A cover alone would leave an empty show in Reborn's folders. */
    return there_count(a, s) || remove_files(a, s);
}
