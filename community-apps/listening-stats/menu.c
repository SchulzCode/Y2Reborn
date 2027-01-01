/* A list to choose from, for themes that change more than the colours of the toolkit's own. SPDX-License-Identifier: MIT */
#include "app.h"

enum { LIST = 62, ROW = 50, SHOWN = 5 };

static void draw_item(const app *a, int y, const y2_item *item, bool on) {
    int right = y2_width(a->p) - EDGE;
    uint32_t quiet = on ? y2_style.on_accent : y2_style.dim;
    if (on) draw_chosen(a, y, ROW - 2, y2_style.accent);
    if (item->note) right_text(a, right, y + (ROW - y2_line_height(Y2_SMALL)) / 2, item->note, quiet, Y2_SMALL);
    strong_text(a, EDGE, y + 6, item->label, on ? y2_style.on_accent : y2_style.text, Y2_NORMAL);
}

int menu_page(app *a, const char *title, const y2_item *items, int count, int start) {
    if (look->style == PLAIN) return y2_menu(a->p, title, items, count, start);
    for (int at = start, first = 0;;) {
        if (at < first) first = at;
        if (at >= first + SHOWN) first = at - SHOWN + 1;
        draw_page(a, title, false);
        for (int i = first; i < count && i < first + SHOWN; i++) draw_item(a, LIST + (i - first) * ROW, &items[i], i == at);
        draw_rail(a, first, SHOWN, count);
        y2_present(a->p);
        did what;
        while ((what = next(a, &at, count, false, -1)) == DID_NOTHING) {}
        if (what == DID_END) return Y2_MUST_END;
        if (what == DID_BACK) return Y2_WENT_BACK;
        if (what == DID_SELECT) return at;
    }
}
