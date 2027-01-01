/* The looks to choose from in Settings. SPDX-License-Identifier: MIT */
#ifndef THEMES_H
#define THEMES_H
#include "y2ui.h"

/* What a theme changes beside the colours: nothing; cut-out letters, slanted shapes and a taped photo (cutout.c); thin frames
 * and the letters of a terminal (terminal.c). */
typedef enum { PLAIN, CUT_OUT, TERMINAL } theme_style;

typedef struct {
    const char *name;
    theme_style style;
    y2_look pages;                   /* for the toolkit's own pages, and y2_style for ours */
    uint32_t faint;                  /* lines, and places that are still empty */
    uint32_t strong;                 /* large numbers and the chosen bar */
    uint32_t bar;                    /* a bar that isn't chosen */
    uint32_t row, row_text, row_note, row_bar;   /* the chosen row of a list */
    uint32_t rail;                   /* where in a list the page is */
    uint32_t heat[5];                /* when you listen: from nothing to the most */
} theme;

extern const theme *look;
int theme_count(void);
void theme_use(int which);           /* the first one if there's no such theme */
#endif
