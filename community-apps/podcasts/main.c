/* Podcasts: finds shows, subscribes to them and brings their episodes onto the player, where Reborn plays them. The start page, a show's
 * page and the settings are here; finding shows is in add.c and directory.c, reading a feed in feed.c, choosing episodes in episodes.c,
 * loading in load_page.c (as it is seen) and load.c (its work), and what is kept in shows.c. SPDX-License-Identifier: MIT */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "app.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>

bool answered(app *a, int answer) {
    if (answer == Y2_MUST_END) a->end = true;
    return answer >= 0;
}
bool say(app *a, const char *title, const char *text) { return answered(a, y2_message(a->p, title, text)); }
bool says_yes(app *a, const char *title, const char *text, const char *no, const char *yes) {
    int answer = y2_question(a->p, title, text, no, yes);
    return answered(a, answer) && answer == 1;
}

/* ---- How many come by themselves ---- */

const int keeps[KEEPS] = {1, 3, 5, 10, 0};
void keep_text(int keep, char *text, size_t size) {
    if (!keep) snprintf(text, size, "What I choose");
    else if (keep == 1) snprintf(text, size, "The newest");
    else snprintf(text, size, "Newest %d", keep);
}
static void keep_card(y2_program *p, void *with, int row) {
    const show *s = with;
    int y = card_art(p, s->art, Y2_CARD_Y);
    if (s->number < 0) {                 /* not subscribed yet: what it is about helps more */
        card_words(p, card_title(p, y, s->title, 2) - 4, *s->about ? s->about : s->author);
        return;
    }
    card_words(p, y, keeps[row] ? "New ones come with each check. The app asks before it removes older ones. Episodes you chose yourself stay."
                                : "Nothing comes by itself. Choose under Episodes.");
}
bool keep_page(app *a, const show *s, const char *title, int *keep) {
    static const char *const labels[KEEPS] = {"Newest Episode", "Newest 3", "Newest 5", "Newest 10", "Choose Myself"};
    y2_row rows[KEEPS];
    int start = 0;
    for (int i = 0; i < KEEPS; i++) {
        bool now = keeps[i] == *keep && s->number >= 0;
        if (keeps[i] == *keep) start = i;
        rows[i] = (y2_row){labels[i], NULL, now ? Y2_ICON_CHECK : keeps[i] ? Y2_ICON_PODCAST : Y2_ICON_PLAYLIST, now ? Y2_TILE_BLUE : Y2_TILE_GREY, false};
    }
    int row = y2_halves_menu(a->p, &(y2_halves){.title = title, .rows = rows, .count = KEEPS, .card = keep_card, .with = (void *)s}, start);
    if (!answered(a, row)) return false;
    *keep = keeps[row];
    return true;
}

/* ---- A show ---- */

typedef struct { app *a; show *s; } of_show;
static void show_card(app *a, const show *s) {
    char text[40];
    y2_program *p = a->p;
    int y = card_title(p, card_art(p, s->art, Y2_CARD_Y), s->title, 2);
    snprintf(text, sizeof(text), "%d", there_count(a, s));
    y = y2_fact(p, y, "On the player", text);
    if (s->count) {
        day_text(s->all[0].day, text, sizeof(text));
        if (*text) y = y2_fact(p, y, "Newest", text);
    }
    ago(s->checked, text, sizeof(text));
    y2_fact(p, y, "Checked", text);
}
static void show_row_card(y2_program *p, void *with, int row) {
    const of_show *of = with;
    char text[40];
    if (!row) { show_card(of->a, of->s); return; }
    if (row == 1) { card_words(p, card_title(p, Y2_CARD_Y, of->s->title, 2), *of->s->about ? of->s->about : "See what each episode is about, and choose the ones you want."); return; }
    int y = card_title(p, Y2_CARD_Y, row == 2 ? "Keep on the Player" : "Unsubscribe", 1);
    if (row == 3) { card_words(p, y, "No new episodes come then. You can keep those on the player, or remove them too."); return; }
    keep_text(of->s->keep, text, sizeof(text));
    y = y2_write_lines(p, Y2_CARD_X, y, Y2_CARD_W, 1, text, Y2_S20, Y2_TEXT, Y2_LEFT) + 10;
    card_words(p, y, "An episode you delete in Reborn doesn't come back.");
}
/* True when it is gone. */
static bool unsubscribe(app *a, show *s) {
    int answer = y2_menu(a->p, "Unsubscribe", (const y2_item[]){{"Cancel", NULL}, {"Unsubscribe, Keep Its Episodes", NULL}, {"Unsubscribe and Remove Them", NULL}}, 3, 0);
    if (!answered(a, answer) || !answer) return false;
    if (answer == 2) {
        y2_working(a->p, "Removing…", -1);
        look_at_files(a);
        if (!remove_files(a, s)) { say(a, "Not Removed", y2_music_problem(errno)); return false; }
    }
    drop_show(a, s);
    return true;
}
static void show_page(app *a, show *s) {
    of_show of = {a, s};
    for (int row = 0; !a->end;) {
        char chosen[24], keep[24], count[24];
        int wanted = chosen_count(s);
        snprintf(chosen, sizeof(chosen), "%d chosen", wanted);
        snprintf(count, sizeof(count), "%d", s->count);
        keep_text(s->keep, keep, sizeof(keep));
        const y2_row rows[] = {{"Check for New", wanted ? chosen : NULL, Y2_ICON_SYNC, Y2_TILE_BLUE, false}, {"Episodes", count, Y2_ICON_PODCAST, Y2_TILE_PURPLE, true},
                               {"Keep", keep, Y2_ICON_CARD, Y2_TILE_ORANGE, true}, {"Unsubscribe", NULL, Y2_ICON_REMOVE, Y2_TILE_GREY, true}};
        row = y2_halves_menu(a->p, &(y2_halves){.title = s->title, .rows = rows, .count = 4, .card = show_row_card, .with = &of}, row);
        if (!answered(a, row)) return;
        if (!row) check_page(a, s, false);
        else if (row == 1) episodes_page(a, s);
        else if (row == 2) { if (keep_page(a, s, "Keep on the Player", &s->keep)) save_show(a, s); }
        else if (unsubscribe(a, s)) return;
    }
}

/* ---- The start page ---- */

static int storage_facts(app *a, int y) {
    y2_storage there;
    char size[24], text[40];
    if (!storage_of(a, &there)) return y2_fact(a->p, y, "Save to", *a->storage ? "Not inserted" : "Not chosen");
    y2_size_text(there.free, size, sizeof(size));
    snprintf(text, sizeof(text), "%s free", size);
    y = y2_fact(a->p, y, strcmp(there.id, "sd") ? "Internal" : "SD card", text);
    y2_bar(a->p, Y2_CARD_X, y + 2, Y2_CARD_W, 6, used_part(&there));
    return y + 20;
}
static void start_card(y2_program *p, void *with, int row) {
    app *a = with;
    char text[24];
    if (row > 0 && row <= a->count) { show_card(a, a->all[row - 1]); return; }
    if (row == a->count + 1) { card_words(p, card_title(p, Y2_CARD_Y, "Add Podcast", 1), "Search by name, or paste an address on your phone."); return; }
    int y = card_title(p, Y2_CARD_Y, row ? "Save To" : "Check for New", 1), there = 0;
    if (row) { card_words(p, storage_facts(a, y), "New episodes go here. What another storage holds already stays there."); return; }
    for (int i = 0; i < a->count; i++) there += there_count(a, a->all[i]);
    snprintf(text, sizeof(text), "%d", a->count);
    y = y2_fact(p, y, "Podcasts", text);
    snprintf(text, sizeof(text), "%d", there);
    y = storage_facts(a, y2_fact(p, y, "On the player", text));
    card_words(p, y + 4, "You play them in Reborn, under Podcasts.");
}
static const uint32_t *start_picture(void *with, int row) {
    const app *a = with;
    return row > 0 && row <= a->count ? a->all[row - 1]->art_row : NULL;
}
static void start_page(app *a) {
    int top = 0;
    for (int row = 0; !a->end && a->count;) {
        y2_row rows[SHOWS + 3];
        char notes[SHOWS][48], when[24], last[40];
        int n = 0;
        int64_t newest = 0;
        for (int i = 0; i < a->count; i++) if (a->all[i]->checked > newest) newest = a->all[i]->checked;
        ago(newest, when, sizeof(when));
        snprintf(last, sizeof(last), "Last: %s", when);
        rows[n++] = (y2_row){"Check for New", newest ? last : NULL, Y2_ICON_SYNC, Y2_TILE_BLUE, false};
        for (int i = 0; i < a->count; i++) {
            const show *s = a->all[i];
            int there = there_count(a, s), wanted = chosen_count(s);
            if (wanted) snprintf(notes[i], sizeof(notes[i]), "%d chosen", wanted);
            else if (there) snprintf(notes[i], sizeof(notes[i]), "%d on the player", there);
            else snprintf(notes[i], sizeof(notes[i]), "Nothing on the player");
            rows[n++] = (y2_row){s->title, notes[i], Y2_ICON_PODCAST, Y2_TILE_PURPLE, true};
        }
        rows[n++] = (y2_row){"Add Podcast", NULL, Y2_ICON_PLUS, Y2_TILE_GREEN, true};
        rows[n++] = (y2_row){"Save To", !*a->storage ? "Not chosen" : strcmp(a->storage, "sd") ? "Internal Storage" : "SD card", Y2_ICON_CARD, Y2_TILE_ORANGE, true};
        row = y2_halves_menu(a->p, &(y2_halves){.title = "Podcasts", .first_page = true, .rows = rows, .count = n, .card = start_card, .with = a,
                                                .picture = start_picture, .top = &top}, row);
        if (!answered(a, row)) { a->end = true; return; }
        if (!row) check_page(a, NULL, false);
        else if (row <= a->count) show_page(a, a->all[row - 1]);
        else if (row == n - 2) { add_page(a); row = 0; }
        else if (answered(a, y2_choose_storage(a->p, "Save To", a->storage))) save_settings(a);
    }
}

int main(void) {
    app a = {.p = y2_open()};
    if (!a.p) { perror("y2_open"); return 1; }
    if (!y2_reborn(a.p)) { perror("fonts"); return 1; }
    if (!load_all(&a)) { perror("load"); return 1; }
    look_at_files(&a);
    while (!a.end) {
        if (!a.count) { add_page(&a); if (!a.count) break; }
        start_page(&a);
    }
    y2_close(a.p);                       /* the loader of covers may still be at work, so nothing is freed */
    return 0;
}
