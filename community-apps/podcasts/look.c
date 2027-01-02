/* What several pages draw, and words for days, times and sizes. SPDX-License-Identifier: MIT */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "app.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

const char *plural(int count) { return count == 1 ? "" : "s"; }
void ago(int64_t when, char *text, size_t size) {
    int64_t minutes = when ? ((int64_t)time(NULL) - when) / 60 : -1;
    if (minutes < 0) snprintf(text, size, "%s", when ? "Before" : "Never");         /* the player's clock was wrong once */
    else if (minutes < 2) snprintf(text, size, "Just now");
    else if (minutes < 60) snprintf(text, size, "%d min ago", (int)minutes);
    else if (minutes < 48 * 60) snprintf(text, size, "%d h ago", (int)(minutes / 60));
    else snprintf(text, size, "%d days ago", (int)(minutes / 1440));
}
void day_text(const char *day, char *text, size_t size) {
    static const char months[][4] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    int y, m, d;
    *text = 0;
    if (sscanf(day, "%d-%d-%d", &y, &m, &d) == 3 && m >= 1 && m <= 12) snprintf(text, size, "%d %s %d", d, months[m - 1], y);
}
static void length_text(int seconds, char *text, size_t size) {
    int minutes = (seconds + 30) / 60;
    if (seconds < 60) snprintf(text, size, "%d s", seconds);
    else if (minutes < 60) snprintf(text, size, "%d min", minutes);
    else if (minutes % 60) snprintf(text, size, "%d h %d min", minutes / 60, minutes % 60);
    else snprintf(text, size, "%d h", minutes / 60);
}
void episode_line(const episode *e, char *text, size_t size) {
    char day[24], length[24] = "";
    day_text(e->day, day, sizeof(day));
    if (e->seconds) length_text(e->seconds, length, sizeof(length));
    snprintf(text, size, "%s%s%s", day, *day && *length ? " · " : "", length);
}
int64_t size_of(const episode *e) {
    if (e->size) return e->size;
    return (e->seconds ? e->seconds : 2700) * (int64_t)16000;        /* 128 kbit/s */
}
int card_title(y2_program *p, int y, const char *text, int lines) {
    return y2_write_lines(p, Y2_CARD_X, y, Y2_CARD_W, lines, text, Y2_S15, Y2_TEXT, Y2_LEFT) + 8;
}
void card_words(y2_program *p, int y, const char *text) {
    int lines = (Y2_CARD_END - y) / (y2_face_height(Y2_R13) + 1);
    if (lines > 0) y2_write_lines(p, Y2_CARD_X, y, Y2_CARD_W, lines, text, Y2_R13, Y2_MUTED, Y2_LEFT);
}
int card_art(y2_program *p, const uint32_t *pixels, int y) {
    if (pixels) y2_round_image(p, Y2_CARD_X, y, ART, ART, pixels, 10);
    else y2_tile(p, Y2_ICON_PODCAST, Y2_CARD_X, y, ART, 10, Y2_TILE_PURPLE);
    return y + ART + 10;
}
bool storage_of(app *a, y2_storage *found) {
    y2_storage there[2];
    for (int i = y2_music_storages(a->p, there); i-- > 0;)
        if (!strcmp(there[i].id, a->storage)) { *found = there[i]; return true; }
    return false;
}
int used_part(const y2_storage *s) { return s->total > 0 ? (int)((s->total - s->free) * 1000 / s->total) : 0; }
