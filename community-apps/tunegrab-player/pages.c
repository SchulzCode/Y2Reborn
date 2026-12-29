#define _GNU_SOURCE
#include "pages.h"
#include "audio.h"
#include "library.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

static int coming;                       /* where the next page slides in from: 1 right, -1 left */

scene new_scene(int layout, const char *title) { return (scene){.layout = layout, .title = title, .seek = -1, .cover = -1}; }

/* Keys that do the same on every page. */
static bool common(const y2_event *e) {
    if (e->kind != Y2_PRESSED) return false;
    if (e->button == Y2_PLAY) audio_toggle();
    else if (e->button == Y2_NEXT) audio_skip(1);
    else if (e->button == Y2_PREVIOUS) audio_skip(-1);
    else return false;
    return true;
}
/* The next event; draws (with `paint`) once nothing waits, or often enough while the wheel turns. */
static double drawn;
/* Moving parts take at most about a third of the time, however slow the skin draws. */
static int beat(void) { return look_took > .03 ? (int)(look_took * 2000) : 60; }
static int pause_for(const scene *s) { return s->moving ? beat() : audio_now().playing || s->refresh ? 1000 : 10000; }

/* How far a turn goes: one row, more the longer the wheel is spun fast. */
static int stride(int count, bool *fast) {
    static double last;
    static int streak;
    double now = clock_now();
    streak = now - last < .07 ? streak + 1 : 0;
    last = now;
    *fast = count > 30 && streak > 10;
    return !*fast ? 1 : streak > 40 ? 8 : streak > 22 ? 4 : 2;
}
static void letter_box(const look_row *r) {          /* the letter gone past, while spinning */
    char one[8];
    const char *l = r->label;
    size_t n = 1;
    if (!strncasecmp(l, "the ", 4)) l += 4;
    while ((l[n] & 0xC0) == 0x80 && n < 4) n++;
    snprintf(one, sizeof(one), "%.*s", (int)n, l);
    if (*one >= 'a' && *one <= 'z') *one -= 32;
    put_round(204, 144, 72, 72, 12, 0, (look->palette[P_accent] & 0xFFFFFF00u) | 0xEE);
    put_text(204, 144, 72, 72, one, BIG_FONT, look->palette[P_on_accent], 1);
}
int list_page(y2_program *p, scene *s) {
    int slide = coming;
    double spun = 0;
    coming = 0;
    for (bool paint = true;;) {
        if (paint && y2_lit(p)) {
            if (s->refresh) s->refresh(s);
            look_draw(s);
            if (clock_now() - spun < .6 && s->count) { static look_row r; memset(&r, 0, sizeof(r)); r.cover = -1; s->row(s->of, s->focus, &r); letter_box(&r); }
            look_show(p, slide);
            slide = 0; paint = false; drawn = clock_now();
        }
        bool letter = clock_now() - spun < .6;
        y2_event e = y2_wait(p, paint ? 0 : letter ? 300 : pause_for(s));
        if (e.kind == Y2_END) return Y2_MUST_END;
        if (e.kind == Y2_REDRAW || e.kind == Y2_NOTHING) paint = true;
        if (e.kind == Y2_RELEASED && e.button == Y2_BACK) { coming = -1; return Y2_WENT_BACK; }
        if (common(&e)) paint = true;
        if (e.kind != Y2_PRESSED) continue;
        if (e.button == Y2_SELECT && s->count) { coming = 1; return s->focus; }
        if (e.button != Y2_WHEEL_ON && e.button != Y2_WHEEL_BACK) continue;
        bool fast;
        int by = stride(s->count, &fast), to = s->focus + (e.button == Y2_WHEEL_ON ? by : -by);
        s->focus = to < 0 || !s->count ? 0 : to >= s->count ? s->count - 1 : to;
        if (fast && s->layout > L_cover_flow) spun = clock_now();
        if (clock_now() - drawn < .05) {             /* more may come at once */
            y2_event more = {0};
            while (clock_now() - drawn < .05 && (more = y2_wait(p, 0)).kind == Y2_PRESSED && (more.button == Y2_WHEEL_ON || more.button == Y2_WHEEL_BACK)) {
                to = s->focus + (more.button == Y2_WHEEL_ON ? by : -by);
                s->focus = to < 0 || !s->count ? 0 : to >= s->count ? s->count - 1 : to;
            }
            if (more.kind == Y2_END) return Y2_MUST_END;
            if (more.kind == Y2_RELEASED && more.button == Y2_BACK) { coming = -1; return Y2_WENT_BACK; }
            if (more.kind == Y2_PRESSED && more.button == Y2_SELECT && s->count) { coming = 1; return s->focus; }
            common(&more);
        }
        paint = true;
    }
}
typedef struct { const char *const *items; } choices;
static void choice(void *of, int i, look_row *r) { snprintf(r->label, sizeof(r->label), "%s", ((choices *)of)->items[i]); }
int menu_page(y2_program *p, scene *under, const char *title, const char *body, const char *const *items, int count) {
    choices c = {items};
    scene s = new_scene(L_sheet, title);
    s.body = body; s.count = count; s.row = choice; s.of = &c; s.under = under;
    coming = 0;
    int row = list_page(p, &s);
    coming = 0;
    return row;
}
/* The room for a page's own words: where the skin has its rows. */
static void room(scene *s, int *x, int *y, int *w, int *h) {
    bool known = s->w > 100 && s->h > 100;
    *x = (known ? s->x : 0) + 14; *y = (known ? s->y : 40) + 8; *w = (known ? s->w : WIDE) - 32; *h = (known ? s->h : HIGH - 44) - 14;
    if (*y + *h > HIGH - 6) *h = HIGH - 6 - *y;
}
int text_page(y2_program *p, const char *title, const char *text) {
    scene s = new_scene(L_list, title);
    int first = 0, slide = coming, x, y, w, h, f = page_font(), all = 0, shown = 1;
    coming = 0;
    for (bool paint = true;;) {
        if (paint && y2_lit(p)) {
            look_draw(&s);
            room(&s, &x, &y, &w, &h);
            int line = put_lines(0, 0, (float)w, "x", f, 0, 0, 0, 0) ? (int)text_line(f) : 20;
            shown = h / line;
            all = put_lines((float)x, (float)y, (float)w, text, f, look->palette[P_text], 0, first, shown);
            if (all > shown) {
                int size = h * shown / all;
                put_round((float)(x + w + 8), (float)y, 4, (float)h, 2, 0, (look->palette[P_dim] & 0xFFFFFF00u) | 0x40);
                put_round((float)(x + w + 8), (float)(y + (h - size) * first / (all - shown)), 4, (float)size, 2, 0, look->palette[P_accent]);
            }
            look_show(p, slide);
            slide = 0;
        }
        y2_event e = y2_wait(p, pause_for(&s));
        paint = e.kind == Y2_REDRAW || e.kind == Y2_NOTHING || common(&e);
        if (e.kind == Y2_END) return Y2_MUST_END;
        if ((e.kind == Y2_RELEASED && e.button == Y2_BACK) || (e.kind == Y2_PRESSED && e.button == Y2_SELECT)) { coming = -1; return e.button == Y2_BACK ? Y2_WENT_BACK : 0; }
        if (e.kind == Y2_PRESSED && e.button == Y2_WHEEL_ON && first + shown < all) { first++; paint = true; }
        if (e.kind == Y2_PRESSED && e.button == Y2_WHEEL_BACK && first > 0) { first--; paint = true; }
    }
}
/* ---- Now Playing: the wheel is the volume; after Select it goes through the song ---- */
int playing_page(y2_program *p) {
    scene s = new_scene(L_now_playing, "Now Playing"), over_it;
    int slide = coming;
    double volume_until = 0, seek = -1, seek_since = 0;
    int seek_in = 0;                     /* the song it goes through */
    coming = 0;
    for (bool paint = true;;) {
        double now = clock_now();
        if (seek >= 0 && (now - seek_since > 5 || audio_now().index != seek_in)) seek = -1;     /* forgotten, or another song by now */
        bool volume = now < volume_until;
        if (paint && y2_lit(p)) {
            s.seek = seek;
            if (volume || seek >= 0) {
                bool own = look->layout[L_scrub][1] > 0;
                over_it = new_scene(seek < 0 ? L_volume : own ? L_scrub : L_toast, NULL);
                if (seek >= 0 && !own) over_it.message = "Turn to seek · Select to confirm";
                over_it.under = &s; over_it.seek = seek;
                look_draw(&over_it);
                s.moving = over_it.moving;
            } else look_draw(&s);
            look_show(p, slide);
            slide = 0;
        }
        y2_event e = y2_wait(p, s.moving ? beat() : volume || seek >= 0 ? 400 : audio_now().playing ? 500 : 5000);
        paint = true;
        if (e.kind == Y2_END) return Y2_MUST_END;
        if (e.kind == Y2_RELEASED && e.button == Y2_BACK) {
            if (seek < 0) { coming = -1; return Y2_WENT_BACK; }
            seek = -1;
        }
        if (common(&e)) { seek = -1; continue; }
        if (e.kind != Y2_PRESSED) continue;
        audio_state a = audio_now();
        if (e.button == Y2_SELECT) {
            if (seek >= 0) { if (a.index == seek_in) audio_seek(seek); seek = -1; }
            else if (a.seconds > 0) { seek = a.at; seek_in = a.index; seek_since = clock_now(); volume_until = 0; }
        }
        if (e.button != Y2_WHEEL_ON && e.button != Y2_WHEEL_BACK) continue;
        int way = e.button == Y2_WHEEL_ON ? 1 : -1;
        if (seek < 0) { audio_volume(way); volume_until = clock_now() + 2; continue; }
        bool fast;
        seek += way * (stride(1000, &fast) > 1 ? 10 : 3);
        seek = seek < 0 ? 0 : seek > a.seconds ? a.seconds : seek;
        seek_since = clock_now();
    }
}
/* ---- The covers ---- */
static struct { double at; int count; void (*row)(void *, int, look_row *, char *, size_t); void *of; } flow;
#define SIDE 168
#define BASE 212                         /* where the covers stand */
/* One cover, turned: its left and right edge on the screen and how high it is there. */
static void slab(const uint32_t *from, float x0, float x1, float h0, float h1, float shade) {
    uint32_t bg = look->palette[P_bg], plain = over(bg) == 0xFFFFFFFF ? 0x2A2D34 : 0xC4C8CE;
    int first = (int)ceilf(x0), last = (int)ceilf(x1);
    for (int x = first < 0 ? 0 : first; x < last && x < WIDE; x++) {
        float t = ((float)x - x0) / (x1 - x0), high = h0 + (h1 - h0) * t;
        float u = t * h1 / (h0 + (h1 - h0) * t);     /* nearer parts are wider: 1/z goes evenly */
        int column = (int)(u * THUMB);
        column = column < 0 ? 0 : column >= THUMB ? THUMB - 1 : column;
        float top = (float)BASE - (SIDE + high) / 2 , bottom = top + high;
        int y0 = (int)roundf(top), y1 = (int)roundf(bottom);
        for (int y = y0 < 0 ? 0 : y0; y < y1 + 52 && y < HIGH; y++) {
            bool mirror = y >= y1;
            float v = mirror ? ((float)(2 * y1 - y) - .5f - top) / high : ((float)y + .5f - top) / high;
            if (v < 0) break;
            int line = (int)(v * THUMB);
            line = line >= THUMB ? THUMB - 1 : line;
            uint32_t c = from ? from[line * THUMB + column] : plain;
            float strong = shade * (mirror ? .32f * (1 - (float)(y - y1) / 52) : 1);
            unsigned k = (unsigned)(strong * 256);
            uint32_t made = 0;
            for (int s = 0; s < 24; s += 8) made |= (((c >> s & 255) * k + (bg >> (s + 8) & 255) * (256 - k)) >> 8) << s;
            canvas[y * WIDE + x] = made;
        }
    }
    if (!from && h0 == h1) put_icon(I_note, (x0 + x1) / 2 - 32, (float)BASE - SIDE / 2.f - 32, 64, look->palette[P_dim]);
}
static void covers(scene *s) {
    put_rect(0, 0, WIDE, HIGH, look->palette[P_bg]);
    int middle = (int)lround(flow.at);
    for (int far = 5; far >= 0; far--) for (int side = -1; side <= 1; side += 2) {
        int i = middle + side * far;
        if ((far == 0 && side > 0) || i < 0 || i >= flow.count) continue;
        look_row r = {.cover = -1};
        flow.row(flow.of, i, &r, NULL, 0);
        const uint32_t *from = r.cover >= 0 ? cover_of(r.cover) : NULL;
        float off = (float)(i - flow.at), turn = fminf(fabsf(off), 1), way = off < 0 ? -1 : 1;
        float centre = 240 + way * (turn * 128 + fmaxf(fabsf(off) - 1, 0) * 40), wide = SIDE + (58 - SIDE) * turn;
        float near = SIDE - 22 * turn, away = SIDE - 62 * turn;      /* the edge to the middle is farther away */
        float shade = 1 - .3f * turn - .07f * fmaxf(fabsf(off) - 1, 0);
        slab(from, centre - wide / 2, centre + wide / 2, way < 0 ? near : away, way < 0 ? away : near, fmaxf(shade, .3f));
    }
    if (!s->captions) return;
    put_text(20, 276, 440, 28, s->flow[0], row_font(NULL), look->palette[P_text], 1);
    put_text(20, 304, 440, 22, s->flow[1], page_font(), look->palette[P_muted], 1);
}
int flow_page(y2_program *p, int count, int start, void (*row)(void *, int, look_row *, char *, size_t), void *of) {
    scene s = new_scene(L_cover_flow, "Covers");
    int slide = coming;
    double before = clock_now();
    static look_row r;
    static char detail[100];
    flow.count = count; flow.row = row; flow.of = of;
    s.native = covers; s.count = count; s.focus = start < count ? start : 0;
    flow.at = s.focus;
    s.flow[0] = r.label; s.flow[1] = r.detail; s.flow[2] = detail;
    coming = 0;
    for (bool paint = true;;) {
        double now = clock_now(), away = s.focus - flow.at;
        double step = 1 - exp(-(now - before) * 11);
        before = now;
        flow.at = fabs(away) < .01 ? s.focus : flow.at + away * step;
        if (fabs(s.focus - flow.at) > 6) flow.at = s.focus + (flow.at < s.focus ? -6 : 6);
        if ((paint || away != 0) && y2_lit(p)) {
            memset(&r, 0, sizeof(r)); r.cover = -1; detail[0] = 0;
            row(of, s.focus, &r, detail, sizeof(detail));
            look_draw(&s);
            look_show(p, slide);
            slide = 0;
        }
        bool turning = flow.at != s.focus;
        y2_event e = y2_wait(p, turning ? 12 : pause_for(&s));
        if (!turning) before = clock_now();
        paint = e.kind == Y2_REDRAW || e.kind == Y2_NOTHING || common(&e);
        if (e.kind == Y2_END) return Y2_MUST_END;
        if (e.kind == Y2_RELEASED && e.button == Y2_BACK) { coming = -1; return Y2_WENT_BACK; }
        if (e.kind != Y2_PRESSED) continue;
        if (e.button == Y2_SELECT) { coming = 1; return s.focus; }
        bool fast;
        int by = e.button == Y2_WHEEL_ON ? 1 : e.button == Y2_WHEEL_BACK ? -1 : 0;
        if (by) by *= stride(count, &fast);
        int to = s.focus + by;
        s.focus = to < 0 ? 0 : to >= count ? count - 1 : to;
    }
}
