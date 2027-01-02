/* Reading a feed as it comes: some are over 20 MB, and the newest episodes stand at their beginning. SPDX-License-Identifier: MIT */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "feed.h"
#include "y2xml.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ABOUT 900                    /* bytes of a description that are kept */

/* ---- Words of a feed ---- */

static int64_t days(int year, int month, int day) {          /* since 1970 */
    year -= month <= 2;
    int64_t era = (year >= 0 ? year : year - 399) / 400, of_era = year - era * 400;
    return era * 146097 + of_era * 365 + of_era / 4 - of_era / 100 + (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1 - 719468;
}
static int zone(const char *text) {  /* seconds */
    static const struct { const char *name; int hours; } zones[] = {{"EST", -5}, {"EDT", -4}, {"CST", -6}, {"CDT", -5}, {"MST", -7}, {"MDT", -6},
                                                                   {"PST", -8}, {"PDT", -7}, {"CET", 1}, {"CEST", 2}, {"BST", 1}};
    int number = 0;
    if ((*text == '+' || *text == '-') && sscanf(text + 1, "%4d", &number) == 1) return (*text == '-' ? -1 : 1) * (number / 100 * 3600 + number % 100 * 60);
    for (size_t i = 0; i < sizeof(zones) / sizeof(*zones); i++) if (!strcmp(text, zones[i].name)) return zones[i].hours * 3600;
    return 0;
}
int64_t feed_time(const char *text, char day_text[11]) {
    static const char months[] = "janfebmaraprmayjunjulaugsepoctnovdec";
    int year, month = 0, day, hour = 0, minute = 0, second = 0;
    char word[12] = "";
    const char *last = strrchr(text, ' ');
    *day_text = 0;
    text += strcspn(text, "0123456789");
    if (sscanf(text, "%d %11[A-Za-z] %d %d:%d:%d", &day, word, &year, &hour, &minute, &second) >= 3) {
        for (int i = 0; i < 12; i++) if (!strncasecmp(word, months + 3 * i, 3)) month = i + 1;
    } else if (sscanf(text, "%4d-%2d-%2d%*c%d:%d:%d", &year, &month, &day, &hour, &minute, &second) < 3) return 0;
    if (year < 100) year += year < 70 ? 2000 : 1900;
    if (year < 1990 || year > 2099 || month < 1 || month > 12 || day < 1 || day > 31) return 0;
    snprintf(day_text, 11, "%04d-%02d-%02d", year % 10000, month % 100, day % 100);
    return days(year, month, day) * 86400 + hour * 3600 + minute * 60 + second - (last ? zone(last + 1) : 0);
}
int feed_seconds(const char *text) {
    int part[3], count = sscanf(text, "%d:%d:%d", &part[0], &part[1], &part[2]), sum = 0;
    for (int i = 0; i < count; i++) {
        if (part[i] < 0 || part[i] > 1000000) return 0;
        sum = sum * 60 + part[i];
    }
    return sum > 0 && sum < 360000 ? sum : 0;
}
static void set_id(episode *e, const char *text) {
    uint64_t sum = 14695981039346656037u;
    for (; *text; text++) sum = (sum ^ (unsigned char)*text) * 1099511628211u;
    snprintf(e->id, sizeof(e->id), "%016llx", (unsigned long long)sum);
}
/* `mp3` for the kind of a file; "" for what is no sound, and `video` is set for films. */
static const char *kind_of(const char *type, const char *url, bool *video) {
    static const char *const types[][2] = {{"audio/mpeg", "mp3"}, {"audio/mp3", "mp3"}, {"audio/x-m4a", "m4a"}, {"audio/m4a", "m4a"}, {"audio/mp4", "m4a"},
        {"audio/aac", "aac"}, {"audio/x-aac", "aac"}, {"audio/aacp", "aac"}, {"audio/ogg", "ogg"}, {"audio/opus", "opus"}, {"application/ogg", "ogg"},
        {"audio/flac", "flac"}, {"audio/x-flac", "flac"}, {"audio/wav", "wav"}, {"audio/x-wav", "wav"}};
    static const char *const endings[] = {"mp3", "m4a", "m4b", "aac", "ogg", "opus", "flac", "wav"};
    size_t length = strcspn(url, "?#");
    const char *dot = memrchr(url, '.', length);
    *video = !strncasecmp(type, "video/", 6);
    if (*video) return "";
    /* Many say audio/mpeg of everything, so the ending comes first. */
    for (size_t i = 0; dot && i < sizeof(endings) / sizeof(*endings); i++)
        if ((size_t)(url + length - dot - 1) == strlen(endings[i]) && !strncasecmp(dot + 1, endings[i], strlen(endings[i]))) return endings[i];
    for (size_t i = 0; i < sizeof(types) / sizeof(*types); i++) if (!strcasecmp(type, types[i][0])) return types[i][1];
    *video = dot && (!strncasecmp(dot, ".mp4", 4) || !strncasecmp(dot, ".m4v", 4) || !strncasecmp(dot, ".mov", 4));
    return *video || (*type && strncasecmp(type, "audio/", 6) && strcasecmp(type, "application/octet-stream")) ? "" : "mp3";
}

/* ---- What was read so far ---- */

typedef struct {
    feed *to;
    y2_xml *xml;
    bool (*go_on)(void *with);
    void *with;
    bool is_feed, in_item, in_image, damaged, stopped, no_memory;
    episode now;
    char *long_about;                /* when there is no short one */
    int read;                        /* episodes, also those that were too old */
    int64_t first, last;             /* when the first and the last one read came out */
} reader;

static char *copy(const char *text, size_t most) {
    size_t length = strnlen(text, most);
    while (length && length == most && ((unsigned char)text[length] & 0xC0) == 0x80) length--;
    char *out = strndup(text, length);
    for (char *c = out; c && *c; c++) if ((unsigned char)*c < 32) *c = ' ';
    return out;
}
static void set(reader *r, char **to, const char *text, size_t most) {
    free(*to);
    *to = copy(text, most);
    if (!*to) r->no_memory = true;
}
/* Once: what comes first counts. */
static void set_plain(reader *r, char **to, const char *text, size_t most) {
    if ((*to && **to) || !*text) return;
    char *plain = strdup(text);
    if (!plain) { r->no_memory = true; return; }
    y2_xml_plain(plain);
    y2_xml_plain(plain);                 /* some hide HTML in HTML */
    set(r, to, plain, most);
    free(plain);
}
void episode_free(episode *e) {
    free(e->title); free(e->about); free(e->url); free(e->file);
    *e = (episode){0};
}
void feed_free(feed *f) {
    free(f->title); free(f->author); free(f->about); free(f->image); free(f->other);
    for (int i = 0; i < f->count; i++) episode_free(&f->all[i]);
    free(f->all);
    *f = (feed){0};
}

/* ---- Episodes ---- */

/* Into its place, the newest first; those without a time stay as the feed has them. The oldest leaves when there are too many. */
static void keep(reader *r) {
    feed *f = r->to;
    int place = f->count;
    while (place && r->now.at && f->all[place - 1].at && f->all[place - 1].at < r->now.at) place--;
    if (place == NEWEST) { episode_free(&r->now); return; }
    if (f->count == NEWEST) episode_free(&f->all[--f->count]);
    memmove(&f->all[place + 1], &f->all[place], (size_t)(f->count - place) * sizeof(episode));
    f->all[place] = r->now;
    f->count++;
    r->now = (episode){0};
}
static void end_item(reader *r) {
    episode *e = &r->now;
    r->in_item = false;
    if (!e->url || !*e->kind) { episode_free(e); free(r->long_about); r->long_about = NULL; return; }
    if (!e->title || !*e->title) set(r, &e->title, *e->day ? e->day : "Episode", 200);
    if (!e->about || !*e->about) { free(e->about); e->about = r->long_about ? r->long_about : strdup(""); r->long_about = NULL; }
    free(r->long_about);
    r->long_about = NULL;
    if (!*e->id) set_id(e, e->url);
    if (!e->about || !e->title) { r->no_memory = true; episode_free(e); return; }
    if (!r->read++) r->first = e->at;
    r->last = e->at;
    keep(r);
}
/* All the newest were read. A few feeds begin with the oldest: those are read to their end. */
static bool enough(const reader *r) { return (!r->is_feed && *r->to->other) || (r->read >= NEWEST && r->first >= r->last); }

/* ---- Tags ---- */

static void enclosure(reader *r, const y2_xml *x) {
    bool video;
    char type[60];
    snprintf(type, sizeof(type), "%s", y2_xml_attribute(x, "type"));
    int64_t size = atoll(y2_xml_attribute(x, "length"));
    const char *url = y2_xml_attribute(x, "url"), *kind;
    url += strspn(url, " \t\r\n");
    if (r->now.url || strncasecmp(url, "http", 4)) return;
    kind = kind_of(type, url, &video);
    if (video) r->to->videos++;
    if (!*kind) return;
    set(r, &r->now.url, url, 2000);
    for (char *c = r->now.url; c && *c; c++) if (*c == ' ') *c = '+';
    snprintf(r->now.kind, sizeof(r->now.kind), "%s", kind);
    r->now.size = size > 100000 ? size : 0;      /* some write 0 or 1, or the seconds */
}
static void opened(void *with, const char *name, const y2_xml *x) {
    reader *r = with;
    if (!strcmp(name, "rss") || !strcmp(name, "channel")) r->is_feed = true;
    else if (!strcmp(name, "item")) { r->in_item = true; episode_free(&r->now); }
    else if (!strcmp(name, "image")) r->in_image = !r->in_item;
    else if (!strcmp(name, "itunes:image") && !r->in_item && *y2_xml_attribute(x, "href")) set(r, &r->to->image, y2_xml_attribute(x, "href"), 2000);
    else if (!strcmp(name, "enclosure") && r->in_item) enclosure(r, x);
    else if (!strcasecmp(name, "link") && !r->is_feed && !*r->to->other && !strcasecmp(y2_xml_attribute(x, "type"), "application/rss+xml"))
        set(r, &r->to->other, y2_xml_attribute(x, "href"), 2000);
}
static void closed_in_item(reader *r, const char *name, const char *text) {
    episode *e = &r->now;
    if (!strcmp(name, "item")) end_item(r);
    else if (!strcmp(name, "title")) set_plain(r, &e->title, text, 200);
    else if (!strcmp(name, "guid")) { if (*text) set_id(e, text); }
    else if (!strcmp(name, "pubDate")) e->at = feed_time(text, e->day);
    else if (!strcmp(name, "itunes:duration")) e->seconds = feed_seconds(text);
    else if (!strcmp(name, "description")) set_plain(r, &e->about, text, ABOUT);
    else if (!strcmp(name, "itunes:summary") || !strcmp(name, "content:encoded")) set_plain(r, &r->long_about, text, ABOUT);
}
static void closed(void *with, const char *name, const char *text) {
    reader *r = with;
    feed *f = r->to;
    if (r->in_item) { closed_in_item(r, name, text); return; }
    if (!strcmp(name, "image")) r->in_image = false;
    else if (r->in_image) { if (!strcmp(name, "url") && !*f->image) set(r, &f->image, text + strspn(text, " \t\r\n"), 2000); }
    else if (!r->is_feed) return;
    else if (!strcmp(name, "title")) set_plain(r, &f->title, text, 119);
    else if (!strcmp(name, "itunes:author")) set_plain(r, &f->author, text, 99);
    else if (!strcmp(name, "description") || !strcmp(name, "itunes:summary")) set_plain(r, &f->about, text, ABOUT);
}

/* ---- Reading ---- */

static bool take(void *with, const char *data, size_t size) {
    reader *r = with;
    if (r->go_on && !r->go_on(r->with)) { r->stopped = true; return false; }
    if (!y2_xml_read(r->xml, data, size)) { r->damaged = true; return false; }
    return !r->no_memory && !enough(r);
}
static const char *what_came(const reader *r, int status) {
    if (r->stopped) return "";
    if (r->no_memory) return "The player has no memory left for this.";
    if (status == 404 || status == 410) return "This podcast is no longer at this address.";
    if (status == 401 || status == 403) return "This podcast is only for its members. Paste the address they gave you.";
    if (status >= 300) return "The podcast's server has a problem. Try again later.";
    /* Cut off in the middle: what came is good, but the newest may be missing when it begins with the oldest. */
    if (status < 0 && !r->to->count) return errno == EACCES ? "This app doesn't have permission." : "No answer. Check your Wi-Fi, and the address.";
    if (status < 0) return "The connection broke.";
    if (*r->to->other && !r->to->count) return NULL;
    if (r->damaged || !r->is_feed) return "There is no podcast at this address.";
    if (!r->to->count) return r->to->videos ? "This podcast has only videos. This app loads sound." : "This podcast has no episodes yet.";
    return NULL;
}
const char *feed_read(y2_program *p, const char *url, bool (*go_on)(void *with), void *with, feed *f) {
    reader r = {.to = f, .go_on = go_on, .with = with};
    *f = (feed){.title = strdup(""), .author = strdup(""), .about = strdup(""), .image = strdup(""), .other = strdup(""),
                .all = calloc(NEWEST + 1, sizeof(episode))};
    r.xml = y2_xml_start(&(y2_xml_reader){opened, closed, &r});
    r.no_memory = !f->title || !f->author || !f->about || !f->image || !f->other || !f->all || !r.xml;
    int status = r.no_memory ? 200 : y2_fetch_pieces(p, url, take, &r);
    const char *problem = what_came(&r, status);
    episode_free(&r.now);
    free(r.long_about);
    y2_xml_free(r.xml);
    if (problem) feed_free(f);
    return problem;
}
