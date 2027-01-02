/* A podcast's feed: what the show is, and its newest episodes. SPDX-License-Identifier: MIT */
#ifndef FEED_H
#define FEED_H
#include "y2program.h"

#define NEWEST 60                    /* episodes of a show that are looked at */

typedef struct {
    char id[17];                     /* of what the feed calls it, for good */
    char *title, *about, *url;
    int64_t at;                      /* when it came out, seconds since 1970, UTC; 0: not told */
    char day[11];                    /* "2026-12-17", as its makers wrote it, or "" */
    int seconds;                     /* 0: not told */
    int64_t size;                    /* as the feed says, which is often wrong; 0: not told */
    char kind[5];                    /* "mp3" */
    /* What the player knows of it. */
    bool chosen;                     /* the owner wants it, and it isn't there yet */
    bool by_hand;                    /* the owner chose it, or wants to keep it: it is never an old one */
    char *file;                      /* where it was saved ("sd/Show/2026-12-17 Title.mp3"), also when it is gone since; or NULL */
} episode;

typedef struct {
    char *title, *author, *about, *image;       /* "" when not told */
    char *other;                     /* this was a web page that names its feed, or "" */
    episode *all;                    /* the newest first */
    int count;
    int videos;                      /* episodes left out because they are films */
} feed;

/* Read the feed at `url`. `go_on` is called as it comes; false stops it. NULL, or what to tell the owner; "" when it was stopped. */
const char *feed_read(y2_program *, const char *url, bool (*go_on)(void *with), void *with, feed *);
void feed_free(feed *);
void episode_free(episode *);

/* Both are there for tests, too. */
int64_t feed_time(const char *text, char day[11]);          /* "Sat, 2 Jan 2027 11:00:00 +0000" */
int feed_seconds(const char *text);                         /* "1:02:03", "62:03" or "3723" */
#endif
