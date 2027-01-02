/* The episodes of a show: what each is about, and choosing them one by one. SPDX-License-Identifier: MIT */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "app.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Row 0 loads what is chosen; the others are episodes. */
typedef struct { app *a; show *s; } list;

static void load_card(const list *l, int y) {
    char text[40], size[24];
    int64_t bytes = 0;
    y2_storage there;
    y2_program *p = l->a->p;
    for (int i = 0; i < l->s->count; i++) if (l->s->all[i].chosen) bytes += size_of(&l->s->all[i]);
    if (!bytes) { card_words(p, y, "Press Select on the episodes you want, then come back up here."); return; }
    snprintf(text, sizeof(text), "%d", chosen_count(l->s));
    y = y2_fact(p, y, "Chosen", text);
    y2_size_text(bytes, size, sizeof(size));
    snprintf(text, sizeof(text), "about %s", size);
    y = y2_fact(p, y, "They take", text);
    if (!storage_of(l->a, &there)) return;
    y2_size_text(there.free, size, sizeof(size));
    y = y2_fact(p, y, strcmp(there.id, "sd") ? "Internal free" : "SD card free", size);
    y2_bar(p, Y2_CARD_X, y + 2, Y2_CARD_W, 6, used_part(&there));
}
static void card(y2_program *p, void *with, int row) {
    static const char *const states[] = {[WANTED] = "Chosen", [THERE] = "On the player", [AWAY] = "On the SD card", [GONE] = "Deleted from the player"};
    const list *l = with;
    char text[80], size[24];
    if (!row) { load_card(l, card_title(p, Y2_CARD_Y, "Load", 1)); return; }
    const episode *e = &l->s->all[row - 1];
    place at = place_of(l->a, e);
    int y = card_title(p, Y2_CARD_Y, e->title, 4) - 2;
    episode_line(e, text, sizeof(text));
    if (*text) y = y2_write_lines(p, Y2_CARD_X, y, Y2_CARD_W, 1, text, Y2_R11, Y2_MUTED, Y2_LEFT);
    y2_size_text(size_of(e), size, sizeof(size));
    snprintf(text, sizeof(text), "%s%s%s%s", e->size ? "" : "About ", size, at ? " · " : "", at ? states[at] : "");
    y = y2_write_lines(p, Y2_CARD_X, y, Y2_CARD_W, 2, text, Y2_R11, at ? Y2_TEXT : Y2_MUTED, Y2_LEFT) + 8;
    card_words(p, y, e->about);
}
static void choose(app *a, show *s, episode *e) {
    char text[300];
    switch (place_of(a, e)) {
    case THERE:
        snprintf(text, sizeof(text), "%.200s is on the player.", e->title);
        if (says_yes(a, "Remove This Episode?", text, "Keep", "Remove") && !remove_episode(a, s, e)) say(a, "Not Removed", y2_music_problem(errno));
        return;
    case AWAY: say(a, "On the SD Card", "This episode is on the SD card, which isn't inserted."); return;
    default: e->chosen = !e->chosen; save_show(a, s);
    }
}
void episodes_page(app *a, show *s) {
    list l = {a, s};
    int top = 0;
    look_at_files(a);
    for (int row = 1; !a->end;) {
        y2_row *rows = calloc((size_t)s->count + 1, sizeof(*rows));
        char (*notes)[60] = calloc((size_t)s->count + 1, sizeof(*notes));
        int chosen = chosen_count(s);
        if (!rows || !notes) { free(rows); free(notes); say(a, s->title, NO_MEMORY); return; }
        snprintf(notes[0], sizeof(notes[0]), "%d chosen", chosen);
        rows[0] = (y2_row){"Load", notes[0], Y2_ICON_SYNC, chosen ? Y2_TILE_BLUE : Y2_TILE_GREY, false};
        for (int i = 0; i < s->count; i++) {
            const episode *e = &s->all[i];
            place at = place_of(a, e);
            episode_line(e, notes[i + 1], sizeof(notes[i + 1]));
            rows[i + 1] = (y2_row){e->title, notes[i + 1], at == WANTED ? Y2_ICON_CHECK : at == THERE || at == AWAY ? Y2_ICON_CARD : Y2_ICON_PODCAST,
                                   at == WANTED ? Y2_TILE_BLUE : at == THERE ? Y2_TILE_GREEN : Y2_TILE_GREY, false};
        }
        row = y2_halves_menu(a->p, &(y2_halves){.title = s->title, .rows = rows, .count = s->count + 1, .card = card, .with = &l, .top = &top}, row);
        free(rows); free(notes);
        if (!answered(a, row)) return;
        if (row) choose(a, s, &s->all[row - 1]);
        else if (chosen) check_page(a, s, true);
    }
}
