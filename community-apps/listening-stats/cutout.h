/* Shapes as if cut out of paper, for themes of the style CUT_OUT. SPDX-License-Identifier: MIT */
#ifndef CUTOUT_H
#define CUTOUT_H
#include "themes.h"

void cutout_open(void);                                           /* its font; without it the player's letters do */
void cutout_close(void);
/* A title, each letter on its own piece of paper. False when it is too long for that, or has other letters than A to Z. */
bool cutout_title(y2_program *, int x, int y, const char *text, int width);
/* As y2_text_sized, in narrow capitals; cutout_has: its font has the letters, and they fit. */
bool cutout_has(const char *text, int width);
int cutout_text(y2_program *, int x, int y, const char *text, uint32_t colour, y2_size);
void cutout_slab(y2_program *, int x, int y, int w, int h, uint32_t colour);      /* a box that leans to the right */
void cutout_edge(y2_program *);                                   /* the jagged one at the left of a page */
/* Make a photo, taped on a little askew, of the square picture drawn at x, y. */
void cutout_photo(y2_program *, int x, int y, int size);
#endif
