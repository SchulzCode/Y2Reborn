/* Pages with a chart; the wheel goes through it, and the chosen part is told in words. SPDX-License-Identifier: MIT */
#include "app.h"
#include <stdio.h>
#include <string.h>

enum { LEFT = EDGE + 44, READING = 54, MONTHS_MAX = 24, COLUMNS_MAX = 31 };

/* ---- Time listened: a column for each day, or for each month ---- */

typedef struct { int first, count; bool months; int64_t seconds[COLUMNS_MAX]; int plays[COLUMNS_MAX]; } columns;

static columns count_columns(const app *a) {
    int first = first_day(a), last = today(a);
    columns c = {.months = !periods[a->period].days || periods[a->period].days > COLUMNS_MAX};
    c.first = c.months ? month_of(first) : first;
    c.count = (c.months ? month_of(last) : last) - c.first + 1;
    if (c.months) {                                               /* a year has 12 columns; everything 6 to 24 */
        int want = periods[a->period].days ? 12 : c.count < 6 ? 6 : c.count > MONTHS_MAX ? MONTHS_MAX : c.count;
        c.first += c.count - want;
        c.count = want;
    }
    span plays = plays_now(a);
    for (const play *p = plays.all; p < plays.all + plays.count; p++) {
        int day = day_of(p->at), at = (c.months ? month_of(day) : day) - c.first;
        if (at < 0 || at >= c.count) continue;
        c.seconds[at] += p->seconds;
        c.plays[at]++;
    }
    return c;
}

/* A step for the lines behind the columns that gives two to four of them. */
static int line_step(int64_t most) {
    static const int minutes[] = {5, 10, 20, 30, 60, 120, 180, 300, 600, 1200, 3000, 6000, 12000};
    for (size_t i = 0; i < sizeof(minutes) / sizeof(*minutes); i++) if (most <= minutes[i] * 60 * 3) return minutes[i] * 60;
    return (int)(most / 3) + 1;
}
static void line_text(int seconds, char *text, size_t size) {
    if (seconds % 3600) snprintf(text, size, "%dm", seconds / 60); else snprintf(text, size, "%dh", seconds / 3600);
}

static void column_name(const columns *c, int at, bool full, char *text, size_t size) {
    static const char *const months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    int key = c->first + at;
    if (!c->months) day_text(key, full ? "%a %-d %b" : c->count > 7 ? "%-d" : "%a", text, size);
    else if (full) snprintf(text, size, "%s %d", months[key % 12], key / 12);
    else snprintf(text, size, "%s", months[key % 12]);
}

static void draw_columns(const app *a, const columns *c, int chosen) {
    int bottom = y2_height(a->p) - 40, high = bottom - 112, right = y2_width(a->p) - EDGE;
    int slot = (right - LEFT) / c->count, wide = slot - 2 > 24 ? 24 : slot - 2;
    int64_t most = 1;
    char text[40], name[24];
    for (int i = 0; i < c->count; i++) if (c->seconds[i] > most) most = c->seconds[i];
    int step = line_step(most), lines = (int)((most + step - 1) / step);
    for (int i = 0; i <= lines; i++) {
        int y = bottom - high * i / lines;
        y2_fill(a->p, LEFT, y, right - LEFT, 1, look->faint);
        line_text(i * step, text, sizeof(text));
        if (i) right_text(a, LEFT - 8, y - 10, text, y2_style.dim, Y2_SMALL);
    }
    /* As many names as fit, evenly, with the last one always there. */
    int every = (text_width(c->count > 7 && !c->months ? "00" : "Mmm", Y2_SMALL) + 9 + slot) / slot;
    for (int i = 0; i < c->count; i++) {
        int x = LEFT + i * slot + (slot - wide) / 2, h = (int)(c->seconds[i] * high / ((int64_t)lines * step));
        if (c->seconds[i]) draw_column(a, x, bottom, wide, h < 2 ? 2 : h, i == chosen ? look->strong : look->bar);
        if (i == chosen) y2_fill(a->p, x, bottom + 3, wide, 3, y2_style.text);
        column_name(c, i, false, text, sizeof(text));
        int middle = LEFT + i * slot + slot / 2 - text_width(text, Y2_SMALL) / 2;
        if ((c->count - 1 - i) % every == 0) write_text(a, middle, bottom + 12, text, y2_style.dim, Y2_SMALL);
    }
    column_name(c, chosen, true, name, sizeof(name));
    time_text(c->seconds[chosen], text, sizeof(text));
    strong_text(a, EDGE, READING, text, look->strong, Y2_NORMAL);
    snprintf(text, sizeof(text), "%s, %d %s", name, c->plays[chosen], c->plays[chosen] == 1 ? "play" : "plays");
    right_text(a, right, READING + 9, text, y2_style.dim, Y2_SMALL);
}

static int last_with_music(const columns *c) {
    for (int i = c->count - 1; i >= 0; i--) if (c->plays[i]) return i;
    return c->count - 1;
}

bool listened_page(app *a) {
    columns c = count_columns(a);
    for (int at = last_with_music(&c);;) {
        draw_page(a, "Time Listened", true);
        draw_columns(a, &c, at);
        y2_present(a->p);
        did what;
        while ((what = next(a, &at, c.count, true, -1)) == DID_NOTHING || what == DID_SELECT) {}
        if (what == DID_END) return false;
        if (what == DID_BACK) return true;
        if (what == DID_PERIOD) { c = count_columns(a); at = last_with_music(&c); }
    }
}

/* ---- When you listen: days of the week by hours ---- */

typedef struct { int plays[7][24], by_hour[24], most, day, hour; } week;

static week count_week(const app *a) {
    week w = {0};
    span plays = plays_now(a);
    for (const play *p = plays.all; p < plays.all + plays.count; p++) {
        int day = weekday_of(day_of(p->at)), hour = hour_of(p->at);
        w.by_hour[hour]++;
        if (++w.plays[day][hour] > w.most) { w.most = w.plays[day][hour]; w.day = day; w.hour = hour; }
    }
    return w;
}

static uint32_t shade(int plays, int most) {
    return look->heat[plays ? 1 + (plays * 4 - 1) / most : 0];
}

static void draw_week(const app *a, const week *w, int chosen) {
    static const char *const days[] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
    int cell = (y2_width(a->p) - EDGE - LEFT) / 24, row = 27, top = 104;
    char text[64];
    for (int day = 0; day < 7; day++) {
        write_text(a, EDGE, top + day * row + 4, days[day], y2_style.dim, Y2_SMALL);
        for (int hour = 0; hour < 24; hour++)
            y2_fill(a->p, LEFT + hour * cell, top + day * row, cell - 2, row - 2, shade(w->plays[day][hour], w->most));
    }
    y2_fill(a->p, LEFT + chosen * cell, top + 7 * row + 1, cell - 2, 3, y2_style.text);
    for (int hour = 0; hour < 24; hour += 6) {
        snprintf(text, sizeof(text), "%d:00", hour);
        write_text(a, LEFT + hour * cell, top + 7 * row + 10, text, y2_style.dim, Y2_SMALL);
    }
    snprintf(text, sizeof(text), "%d:00 to %d:00", chosen, chosen + 1);
    strong_text(a, EDGE, READING, text, look->strong, Y2_NORMAL);
    snprintf(text, sizeof(text), "%d %s", w->by_hour[chosen], w->by_hour[chosen] == 1 ? "play" : "plays");
    right_text(a, y2_width(a->p) - EDGE, READING + 9, text, y2_style.dim, Y2_SMALL);
    snprintf(text, sizeof(text), "Most: %s %d:00", days[w->day], w->hour);
    if (w->most) right_text(a, y2_width(a->p) - EDGE, top + 7 * row + 32, text, y2_style.dim, Y2_SMALL);
}

bool hours_page(app *a) {
    week w = count_week(a);
    for (int at = w.hour;;) {
        draw_page(a, "When You Listen", true);
        draw_week(a, &w, at);
        y2_present(a->p);
        did what;
        while ((what = next(a, &at, 24, true, -1)) == DID_NOTHING || what == DID_SELECT) {}
        if (what == DID_END) return false;
        if (what == DID_BACK) return true;
        if (what == DID_PERIOD) { w = count_week(a); at = w.hour; }
    }
}
