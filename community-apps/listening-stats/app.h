/* What all pages share. SPDX-License-Identifier: MIT */
#ifndef APP_H
#define APP_H
#include "covers.h"
#include "plays.h"
#include "themes.h"
#include "y2ui.h"

typedef struct {
    y2_program *p;
    history plays;
    int64_t now;                     /* by the clock where the owner is, as in a play */
    int period;                      /* in periods[] */
    int theme;                       /* in themes.c */
    covers covers;
} app;

/* ---- app.c: time, settings, buttons ---- */
int today(const app *);
int first_day(const app *);                                       /* of the period */
span plays_now(const app *);                                      /* in the period */
void settings_load(app *);
void settings_save(app *);

typedef enum { DID_NOTHING, DID_REDRAW, DID_MOVE, DID_SELECT, DID_PERIOD, DID_BACK, DID_END } did;
/* What the owner does next, waiting at most `ms` (-1: for good). The wheel moves `at` within 0 to `count` - 1; Previous and Next change the period
 * if the page has one. */
did next(app *, int *at, int count, bool has_period, int ms);

void time_text(int64_t seconds, char *text, size_t size);         /* "2h 5m" */
void day_text(int day, const char *format, char *text, size_t size);   /* as strftime */
void ago_text(int64_t seconds, char *text, size_t size);          /* "5 min ago" */

/* ---- draw.c ---- */
#define EDGE 20
#define TOP 54                       /* where a page's content begins */
int width_of(const app *);                                        /* between the edges */
/* As y2_text_sized, y2_text_width and y2_text_fit, in the letters of the theme. */
int write_text(const app *, int x, int y, const char *text, uint32_t colour, y2_size);
int text_width(const char *text, y2_size);
size_t text_fit(const char *text, int width, y2_size);
int cut_text(const app *, int x, int y, const char *text, int width, uint32_t colour, y2_size);   /* x after it */
void right_text(const app *, int right, int y, const char *text, uint32_t colour, y2_size);
/* Numbers and names that stand out. */
int strong_text(const app *, int x, int y, const char *text, uint32_t colour, y2_size);
void draw_chosen(const app *, int y, int h, uint32_t colour);     /* behind a chosen row */
void draw_page(const app *, const char *title, bool has_period);
void draw_empty(const app *, const char *text);
void draw_rail(const app *, int first, int shown, int count);
void draw_bar(const app *, int x, int y, int w, int h, uint32_t colour);       /* to the right, its end rounded */
void draw_column(const app *, int x, int bottom, int w, int h, uint32_t colour);   /* upwards */

/* ---- covers.c: `large` is the one of the song's own page ---- */
void covers_load(app *);
void covers_save(app *);
void covers_forget(app *);
bool cover_missing(const app *, const play *, bool large);        /* there may be one that isn't read yet */
void cover_read(app *, const play *, bool large);
void draw_cover(const app *, int x, int y, const play *, bool large);

/* ---- menu.c: as y2_menu, in the look of the theme ---- */
int menu_page(app *, const char *title, const y2_item *items, int count, int start);

/* ---- The pages. Each returns false when the app has to end. ---- */
bool home_page(app *);                                            /* home.c */
bool settings_page(app *);                                        /* settings.c */
bool listened_page(app *);                                        /* charts.c */
bool hours_page(app *);
bool ranking_page(app *, const char *title, rank_by);             /* lists.c */
bool recent_page(app *);
bool records_page(app *);                                         /* facts.c */
bool library_page(app *);
bool song_page(app *, const play *);                              /* song.c */
#endif
