/* Thin frames and the letters of a terminal, for themes of the style TERMINAL. SPDX-License-Identifier: MIT */
#ifndef TERMINAL_H
#define TERMINAL_H
#include "themes.h"

void terminal_open(void);                                         /* its font; without it the letters are the SDK's */
void terminal_close(void);
/* As y2_text_sized, y2_text_width and y2_text_fit, in the letters of a terminal. */
int terminal_text(y2_program *, int x, int y, const char *text, uint32_t colour, y2_size);
int terminal_width(const char *text, y2_size);
size_t terminal_fit(const char *text, int width, y2_size);
const char *terminal_prompt(void);                                /* before a title */
/* Around a page. Its upper line leaves room for the title, and for what stands from `from` to `to`, if that is anything. */
void terminal_frame(y2_program *, int title, int title_end, int from, int to);
#endif
