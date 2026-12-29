/* Draws the screens as a skin says (look_data.h). */
#ifndef LOOK_H
#define LOOK_H
#include "look_data.h"
#include "y2program.h"
#define WIDE 480
#define HIGH 360
typedef struct {
    char label[260], detail[164];
    int cover, number, seconds, year;    /* cover: of the library, or -1 */
    bool chevron, current, disabled, checked;
} look_row;
typedef struct scene scene;
struct scene {
    int layout;
    const char *title;
    int count, focus, first, shown;      /* shown: rows of the list, set by drawing */
    void (*row)(void *of, int index, look_row *);
    void *of;
    const char *empty_title, *empty_body, *body, *flow[3], *message;
    scene *under;                        /* drawn first (menus, the volume) */
    void (*native)(scene *);             /* what the app draws itself: the covers */
    void (*refresh)(scene *);            /* asked now and then: the rows may have changed */
    double seek;                         /* scrub: where, or below 0 */
    int cover;                           /* for "focused" art when no row has one, or -1 */
    bool moving, captions;               /* set by drawing: something moves; the native part writes its captions */
    int x, y, w, h;                      /* set by drawing: the list's place, the room for a page's own words */
};
typedef struct { char name[64], id[150]; } look_choice;
int look_choices(look_choice *, int most);       /* the app's own two looks, then the skins of the player and the storages */
bool look_choose(const char *id);        /* from now on; false: it can't be read, nothing changed */
bool look_load(y2_program *);            /* the one chosen last; false: not even the app's own */
extern uint32_t canvas[WIDE * HIGH];     /* 0xRRGGBB */
extern const head *look;
void look_draw(scene *);
extern double look_took;                 /* seconds, the last time */
void look_show(y2_program *, int slide); /* -1, 0, 1: from the left, at once, from the right */
/* For the native parts; colours 0xRRGGBBAA. */
void put_rect(int x, int y, int w, int h, uint32_t colour);
void put_round(float x, float y, float w, float h, float radius, float stroke, uint32_t colour);
float text_wide(int font, const char *text, float tracking);
/* One line in a box, cut with "…"; align 0, 1, 2: left, middle, right. */
void put_text(float x, float y, float w, float h, const char *text, int font, uint32_t colour, int align);
int put_lines(float x, float y, float w, const char *text, int font, uint32_t colour, int align, int from, int most);   /* how many there are */
float text_line(int font);                 /* from one line to the next */
int row_font(uint32_t *colour);          /* what rows are written in */
int page_font(void);
uint32_t over(uint32_t colour);          /* black or white, to be read on it */
void put_icon(int icon, float x, float y, float size, uint32_t colour);
const uint32_t *cover_of(int cover);      /* THUMB x THUMB, or NULL */
double clock_now(void);
#endif
