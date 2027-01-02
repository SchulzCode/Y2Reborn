// SPDX-License-Identifier: MIT
#include "resume.h"
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The SDK removes its temporary music writer on interruption. Keep a bounded
// prefix in private app storage and replay it through a new writer on retry.
// Only the queue worker accesses it, or sign-out after the queue is idle.
#define MAX_BLOCKS 1024
#define SLOTS 4
typedef struct {
    uint64_t source, book, revision;
    int64_t size;
    int blocks;
} Record;
typedef struct {
    Record record;
    int limit, slot;
} Cache;

static Record previous(y2_program *p, int slot) {
    char name[32];
    snprintf(name, sizeof(name), "resume-v1-%d", slot);
    size_t n = 0;
    char *data = y2_load(p, name, &n);
    Record r = {0};
    if (data && n == sizeof(r))
        memcpy(&r, data, n);
    free(data);
    if (r.blocks < 0 || r.blocks > MAX_BLOCKS)
        return (Record){0};
    return r;
}

static int save_record(y2_program *p, int slot, const Record *r) {
    char name[32];
    snprintf(name, sizeof(name), "resume-v1-%d", slot);
    return y2_save(p, name, r, r->blocks ? sizeof(*r) : 0);
}

static void block_name(char name[48], int slot, int index) {
    snprintf(name, 48, "resume-part-%d-%04d", slot, index);
}

static void clear_slot(y2_program *p, int slot) {
    Record r = previous(p, slot);
    if (!r.blocks)
        return;
    for (int i = 0; i < r.blocks; i++) {
        char name[48];
        block_name(name, slot, i);
        // The SDK can replace private data atomically but has no private unlink.
        if (y2_save(p, name, "", 0))
            return;
    }
    (void)save_record(p, slot, &(Record){0});
}

void discard_resume(y2_program *p) {
    for (int i = 0; i < SLOTS; i++)
        clear_slot(p, i);
}

static int cache_limit(const App *a, int64_t size) {
    y2_storage storage[2];
    int count = y2_music_storages(a->p, storage);
    for (int i = 0; i < count; i++) {
        const y2_storage *s = &storage[i];
        if (strcmp(s->id, "internal") || s->problem)
            continue;
        int64_t room = s->free - 64LL * RANGE_BYTES;
        if (!strcmp(a->account.storage, "internal")) {
            if (room < size)
                return 0;
            room -= size;
        }
        if (room <= 0)
            return 0;
        return room / RANGE_BYTES > MAX_BLOCKS ? MAX_BLOCKS : (int)(room / RANGE_BYTES);
    }
    return 0;
}

static Cache begin_cache(App *a, const Part *file, const char *url) {
    Cache c = {0};
    if (file->size <= RANGE_BYTES)
        return c;
    c.record.source = folder_key(a->account.service, url);
    c.record.book = folder_key(a->account.storage, a->book.id);
    c.record.revision = folder_key(file->id, file->revision);
    c.record.size = file->size;

    // A later file in the queue must not erase an earlier interrupted part.
    int free_slot = -1, available = MAX_BLOCKS;
    for (int i = 0; i < SLOTS; i++) {
        Record old = previous(a->p, i);
        if (old.blocks && old.source == c.record.source && old.book == c.record.book) {
            if (old.revision != c.record.revision || old.size != file->size) {
                clear_slot(a->p, i);
                old = previous(a->p, i);
            } else {
                c.slot = i;
                c.record.blocks = old.blocks;
            }
        }
        if (!old.blocks && free_slot < 0)
            free_slot = i;
        available -= old.blocks;
    }
    if (!c.record.blocks) {
        if (free_slot < 0)
            return c;
        c.slot = free_slot;
    }
    int room = cache_limit(a, file->size);
    c.limit = c.record.blocks + (room < available ? room : available);
    return c;
}

static char *cached(App *a, Cache *c, int64_t offset, size_t *n) {
    int64_t i = offset / RANGE_BYTES;
    if (i >= c->record.blocks)
        return NULL;
    char name[48];
    block_name(name, c->slot, (int)i);
    char *data = y2_load(a->p, name, n);
    if (data && *n == RANGE_BYTES && offset <= c->record.size - RANGE_BYTES)
        return data;
    free(data);
    clear_slot(a->p, c->slot);
    c->limit = c->record.blocks = 0;
    return NULL;
}

static void remember(App *a, Cache *c, int64_t offset, const char *data, size_t n) {
    int i = c->record.blocks;
    if (i >= c->limit || offset != (int64_t)i * RANGE_BYTES || n != RANGE_BYTES ||
        offset >= c->record.size - RANGE_BYTES)
        return;
    char name[48];
    block_name(name, c->slot, i);
    if (y2_save(a->p, name, data, n)) {
        c->limit = 0;
        return;
    }
    c->record.blocks++;
    if (save_record(a->p, c->slot, &c->record)) {
        (void)y2_save(a->p, name, "", 0);
        c->record.blocks--;
        c->limit = 0;
    }
}

// Use bounded HTTP ranges since y2_request buffers its answer. Never append a
// full-body response to an earlier range or commit a short transfer.
static int read_chunk(App *a, const char *url, const char *auth, int64_t offset, char **chunk,
                      size_t *length) {
    int64_t size = a->progress.size;
    int64_t want = size - offset;
    if (want > RANGE_BYTES)
        want = RANGE_BYTES;
    char range[96], *data = NULL;
    snprintf(range, sizeof(range), "Range: bytes=%" PRId64 "-%" PRId64, offset, offset + want - 1);
    const char *headers[] = {auth, range, "Accept-Encoding: identity", NULL};
    size_t n = 0;
    int status = y2_request(a->p, url, &(y2_ask){.headers = headers}, &data, &n);
    if (!data ||
        !((status == 206 && (int64_t)n == want) || (status == 200 && !offset && (int64_t)n == size))) {
        free(data);
        if (status != 200 && status != 206)
            return status;
        else
            errno = EBADMSG;
        return -1;
    }
    *chunk = data;
    *length = n;
    return status;
}

static bool error_page(const char *data) {
    char first = data[strspn(data, " \t\r\n")];
    return first == '<' || first == '[' || first == '{';
}

static int range_error(int status, int64_t offset, const Picture *art) {
    // Some servers ignore Range and exceed the SDK response buffer.
    if (!art && !offset && status < 0 && errno == EIO)
        return 0;
    return status;
}

static int receive(App *a, const char *url, const char *auth, const char *path, const Part *file,
                   const Picture *art, Cache *c, AudioWriter *w) {
    BookProgress *b = &a->progress;
    int64_t offset = 0;
    while (offset < file->size && !atomic_load(&a->cancel)) {
        size_t n = 0;
        char *data = cached(a, c, offset, &n);
        bool replay = data != NULL;
        if (!data) {
            int status = read_chunk(a, url, auth, offset, &data, &n);
            if (!data)
                return range_error(status, offset, art);
        }
        if (!offset && !art && error_page(data)) {
            free(data);
            errno = EBADMSG;
            return -1;
        }
        if (!offset)
            w->out = open_audio(a, path, file, art, data, n, w);
        bool ok = w->out && append_audio(w, data, n, art != NULL);
        if (ok && !replay)
            remember(a, c, offset, data, n);
        free(data);
        if (!ok)
            return -1;
        offset += (int64_t)n;
        if (replay)
            b->reused += (int64_t)n;
        b->current = offset;
        b->updated = y2_ms();
        publish_progress(*b);
    }
    if (atomic_load(&a->cancel))
        return -1;
    if (art && w->checked != sizeof(w->prefix)) {
        errno = EBADMSG;
        return -1;
    }
    return 200;
}

int ranged_download(App *a, const char *url, const char *auth, const char *path, const Part *file,
                    const Picture *art) {
    Cache c = begin_cache(a, file, url);
    AudioWriter w = {0};
    int64_t reused = a->progress.reused;
    int status = receive(a, url, auth, path, file, art, &c, &w);
    if (status == 200 && !atomic_load(&a->cancel)) {
        if (y2_music_keep(w.out)) {
            a->progress.reused = reused;
            return -1;
        }
        if (c.record.blocks)
            clear_slot(a->p, c.slot);
        return 200;
    }
    int reason = errno;
    if (w.out)
        y2_music_drop(w.out);
    a->progress.current = 0;
    a->progress.reused = reused;
    errno = reason;
    return status == 200 ? -1 : status;
}
