/* SPDX-License-Identifier: MIT */
#include "terminal.h"
#include <stdlib.h>

enum { SIDE = 4, TITLE = 28 };                                    /* the frame: from the edge of the screen, and its upper line */

static char *font_file;
static y2_font *fonts[3];                                         /* for each y2_size */

void terminal_open(void) {
    static const int heights[] = {21, 32, 54};
    size_t size;
    font_file = y2_asset("Iosevka-Medium.ttf", &size);
    for (int i = 0; font_file && i < 3; i++) fonts[i] = y2_font_open(font_file, size, heights[i]);
}
void terminal_close(void) {
    for (int i = 0; i < 3; i++) { y2_font_close(fonts[i]); fonts[i] = NULL; }
    free(font_file);
    font_file = NULL;
}

int terminal_text(y2_program *p, int x, int y, const char *text, uint32_t colour, y2_size size) {
    y2_font *font = fonts[size];
    if (!font) return y2_text_sized(p, x, y, text, colour, size);
    return y2_font_text(p, font, x, y + (y2_line_height(size) - y2_font_height(font)) / 2, text, colour);
}
int terminal_width(const char *text, y2_size size) {
    return fonts[size] ? y2_font_width(fonts[size], text) : y2_text_width(text, size);
}
size_t terminal_fit(const char *text, int width, y2_size size) {
    return fonts[size] ? y2_font_fit(fonts[size], text, width) : y2_text_fit(text, width, size);
}

const char *terminal_prompt(void) { return fonts[Y2_NORMAL] ? "❯ " : "> "; }   /* the SDK's letters have no ❯ */

static void across(y2_program *p, int from, int to, int y) { if (to > from) y2_fill(p, from, y, to - from, 1, y2_style.accent); }

void terminal_frame(y2_program *p, int title, int title_end, int from, int to) {
    enum { GAP = 7 };
    int right = y2_width(p) - SIDE - 1, bottom = y2_height(p) - 3;
    across(p, SIDE + 1, title - GAP, TITLE);
    across(p, title_end + GAP, from < to ? from - GAP : right, TITLE);
    if (from < to) across(p, to + GAP, right, TITLE);
    across(p, SIDE + 1, right, bottom);
    y2_fill(p, SIDE, TITLE + 1, 1, bottom - TITLE - 1, y2_style.accent);
    y2_fill(p, right, TITLE + 1, 1, bottom - TITLE - 1, y2_style.accent);
}
