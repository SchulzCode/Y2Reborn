/* ListenBrainz, both ways: the server's listens come in, the player's plays go out, and what both have is left
 * alone. Then covers that the player lacks are fetched from the Cover Art Archive. The user token is read from
 * listenbrainz.txt and goes to api.listenbrainz.org only. SPDX-License-Identifier: MIT */
#include "app.h"
#include "y2json.h"
#include "y2ui.h"
#include <time.h>
#include <unistd.h>

#define API "https://api.listenbrainz.org"
#define ARCHIVE "https://coverartarchive.org"
#define PAGE 500                       /* listens a request */
#define FIRST_PAGES 2                  /* the first sync takes the newest 1,000: the API is not for whole histories */
#define GAP_PAGES 20                   /* later ones take what is new */
#define MOST_REFUSED 20                /* more than this and something else is wrong */
#define BATCH 200                      /* plays a submission */
#define NEAR 30                        /* seconds: the same song this close is the same play */
#define EARLIEST 1033430400LL          /* ListenBrainz takes nothing from before October 2002 */

typedef struct {
    y2_program *p;
    char auth[128];
    const char *why;                   /* what stopped it, NULL while all is well */
    bool cancel, end;
} session;

bool sync_token(y2_program *p, char *token, size_t size) {
    static const char *const places[] = {"internal/listenbrainz.txt", "sd/listenbrainz.txt",
                                         "internal/listenbrainz.txt.txt"};
    for (int i = 0; i < 3; i++) {
        int fd = y2_open_file(p, places[i]);
        if (fd < 0) continue;
        char text[1024];
        ssize_t n = read(fd, text, sizeof(text) - 1);
        close(fd);
        if (n <= 0) continue;
        text[n] = 0;
        char *at = text;
        if (!strncmp(at, "\xEF\xBB\xBF", 3)) at += 3;
        /* the first run of 30 or more letters, digits and dashes outside a # line */
        while (*at) {
            if (*at == '#') { at += strcspn(at, "\n"); continue; }
            size_t len = strspn(at, "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ-");
            if (len >= 30 && len < size) {
                memcpy(token, at, len);
                token[len] = 0;
                return true;
            }
            at += len ? len : 1;
        }
    }
    return false;
}

/* The file "sync": when the last sync was, the newest listen it saw, and whose account it was. */
typedef struct { int64_t when, newest; char user[128]; } memory;
static memory recall(y2_program *p) {
    memory m = {0};
    char *text = y2_load(p, "sync", NULL);
    if (text) {
        long long when = 0, newest = 0;
        int used = 0;
        if (sscanf(text, "%lld %lld %n", &when, &newest, &used) >= 2) {
            m.when = when;
            m.newest = newest;
            snprintf(m.user, sizeof(m.user), "%.*s", (int)strcspn(text + used, "\n"), text + used);
        }
        free(text);
    }
    return m;
}
static void remember(y2_program *p, const memory *m) {
    char text[200];
    int n = snprintf(text, sizeof(text), "%lld %lld %s\n", (long long)m->when, (long long)m->newest, m->user);
    y2_save(p, "sync", text, (size_t)n);
}

void sync_status(y2_program *p, char *to, size_t size) {
    char token[80];
    if (!sync_token(p, token, sizeof(token))) {
        snprintf(to, size, "Put your user token in listenbrainz.txt first");
        return;
    }
    memory m = recall(p);
    if (!m.when) { snprintf(to, size, "Token found. Turn Wi-Fi on and press Select"); return; }
    int64_t ago = (int64_t)time(NULL) - m.when;
    if (ago < 120) snprintf(to, size, "%s  ·  synced just now", m.user);
    else if (ago < 7200) snprintf(to, size, "%s  ·  synced %lld min ago", m.user, (long long)(ago / 60));
    else if (ago < 172800) snprintf(to, size, "%s  ·  synced %lld hours ago", m.user, (long long)(ago / 3600));
    else snprintf(to, size, "%s  ·  synced %lld days ago", m.user, (long long)(ago / 86400));
}

/* Show how far it is, and see whether Back was pressed. false: stop. */
static bool going(session *s, const char *text, int part) {
    for (y2_event e = y2_wait(s->p, 0); e.kind != Y2_NOTHING; e = y2_wait(s->p, 0)) {
        if (e.kind == Y2_END) s->end = s->cancel = true;
        if (e.kind == Y2_PRESSED && e.button == Y2_BACK) s->cancel = true;
    }
    if (s->cancel) return false;
    y2_working(s->p, text, part);
    return true;
}

/* One request to the API; its answer as JSON, to free. NULL: `why` says what went wrong. */
static y2_json *ask(session *s, const char *url, const char *body, size_t length, int *status) {
    const char *const headers[] = {s->auth, "Content-Type: application/json", NULL};
    y2_ask with = {.headers = headers, .data = body, .size = length};
    for (int attempt = 0;; attempt++) {
        char *answer = NULL;
        size_t size;
        *status = y2_request(s->p, url, &with, &answer, &size);
        if (*status == 429 && attempt < 4) {          /* too many requests: wait and try again */
            free(answer);
            for (int i = 0; i < 50 + attempt * 50; i++) {
                if (!going(s, "ListenBrainz asks to wait …", -1)) return NULL;
                usleep(200000);
            }
            continue;
        }
        y2_json *all = *status == 200 ? y2_json_read(answer) : NULL;
        free(answer);
        if (all) return all;
        if (*status < 0) s->why = "No connection. Is Wi-Fi on?";
        else if (*status == 401) s->why = "ListenBrainz did not accept the token.";
        else if (*status == 429) s->why = "ListenBrainz is busy. Try again later.";
        else if (*status == 200) s->why = "ListenBrainz sent an answer that could not be read.";
        else s->why = "ListenBrainz answered with an error.";
        return NULL;
    }
}

/* ---- Coming in ---- */

typedef struct { play *list; int count, room; } listens;

static int64_t number(const y2_json *j, const char *path) {
    const char *text = y2_json_text(j, path);
    return *text ? strtoll(text, NULL, 10) : y2_json_number(j, path);
}
static const char *either(const y2_json *j, const char *first, const char *second) {
    const char *text = y2_json_text(j, first);
    return *text ? text : y2_json_text(j, second);
}

/* As history_add keeps it, so that a later sync finds it the same. */
static char *plain(const char *text) {
    char *c = xstrdup(text);
    for (unsigned char *at = (unsigned char *)c; *at; at++) if (*at < 32 || *at == 127) *at = ' ';
    return c;
}

/* The cover that `release` names: its own picture number when there is one. */
static char *cover_of(const char *release, const char *picture) {
    char web[96] = "";
    if (strlen(release) == 36) {
        if (*picture && strspn(picture, "0123456789") == strlen(picture) && strlen(picture) < 20 && strcmp(picture, "0"))
            snprintf(web, sizeof(web), "%s/%s", release, picture);
        else snprintf(web, sizeof(web), "%s", release);
    }
    return xstrdup(web);
}

/* One page of the answer. The oldest and newest times on it go to `low` and `high`. */
static int take(const y2_json *all, listens *in, int64_t *low, int64_t *high) {
    int n = 0;
    for (const y2_json *l = y2_json_first(y2_json_at(all, "payload.listens")); l; l = y2_json_next(l), n++) {
        const y2_json *m = y2_json_at(l, "track_metadata");
        int64_t ts = number(l, "listened_at");
        const char *artist = y2_json_text(m, "artist_name"), *title = y2_json_text(m, "track_name");
        if (ts <= 0) continue;
        if (!*low || ts < *low) *low = ts;
        if (ts > *high) *high = ts;
        if (!*artist || !*title) continue;
        int64_t seconds = number(m, "additional_info.duration_ms") / 1000;
        if (!seconds) seconds = number(m, "additional_info.duration");
        if (in->count == in->room) in->list = xalloc(in->list, (size_t)(in->room = in->room ? in->room * 2 : 512) * sizeof(play));
        in->list[in->count++] = (play){
            .ts = ts, .artist = plain(artist), .title = plain(title),
            .album = plain(y2_json_text(m, "release_name")),
            .duration = seconds > 0 && seconds <= 86400 ? (int)seconds : 0,
            .mbid = xstrdup(either(m, "mbid_mapping.recording_mbid", "additional_info.recording_mbid")),
            .web = *y2_json_text(m, "mbid_mapping.caa_release_mbid") ?
                   cover_of(y2_json_text(m, "mbid_mapping.caa_release_mbid"), y2_json_text(m, "mbid_mapping.caa_id")) :
                   cover_of(either(m, "mbid_mapping.release_mbid", "additional_info.release_mbid"), ""),
            .flags = P_ON_SERVER | P_REMOTE};
    }
    return n;
}

/* The newest listens, and on until they reach what the last sync saw. */
static bool pull(session *s, const char *user, int64_t seen, listens *in) {
    int64_t before = 0, high = 0;
    for (int page = 0; page < (seen ? GAP_PAGES : FIRST_PAGES); page++) {
        char url[600], text[64], *name = y2_url_text(user);
        if (!name) return false;
        if (before) snprintf(url, sizeof(url), API "/1/user/%s/listens?count=%d&max_ts=%lld", name, PAGE, (long long)before);
        else snprintf(url, sizeof(url), API "/1/user/%s/listens?count=%d", name, PAGE);
        free(name);
        snprintf(text, sizeof(text), "Getting your listens … %d", in->count);
        if (!going(s, text, -1)) return false;
        int status;
        y2_json *all = ask(s, url, NULL, 0, &status);
        if (!all) return false;
        int64_t low = 0;
        int n = take(all, in, &low, &high);
        y2_json_free(all);
        if (n < PAGE || !low || (seen && low <= seen)) break;
        /* one second on: others of the same second are not lost, and the merge drops what comes twice */
        int64_t next = low + 1;
        if (before && next >= before) next = before - 1;
        before = next;
    }
    return true;
}

/* ---- What both have ---- */

static int by_time(const void *a, const void *b) {
    const play *x = a, *y = b;
    return x->ts < y->ts ? -1 : x->ts > y->ts;
}
static bool same(const play *a, const play *b) {
    char x[256], y[256];
    fold(x, sizeof(x), a->title);
    fold(y, sizeof(y), b->title);
    if (strcmp(x, y)) return false;
    fold(x, sizeof(x), a->artist);
    fold(y, sizeof(y), b->artist);
    size_t i = strlen(x), j = strlen(y), n = i < j ? i : j;
    /* the log names the first of several artists */
    return !strcmp(x, y) || (n && !strncmp(x, y, n) && strchr(";,/& ", (i < j ? y : x)[n]));
}
static void learn(play *mine, const play *theirs) {
    mine->flags |= P_ON_SERVER;
    if (strlen(theirs->web) > (strchr(mine->web, '/') ? 999 : strlen(mine->web))) { free((char *)mine->web); mine->web = xstrdup(theirs->web); }
    if (!*mine->mbid && strlen(theirs->mbid) == 36) { free((char *)mine->mbid); mine->mbid = xstrdup(theirs->mbid); }
    if (!mine->duration) mine->duration = theirs->duration;
}

/* The number of listens that were new here. */
static int merge(history *h, listens *in) {
    int mine = h->count, added = 0;       /* h->plays[0..mine) is sorted, newest first */
    if (in->count) qsort(in->list, (size_t)in->count, sizeof(play), by_time);
    for (int i = 0; i < in->count; i++) {
        play *r = &in->list[i];
        if (r->ts <= h->hidden_before) continue;
        int low = 0, high = mine;         /* the first of mine that is not after r->ts + NEAR */
        while (low < high) {
            int mid = (low + high) / 2;
            if (h->plays[mid].ts > r->ts + NEAR) low = mid + 1; else high = mid;
        }
        bool had = false;
        for (int k = low; k < mine && h->plays[k].ts >= r->ts - NEAR; k++)
            if (same(&h->plays[k], r)) { learn(&h->plays[k], r); had = true; }
        /* and among those just added: two programs may have sent one play */
        for (int k = h->count - 1; !had && k >= mine && h->plays[k].ts >= r->ts - NEAR; k--)
            had = same(&h->plays[k], r);
        if (had) continue;
        history_add(h, r);
        added++;
    }
    return added;
}

/* ---- Going out ---- */

/* A JSON text: escaped, cut at `most` bytes, and damaged UTF-8 replaced, which the server would refuse. */
static void quoted(FILE *f, const char *text) {
    const unsigned char *s = (const unsigned char *)text;
    int most = 1000;
    fputc('"', f);
    while (*s && most > 0) {
        int n = *s < 0x80 ? 1 : *s >= 0xC2 && *s <= 0xDF ? 2 : (*s & 0xF0) == 0xE0 ? 3 : *s >= 0xF0 && *s <= 0xF4 ? 4 : 0;
        for (int i = 1; i < n; i++) if ((s[i] & 0xC0) != 0x80) n = 0;
        if (n == 3 && ((*s == 0xE0 && s[1] < 0xA0) || (*s == 0xED && s[1] > 0x9F))) n = 0;
        if (n == 4 && ((*s == 0xF0 && s[1] < 0x90) || (*s == 0xF4 && s[1] > 0x8F))) n = 0;
        if (!n) { fputs("\xEF\xBF\xBD", f); s++; most -= 3; continue; }
        if (*s == '"' || *s == '\\') fprintf(f, "\\%c", *s);
        else if (*s < 32) fprintf(f, "\\u%04x", *s);
        else fwrite(s, 1, (size_t)n, f);
        s += n;
        most -= n;
    }
    fputc('"', f);
}

static void put_listen(FILE *f, const play *p) {
    fprintf(f, "{\"listened_at\":%lld,\"track_metadata\":{\"artist_name\":", (long long)p->ts);
    quoted(f, p->artist);
    fputs(",\"track_name\":", f);
    quoted(f, p->title);
    if (*p->album) { fputs(",\"release_name\":", f); quoted(f, p->album); }
    fputs(",\"additional_info\":{\"media_player\":\"Y2Reborn\",\"submission_client\":\"History for Y2\","
          "\"submission_client_version\":\"4\"", f);
    if (p->duration) fprintf(f, ",\"duration_ms\":%lld", (long long)p->duration * 1000);
    if (p->track) fprintf(f, ",\"tracknumber\":%d", p->track);
    if (*p->mbid) fprintf(f, ",\"recording_mbid\":\"%s\"", p->mbid);
    fputs("}}}", f);
}

typedef struct { int sent, refused, total; } outcome;

/* Send plays[which[0..n)]; a batch with a bad one in it is halved until that one is alone. */
static bool submit(session *s, history *h, const int *which, int n, outcome *o) {
    char *body = NULL, text[64];
    size_t size = 0;
    FILE *f = open_memstream(&body, &size);
    if (!f) return false;
    fputs("{\"listen_type\":\"import\",\"payload\":[", f);
    for (int i = 0; i < n; i++) {
        if (i) fputc(',', f);
        put_listen(f, &h->plays[which[i]]);
    }
    fputs("]}", f);
    if (fclose(f)) { free(body); return false; }
    snprintf(text, sizeof(text), "Sending plays … %d of %d", o->sent + o->refused, o->total);
    if (!going(s, text, (o->sent + o->refused) * 100 / o->total)) { free(body); return false; }
    int status;
    y2_json *all = ask(s, API "/1/submit-listens", body, size, &status);
    free(body);
    if (all) {
        y2_json_free(all);
        for (int i = 0; i < n; i++) h->plays[which[i]].flags |= P_ON_SERVER;
        o->sent += n;
        return true;
    }
    if (status != 400 && status != 413) return false;
    s->why = NULL;
    if (n == 1) {                      /* it would be refused every time */
        h->plays[which[0]].flags |= P_ON_SERVER;
        if (++o->refused <= MOST_REFUSED) return true;
        s->why = "ListenBrainz refuses these plays.";
        return false;
    }
    return submit(s, h, which, n / 2, o) && submit(s, h, which + n / 2, n - n / 2, o);
}

static bool push(session *s, history *h, outcome *o) {
    int *which = xalloc(NULL, (size_t)(h->count ? h->count : 1) * sizeof(int));
    int64_t now = (int64_t)time(NULL);
    for (int i = 0; i < h->count; i++) {
        const play *p = &h->plays[i];
        /* a clock that is far ahead gives times that cannot be */
        if (!(p->flags & (P_ON_SERVER | P_REMOTE)) && p->ts >= EARLIEST && p->ts <= now + 86400) which[o->total++] = i;
    }
    bool good = true;
    for (int at = 0; good && at < o->total; at += BATCH) {
        int n = o->total - at < BATCH ? o->total - at : BATCH;
        good = submit(s, h, which + at, n, o);
        history_save(s->p, h);         /* kept after each: a broken connection loses nothing (order is unchanged) */
    }
    free(which);
    return good;
}

/* ---- Covers ---- */

#define LOOKUPS 150                    /* records asked about in one sync */

/* 1: fetched, 0: the archive has none, -1: it did not answer. */
static int fetch_cover(session *s, int record, const char *web) {
    char url[200], *data = NULL;
    size_t size = 0;
    if (strchr(web, '/')) snprintf(url, sizeof(url), ARCHIVE "/release/%s-250.jpg", web);
    else snprintf(url, sizeof(url), ARCHIVE "/release/%s/front-250", web);
    int status = y2_fetch(s->p, url, &data, &size), result = -1;
    if (status == 200 && size) { art_web_store(record, data, size); result = 1; }
    else if (status == 404 || status == 400) { art_web_store(record, "", 0); result = 0; }
    free(data);
    return result;
}

/* A listen ListenBrainz has not matched for us yet, or an old one: ask which release it is.
 * The answer is to free; "" when there is none; NULL when asking failed. */
static char *look_up(session *s, const group *g) {
    char *artist = y2_url_text(g->artist), *title = y2_url_text(g->title), *album = y2_url_text(g->album);
    char url[4096], *web = NULL;
    if (artist && title && album &&
        (size_t)snprintf(url, sizeof(url), API "/1/metadata/lookup/?artist_name=%s&recording_name=%s%s%s&metadata=true&inc=release",
                         artist, title, *album ? "&release_name=" : "", album) < sizeof(url)) {
        int status;
        y2_json *all = ask(s, url, NULL, 0, &status);
        if (all) {
            const char *release = either(all, "metadata.release.caa_release_mbid", "release.caa_release_mbid");
            const char *picture = either(all, "metadata.release.caa_id", "release.caa_id");
            web = *release ? cover_of(release, picture) : cover_of(y2_json_text(all, "release_mbid"), "");
            y2_json_free(all);
        } else if (status == 400) {          /* names it will not take */
            s->why = NULL;
            web = xstrdup("");
        }
    } else web = xstrdup("");
    free(artist); free(title); free(album);
    return web;
}

typedef struct { int got, none; bool down; } covered;

static covered covers(session *s, history *h) {
    covered c = {0};
    art_start(s->p, h->groups, h->group_count);
    /* first let the player's own music be looked through: only what it lacks is fetched */
    int read;
    while (art_busy(&read) && read >= 0) {
        char text[64];
        snprintf(text, sizeof(text), "Looking for your own covers … %d", read);
        if (!going(s, text, -1)) return c;
        usleep(100000);
    }
    int failed = 0, asked = 0;
    bool learned = false;
    for (int i = 0; i < h->group_count; i++) {
        if (failed >= 3) { c.down = true; break; }
        int state = 0;                 /* a picture of your own comes first */
        for (int wait = 0; wait < 500 && !(state = art_state(i)); wait++) usleep(10000);
        if (state != 2) continue;
        char text[64];
        snprintf(text, sizeof(text), "Getting covers … %d", c.got);
        if (!going(s, text, i * 100 / h->group_count)) break;
        const group *g = &h->groups[i];
        if (art_web_wanted(i)) {
            int result = fetch_cover(s, i, g->web);
            if (result < 0) { failed++; continue; }
            failed = 0;
            if (result) { c.got++; continue; }
        }
        if (asked >= LOOKUPS) { c.none++; continue; }
        asked++;
        char *web = look_up(s, g);
        if (!web) {                      /* the API did not answer: leave the rest for another time */
            s->why = NULL;
            c.down = true;
            break;
        }
        int result = 0;
        if (*web && strcmp(web, g->web)) {
            art_web_set(i, web);
            for (int k = 0; k < h->count; k++) {
                if (h->plays[k].record != i) continue;
                free((char *)h->plays[k].web);
                h->plays[k].web = xstrdup(web);
                learned = true;
            }
            if (art_web_wanted(i)) result = fetch_cover(s, i, web);
        }
        free(web);
        if (result > 0) { c.got++; failed = 0; }
        else if (result < 0) failed++;
        else c.none++;
    }
    if (learned) history_save(s->p, h);    /* last: the records' numbers stay as they are */
    return c;
}

/* ---- The whole of it ---- */

static void say(sync_report *r, const char *title, const char *a, const char *b, const char *c) {
    snprintf(r->title, sizeof(r->title), "%s", title);
    snprintf(r->line[0], sizeof(r->line[0]), "%s", a);
    snprintf(r->line[1], sizeof(r->line[1]), "%s", b);
    snprintf(r->line[2], sizeof(r->line[2]), "%s", c);
}

void sync_run(y2_program *p, history *h, int offset_minutes, sync_report *r) {
    memset(r, 0, sizeof(*r));
    session s = {.p = p};
    art_stop();
    char token[80];
    if (!sync_token(p, token, sizeof(token))) {
        say(r, "No token yet", "Save your ListenBrainz user token as", "listenbrainz.txt in Internal Storage.",
            "It is on listenbrainz.org/settings");
        return;
    }
    snprintf(s.auth, sizeof(s.auth), "Authorization: Token %s", token);

    listens in = {0};
    outcome out = {0};
    int added = 0, status;
    covered got = {0};
    memory m = recall(p);
    if (going(&s, "Connecting to ListenBrainz …", -1)) {
        y2_json *who = ask(&s, API "/1/validate-token", NULL, 0, &status);
        const char *user = y2_json_text(who, "user_name");
        if (who && !*user) s.why = "ListenBrainz did not accept the token.";
        else if (who) {
            if (strcmp(user, m.user)) {       /* another account has none of these yet */
                if (*m.user) for (int i = 0; i < h->count; i++)
                    if (!(h->plays[i].flags & P_REMOTE)) h->plays[i].flags = 0;
                m = (memory){0};
                snprintf(m.user, sizeof(m.user), "%s", user);
            }
            if (pull(&s, m.user, m.newest, &in)) {
                int64_t newest = m.newest;
                for (int i = 0; i < in.count; i++) if (in.list[i].ts > newest) newest = in.list[i].ts;
                added = merge(h, &in);
                history_save(p, h);
                m.newest = newest;
                m.when = (int64_t)time(NULL);
                remember(p, &m);
                push(&s, h, &out);
            }
        }
        y2_json_free(who);
    }
    for (int i = 0; i < in.count; i++) {
        free((char *)in.list[i].artist); free((char *)in.list[i].album); free((char *)in.list[i].title);
        free((char *)in.list[i].mbid); free((char *)in.list[i].web);
    }
    free(in.list);

    bool synced = !s.why && !s.cancel;
    if (synced) {
        history_load(p, h, offset_minutes);        /* to find the records */
        got = covers(&s, h);
        art_stop();
    }
    char a[128], b[128], c[128] = "";
    snprintf(a, sizeof(a), "%d new from ListenBrainz", added);
    if (out.refused) snprintf(b, sizeof(b), "%d sent, %d refused by the server", out.sent, out.refused);
    else snprintf(b, sizeof(b), "%d sent to ListenBrainz", out.sent);
    if (synced) {
        int n = snprintf(c, sizeof(c), "%d new cover%s", got.got, got.got == 1 ? "" : "s");
        if (got.down) snprintf(c + n, sizeof(c) - (size_t)n, ", cover server not answering");
        else if (got.none) snprintf(c + n, sizeof(c) - (size_t)n, ", %d without one", got.none);
        if (s.cancel) snprintf(c + strlen(c), sizeof(c) - strlen(c), " (stopped)");
    }
    r->ok = synced;
    r->end = s.end;
    if (synced) say(r, "Synced", a, b, c);
    else say(r, s.cancel ? "Sync stopped" : "Sync failed", s.cancel ? a : s.why, s.cancel ? b : a, s.cancel ? "" : b);
}
