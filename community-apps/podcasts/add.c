/* Finding a show and subscribing to it. SPDX-License-Identifier: MIT */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "app.h"
#include "y2phone.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- Addresses ---- */

static bool is_address(const char *text) {
    return strstr(text, "://") || !strncasecmp(text, "feed:", 5) || (strchr(text, '.') && strchr(text, '/') && !strchr(text, ' '));
}
/* As people have them: "feed://…", "podcast://…", or without any beginning. */
static void as_url(const char *text, const char *begin, char *url, size_t size) {
    if (!strncasecmp(text, "feed:http", 9)) text += 5;
    const char *host = strstr(text, "://");
    if (!strncasecmp(text, "http", 4) && host) snprintf(url, size, "%s", text);
    else snprintf(url, size, "%s%s", begin, host ? host + 3 : text);
}
/* `other` as a page at `url` names it. */
static void follow(char *url, size_t size, const char *other) {
    char whole[2000];
    const char *host = strstr(url, "://"), *end = host ? strchrnul(host + 3, '/') : url;
    if (!strncasecmp(other, "http", 4)) snprintf(whole, sizeof(whole), "%s", other);
    else snprintf(whole, sizeof(whole), "%.*s%s%s", (int)(end - url), url, *other == '/' ? "" : "/", other);
    snprintf(url, size, "%s", whole);
}
typedef struct { app *a; bool stopped; } reading;
static bool still(void *with) {
    reading *r = with;
    for (y2_event e; !r->stopped && (e = y2_wait(r->a->p, 0)).kind != Y2_NOTHING;) {
        if (e.kind == Y2_END) r->a->end = true;
        if (e.kind == Y2_END || (e.kind == Y2_RELEASED && e.button == Y2_BACK)) r->stopped = true;
    }
    return !r->stopped;
}
/* The feed at `url`, or the one the page there names; `url` is then its address. */
static const char *read_any(app *a, char *url, size_t size, feed *f) {
    reading r = {a, false};
    const char *problem = feed_read(a->p, url, still, &r, f);
    if (problem || f->count) return problem;
    follow(url, size, f->other);
    feed_free(f);
    problem = feed_read(a->p, url, still, &r, f);
    if (problem || f->count) return problem;
    feed_free(f);
    return "There is no podcast at this address.";
}
static const char *read_written(app *a, const char *text, char *url, size_t size, feed *f) {
    y2_working(a->p, "Loading…", -1);
    if (directory_link(a->p, text, url, size)) return read_any(a, url, size, f);
    as_url(text, "https://", url, size);
    const char *problem = read_any(a, url, size, f);
    bool whole = strstr(text, "http://") || strstr(text, "https://");
    if (!problem || !*problem || whole) return problem;
    as_url(text, "http://", url, size);          /* a server at home */
    return read_any(a, url, size, f);
}

/* ---- Subscribing ---- */

static show *subscribed(app *a, const char *url) {
    for (int i = 0; i < a->count; i++) if (!strcmp(a->all[i]->url, url)) return a->all[i];
    return NULL;
}
/* True when the show is there now: the owner is done here. */
static bool subscribe(app *a, const char *url, feed *f) {
    if (subscribed(a, url)) { feed_free(f); say(a, subscribed(a, url)->title, "You have this podcast already."); return false; }
    /* Only to look at until the owner has chosen. */
    show look = {.all = f->all, .count = f->count, .about = f->about, .number = -1};
    snprintf(look.title, sizeof(look.title), "%s", f->title);
    snprintf(look.image, sizeof(look.image), "%s", f->image);
    fetch_cover(a, &look, false);
    int keep = 3;
    bool yes = keep_page(a, &look, "Subscribe", &keep);
    show *s = yes ? add_show(a, url, f) : NULL;
    feed_free(f);
    if (s) { s->keep = keep; s->art = look.art; s->art_row = look.art_row; save_show(a, s); save_art(a, s); }
    else { free(look.art); free(look.art_row); }
    if (yes && !s) { say(a, "Not Subscribed", a->count == SHOWS ? "There are as many podcasts as this app can keep. Unsubscribe from one first." : NO_MEMORY); return false; }
    if (!s) return false;
    if (keep) check_page(a, s, true); else episodes_page(a, s);
    return true;
}
static bool open_written(app *a, const char *text) {
    char url[2000];
    feed f;
    const char *problem = read_written(a, text, url, sizeof(url), &f);
    if (!problem) return subscribe(a, url, &f);
    if (*problem && !a->end) say(a, "Not Found", problem);
    return false;
}

/* ---- Results ---- */

typedef struct { app *a; findings *found; } results;
static const uint32_t *result_picture(void *with, int row) {
    const results *r = with;
    return cover_small(r->found->all[row].image);
}
static bool result_changed(void *with) { (void)with; return cover_came(); }
static void result_card(y2_program *p, void *with, int row) {
    const results *r = with;
    const found_show *s = &r->found->all[row];
    int y = card_title(p, card_art(p, cover_get(p, s->image), Y2_CARD_Y), s->title, 2) - 4;
    y = y2_write_lines(p, Y2_CARD_X, y, Y2_CARD_W, 1, s->author, Y2_R11, Y2_MUTED, Y2_LEFT) + 6;
    card_words(p, y, s->about);
}
static bool search(app *a, const char *words) {
    static findings found;
    char title[100];
    y2_row rows[FOUND];
    int top = 0;
    y2_working(a->p, "Searching…", -1);
    const char *problem = directory_search(a->p, words, &found);
    if (problem) { say(a, "Nothing Found", problem); return false; }
    for (int i = 0; i < found.count; i++) rows[i] = (y2_row){found.all[i].title, found.all[i].author, Y2_ICON_PODCAST, Y2_TILE_PURPLE, true};
    snprintf(title, sizeof(title), "%.90s", words);
    results r = {a, &found};
    for (int row = 0; !a->end;) {
        row = y2_halves_menu(a->p, &(y2_halves){.title = title, .rows = rows, .count = found.count, .card = result_card, .with = &r,
                                                .picture = result_picture, .changed = result_changed, .top = &top}, row);
        if (!answered(a, row)) return false;
        char url[2000];
        feed f;
        snprintf(url, sizeof(url), "%s", found.all[row].url);
        y2_working(a->p, "Loading…", -1);
        problem = read_any(a, url, sizeof(url), &f);
        if (!problem && subscribe(a, url, &f)) return true;
        if (problem && *problem) say(a, found.all[row].title, problem);
    }
    return false;
}

/* ---- The page ---- */

static void add_card(y2_program *p, void *with, int row) {
    (void)with;
    int y = card_title(p, Y2_CARD_Y, row ? "On the Phone" : "Search", 1);
    card_words(p, y, row ? "The player shows a QR code. Scan it with your phone, and write a name there, or paste the address of a podcast's feed or its "
                           "link from Apple Podcasts."
                         : "Write the name of a podcast with the wheel. A part of it is enough.\n\nThe words go to Apple's podcast directory and to "
                           "fyyd.de. The episodes come from the podcast's own server.");
}
void add_page(app *a) {
    static const y2_row rows[] = {{"Search", "By name", Y2_ICON_SEARCH, Y2_TILE_BLUE, true},
                                  {"On the Phone", "A name or an address", Y2_ICON_PODCAST, Y2_TILE_PURPLE, true}};
    char text[1500] = "";
    for (int row = 0; !a->end;) {
        row = y2_halves_menu(a->p, &(y2_halves){.title = "Add Podcast", .first_page = !a->count, .rows = rows, .count = 2, .card = add_card}, row);
        if (!answered(a, row)) return;
        const y2_field field = {"Name or address of a podcast", "The Daily", false, false, text, sizeof(text)};
        int said = row ? y2_phone_form(a->p, "Podcasts", &field, 1) : Y2_WRITE_HERE;
        if (said == Y2_WRITE_HERE || said == Y2_NO_WIFI) said = y2_enter_text(a->p, "Search", text, sizeof(text));
        if (!answered(a, said)) continue;
        for (size_t n = strlen(text); n && text[n - 1] == ' ';) text[--n] = 0;
        const char *words = text + strspn(text, " ");
        if (*words && (is_address(words) ? open_written(a, words) : search(a, words))) return;
    }
}
