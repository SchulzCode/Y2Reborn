/* Apple's directory has nearly everything; fyyd (fyyd.de), run by a community, has some it lacks, and
 * knows where the makers keep their covers. Neither needs a key. Of Apple only names and addresses are used: its pictures are for links into
 * its store alone.
 * SPDX-License-Identifier: MIT */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "directory.h"
#include "y2json.h"
#include "y2xml.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Tests have small ones of their own. */
static const char *host(const char *real) {
    const char *test = getenv("PODCASTS_TEST_DIRECTORY");
    return test ? test : real;
}
static y2_json *ask(y2_program *p, const char *address) {
    char *body = NULL;
    int status = y2_fetch(p, address, &body, NULL);
    y2_json *all = status == 200 ? y2_json_read(body) : NULL;
    free(body);
    return all;
}
static void copy(char *to, size_t size, const char *from) {
    size_t length = strnlen(from, size);
    if (length == size) for (length--; length && ((unsigned char)from[length] & 0xC0) == 0x80;) length--;
    memcpy(to, from, length);
    to[length] = 0;
    for (; *to; to++) if ((unsigned char)*to < 32) *to = ' ';
}

/* The same feed is written in many ways. */
static const char *bare(const char *url, size_t *length) {
    const char *start = strstr(url, "://") ? strstr(url, "://") + 3 : url;
    if (!strncasecmp(start, "www.", 4)) start += 4;
    *length = strlen(start);
    while (*length && start[*length - 1] == '/') --*length;
    return start;
}
static bool same(const found_show *a, const found_show *b) {
    size_t one, other;
    const char *of_a = bare(a->url, &one), *of_b = bare(b->url, &other);
    return (one == other && !strncasecmp(of_a, of_b, one)) || (!strcasecmp(a->title, b->title) && !strcasecmp(a->author, b->author));
}
static void add(findings *f, const found_show *new) {
    if (!*new->title || strncasecmp(new->url, "http", 4)) return;
    for (int i = 0; i < f->count; i++) {
        found_show *old = &f->all[i];
        if (!same(old, new)) continue;
        if (!*old->image) memcpy(old->image, new->image, sizeof(old->image));
        if (!*old->about) memcpy(old->about, new->about, sizeof(old->about));
        return;
    }
    if (f->count < FOUND) f->all[f->count++] = *new;
}

static void of_apple(const y2_json *one, found_show *s) {
    *s = (found_show){0};
    copy(s->title, sizeof(s->title), y2_json_text(one, "collectionName"));
    copy(s->author, sizeof(s->author), y2_json_text(one, "artistName"));
    copy(s->url, sizeof(s->url), y2_json_text(one, "feedUrl"));     /* some have none: they play only there */
}
static bool apple(y2_program *p, const char *words, findings *f) {
    char address[1200];
    snprintf(address, sizeof(address), "%s/search?media=podcast&limit=25&term=%s", host("https://itunes.apple.com"), words);
    y2_json *all = ask(p, address);
    for (const y2_json *one = y2_json_first(y2_json_at(all, "results")); one; one = y2_json_next(one)) {
        found_show s;
        of_apple(one, &s);
        add(f, &s);
    }
    bool answered = all != NULL;
    y2_json_free(all);
    return answered;
}
static bool fyyd(y2_program *p, const char *words, findings *f) {
    char address[1200];
    snprintf(address, sizeof(address), "%s/0.2/search/podcast?count=15&title=%s", host("https://api.fyyd.de"), words);
    y2_json *all = ask(p, address);
    for (const y2_json *one = y2_json_first(y2_json_at(all, "data")); one; one = y2_json_next(one)) {
        found_show s = {0};
        copy(s.title, sizeof(s.title), y2_json_text(one, "title"));
        copy(s.author, sizeof(s.author), y2_json_text(one, "author"));
        copy(s.url, sizeof(s.url), y2_json_text(one, "xmlURL"));
        copy(s.image, sizeof(s.image), y2_json_text(one, "imgURL"));
        copy(s.about, sizeof(s.about), y2_json_text(one, "description"));
        y2_xml_plain(s.about);
        add(f, &s);
    }
    bool answered = all != NULL;
    y2_json_free(all);
    return answered;
}
const char *directory_search(y2_program *p, const char *words, findings *f) {
    char *part = y2_url_text(words);
    f->count = 0;
    if (!part || strlen(part) > 900) { free(part); return "This is too long to search for."; }
    bool one = apple(p, part, f), other = fyyd(p, part, f);
    free(part);
    if (f->count) return NULL;
    return one || other ? "No podcast has this name. Try fewer words, or paste the address of its feed." : "No answer. Check your Wi-Fi.";
}
bool directory_link(y2_program *p, const char *link, char *url, size_t size) {
    const char *id = strstr(link, "podcasts.apple.com/") ? strstr(link, "/id") : NULL;
    char address[200];
    if (!id || !isdigit((unsigned char)id[3])) return false;
    snprintf(address, sizeof(address), "%s/lookup?id=%lld", host("https://itunes.apple.com"), atoll(id + 3));
    y2_json *all = ask(p, address);
    found_show s;
    of_apple(y2_json_first(y2_json_at(all, "results")), &s);
    y2_json_free(all);
    snprintf(url, size, "%s", s.url);
    return *s.url;
}
