/* Listening History for Y2Linux: what .scrobbler.log knows, in Reborn's look, with your own covers.
 * SPDX-License-Identifier: MIT */
#include "app.h"
#include "y2ui.h"
#include <math.h>
#include <time.h>

/* Reborn's colours (reborn-ui/src/theme.rs), 0xAARRGGBB. */
#define BG     0x06070Au
#define TEXT   0xFFF6F6F8u
#define MUTED  0xFFB4B8C2u
#define DIM    0xFF989CA8u
#define ACCENT 0x6EA0FFu
#define GLASS  0x24FFFFFFu
#define FAINT  0x10FFFFFFu
#define OPAQUE 0xFF000000u

enum { HOME, RECENT, ALBUMS, ARTISTS, SONGS, ALBUM, ARTIST, SONG, STATS, SETTINGS };
enum { R_DAY, R_PLAY, R_RANK, R_SETTING };
enum { BY_ALBUM, BY_ARTIST, BY_SONG };
enum { S_SYNC, S_TOP, S_ZONE, S_CLOCK, S_COVERS, S_CLEAR, S_COUNT };
/* How many places the top lists show; 0: all of them. */
static const int limits[] = {10, 25, 50, 75, 100, 200, 0};
#define LIMITS ((int)(sizeof(limits) / sizeof(*limits)))
static const char *const period_names[] = {"7 Days", "30 Days", "Year", "All Time"};
static const int period_days[] = {7, 30, 365, 0};

typedef struct { uint8_t kind; int ref, extra, y, h; } row;
typedef struct { uint64_t key; int first, count, seconds; int64_t oldest; bool several; } ranked;
typedef struct { int kind, sel, id; float scroll, glide; bool placed; } view;

static y2_program *app;
static history plays;
static view stack[8];
static int depth;
static row *rows;
static int row_count, row_room, content;
static ranked *top;
static int top_count;
static int period = 3, offset_minutes = -420, clock24 = 1, stats_page;
static bool dirty = true, editing_zone, asking, answer_clear, moving, reporting, quitting;
static sync_report report;
static int limit = 50;
static char sync_line[128];
static float flow, home_glide, fade = 1, page_slide;
static uint32_t previous[W * H], wash[W * H];
static uint32_t wash_colour = 1;
static float dt = .016f;
static unsigned generation;          /* counts the rebuilds: what was summed before is old */

/* ---- Time ---- */

static int day_of(int64_t ts) {
    int64_t local = ts + offset_minutes * 60;
    return (int)(local >= 0 ? local / 86400 : -((-local + 86399) / 86400));
}
static int today(void) { return day_of((int64_t)time(NULL)); }
static void parts(int64_t ts, struct tm *tm) {
    time_t t = (time_t)(ts + offset_minutes * 60);
    gmtime_r(&t, tm);
}
static void clock_text(int64_t ts, char *to, size_t size) {
    struct tm tm;
    parts(ts, &tm);
    if (clock24) snprintf(to, size, "%02d:%02d", tm.tm_hour, tm.tm_min);
    else snprintf(to, size, "%d:%02d %s", (tm.tm_hour + 11) % 12 + 1, tm.tm_min, tm.tm_hour < 12 ? "AM" : "PM");
}
static void day_text(int day, char *to, size_t size, bool upper) {
    static const char *const week[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    static const char *const month[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    time_t t = (time_t)day * 86400, now = (time_t)today() * 86400;
    struct tm tm, n;
    gmtime_r(&t, &tm);
    gmtime_r(&now, &n);
    int ago = today() - day;
    if (ago == 0) snprintf(to, size, "Today");
    else if (ago == 1) snprintf(to, size, "Yesterday");
    else if (tm.tm_year == n.tm_year) snprintf(to, size, "%s %d %s", week[tm.tm_wday], tm.tm_mday, month[tm.tm_mon]);
    else snprintf(to, size, "%d %s %d", tm.tm_mday, month[tm.tm_mon], tm.tm_year + 1900);
    for (; upper && *to; to++) if (*to >= 'a' && *to <= 'z') *to -= 32;
}
static void span_text(int64_t seconds, char *to, size_t size) {
    if (seconds >= 3600) snprintf(to, size, "%lld h %lld min", (long long)(seconds / 3600), (long long)(seconds / 60 % 60));
    else snprintf(to, size, "%lld min", (long long)(seconds / 60));
}
static const char *count_text(int n, const char *one, const char *many) {
    static char text[4][48];
    static int turn;
    char *t = text[turn++ & 3];
    snprintf(t, 48, "%d %s", n, n == 1 ? one : many);
    return t;
}

/* ---- Rankings ---- */

static uint64_t key_of(int by, const play *p) {
    if (by == BY_ARTIST) return (uint64_t)p->performer;
    if (by == BY_SONG) return (uint64_t)p->song;
    /* One album with several artists is one, when its songs lie in one folder of their own. */
    uint64_t folder = art_folder(p->record);
    if (!folder) return (uint64_t)p->record;
    char album[256];
    fold(album, sizeof(album), p->album);
    return folder ^ hash_str(album);
}
static int by_key(const void *a, const void *b) {
    const ranked *x = a, *y = b;
    if (x->key != y->key) return x->key < y->key ? -1 : 1;
    return x->first - y->first;
}
static int by_count(const void *a, const void *b) {
    const ranked *x = a, *y = b;
    return x->count != y->count ? y->count - x->count : x->first - y->first;    /* newer first */
}
/* Count the plays `keep` lets through, grouped; the most played first. The caller frees. */
static ranked *rank(int by, int days, int only_by, uint64_t only, int *found) {
    ranked *all = xalloc(NULL, (size_t)plays.count * sizeof(*all));
    int n = 0, since = days ? today() - days + 1 : -1000000;
    /* The folder of each record is asked once, not once a play. */
    uint64_t *album_key = NULL;
    if (by == BY_ALBUM || only_by == BY_ALBUM) {
        album_key = xalloc(NULL, (size_t)plays.group_count * sizeof(*album_key));
        memset(album_key, 0, (size_t)plays.group_count * sizeof(*album_key));
        for (int i = 0; i < plays.count; i++)
            if (!album_key[plays.plays[i].record]) album_key[plays.plays[i].record] = key_of(BY_ALBUM, &plays.plays[i]) + 1;
    }
#define KEY(k, p) ((k) == BY_ALBUM ? album_key[(p)->record] - 1 : key_of(k, p))
    for (int i = 0; i < plays.count; i++) {
        const play *p = &plays.plays[i];
        if (day_of(p->ts) < since) continue;
        if (by == BY_ALBUM && !*p->album) continue;
        if (only_by >= 0 && KEY(only_by, p) != only) continue;
        all[n++] = (ranked){KEY(by, p), i, 1, p->duration, p->ts, false};
    }
#undef KEY
    free(album_key);
    qsort(all, (size_t)n, sizeof(*all), by_key);
    int out = 0;
    for (int i = 0; i < n; i++) {
        if (out && all[out - 1].key == all[i].key) {
            all[out - 1].count++;
            if (plays.plays[all[i].first].performer != plays.plays[all[out - 1].first].performer) all[out - 1].several = true;
            all[out - 1].seconds += all[i].seconds;
            if (all[i].oldest < all[out - 1].oldest) all[out - 1].oldest = all[i].oldest;
        } else all[out++] = all[i];
    }
    qsort(all, (size_t)out, sizeof(*all), by_count);
    *found = out;
    return all;
}

/* The top lists end at the chosen place. */
static void shorten(int *count) { if (limit && *count > limit) *count = limit; }

/* What the home screen shows beside its menu. */
static struct { int record[3]; int count[3]; int today, best; } home;
static void sum_home(void) {
    for (int by = 0; by < 3; by++) {
        int n;
        ranked *r = rank(by, 0, -1, 0, &n);
        home.record[by] = n ? plays.plays[r[0].first].record : -1;
        home.count[by] = n ? r[0].count : 0;
        free(r);
    }
    home.today = home.best = 0;
    for (int i = 0, run = 0; i < plays.count; i++) {
        int day = day_of(plays.plays[i].ts);
        run = i && day == day_of(plays.plays[i - 1].ts) ? run + 1 : 1;
        if (day == today()) home.today++;
        if (run > home.best) home.best = run;
    }
}

/* ---- The rows of the page in front ---- */

static void add_row(int kind, int ref, int extra, int height) {
    if (row_count == row_room) rows = xalloc(rows, (size_t)(row_room = row_room ? row_room * 2 : 256) * sizeof(*rows));
    rows[row_count++] = (row){(uint8_t)kind, ref, extra, content, height};
    content += height;
}
static bool is_detail(int kind) { return kind == ALBUM || kind == ARTIST || kind == SONG; }

static void build(void) {
    view *v = &stack[depth];
    dirty = false;
    generation++;
    row_count = content = 0;
    uint64_t in_front = v->kind == ALBUMS && v->placed && v->sel < top_count ? top[v->sel].key : 0;
    free(top);
    top = NULL;
    top_count = 0;
    if (v->kind == HOME || v->kind == STATS) sum_home();    /* three rankings: only where shown */
    if (v->kind == RECENT) {
        /* today and the six days before; older plays stay in the history */
        for (int i = 0, since = today() - 6; i < plays.count && day_of(plays.plays[i].ts) >= since;) {
            int day = day_of(plays.plays[i].ts), end = i;
            while (end < plays.count && day_of(plays.plays[end].ts) == day) end++;
            add_row(R_DAY, day, end - i, 30);
            for (; i < end; i++) add_row(R_PLAY, i, 0, 53);
        }
    } else if (v->kind == ALBUMS) {
        top = rank(BY_ALBUM, period_days[period], -1, 0, &top_count);
        shorten(&top_count);
        for (int i = 0; in_front && i < top_count; i++)
            if (top[i].key == in_front) { flow += i - v->sel; v->sel = i; break; }
    } else if (v->kind == ARTISTS || v->kind == SONGS) {
        top = rank(v->kind == ARTISTS ? BY_ARTIST : BY_SONG, period_days[period], -1, 0, &top_count);
        shorten(&top_count);
        for (int i = 0; i < top_count; i++) add_row(R_RANK, i, 0, 53);
    } else if (is_detail(v->kind)) {
        /* `id` is one of its plays: the same however the rankings change. */
        int by = v->kind == ALBUM ? BY_ALBUM : v->kind == ARTIST ? BY_ARTIST : BY_SONG;
        uint64_t key = key_of(by, &plays.plays[v->id]);
        content = 156;
        if (v->kind == SONG) {
            for (int i = 0; i < plays.count; i++)
                if (plays.plays[i].song == plays.plays[v->id].song) add_row(R_PLAY, i, 1, 40);
        } else {
            top = rank(BY_SONG, 0, by, key, &top_count);
            for (int i = 0; i < top_count; i++) add_row(R_RANK, i, 1, 46);
        }
    } else if (v->kind == SETTINGS) {
        sync_status(app, sync_line, sizeof(sync_line));
        for (int i = 0; i < S_COUNT; i++) add_row(R_SETTING, i, 0, 53);
    }
    int choices = v->kind == ALBUMS ? top_count : row_count;
    if (v->kind != HOME && v->kind != STATS) {
        if (v->sel >= choices) v->sel = choices - 1;
        if (v->sel < 0) v->sel = 0;
        if (v->kind == RECENT && row_count > 1 && rows[v->sel].kind == R_DAY) v->sel++;
    }
}

/* ---- Pieces of a page ---- */

static float approach(float now, float target, float speed) {
    float next = now + (target - now) * (1 - expf(-dt * speed));
    if (fabsf(target - next) < .4f / (speed > 15 ? 1 : 100)) return target;
    moving = true;
    return next;
}
static void centred(int x, int y, int font, int size, uint32_t colour, const char *s, int max) {
    int w = gfx_text_width(font, size, s);
    if (w > max) w = max;
    gfx_text(x - w / 2, y, font, size, colour, s, max);
}
static void right(int x, int y, int font, int size, uint32_t colour, const char *s) {
    gfx_text(x - gfx_text_width(font, size, s), y, font, size, colour, s, 0);
}

/* A record's cover, or a tile in its place. */
static void art(float x, float y, float size, float radius, int record, int alpha) {
    const cover *c = art_get(record);
    if (c) {
        gfx_image(x, y, size, size, radius, c->pixels, COVER, COVER, alpha);
        return;
    }
    static const uint32_t tiles[] = {0x2C3F66, 0x4A2F52, 0x23494A, 0x57372B, 0x3D4127, 0x333750};
    uint32_t tile = record >= 0 && record < plays.group_count ? tiles[hash_str(plays.groups[record].album) % 6] : 0x202228;
    gfx_round(x, y, size, size, radius, (uint32_t)alpha << 24 | tile);
    /* a note */
    float u = size / 40, cx = x + size / 2, cy = y + size / 2;
    uint32_t ink = 0xC9CCD6;
    gfx_line(cx + 5 * u, cy - 9 * u, cx + 5 * u, cy + 6 * u, 2.2f * u, ink);
    gfx_line(cx + 5 * u, cy - 9 * u, cx - 3 * u, cy - 7 * u, 2.8f * u, ink);
    gfx_line(cx - 3 * u, cy - 7 * u, cx - 3 * u, cy + 8 * u, 2.2f * u, ink);
    gfx_line(cx - 6 * u, cy + 8 * u, cx - 4 * u, cy + 8 * u, 6 * u, ink);
    gfx_line(cx + 2 * u, cy + 6 * u, cx + 4 * u, cy + 6 * u, 6 * u, ink);
}

/* The page's ground: near black, washed with the colour of the cover in front, as Now Playing is. */
static void ground(uint32_t colour, float cx, float cy) {
    static float at_x, at_y;
    if (colour != wash_colour || at_x != cx || at_y != cy) {
        wash_colour = colour;
        at_x = cx;
        at_y = cy;
        for (int i = 0; i < W * H; i++) wash[i] = BG;
        if (colour) gfx_glow(wash, cx, cy, 330, colour, 76);
    }
    memcpy(y2_pixels(app), wash, sizeof(wash));
}
static uint32_t colour_of(int record) {
    const cover *c = record >= 0 ? art_get(record) : NULL;
    return c ? c->colour : 0;
}

static void status(const char *title, bool back) {
    int x = 16;
    if (back) {
        gfx_line(22, 10, 15, 17, 2.2f, 0xF6F6F8);
        gfx_line(15, 17, 22, 24, 2.2f, 0xF6F6F8);
        x = 40;
    }
    gfx_text(x, 18, F_BOLD, 15, TEXT, title, 300);
    char now[16];
    clock_text((int64_t)time(NULL), now, sizeof(now));
    right(464, 18, F_BOLD, 15, TEXT, now);
    int read;
    if (art_busy(&read) && read > 0) {
        /* three dots that light in turn while the music is looked through */
        for (int i = 0; i < 3; i++)
            gfx_round(464 - gfx_text_width(F_BOLD, 15, now) - 34 + i * 7, 16, 4, 4, 2, (read / 8) % 3 == i ? 0xFF6EA0FF : 0x50FFFFFF);
    }
}

static void wave(float x, float y, float w, float part, uint32_t colour) {
    float end = x + w * part;
    gfx_round(end, y - 2, x + w - end, 4, 2, 0x32FFFFFFu);
    for (float at = x; at < end; at += 3) {
        float to = at + 3 < end ? at + 3 : end;
        gfx_line(at, y + 2.6f * sinf((at - x) / 4.2f), to, y + 2.6f * sinf((to - x) / 4.2f), 3.4f, colour);
    }
}

/* ---- Home ---- */

static const char *const menu[] = {"Recent", "Top Albums", "Top Artists", "Top Songs", "Stats", "Settings"};

static void draw_home(void) {
    view *v = &stack[0];
    int latest = plays.plays[0].record;
    int record = v->sel >= 1 && v->sel <= 3 ? home.record[v->sel - 1] : latest;
    const cover *c = art_get(record);
    ground(c ? c->colour : 0, 352, 140);
    status("History", false);
    float target = 62 + v->sel * 44.f;
    home_glide = home_glide ? approach(home_glide, target, 18) : target;
    gfx_round(26, home_glide - 16, 4, 32, 2, OPAQUE | ACCENT);
    for (int i = 0; i < 6; i++)
        gfx_text(42, 62 + i * 44, i == v->sel ? F_BOLD : F_LIGHT, i == v->sel ? 27 : 22, i == v->sel ? TEXT : DIM, menu[i], 200);

    art(262, 50, 180, 12, record, 255);
    const group *g = &plays.groups[record < 0 ? latest : record];
    char one[320], two[320];
    if (v->sel == 1) {
        snprintf(one, sizeof(one), "%s", *g->album ? g->album : "No albums yet");
        snprintf(two, sizeof(two), "%s  ·  %s", g->artist, count_text(home.count[0], "play", "plays"));
    } else if (v->sel == 2) {
        snprintf(one, sizeof(one), "%s", g->artist);
        snprintf(two, sizeof(two), "%s", count_text(home.count[1], "play", "plays"));
    } else if (v->sel == 3) {
        snprintf(one, sizeof(one), "%s", g->title);
        snprintf(two, sizeof(two), "%s  ·  %s", g->artist, count_text(home.count[2], "play", "plays"));
    } else {
        const play *p = &plays.plays[0];
        char when[32], at[16];
        day_text(day_of(p->ts), when, sizeof(when), false);
        clock_text(p->ts, at, sizeof(at));
        snprintf(one, sizeof(one), "%s", p->title);
        snprintf(two, sizeof(two), "%s  ·  %s %s", p->artist, when, at);
    }
    centred(352, 250, F_BOLD, 15, TEXT, one, 220);
    centred(352, 271, F_REGULAR, 12, MUTED, two, 220);
    /* today against the best day there was */
    wave(272, 298, 160, home.best ? (float)home.today / home.best : 0, c ? c->colour : ACCENT);
    snprintf(one, sizeof(one), "%s today  ·  best day %d", count_text(home.today, "play", "plays"), home.best);
    centred(352, 320, F_REGULAR, 11, DIM, one, 220);
}

/* ---- Lists ---- */

static void draw_item(const view *v, int i, float y) {
    const row *r = &rows[i];
    bool on = i == v->sel;
    int font = on ? F_BOLD : F_REGULAR, mid = (int)lroundf(y) + r->h / 2;
    char sub[600], side[64];
    if (r->kind == R_DAY) {
        day_text(r->ref, sub, sizeof(sub), true);
        gfx_text(22, mid + 3, F_BOLD, 11, DIM, sub, 0);
        right(456, mid + 3, F_REGULAR, 11, DIM, count_text(r->extra, "play", "plays"));
    } else if (r->kind == R_PLAY && !r->extra) {
        const play *p = &plays.plays[r->ref];
        art(22, mid - 20, 40, 6, p->record, 255);
        clock_text(p->ts, side, sizeof(side));
        snprintf(sub, sizeof(sub), "%s%s%s", p->artist, *p->album ? "  ·  " : "", p->album);
        gfx_text(74, mid - 8, font, 16, TEXT, p->title, 310);
        gfx_text(74, mid + 12, F_REGULAR, 12, MUTED, sub, 310);
        right(456, mid - 8, F_REGULAR, 12, DIM, side);
    } else if (r->kind == R_PLAY) {
        const play *p = &plays.plays[r->ref];
        day_text(day_of(p->ts), sub, sizeof(sub), false);
        clock_text(p->ts, side, sizeof(side));
        gfx_text(28, mid, font, 15, TEXT, sub, 300);
        right(452, mid, F_REGULAR, 13, MUTED, side);
    } else if (r->kind == R_RANK) {
        const ranked *k = &top[r->ref];
        const play *p = &plays.plays[k->first];
        bool artist = v->kind == ARTISTS, inner = r->extra;
        snprintf(side, sizeof(side), "%d", r->ref + 1);
        centred(30, mid, F_BOLD, 12, r->ref < 3 ? OPAQUE | ACCENT : DIM, side, 30);
        int x = 48;
        if (!inner) {
            art(x, mid - 20, 40, artist ? 20 : 6, p->record, 255);
            x += 52;
        }
        const char *title = artist ? p->artist : p->title;
        if (artist) span_text(k->seconds, sub, sizeof(sub));
        else snprintf(sub, sizeof(sub), "%s", p->artist);
        bool one_line = v->kind == ARTIST;
        gfx_text(x, one_line ? mid : mid - 8, font, 15, TEXT, title, 368 - x);
        if (!one_line) gfx_text(x, mid + 11, F_REGULAR, 11, MUTED, sub, 368 - x);
        right(456, mid - 6, F_REGULAR, 12, MUTED, count_text(k->count, "play", "plays"));
        float part = (float)k->count / top[0].count;
        gfx_round(386, mid + 7, 70, 3, 1.5f, FAINT);
        gfx_round(456 - 70 * part, mid + 7, 70 * part, 3, 1.5f, OPAQUE | ACCENT);
    } else {
        static const char *const names[] = {"Sync ListenBrainz", "Top List Size", "Time Zone", "Clock",
                                            "Reload Covers", "Clear History"};
        const char *const notes[] = {sync_line, "Top Albums, Artists and Songs", "For days and times", "How times are written",
                                            "After you change pictures", "Start counting from now"};
        side[0] = 0;
        if (r->ref == S_TOP) {
            if (limits[0] && limit) snprintf(side, sizeof(side), "Top %d", limit);
            else snprintf(side, sizeof(side), "All");
        } else if (r->ref == S_ZONE) {
            int m = abs(offset_minutes);
            snprintf(side, sizeof(side), editing_zone ? "‹ UTC%c%02d:%02d ›" : "UTC%c%02d:%02d", offset_minutes < 0 ? '-' : '+', m / 60, m % 60);
        } else if (r->ref == S_CLOCK) snprintf(side, sizeof(side), clock24 ? "24-hour" : "12-hour");
        gfx_text(28, mid - 8, font, 16, r->ref == S_CLEAR ? 0xFFFF7864u : TEXT, names[r->ref], 250);
        gfx_text(28, mid + 12, F_REGULAR, 11, MUTED, notes[r->ref], r->ref == S_SYNC ? 420 : 300);
        right(452, mid, F_REGULAR, 14, r->ref == S_ZONE && editing_zone ? OPAQUE | ACCENT : MUTED, side);
    }
}

static void draw_header(view *v, float y) {
    const play *p = &plays.plays[v->id];
    int by = v->kind == ALBUM ? BY_ALBUM : v->kind == ARTIST ? BY_ARTIST : BY_SONG;
    uint64_t key = key_of(by, p);
    int count = 0;
    int64_t seconds = 0, first = p->ts;
    bool several = false;
    static uint64_t had_key;
    static int had_by = -1, had_count, had_several;
    static int64_t had_seconds, had_first;
    static unsigned had;
    if (had != generation || had_by != by || had_key != key) {
        for (int i = 0; i < plays.count; i++) {
            const play *q = &plays.plays[i];
            if (key_of(by, q) != key) continue;
            count++;
            seconds += q->duration;
            if (q->ts < first) first = q->ts;
            if (by == BY_ALBUM && q->performer != p->performer) several = true;
        }
        had = generation; had_by = by; had_key = key; had_count = count; had_seconds = seconds;
        had_first = first; had_several = several;
    }
    int top_y = (int)lroundf(y);
    art(20, y + 6, 136, v->kind == ARTIST ? 68 : 12, p->record, 255);
    const char *title = v->kind == ALBUM ? p->album : v->kind == ARTIST ? p->artist : p->title;
    /* a long title gets two lines */
    int line = top_y + 24;
    if (gfx_text_width(F_BOLD, 21, title) > 290) {
        size_t cut = strlen(title);
        char head[256];
        while (cut) {
            do cut--; while (cut && ((unsigned char)title[cut] & 0xC0) == 0x80);
            snprintf(head, sizeof(head), "%.*s", (int)(cut < 255 ? cut : 255), title);
            if (gfx_text_width(F_BOLD, 21, head) <= 290) break;
        }
        size_t space = cut;
        while (space > cut / 2 && title[space] != ' ') space--;
        if (title[space] == ' ') cut = space;
        snprintf(head, sizeof(head), "%.*s", (int)(cut < 255 ? cut : 255), title);
        gfx_text(174, line - 4, F_BOLD, 21, TEXT, head, 292);
        gfx_text(174, line + 22, F_BOLD, 21, TEXT, title + cut + (title[cut] == ' '), 290);
        line += 26;
    } else gfx_text(174, line, F_BOLD, 21, TEXT, title, 292);
    char text[320], when[32];
    if (v->kind != ARTIST) {
        gfx_text(174, line + 28, F_REGULAR, 15, TEXT, had_several ? "Various Artists" : p->artist, 290);
        line += 24;
    }
    if (v->kind == SONG && *p->album) {
        gfx_text(174, line + 25, F_REGULAR, 12, MUTED, p->album, 290);
        line += 18;
    }
    char span[32];
    span_text(had_seconds, span, sizeof(span));
    snprintf(text, sizeof(text), "%s  ·  %s", count_text(had_count, "play", "plays"), span);
    gfx_text(174, line + 32, F_BOLD, 13, OPAQUE | ACCENT, text, 290);
    day_text(day_of(had_first), when, sizeof(when), false);
    snprintf(text, sizeof(text), "First played %s", when);
    gfx_text(174, line + 52, F_REGULAR, 11, DIM, text, 290);
}

static void draw_list(void) {
    view *v = &stack[depth];
    bool detail = is_detail(v->kind);
    int record = detail ? plays.plays[v->id].record : -1;
    ground(colour_of(record), 90, 100);

    if (row_count) {
        row *r = &rows[v->sel];
        float view_h = H - 40;
        float want = v->scroll;
        /* keep a row's room around the one in front */
        int above = r->y - (v->sel && rows[v->sel - 1].kind == R_DAY ? 30 : 0);
        if (above - want < 8) want = (float)above - 8;
        if (r->y + r->h - want > view_h - 12) want = r->y + r->h - view_h + 12;
        if (v->sel == 0 || (v->sel == 1 && rows[0].kind == R_DAY)) want = 0;
        if (want > content - view_h + 6) want = content - view_h + 6;
        if (want < 0) want = 0;
        if (!v->placed) { v->scroll = want; v->glide = (float)r->y; v->placed = true; }
        /* a jump of many rows lands near at once */
        if (fabsf(want - v->scroll) > 2 * H) v->scroll = want + (want > v->scroll ? -H : H) / 2.f;
        v->scroll = approach(v->scroll, want, 17);
        if (fabsf(r->y - v->glide) > H) v->glide = (float)r->y;
        v->glide = approach(v->glide, (float)r->y, 22);
    }
    gfx_clip(36, H);
    float base = 40 - v->scroll;
    if (row_count) gfx_round(12, base + v->glide + 1, 456, rows[v->sel].h - 3, 12, GLASS);
    if (detail && base + 156 > 36) draw_header(v, base);
    int low = 0, high = row_count;         /* the first row in sight */
    while (low < high) {
        int mid = (low + high) / 2;
        if (base + rows[mid].y + rows[mid].h <= 36) low = mid + 1; else high = mid;
    }
    for (int i = low; i < row_count && base + rows[i].y < H; i++) draw_item(v, i, base + rows[i].y);
    if (content > H - 40) {
        float length = (H - 48.f) * (H - 40) / content;
        if (length < 24) length = 24;
        gfx_round(473, 42 + (H - 50 - length) * v->scroll / (content - (H - 40) + 6), 3, length, 1.5f, 0x906EA0FFu);
    }
    gfx_clip(0, H);

    char title[64];
    if (v->kind == ARTISTS || v->kind == SONGS)
        snprintf(title, sizeof(title), "%s · %s", menu[v->kind == ARTISTS ? 2 : 3], period_names[period]);
    else snprintf(title, sizeof(title), "%s", v->kind == RECENT ? "Recent" : v->kind == ALBUM ? "Album" :
                  v->kind == ARTIST ? "Artist" : v->kind == SONG ? "Song" : "Settings");
    status(title, true);
    if (!row_count) {
        bool recent = v->kind == RECENT;
        centred(W / 2, 170, F_BOLD, 18, TEXT, recent ? "Nothing played in the past 7 days" : "Nothing played in this time", 440);
        centred(W / 2, 198, F_REGULAR, 13, MUTED, recent ? "Older plays are in the top lists and Stats" :
                "Press Play for a longer one", 440);
    }
}

/* ---- Cover Flow of the most played albums ---- */

static void chips(void) {
    int x = 240 - 156;
    for (int i = 0; i < 4; i++, x += 78) {
        if (i == period) gfx_round(x + 2, 329, 74, 22, 11, GLASS);
        centred(x + 39, 340, i == period ? F_BOLD : F_REGULAR, 11, i == period ? TEXT : DIM, period_names[i], 74);
    }
}

static void turned(int i, float d) {
    int record = plays.plays[top[i].first].record;
    float far = fabsf(d), turn = far < 1 ? far : 1;
    float cx = 240 + (d < 0 ? -1 : 1) * (turn * 126 + (far > 1 ? (far - 1) * 40 : 0));
    float size = 168, width = size * (1 - .6f * turn), left = cx - width / 2, y = 42;
    const cover *c = art_get(record);
    int alpha = far > 3.4f ? (int)(255 * (4.4f - far)) : 255;
    if (alpha <= 0) return;
    for (int x = (int)ceilf(left); x < left + width; x++) {
        float u = (x + .5f - left) / width;
        if (u >= 1) break;
        /* the edge towards the middle stands further back */
        float near = d < 0 ? u : 1 - u, height = size * (1 - .2f * turn * near);
        float top_y = y + (size - height) / 2;
        if (c) {
            int sx = (int)(u * COVER);
            gfx_column(x, top_y, height, c->pixels, sx, alpha, turn * .32f);
            gfx_mirror(x, top_y, height, 34, c->pixels, sx, alpha);
        } else gfx_rect(x, (int)top_y, 1, (int)height, (uint32_t)alpha << 24 | (turn > .5f ? 0x1C1E25 : 0x2A2D38));
    }
    if (!c && far < .5f) art(left, y, width, 2, record, alpha);
}

static void draw_flow(void) {
    view *v = &stack[depth];
    if (!top_count) {
        ground(0, 0, 0);
        status("Top Albums", true);
        centred(W / 2, 165, F_BOLD, 18, TEXT, "No albums in this time", 440);
        chips();
        return;
    }
    const play *p = &plays.plays[top[v->sel].first];
    ground(colour_of(p->record), 240, 120);
    if (!v->placed || fabsf(v->sel - flow) > 6) { flow = v->sel + (v->placed ? (flow < v->sel ? -3.f : 3.f) : 0); v->placed = true; }
    flow = approach(flow, (float)v->sel, 13);
    /* far ones first, so that the nearer cover them */
    int middle = (int)lroundf(flow);
    for (int away = 5; away >= 0; away--)
        for (int side = -1; side <= 1; side += 2) {
            int i = middle + side * away;
            if ((away || side < 0) && i >= 0 && i < top_count) turned(i, i - flow);
        }
    char text[320], span[32];
    centred(240, 254, F_BOLD, 19, TEXT, p->album, 420);
    centred(240, 279, F_REGULAR, 14, MUTED, top[v->sel].several ? "Various Artists" : p->artist, 420);
    span_text(top[v->sel].seconds, span, sizeof(span));
    snprintf(text, sizeof(text), "#%d  ·  %s  ·  %s", v->sel + 1, count_text(top[v->sel].count, "play", "plays"), span);
    centred(240, 303, F_REGULAR, 12, DIM, text, 420);
    chips();
    snprintf(text, sizeof(text), "Albums · %d of %d", v->sel + 1, top_count);
    status(text, true);
}

/* ---- Stats ---- */

static void tile(float x, float y, float w, const char *number, const char *label) {
    gfx_round(x, y, w, 82, 14, FAINT);
    int size = gfx_text_width(F_BOLD, 28, number) > w - 20 ? 20 : 28;
    gfx_text((int)x + 14, (int)y + 32, F_BOLD, size, TEXT, number, (int)w - 20);
    gfx_text((int)x + 14, (int)y + 62, F_REGULAR, 12, MUTED, label, (int)w - 20);
}

/* A bar for each of `n` counts; every `step`th has its label. */
static void bars(const int *counts, int n, const char (*labels)[12], int step) {
    int most = 1;
    for (int i = 0; i < n; i++) if (counts[i] > most) most = counts[i];
    static float grown;
    static int had_page = -1;
    if (had_page != stats_page * 8 + period) { had_page = stats_page * 8 + period; grown = .01f; }
    grown = approach(grown * 100, 100, 9) / 100;
    float w = 432.f / n;
    char text[16];
    snprintf(text, sizeof(text), "%d", most);
    gfx_text(24, 62, F_REGULAR, 11, DIM, text, 0);
    gfx_rect(24, 74, 432, 1, 0x20FFFFFFu);
    for (int i = 0; i < n; i++) {
        float h = 210.f * counts[i] / most * grown, x = 24 + i * w;
        gfx_round(x + 2, 284 - (h < 3 ? 3 : h), w - 4, h < 3 ? 3 : h, w > 20 ? 6 : 3,
                  counts[i] == most ? OPAQUE | ACCENT : counts[i] ? 0xA06EA0FFu : FAINT);
        if (!(i % step)) centred((int)(x + w / 2), 300, F_REGULAR, 11, DIM, labels[i], 40);
    }
}

static void draw_stats(void) {
    int since = period_days[period] ? today() - period_days[period] + 1 : -1000000;
    ground(colour_of(plays.plays[0].record), 400, 40);
    page_slide = approach(page_slide * 10, 0, 16) / 10;
    char title[64], a[32], b[32];
    static const char *const names[] = {"Overview", "Last 14 Days", "Time of Day"};
    if (stats_page == 1) snprintf(title, sizeof(title), "%s", names[1]);
    else snprintf(title, sizeof(title), "%s · %s", names[stats_page], period_names[period]);
    if (stats_page == 0) {
        int count = 0, streak = 0, longest = 0, run = 0, last_day = 0, n_albums = 0, n_artists = 0;
        int64_t seconds = 0;
        static int cached_albums, cached_artists, cached_period = -1;
        static unsigned cached_at;
        for (int i = 0; i < plays.count; i++) {
            int day = day_of(plays.plays[i].ts);
            if (day >= since) { count++; seconds += plays.plays[i].duration; }
            if (!i || day != last_day) {
                run = i && last_day - day == 1 ? run + 1 : 1;
                if (run > longest) longest = run;
                last_day = day;
            }
        }
        /* the run goes on while today or yesterday is in it */
        for (int i = 0, expect = today(); i < plays.count; i++) {
            int day = day_of(plays.plays[i].ts);
            if (day > expect) continue;
            if (day == expect) { streak++; expect--; }
            else if (!streak && day == expect - 1) { streak++; expect = day - 1; }
            else break;
        }
        if (cached_period != period || cached_at != generation) {
            cached_at = generation;
            free(rank(BY_ALBUM, period_days[period], -1, 0, &n_albums));
            free(rank(BY_ARTIST, period_days[period], -1, 0, &n_artists));
            cached_albums = n_albums; cached_artists = n_artists; cached_period = period;
        }
        float x = 16 + page_slide;
        snprintf(a, sizeof(a), "%d", count);
        tile(x, 46, 144, a, "plays");
        span_text(seconds, b, sizeof(b));
        tile(x + 152, 46, 296, b, "of music, by the songs' lengths");
        snprintf(a, sizeof(a), "%d", cached_artists);
        tile(x, 136, 144, a, "artists");
        snprintf(a, sizeof(a), "%d", cached_albums);
        tile(x + 152, 136, 144, a, "albums");
        snprintf(a, sizeof(a), "%d", home.best);
        tile(x + 304, 136, 144, a, "best day, plays");
        snprintf(a, sizeof(a), "%s", count_text(streak, "day", "days"));
        tile(x, 226, 220, a, "in a row right now");
        snprintf(a, sizeof(a), "%s", count_text(longest, "day", "days"));
        tile(x + 228, 226, 220, a, "longest run");
    } else if (stats_page == 1) {
        int counts[14] = {0};
        char labels[14][12];
        for (int i = 0; i < 14; i++) {
            time_t t = (time_t)(today() - 13 + i) * 86400;
            struct tm tm;
            gmtime_r(&t, &tm);
            snprintf(labels[i], 12, "%d", tm.tm_mday);
        }
        for (int i = 0; i < plays.count; i++) {
            int at = day_of(plays.plays[i].ts) - today() + 13;
            if (at >= 0 && at < 14) counts[at]++;
        }
        bars(counts, 14, (const char (*)[12])labels, 1);
    } else {
        int counts[24] = {0};
        char labels[24][12];
        for (int i = 0; i < 24; i++) {
            if (clock24) snprintf(labels[i], 12, "%02d", i);
            else snprintf(labels[i], 12, "%d%s", (i + 11) % 12 + 1, i < 12 ? "a" : "p");
        }
        for (int i = 0; i < plays.count; i++) {
            struct tm tm;
            if (day_of(plays.plays[i].ts) < since) continue;
            parts(plays.plays[i].ts, &tm);
            counts[tm.tm_hour]++;
        }
        bars(counts, 24, (const char (*)[12])labels, 3);
    }
    for (int i = 0; i < 3; i++) gfx_round(220 + i * 16, 341, i == stats_page ? 10 : 6, 6, 3, i == stats_page ? OPAQUE | ACCENT : GLASS);
    status(title, true);
}

static void draw_empty(void) {
    ground(ACCENT, 240, 90);
    status("History", false);
    art(195, 48, 90, 18, -1, 255);
    centred(240, 164, F_BOLD, 20, TEXT, "No plays yet", 440);
    if (!plays.log_found) {
        centred(240, 200, F_REGULAR, 14, MUTED, "Turn on the log in Reborn:", 440);
        centred(240, 224, F_BOLD, 13, TEXT, "Settings  ›  Music & Storage  ›  Last.fm", 450);
        centred(240, 246, F_BOLD, 13, TEXT, "Also Write .scrobbler.log", 450);
    } else centred(240, 212, F_REGULAR, 14, MUTED, "The log is there but holds no plays since you cleared it or began.", 450);
    centred(240, 286, F_REGULAR, 12, DIM, "A song counts after half of it, or 4 minutes.", 440);
    char token[80];
    centred(240, 322, F_REGULAR, 11, DIM, sync_token(app, token, sizeof(token)) ?
            "Select: get your ListenBrainz history  ·  Back: leave" : "Back to leave", 440);
}

static void draw_question(void) {
    gfx_rect(0, 0, W, H, 0xB0000000u);
    gfx_round(60, 72, 360, 216, 18, 0xFF17191Fu);
    centred(240, 104, F_BOLD, 19, TEXT, "Clear History?", 330);
    centred(240, 138, F_REGULAR, 13, MUTED, "Everything up to now leaves this app.", 330);
    centred(240, 158, F_REGULAR, 13, MUTED, "Your log and ListenBrainz are not changed.", 330);
    for (int i = 0; i < 2; i++) {
        bool on = answer_clear == (i == 1);
        gfx_round(80, 184 + i * 48, 320, 40, 20, on ? (i ? 0xFFC0473Au : OPAQUE | ACCENT) : GLASS);
        centred(240, 204 + i * 48, on ? F_BOLD : F_REGULAR, 15, TEXT, i ? "Clear" : "Cancel", 300);
    }
}

static void draw_report(void) {
    gfx_rect(0, 0, W, H, 0xB0000000u);
    gfx_round(40, 80, 400, 200, 18, 0xFF17191Fu);
    centred(240, 112, F_BOLD, 19, TEXT, report.title, 370);
    for (int i = 0; i < 3; i++)
        centred(240, 150 + i * 24, F_REGULAR, 13, i ? MUTED : TEXT, report.line[i], 376);
    gfx_round(80, 228, 320, 36, 18, OPAQUE | ACCENT);
    centred(240, 246, F_BOLD, 14, TEXT, "OK", 300);
}

static void draw(void) {
    moving = false;
    if (dirty) build();
    view *v = &stack[depth];
    if (!plays.count) draw_empty();
    else if (v->kind == HOME) draw_home();
    else if (v->kind == ALBUMS) draw_flow();
    else if (v->kind == STATS) draw_stats();
    else draw_list();
    if (asking) draw_question();
    if (reporting) draw_report();
    if (fade < 1) {
        uint32_t *s = y2_pixels(app);
        unsigned a = (unsigned)(fade * 256);
        for (int i = 0; i < W * H; i++) {
            uint32_t rb = ((previous[i] & 0xFF00FF) * (256 - a) + (s[i] & 0xFF00FF) * a) >> 8;
            uint32_t g = ((previous[i] & 0xFF00) * (256 - a) + (s[i] & 0xFF00) * a) >> 8;
            s[i] = (rb & 0xFF00FF) | (g & 0xFF00);
        }
        fade += dt * 7;
        moving = true;
    }
    y2_present(app);
}

/* ---- Buttons ---- */

static void cross_fade(void) {
    memcpy(previous, y2_pixels(app), sizeof(previous));
    fade = 0;
    dirty = true;
}
static void open_view(int kind, int id) {
    if (depth == 7) return;
    cross_fade();
    stack[++depth] = (view){.kind = kind, .id = id};
}
static void save_settings(void) {
    char text[64];
    int n = snprintf(text, sizeof(text), "%d %d %d", offset_minutes, clock24, limit);
    y2_save(app, "settings", text, (size_t)n);
}
static void reload(void) {
    art_stop();
    history_load(app, &plays, offset_minutes);
    art_start(app, plays.groups, plays.group_count);
    dirty = true;
}

static void synchronise(void) {
    y2_keep_awake(app, true);
    sync_run(app, &plays, offset_minutes, &report);    /* stops the covers' thread */
    y2_keep_awake(app, false);
    if (report.end) { quitting = true; return; }
    reload();
    /* the plays have new places: pages that hold one are closed */
    if (depth && is_detail(stack[depth].kind)) depth = 0;
    reporting = true;
}

/* false: the app is to end. */
static bool pressed(int button) {
    view *v = &stack[depth];
    int step = button == Y2_WHEEL_ON ? 1 : button == Y2_WHEEL_BACK ? -1 : 0;
    if (reporting) {
        if (button == Y2_SELECT || button == Y2_BACK) reporting = false;
        return true;
    }
    if (asking) {
        if (step) answer_clear = step > 0;
        if (button == Y2_BACK || (button == Y2_SELECT && !answer_clear)) asking = false;
        else if (button == Y2_SELECT) {
            asking = false;
            history_clear(app, &plays, (int64_t)time(NULL));
            depth = 0;
            stack[0].sel = 0;
            reload();
        }
        return true;
    }
    if (editing_zone) {
        if (step) {
            int m = offset_minutes + step * 15;
            offset_minutes = m < -720 ? -720 : m > 840 ? 840 : m;
        } else if (button == Y2_SELECT || button == Y2_BACK) {
            editing_zone = false;
            save_settings();
            dirty = true;
        }
        return true;
    }
    if (button == Y2_BACK) {
        if (!depth) return false;
        cross_fade();
        depth--;
        stack[depth].placed = false;
        return true;
    }
    if (!plays.count) {
        char token[80];
        if (button == Y2_SELECT && sync_token(app, token, sizeof(token))) synchronise();
        return !quitting;
    }
    if (dirty) build();
    int other = button == Y2_NEXT || button == Y2_PLAY ? 1 : button == Y2_PREVIOUS ? -1 : 0;
    if (v->kind == HOME) {
        if (step) v->sel = v->sel + step < 0 ? 0 : v->sel + step > 5 ? 5 : v->sel + step;
        if (button == Y2_SELECT) {
            static const int to[] = {RECENT, ALBUMS, ARTISTS, SONGS, STATS, SETTINGS};
            stats_page = 0;
            open_view(to[v->sel], 0);
        }
    } else if (v->kind == STATS) {
        if (step && stats_page + step >= 0 && stats_page + step < 3) { stats_page += step; page_slide = step * 60.f; }
        if (other && stats_page != 1) { period = (period + other + 4) % 4; dirty = true; }
    } else if (v->kind == ALBUMS) {
        if (step && v->sel + step >= 0 && v->sel + step < top_count) v->sel += step;
        if (other) {
            period = (period + other + 4) % 4;
            v->sel = 0;
            v->placed = false;
            cross_fade();
        }
        if (button == Y2_SELECT && top_count) open_view(ALBUM, top[v->sel].first);
    } else {
        if (step) {
            int i = v->sel + step;
            while (i >= 0 && i < row_count && rows[i].kind == R_DAY) i += step;
            if (i >= 0 && i < row_count) v->sel = i;
        }
        if (other && v->kind == RECENT && row_count) {      /* a day at a time */
            int i = v->sel;
            if (other > 0) {
                while (i < row_count && rows[i].kind != R_DAY) i++;
            } else {
                while (i > 0 && rows[i].kind != R_DAY) i--;    /* the head of this day */
                if (i + 1 == v->sel && i > 0) { i--; while (i > 0 && rows[i].kind != R_DAY) i--; }
            }
            if (i < row_count - 1) v->sel = i + 1;
        }
        if (other && (v->kind == ARTISTS || v->kind == SONGS)) {
            period = (period + other + 4) % 4;
            v->sel = 0;
            v->placed = false;
            cross_fade();
        }
        if (button == Y2_SELECT && row_count) {
            const row *r = &rows[v->sel];
            if (r->kind == R_PLAY && !r->extra) open_view(SONG, r->ref);
            else if (r->kind == R_RANK) open_view(v->kind == ARTISTS ? ARTIST : SONG, top[r->ref].first);
            else if (r->kind == R_SETTING) {
                if (r->ref == S_SYNC) synchronise();
                if (r->ref == S_TOP) {
                    int at = 0;
                    while (at < LIMITS - 1 && limits[at] != limit) at++;
                    limit = limits[(at + 1) % LIMITS];
                    save_settings();
                }
                if (r->ref == S_ZONE) editing_zone = true;
                if (r->ref == S_CLOCK) { clock24 = !clock24; save_settings(); }
                if (r->ref == S_COVERS) { art_rescan(); y2_working(app, "Looking for covers again …", -1); }
                if (r->ref == S_CLEAR) { asking = true; answer_clear = false; }
            }
        }
    }
    return !quitting;
}

int main(void) {
    app = y2_open();
    if (!app) return 1;
    y2_style = (y2_look){BG, TEXT & 0xFFFFFF, DIM & 0xFFFFFF, ACCENT, 0xFEFEFE};
    if (!gfx_start(app)) {
        y2_message(app, "History", "The app's fonts are missing. Install it again.");
        y2_close(app);
        return 1;
    }
    char *kept = y2_load(app, "settings", NULL);
    int zone, hours, most = 50;
    if (kept && sscanf(kept, "%d %d %d", &zone, &hours, &most) >= 2 && zone >= -720 && zone <= 840) {
        for (int i = 0; i < LIMITS; i++) if (limits[i] == most) limit = most;
        offset_minutes = zone;
        clock24 = hours != 0;
    }
    free(kept);
    y2_working(app, "Reading your history …", -1);
    history_load(app, &plays, offset_minutes);
    art_start(app, plays.groups, plays.group_count);

    int64_t last = y2_ms(), built = 0;
    unsigned seen = art_revision();
    for (bool running = true; running;) {
        int64_t now = y2_ms();
        dt = (now - last) / 1000.f;
        dt = dt > .05f ? .05f : dt;
        last = now;
        bool lit = y2_lit(app);
        unsigned drawn = art_revision();
        if (lit) draw();
        /* A cover may have arrived while drawing; a rebuild may still be due. */
        int wait = !lit ? 2000 : moving || art_revision() != drawn ? 1 : art_busy(NULL) ? 90 :
                   art_revision() != seen ? 700 : 20000;
        y2_event e = y2_wait(app, wait);
        if (!moving) last = y2_ms() - 16;
        /* take all that waits before drawing again, so that a fast wheel never falls behind */
        while (running && e.kind != Y2_NOTHING) {
            if (e.kind == Y2_END) running = false;
            if (e.kind == Y2_PRESSED) running = pressed(e.button);
            if (running) e = y2_wait(app, 0);
        }
        /* The albums' folders become known while the music is looked through. */
        if (art_revision() != seen && y2_ms() - built > 700) {
            seen = art_revision();
            built = y2_ms();
            int kind = stack[depth].kind;
            if (kind == HOME || kind == ALBUMS || kind == ALBUM) dirty = true;
        }
    }
    art_stop();
    y2_close(app);
    return 0;
}
