/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "history.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define YEAR_2000 946684800                      /* a player that doesn't know the time writes 0 or a day in 1970 */
enum { ENOUGH = 240, DAY = 86400 };              /* seconds heard that count in any song */
enum { SAME = 5 };                               /* the log and the history may say a play began a second apart */

static int by_time(const void *a, const void *b) {
    const play *x = a, *y = b;
    return (x->at > y->at) - (x->at < y->at);
}

/* ---- Reborn's history ---- */

/* Writes the first of "One;Two" to `*room`, which moves on. */
static const char *first_of(const char *artists, char **room) {
    char *to = *room;
    size_t length = strcspn(artists, ";");
    memcpy(to, artists, length);
    to[length] = 0;
    *room += length + 1;
    return to;
}

/* Writes "Rock; Jazz" to `*room` as "Rock", "Jazz" and "", each name once. */
static const char *split_genres(const char *genres, char **room) {
    char *all = *room, *to = all;
    while (*genres) {
        genres += strspn(genres, "; ");
        size_t length = strcspn(genres, ";");
        memcpy(to, genres, length);
        genres += length;
        while (length && to[length - 1] == ' ') length--;
        to[length] = 0;
        bool again = !length;
        for (const char *one = all; one < to; one += strlen(one) + 1) again |= !strcasecmp(one, to);
        if (!again) to += length + 1;
    }
    *to = 0;
    *room = to + 1;
    return all;
}

/* With room for `more` songs that only the log knows. */
static bool take_songs(history *h, int more) {
    const y2_listening *from = h->from;
    size_t size = 1;
    for (const y2_song *s = from->songs; s < from->songs + from->song_count; s++)
        size += 2 * strlen(s->artist) + strlen(s->album_artist) + strlen(s->genre) + 4;
    char *room = h->names = malloc(size);
    h->songs = malloc((size_t)(from->song_count + more + 1) * sizeof(song));
    if (!room || !h->songs) return false;
    for (const y2_song *s = from->songs; s < from->songs + from->song_count; s++)
        h->songs[h->song_count++] = (song){
            .title = s->title, .artist = first_of(s->artist, &room), .album = s->album,
            .album_artist = first_of(*s->album_artist ? s->album_artist : s->artist, &room),
            .genres = split_genres(s->genre, &room), .path = s->path, .seconds = s->seconds};
    return true;
}

/* As the log counted: half of the song, or 4 minutes. */
static bool counts(const y2_played *one, int seconds) {
    return one->end == Y2_FINISHED || one->heard >= ENOUGH || (seconds && one->heard >= (seconds + 1) / 2);
}

/* When the first play began, in UTC: until then the log is asked. */
static int64_t take_plays(history *h, int64_t latest) {
    int64_t first = INT64_MAX;
    for (const y2_played *one = h->from->plays; one < h->from->plays + h->from->play_count; one++) {
        if (one->at < YEAR_2000 || one->at > latest) continue;
        if (one->at < first) first = one->at;
        if (counts(one, h->songs[one->song].seconds))
            h->all[h->count++] = (play){one->at + one->zone, one->heard, &h->songs[one->song]};
    }
    return first;
}

/* ---- The old log, in the format AUDIOSCROBBLER/1.1 ---- */

/* artist, album, title, number, length, L (listened) or S (skipped), time */
static bool read_line(char *line, song *to, int64_t *at) {
    char *field[7];
    for (int i = 0; i < 7; i++) if (!(field[i] = strsep(&line, "\t"))) return false;
    field[0][strcspn(field[0], ";")] = 0;
    *to = (song){.title = field[2], .artist = field[0], .album = field[1], .album_artist = field[0],
                 .genres = "", .path = "", .seconds = atoi(field[4])};
    *at = strtoll(field[6], NULL, 10);
    return *field[5] == 'L' && *to->title && *at >= YEAR_2000 && to->seconds >= 0 && to->seconds < DAY;
}

/* Of one title those on the player come first, as in the history. */
static int by_title(const void *a, const void *b) {
    const song *x = *(const song *const *)a, *y = *(const song *const *)b;
    int order = strcasecmp(x->title, y->title);
    return order ? order : (x > y) - (x < y);
}
/* The song of a line among `count` sorted by title, or NULL. The length settles it where the artist was corrected since. */
static const song *find_song(const song *const *sorted, int count, const song *line) {
    int low = 0, high = count;
    while (low < high) {
        int middle = (low + high) / 2;
        if (strcasecmp(sorted[middle]->title, line->title) < 0) low = middle + 1; else high = middle;
    }
    const song *found = NULL;
    for (; low < count && !strcasecmp(sorted[low]->title, line->title); low++) {
        if (!strcasecmp(sorted[low]->artist, line->artist)) return sorted[low];
        if (!found && line->seconds && abs(sorted[low]->seconds - line->seconds) <= 1) found = sorted[low];
    }
    return found;
}

/* Its plays up to `last`. The log knows neither time zones nor how much was heard: it takes today's, and the whole song. */
static bool read_log(history *h, char *text, int64_t last) {
    int count = h->song_count;
    const song **sorted = malloc((size_t)(count + 1) * sizeof(*sorted));
    if (!sorted) return false;
    for (int i = 0; i < count; i++) sorted[i] = &h->songs[i];
    qsort(sorted, (size_t)count, sizeof(*sorted), by_title);
    for (char *line; (line = strsep(&text, "\r\n"));) {
        song *own = &h->songs[h->song_count];
        int64_t at;
        if (*line == '#' || !read_line(line, own, &at) || at > last) continue;
        const song *known = find_song(sorted, count, own);
        h->all[h->count++] = (play){at + h->from->zone, own->seconds, known ? known : own};
        h->song_count += !known;
    }
    free(sorted);
    return true;
}

bool history_read(history *h, y2_listening *from, char *log, int64_t latest) {
    int lines = 1;
    for (const char *at = log; at && *at; at++) lines += *at == '\n' || *at == '\r';
    *h = (history){.from = from, .log = log, .all = malloc((size_t)(from->play_count + lines) * sizeof(play))};
    bool whole = h->all && take_songs(h, lines);
    int64_t first = whole ? take_plays(h, latest) : 0;
    if (whole && log) whole = read_log(h, log, first - SAME < latest ? first - SAME : latest);
    if (whole) qsort(h->all, (size_t)h->count, sizeof(play), by_time);
    else history_free(h);
    return whole;
}
void history_free(history *h) {
    y2_listening_free(h->from);
    free(h->all);
    free(h->songs);
    free(h->names);
    free(h->log);
    *h = (history){0};
}
