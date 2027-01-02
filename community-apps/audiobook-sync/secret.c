// SPDX-License-Identifier: MIT
#include "shelf.h"
#include <stdio.h>
#include <string.h>

// Keep the secret out of the framebuffer, including on screen wake.
static const char *const layouts[] = {"abcdefghijklmnopqrstuvwxyz0123456789 .,-@/:_",
                                      "ABCDEFGHIJKLMNOPQRSTUVWXYZ!?&#%+=*()'\";~$<>", "[]{}^|\\`"};

static void draw_keys(y2_program *p, const char *title, size_t length, int layout, int cursor) {
    char count[48];
    snprintf(count, sizeof(count), "%zu characters", length);
    y2_fill(p, 0, 0, y2_width(p), y2_height(p), y2_style.background);
    y2_text(p, 24, 12, title, y2_style.text);
    y2_text_sized(p, 24, 58, count, y2_style.dim, Y2_SMALL);
    int width = (y2_width(p) - 40) / 11;
    for (int i = 0; layouts[layout][i]; i++) {
        int x = 20 + i % 11 * width, y = 100 + i / 11 * 48;
        char key[] = {layouts[layout][i], 0};
        const char *label = *key == ' ' ? "□" : key;
        if (i == cursor)
            y2_fill(p, x, y, width - 2, 44, y2_style.accent);
        y2_text(p, x + (width - y2_text_width(label, Y2_NORMAL)) / 2, y + 6, label,
                i == cursor ? y2_style.on_accent : y2_style.text);
    }
    y2_text_sized(p, 20, y2_height(p) - 38, "Play: done   Previous: delete   Next: keys", y2_style.dim,
                  Y2_SMALL);
    y2_present(p);
}

int enter_secret(y2_program *p, const char *title, char *out, size_t capacity) {
    int layout = 0, cursor = 0;
    size_t length = 0;
    for (;;) {
        if (y2_lit(p))
            draw_keys(p, title, length, layout, cursor);
        y2_event e = y2_wait(p, -1);
        if (e.kind == Y2_END)
            return Y2_MUST_END;
        if (e.kind == Y2_RELEASED && e.button == Y2_BACK)
            return Y2_WENT_BACK;
        if (e.kind != Y2_PRESSED)
            continue;
        int count = (int)strlen(layouts[layout]);
        if (e.button == Y2_PLAY)
            return 0;
        if (e.button == Y2_NEXT) {
            layout = (layout + 1) % 3;
            cursor = 0;
        }
        if (e.button == Y2_WHEEL_ON)
            cursor = (cursor + 1) % count;
        if (e.button == Y2_WHEEL_BACK)
            cursor = (cursor + count - 1) % count;
        if (e.button == Y2_PREVIOUS && length)
            out[--length] = 0;
        if (e.button == Y2_SELECT && length + 1 < capacity) {
            out[length++] = layouts[layout][cursor];
            out[length] = 0;
        }
    }
}
