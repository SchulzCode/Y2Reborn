// SPDX-License-Identifier: MIT
#include "shelf.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CAPACITY 64
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER;
static pthread_t worker;
static App transfer;
static BookProgress latest;

void publish_progress(BookProgress value) {
    pthread_mutex_lock(&lock);
    latest = value;
    pthread_mutex_unlock(&lock);
}

static Entry jobs[CAPACITY];
static int count;
static bool stop;
static atomic_int job_version;
int queue_version(void) {
    return atomic_load(&job_version);
}

static int find(const char *id) {
    for (int i = 0; i < count; i++)
        if (!strcmp(jobs[i].id, id))
            return i;
    return -1;
}

static int waiting(void) {
    for (int i = 0; i < count; i++)
        if (jobs[i].state == WAITING)
            return i;
    return -1;
}

bool pending(void) {
    pthread_mutex_lock(&lock);
    bool busy = waiting() >= 0;
    for (int i = 0; i < count; i++)
        if (jobs[i].state == ACTIVE)
            busy = true;
    pthread_mutex_unlock(&lock);
    return busy;
}

void clear_history(void) {
    pthread_mutex_lock(&lock);
    count = 0;
    pthread_mutex_unlock(&lock);
}

State state_for(const char *id) {
    pthread_mutex_lock(&lock);
    int i = find(id);
    State state = i < 0 ? ABSENT : jobs[i].state;
    pthread_mutex_unlock(&lock);
    return state;
}

static void remove_at(int index) {
    atomic_fetch_add(&job_version, 1);
    count--;
    memmove(jobs + index, jobs + index + 1, (size_t)(count - index) * sizeof(Entry));
}

bool enqueue(const char *id, const char *title) {
    if (!valid_id(id))
        return false;
    pthread_mutex_lock(&lock);
    int i = find(id);
    bool ok = i < 0 || jobs[i].state == FAILED;
    if (ok) {
        if (i >= 0)
            remove_at(i);
        if (count == CAPACITY) {
            for (int n = 0; n < count; n++)
                if (jobs[n].state == SAVED) {
                    remove_at(n);
                    break;
                }
        }
        ok = count < CAPACITY;
        if (ok) {
            Entry *job = &jobs[count++];
            *job = (Entry){.state = WAITING};
            snprintf(job->id, sizeof(job->id), "%s", id);
            snprintf(job->title, sizeof(job->title), "%.191s", title);
            atomic_fetch_add(&job_version, 1);
            pthread_cond_signal(&wake);
        }
    }
    pthread_mutex_unlock(&lock);
    return ok;
}

static const char *process(const char *id) {
    transfer.failed = transfer.saved = transfer.skipped = transfer.length = 0;
    transfer.error = NULL;
    transfer.blocked = false;
    transfer.book = (Book){0};
    memcpy(transfer.book.id, id, strlen(id) + 1);
    load_book(&transfer);
    if (!transfer.error && !atomic_load(&transfer.cancel))
        download(&transfer);
    free(transfer.parts);
    transfer.parts = NULL;
    if (atomic_load(&transfer.cancel))
        return "Stopped";
    return transfer.error;
}

static void *consume(void *unused) {
    (void)unused;
    pthread_mutex_lock(&lock);
    while (!stop) {
        int i = waiting();
        if (i < 0) {
            pthread_cond_wait(&wake, &lock);
            continue;
        }
        jobs[i].state = ACTIVE;
        atomic_fetch_add(&job_version, 1);
        Entry current = jobs[i];
        atomic_store(&transfer.cancel, false);
        latest = (BookProgress){0};
        pthread_mutex_unlock(&lock);
        y2_keep_awake(transfer.p, true);
        const char *error = process(current.id);
        y2_keep_awake(transfer.p, false);
        pthread_mutex_lock(&lock);
        i = find(current.id);
        if (i >= 0) {
            jobs[i].state = error || transfer.failed ? FAILED : SAVED;
            jobs[i].error = error;
            jobs[i].failed = transfer.failed;
            jobs[i].missing = transfer.length - transfer.saved - transfer.skipped;
            atomic_fetch_add(&job_version, 1);
        }
        if (transfer.blocked && error) {
            for (int n = 0; n < count; n++)
                if (jobs[n].state == WAITING) {
                    jobs[n].state = FAILED;
                    jobs[n].error = error;
                }
        }
    }
    pthread_mutex_unlock(&lock);
    return NULL;
}

bool queue_start(y2_program *p) {
    transfer.p = p;
    return !pthread_create(&worker, NULL, consume, NULL);
}

void queue_stop(void) {
    pthread_mutex_lock(&lock);
    stop = true;
    atomic_store(&transfer.cancel, true);
    pthread_cond_signal(&wake);
    pthread_mutex_unlock(&lock);
    pthread_join(worker, NULL);
    explicit_bzero(&transfer.account, sizeof(transfer.account));
}

static void change_job(Entry entry) {
    if (entry.state == FAILED) {
        enqueue(entry.id, entry.title);
        return;
    }
    pthread_mutex_lock(&lock);
    int i = find(entry.id);
    if (i >= 0 && jobs[i].state == entry.state) {
        if (entry.state == WAITING)
            remove_at(i);
        if (entry.state == ACTIVE)
            atomic_store(&transfer.cancel, true);
    }
    pthread_mutex_unlock(&lock);
}

static void draw_progress(y2_program *p, int y, uint32_t ink, BookProgress b) {
    if (b.unknown) {
        char status[80], amount[32];
        snprintf(status, sizeof(status), "Part %d of %d", b.part, b.parts);
        clipped(82, y + 38, 378, status, ink, Y2_SMALL, p);
        y2_size_text(b.current, amount, sizeof(amount));
        snprintf(status, sizeof(status), "%s this part", amount);
        clipped(20, y + 91, 298, status, ink, Y2_SMALL, p);
        return;
    }
    if (!b.total) {
        y2_text_sized(p, 82, y + 38, "Checking book and storage…", ink, Y2_SMALL);
        return;
    }
    int64_t received = b.saved + b.current;
    int64_t done = b.existing + received;
    received -= b.reused;
    double fraction = (double)done / (double)b.total;
    int64_t now = y2_ms();
    char eta[48] = "Estimating…";
    if (done == b.total)
        snprintf(eta, sizeof(eta), "Finishing…");
    else if (now - b.updated >= 10000)
        snprintf(eta, sizeof(eta), "No data for 10s+");
    else if (received > 0 && now - b.started >= 1000) {
        double elapsed = (double)(now - b.started) / 1000.0;
        double seconds = (double)(b.total - done) / (double)received * elapsed;
        if (seconds >= 86400)
            snprintf(eta, sizeof(eta), "Over a day left");
        else if (seconds >= 3600)
            snprintf(eta, sizeof(eta), "~%dh %dm left", (int)seconds / 3600, (int)seconds / 60 % 60);
        else if (seconds >= 60)
            snprintf(eta, sizeof(eta), "~%dm %ds left", (int)seconds / 60, (int)seconds % 60);
        else
            snprintf(eta, sizeof(eta), "~%ds left", (int)seconds + 1);
    }
    char line[128], have[32], all[32];
    snprintf(line, sizeof(line), "Part %d of %d  ·  %s", b.part, b.parts, eta);
    clipped(82, y + 38, 378, line, ink, Y2_SMALL, p);
    y2_fill(p, 20, y + 73, 440, 9, ink == y2_style.text ? 0x38465a : 0xe19b50);
    y2_fill(p, 20, y + 73, (int)(440 * fraction), 9, ink == y2_style.text ? y2_style.accent : ink);
    y2_size_text(done, have, sizeof(have));
    y2_size_text(b.total, all, sizeof(all));
    snprintf(line, sizeof(line), "%d%%  ·  %s of %s", (int)(100 * fraction), have, all);
    clipped(20, y + 91, 298, line, ink, Y2_SMALL, p);
}

static void failure_text(const Entry *e, char *note, size_t capacity) {
    if (!e->failed)
        snprintf(note, capacity, "Retry · %s", e->error);
    else if (e->error)
        snprintf(note, capacity, "%d failed · %d left · %s", e->failed, e->missing, e->error);
    else
        snprintf(note, capacity, "%d %s failed · Select to retry", e->failed,
                 e->failed == 1 ? "part" : "parts");
}

static void draw_queue(App *a, Entry *visible, int n, int cursor, BookProgress b) {
    y2_program *p = a->p;
    heading(p, "Downloads", "Play: browse");
    if (!n) {
        panel(p, 98, 116, false);
        y2_text(p, 28, 114, "No downloads yet", y2_style.text);
        y2_text_sized(p, 28, 162, "Open a book and select Add to queue.", y2_style.dim, Y2_SMALL);
    }
    int y = 56;
    for (int i = 0; i < n; i++) {
        Entry *e = visible + i;
        uint32_t ink = i == cursor ? y2_style.on_accent : y2_style.text;
        panel(p, y, e->state == ACTIVE ? 126 : 70, i == cursor);
        draw_cover(p, e->id, 18, y + 9, 52);
        clipped(82, y + 3, 378, e->title, ink, Y2_NORMAL, p);
        const char *status = "Saved";
        char note[240];
        if (e->state == ACTIVE) {
            draw_progress(p, y, ink, b);
            y2_text_sized(p, 324, y + 91, "Back to stop", ink, Y2_SMALL);
            y += 130;
            continue;
        } else if (e->state == WAITING)
            status = "Waiting · Select to remove";
        else if (e->state == FAILED) {
            failure_text(e, note, sizeof(note));
            status = note;
        }
        clipped(82, y + 38, 378, status, ink, Y2_SMALL, p);
        y += 74;
    }
    y2_present(p);
}

static int queue_selection_locked(int at, int total) {
    if (at < 0) {
        at = 0;
        for (int i = 0; i < total; i++)
            if (jobs[i].state == ACTIVE)
                at = i;
    }
    if (at >= total)
        at = total ? total - 1 : 0;
    return at;
}

// Target the job shown when the button was pressed. Never stop its successor.
static void active_locked(Entry *active) {
    for (int i = 0; i < count; i++)
        if (jobs[i].state == ACTIVE)
            *active = jobs[i];
}

static int queue_input(y2_event e, int at, int total, Entry selected) {
    if (e.button == Y2_WHEEL_ON && at + 1 < total)
        return at + 1;
    if (e.button == Y2_WHEEL_BACK && at)
        return at - 1;
    if (e.button == Y2_SELECT && total)
        change_job(selected);
    return at;
}

static int visible_jobs(Entry *visible, int first, int total) {
    int n = total - first > 3 ? 3 : total - first;
    memcpy(visible, jobs + first, (size_t)n * sizeof(Entry));
    return n;
}

void queue_page(App *a) {
    Entry back = {0};
    int at = -1, seen = -1, drawn = -1;
    for (;;) {
        Entry visible[3];
        pthread_mutex_lock(&lock);
        int version = queue_version() + art_version();
        int total = count;
        at = queue_selection_locked(at, total);
        BookProgress b = latest;
        Entry active = {0};
        active_locked(&active);
        int first = at > 2 ? at - 2 : 0;
        int n = visible_jobs(visible, first, total);
        pthread_mutex_unlock(&lock);
        bool dirty = active.state == ACTIVE || version != seen || at != drawn;
        if (dirty && y2_lit(a->p)) {
            draw_queue(a, visible, n, at - first, b);
            drawn = at;
            seen = version;
        }
        y2_event e = y2_wait(a->p, 250);
        if (e.kind == Y2_REDRAW)
            seen = -1;
        if (e.kind == Y2_END) {
            a->end = true;
            return;
        }
        if (e.kind == Y2_RELEASED && e.button == Y2_BACK) {
            if (back.state != ACTIVE)
                return;
            change_job(back);
            back = (Entry){0};
            continue;
        }
        if (e.kind != Y2_PRESSED)
            continue;
        if (e.button == Y2_PLAY)
            return;
        if (e.button == Y2_BACK)
            back = active;
        if (n)
            at = queue_input(e, at, total, visible[at - first]);
    }
}
