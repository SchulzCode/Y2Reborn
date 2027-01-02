// SPDX-License-Identifier: MIT
#include "shelf.h"
#include <stdio.h>

void panel(y2_program *p, int y, int height, bool focused) {
    uint32_t color = focused ? y2_style.accent : 0x1c2c42;
    static const int inset[] = {9, 6, 4, 3, 2, 1};
    for (int i = 0; i < 6; i++) {
        int x = 10 + inset[i];
        y2_fill(p, x, y + i, 480 - 2 * x, 1, color);
        y2_fill(p, x, y + height - i - 1, 480 - 2 * x, 1, color);
    }
    y2_fill(p, 10, y + 6, 460, height - 12, color);
}

void heading(y2_program *p, const char *title, const char *note) {
    y2_fill(p, 0, 0, 480, 360, y2_style.background);
    static const int wave[] = {4, 9, 14, 7, 11, 5};
    for (int i = 0; i < 6; i++)
        y2_fill(p, 16 + i * 5, 27 - wave[i], 3, wave[i] * 2, y2_style.accent);
    y2_fill(p, 16, 50, 448, 1, 0x334760);
    y2_fill(p, 16, 50, 28, 1, y2_style.accent);
    int right = 464;
    if (note) {
        right -= y2_text_width(note, Y2_SMALL);
        y2_text_sized(p, right, 15, note, y2_style.accent, Y2_SMALL);
    }
    clipped(56, 8, right - 66, title, y2_style.text, Y2_NORMAL, p);
}

static void menu_row(y2_program *p, int y, int height, y2_item item, bool focused) {
    panel(p, y, height, focused);
    uint32_t ink = focused ? y2_style.on_accent : y2_style.text;
    int right = 428;
    int mid = y + height / 2;
    int label_y = mid - y2_line_height(Y2_NORMAL) / 2;
    if (item.note) {
        bool stacked = height > 64;
        if (stacked)
            label_y -= 13;
        int x = stacked ? 28 : right - y2_text_width(item.note, Y2_SMALL);
        y2_text_sized(p, x, stacked ? mid + 4 : mid - 12, item.note, focused ? ink : y2_style.dim,
                      Y2_SMALL);
        if (!stacked)
            right = x - 12;
    }
    clipped(28, label_y, right - 28, item.label, ink, Y2_NORMAL, p);
    float cy = (float)mid;
    uint32_t arrow = focused ? ink : y2_style.dim;
    y2_line(p, 444, cy - 6, 450, cy, 2, arrow);
    y2_line(p, 450, cy, 444, cy + 6, 2, arrow);
}

static void draw_menu(y2_program *p, const char *title, const y2_item *items, int count, int at) {
    char position[32];
    snprintf(position, sizeof(position), "%d / %d", at + 1, count);
    heading(p, title, count > 5 ? position : NULL);
    int step = count <= 3 ? 82 : 58;
    int first = at > 2 ? at - 2 : 0;
    if (first + 5 > count)
        first = count > 5 ? count - 5 : 0;
    for (int i = first; i < count && i < first + 5; i++)
        menu_row(p, 58 + (i - first) * step, step - 6, items[i], i == at);
    if (count <= 3)
        y2_text_sized(p, 22, 316, "Wheel to move    ·    Select to choose", y2_style.dim, Y2_SMALL);
    y2_present(p);
}

int menu(y2_program *p, const char *title, const y2_item *items, int count, int at) {
    if (at < 0 || at >= count)
        at = 0;
    bool dirty = true;
    for (;;) {
        if (dirty && y2_lit(p))
            draw_menu(p, title, items, count, at);
        y2_event e = y2_wait(p, -1);
        dirty = e.kind == Y2_REDRAW;
        if (e.kind == Y2_END)
            return Y2_MUST_END;
        if (e.kind == Y2_RELEASED && e.button == Y2_BACK)
            return Y2_WENT_BACK;
        if (e.kind != Y2_PRESSED)
            continue;
        if (e.button == Y2_SELECT && count)
            return at;
        int before = at;
        if (e.button == Y2_WHEEL_ON && at + 1 < count)
            at++;
        if (e.button == Y2_WHEEL_BACK && at)
            at--;
        dirty = at != before;
    }
}
