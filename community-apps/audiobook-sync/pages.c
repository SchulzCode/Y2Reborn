// SPDX-License-Identifier: MIT
#include "shelf.h"
#include <stdio.h>
#include <string.h>

void clipped(int x, int y, int width, const char *text, uint32_t color, y2_size size, y2_program *p) {
    size_t len = strnlen(text, 240);
    while (len && ((unsigned char)text[len] & 192U) == 128U)
        len--;
    char cut[244] = {0};
    memcpy(cut, text, len);
    if (text[len] || y2_text_width(cut, size) > width) {
        size_t bytes = y2_text_fit(cut, width - 30, size);
        if (bytes > len)
            bytes = len;
        memcpy(cut + bytes, "…", 4);
    }
    y2_text_sized(p, x, y, cut, color, size);
}

static const char *row_note(State state, const char *note) {
    if (state == SAVED)
        note = "Downloaded";
    if (state == ACTIVE)
        note = "Downloading";
    if (state == WAITING)
        note = "Queued";
    if (state == FAILED)
        note = "Download failed";
    return note;
}

static void centered(y2_program *p, int y, const char *label, uint32_t color, y2_size size) {
    int width = y2_text_width(label, size);
    clipped(width > 448 ? 16 : (480 - width) / 2, y, 448, label, color, size, p);
}

typedef struct {
    int from, target, seen;
    int64_t start, next;
} Glide;

static int position_at(const Glide *g, int64_t now) {
    int64_t remaining = 150 - (now - g->start);
    if (remaining <= 0 || g->from == g->target)
        return g->target;
    return g->target + (int)((g->from - g->target) * remaining * remaining / (150 * 150));
}

static void retarget(Glide *g, int before, int at, int last) {
    int64_t now = y2_ms();
    int from = position_at(g, now);
    int target = at * COVER_STEP;
    // Skip non-book actions and bound visual lag during rapid scrolling.
    if (!before || !at || before >= last || at >= last)
        from = target;
    else if (from < target - 2 * COVER_STEP)
        from = target - 2 * COVER_STEP;
    else if (from > target + 2 * COVER_STEP)
        from = target + 2 * COVER_STEP;
    g->from = from;
    g->target = target;
    g->start = now;
    g->seen = -1;
}

static void draw_flow(y2_program *p, const Book *const *entries, int last, int pos) {
    int mid = (pos + COVER_STEP / 2) / COVER_STEP;
    if (pos == mid * COVER_STEP) {
        y2_fill(p, 162, 52, 156, 156, y2_style.accent);
        draw_cover(p, entries[mid]->id, 164, 54, 152);
    } else
        flow_cover(p, entries[mid]->id, mid * COVER_STEP - pos);
    for (int d = 1; d <= 3; d++) {
        if (mid > d)
            flow_cover(p, entries[mid - d]->id, (mid - d) * COVER_STEP - pos);
        if (mid + d < last)
            flow_cover(p, entries[mid + d]->id, (mid + d) * COVER_STEP - pos);
    }
}

static void flow_caption(y2_program *p, const Book *book) {
    char byline[224], voice[216] = "";
    snprintf(byline, sizeof(byline), "%s%s%s", book->author,
             *book->author && *book->duration ? "  ·  " : "", book->duration);
    if (*book->narrator)
        snprintf(voice, sizeof(voice), "Read by %s", book->narrator);
    State state = state_for(book->id);
    const char *note = row_note(state, voice);
    centered(p, *note ? 211 : 218, book->title, y2_style.text, Y2_NORMAL);
    centered(p, *note ? 247 : 260, byline, y2_style.dim, Y2_SMALL);
    centered(p, 274, note, state == ABSENT ? y2_style.dim : y2_style.accent, Y2_SMALL);
}

static void draw_rows(y2_program *p, const char *title, const y2_item *rows, const Book *const *entries,
                      int count, int last, int at, int pos) {
    char position[32];
    snprintf(position, sizeof(position), "%d / %d", at, last - 1);
    bool book = at > 0 && at < last;
    heading(p, title, book ? position : NULL);
    if (book) {
        draw_flow(p, entries, last, pos);
        flow_caption(p, entries[at]);
    } else {
        panel(p, 94, 72, true);
        centered(p, 110, rows[at].label, y2_style.on_accent, Y2_NORMAL);
        y2_present(p);
        return;
    }
    y2_fill(p, 18, 302, 444, 1, 0x314359);
    char hint[56] = "Select: details";
    if (at == 1)
        snprintf(hint, sizeof(hint), "Wheel back: %s", rows[0].label);
    else if (at + 1 == last && last < count)
        snprintf(hint, sizeof(hint), "Wheel on: %s", rows[last].label);
    y2_text_sized(p, 18, 316, hint, y2_style.accent, Y2_SMALL);
    y2_text_sized(p, 316, 316, "Play: queue", y2_style.dim, Y2_SMALL);
    y2_present(p);
}

static int move_selection(y2_event e, int at, int count, int64_t *down) {
    if (e.button == Y2_WHEEL_ON && at + 1 < count)
        at++;
    if (e.button == Y2_WHEEL_BACK && at > 0)
        at--;
    if (e.button == Y2_PREVIOUS)
        at = at > 5 ? at - 5 : 0;
    if (e.button == Y2_NEXT)
        at = at + 5 < count ? at + 5 : count - 1;
    if (e.button == Y2_SELECT)
        *down = y2_ms();
    return at;
}

// Let input interrupt every frame. Skip missed deadlines instead of replaying frames.
static int render_browser(y2_program *p, const char *title, const y2_item *rows,
                          const Book *const *entries, int count, int last, int at, Glide *g) {
    if (!y2_lit(p))
        return 100;
    int64_t now = y2_ms();
    int version = art_version() + queue_version();
    if (g->from == g->target && g->seen == version)
        return 100;
    if (now >= g->next) {
        int pos = position_at(g, now);
        draw_rows(p, title, rows, entries, count, last, at, pos);
        g->seen = version;
        g->next = now + 17;
        if (pos == g->target) {
            g->from = pos;
            return 100;
        }
    }
    int64_t wait = g->next - y2_ms();
    return wait > 0 ? (int)wait : 0;
}

int book_rows(App *a, const char *title, const y2_item *rows, const Book *const *entries, int count,
              int last, int at) {
    Glide glide = {.from = at * COVER_STEP, .target = at * COVER_STEP, .seen = -1};
    int64_t down = -1;
    for (;;) {
        int delay = render_browser(a->p, title, rows, entries, count, last, at, &glide);
        y2_event e = y2_wait(a->p, delay);
        if (e.kind == Y2_END)
            return Y2_MUST_END;
        if (e.kind == Y2_REDRAW)
            glide.seen = -1;
        if (e.kind == Y2_RELEASED && e.button == Y2_BACK)
            return Y2_WENT_BACK;
        if (e.kind == Y2_RELEASED && e.button == Y2_SELECT && down >= 0)
            return at;
        if (e.kind == Y2_PRESSED) {
            int before = at;
            at = move_selection(e, at, count, &down);
            if (at != before)
                retarget(&glide, before, at, last);
        }
        if ((e.kind == Y2_PRESSED && e.button == Y2_PLAY) || (down >= 0 && y2_ms() - down >= 650)) {
            queue_page(a);
            if (a->end)
                return Y2_MUST_END;
            down = -1;
            glide.seen = -1;
        }
    }
}

static void book_title(y2_program *p, const char *title) {
    size_t split = y2_text_fit(title, 274, Y2_NORMAL);
    if (split && split < strlen(title)) {
        size_t word = split;
        while (word && title[word] != ' ')
            word--;
        if (word)
            split = word;
        char line[sizeof(((Book *)0)->title)];
        memcpy(line, title, split);
        line[split] = 0;
        y2_text(p, 186, 53, line, y2_style.text);
        title += split;
        if (*title == ' ')
            title++;
    }
    clipped(186, 87, 274, title, y2_style.text, Y2_NORMAL, p);
}

static void audio_info(App *a) {
    const char *format = a->parts[0].ext;
    int64_t bytes = 0;
    bool known = true;
    for (int i = 0; i < a->length; i++) {
        if (strcmp(format, a->parts[i].ext))
            format = "Mixed";
        int64_t length = a->parts[i].size;
        if (length <= 0 || length > INT64_MAX - bytes)
            known = false;
        else
            bytes += length;
    }
    char size[48] = "";
    if (known) {
        char amount[32];
        y2_size_text(bytes, amount, sizeof(amount));
        snprintf(size, sizeof(size), "  ·  %s", amount);
    }
    char info[112];
    snprintf(info, sizeof(info), "%s%s%s%s", a->book.duration, *a->book.duration ? "  ·  " : "", format,
             size);
    clipped(186, 187, 278, info, y2_style.accent, Y2_SMALL, a->p);
}

enum { VISIBLE_LINES = 6 };

static void wrap_text(Summary *summary, const char *text) {
    const char *at = text;
    while (*at) {
        summary->starts[summary->lines++] = (uint16_t)(at - text);
        at += y2_text_fit(at, 428, Y2_SMALL);
        while (*at == ' ' || *at == '\n')
            at++;
    }
}

static int prepare_summary(Summary *summary) {
    if (!summary)
        return 0;
    wrap_text(summary, summary->series);
    summary->series_lines = summary->lines;
    if (!*summary->text && summary->lines <= 1)
        return 0;
    wrap_text(summary, summary->text);
    return summary->lines > VISIBLE_LINES ? summary->lines - VISIBLE_LINES + 1 : 1;
}

static void draw_summary(y2_program *p, Summary *summary, int last) {
    for (int i = 0; i < VISIBLE_LINES; i++) {
        int line = summary->top - 1 + i;
        if (line >= summary->lines)
            break;
        bool series = line < summary->series_lines;
        char *start = (series ? summary->series : summary->text) + summary->starts[line];
        size_t n = y2_text_fit(start, 428, Y2_SMALL);
        char saved = start[n];
        start[n] = 0;
        y2_text_sized(p, 18, 59 + 31 * i, start, series ? y2_style.accent : y2_style.text, Y2_SMALL);
        start[n] = saved;
    }
    if (last > 1) {
        int height = 180 * VISIBLE_LINES / summary->lines;
        if (height < 12)
            height = 12;
        int y = 60 + (180 - height) * (summary->top - 1) / (last - 1);
        y2_fill(p, 459, 60, 4, 180, 0x334760);
        y2_fill(p, 459, y, 4, height, y2_style.accent);
    }
}

static void overview(App *a) {
    y2_program *p = a->p;
    draw_cover(p, a->book.id, 18, 66, 152);
    book_title(p, a->book.title);
    clipped(186, 125, 274, a->book.author, y2_style.text, Y2_SMALL, p);
    if (*a->book.narrator) {
        char voice[216];
        snprintf(voice, sizeof(voice), "Read by %s", a->book.narrator);
        clipped(186, 155, 274, voice, y2_style.dim, Y2_SMALL, p);
    }
    audio_info(a);
    if (a->summary && *a->summary->series)
        centered(p, 220, a->summary->series, y2_style.accent, Y2_SMALL);
}

static void draw_details(App *a, State state, bool allowed, int last) {
    y2_program *p = a->p;
    char parts[64];
    snprintf(parts, sizeof(parts), "%d %s  ·  %s", a->length, a->length == 1 ? "file" : "files",
             !strcmp(a->account.storage, "sd") ? "SD card" : "Internal storage");
    bool reading = last && a->summary->top;
    heading(p, reading ? "Description" : "Book details", parts);
    if (reading)
        draw_summary(p, a->summary, last);
    else
        overview(a);
    panel(p, 253, 54, true);
    const char *action = state == FAILED ? "Retry download" : "Add to queue";
    centered(p, 261, allowed ? action : row_note(state, ""), y2_style.on_accent, Y2_NORMAL);
    const char *hint = "Back: browse    ·    Play: queue";
    if (last)
        hint = reading ? "Wheel: scroll  ·  Back: browse  ·  Play: queue"
                       : "Wheel: more  ·  Back: browse  ·  Play: queue";
    centered(p, 318, hint, y2_style.dim, Y2_SMALL);
    y2_present(p);
}

static bool scroll_summary(Summary *summary, y2_event e, int last) {
    if (!last || (e.button != Y2_WHEEL_ON && e.button != Y2_WHEEL_BACK))
        return false;
    int next = summary->top + (e.button == Y2_WHEEL_ON ? 1 : -1);
    if (next < 0 || next > last)
        return false;
    summary->top = next;
    return true;
}

bool details(App *a) {
    y2_program *p = a->p;
    int seen = -1;
    int last = prepare_summary(a->summary);
    while (!a->end) {
        int version = art_version() + queue_version();
        State state = a->downloaded ? SAVED : state_for(a->book.id);
        bool allowed = state == ABSENT || state == FAILED;
        if (seen != version && y2_lit(p)) {
            draw_details(a, state, allowed, last);
            seen = version;
        }
        y2_event e = y2_wait(p, 250);
        if (e.kind == Y2_END)
            a->end = true;
        if (e.kind == Y2_REDRAW)
            seen = -1;
        if (e.kind == Y2_RELEASED && e.button == Y2_BACK)
            return false;
        if (e.kind != Y2_PRESSED)
            continue;
        if (scroll_summary(a->summary, e, last))
            seen = -1;
        if (e.button == Y2_SELECT && allowed)
            return true;
        if (e.button == Y2_PLAY || e.button == Y2_SELECT) {
            queue_page(a);
            seen = -1;
        }
    }
    return false;
}
