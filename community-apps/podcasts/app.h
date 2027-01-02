/* What the pages share. SPDX-License-Identifier: MIT */
#ifndef APP_H
#define APP_H
#include "directory.h"
#include "feed.h"
#include "y2reborn.h"

#define SHOWS 60
#define ART 112                      /* a cover in the card */
#define ART_ROW 28                   /* and in a row */
#define NO_MEMORY "The player has no memory left for this."

typedef struct {
    int number;                      /* for good; its files are named after it */
    char url[2000], title[120], author[100];
    char folder[108];                /* in App Music/podcasts, for good: Reborn shows it as the show's name */
    char image[2000];
    char *about;
    int keep;                        /* how many of the newest come by themselves; 0: only what the owner chooses */
    int64_t checked;                 /* when its feed was read last, seconds since 1970 */
    episode *all;                    /* the newest first */
    int count;
    uint32_t *art, *art_row;         /* or NULL */
} show;

typedef struct {
    y2_program *p;
    show *all[SHOWS];                /* by title */
    int count;
    char storage[12];                /* "sd", "internal" or "" */
    y2_music_file *held[2];          /* what the app has saved, for each storage that is there */
    int held_count[2];
    char held_on[2][12];             /* which; "" for none */
    bool end;                        /* the app was told to end */
} app;

/* Where an episode is now. AWAY: on a storage that isn't there; GONE: it was loaded, and deleted since. */
typedef enum { NEVER, WANTED, THERE, AWAY, GONE } place;

/* main.c: a page's answer; true when it was given. */
bool answered(app *, int answer);
bool say(app *, const char *title, const char *text);
bool says_yes(app *, const char *title, const char *text, const char *no, const char *yes);
extern const int keeps[];            /* what can be chosen for `keep`, 0 last */
enum { KEEPS = 5 };
void keep_text(int keep, char *text, size_t size);           /* "Newest 3" */
bool keep_page(app *, const show *, const char *title, int *keep);

/* look.c */
const char *plural(int count);
void ago(int64_t when, char *text, size_t size);             /* "2 h ago" */
void day_text(const char *day, char *text, size_t size);     /* "17 Dec 2026" */
void episode_line(const episode *, char *text, size_t size);         /* "17 Dec 2026 · 54 min" */
int64_t size_of(const episode *);                            /* about, when the feed doesn't say */
int card_title(y2_program *, int y, const char *text, int lines);
void card_words(y2_program *, int y, const char *text);      /* down to the card's end */
int card_art(y2_program *, const uint32_t *pixels, int y);   /* ART x ART, or a sign in its place; the y after it */
bool storage_of(app *, y2_storage *);                        /* where the owner saves; false: not chosen, or not there */
int used_part(const y2_storage *);                           /* of 1000 */

/* shows.c: what is kept. Every change is saved at once. */
bool load_all(app *);
void save_settings(const app *);
void save_show(const app *, const show *);                   /* its episodes, too */
show *add_show(app *, const char *url, feed *);                 /* takes what the feed holds; NULL: no room */
void take_feed(app *, show *, feed *);                       /* what is new in it */
void drop_show(app *, show *);                               /* for good */
void look_at_files(app *);                                   /* fill `held` */
place place_of(const app *, const episode *);
int there_count(const app *, const show *);
int chosen_count(const show *);
const y2_music_file *held_file(const app *, const char *path);       /* or NULL */
bool remove_files(app *, const show *);                      /* all in its folder; false with errno set */
bool remove_episode(app *, show *, episode *);               /* from the player; false with errno set */

/* covers.c */
bool fetch_cover(app *, show *, bool to_storage);            /* its art; and cover.jpg beside its episodes */
void save_art(const app *, const show *);
/* The cover at `url`, loaded beside everything else; NULL while it isn't there. Only the last one asked for is loaded: makers have large
 * pictures. Good until the next call, as is the small one, which is never loaded for itself. */
const uint32_t *cover_get(y2_program *, const char *url);
const uint32_t *cover_small(const char *url);
bool cover_came(void);                                       /* one came since this was asked last: draw again */

/* add.c */
void add_page(app *);

/* load_page.c: look for new episodes of `only`, or of all shows, and load what is wanted. `just_read`: its feed is fresh. */
void check_page(app *, show *only, bool just_read);

/* episodes.c */
void episodes_page(app *, show *);
#endif
