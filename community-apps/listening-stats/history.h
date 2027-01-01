/* The songs, and what was played: from Reborn's listening history, and from its old log for the time before that.
 * SPDX-License-Identifier: MIT */
#ifndef HISTORY_H
#define HISTORY_H
#include "y2program.h"

typedef struct {
    const char *title, *artist;      /* of several artists the first */
    const char *album, *album_artist;
    const char *genres;              /* one after the other, each with its 0; the last is "" */
    const char *path;                /* "" when it isn't on the player now */
    int seconds;
} song;
typedef struct {
    int64_t at;                      /* when it began: seconds since 1970 by the clock where the owner was */
    int seconds;                     /* heard of it */
    const song *song;
} play;
typedef struct {
    play *all;                       /* oldest first; only those that count */
    song *songs;
    int count, song_count;
    y2_listening *from;              /* this and the next two hold the texts of the songs */
    char *log, *names;
} history;

/* `log` is what the old log holds, or NULL. Both belong to the history from then on. Plays that began after `latest`, in
 * seconds since 1970, UTC, have a wrong date and are left out. false: not enough memory. */
bool history_read(history *, y2_listening *from, char *log, int64_t latest);
void history_free(history *);
#endif
