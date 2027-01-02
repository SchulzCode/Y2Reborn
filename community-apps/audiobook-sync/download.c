// SPDX-License-Identifier: MIT
#include "shelf.h"
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void locations(App *a) {
    a->count = y2_music_storages(a->p, a->places);
    if (a->count < 0)
        a->error = y2_music_problem(errno);
    else if (!a->count)
        a->error = "No storage available.";
}

static bool progress(void *data, int64_t have, int64_t total) {
    App *a = data;
    (void)total; // The server may stream without Content-Length.
    BookProgress *b = &a->progress;
    if (have > b->current && (!b->size || have <= b->size)) {
        b->current = have;
        b->updated = y2_ms();
        publish_progress(*b);
    }
    return !atomic_load(&a->cancel);
}

static const char *extension(const char *filename) {

    const char *types[] = {"mp3", "m4b",  "m4a", "aac",  "flac", "ogg", "oga", "opus",
                           "wav", "aiff", "aif", "aifc", "ape",  "wv",  NULL};
    for (int i = 0; types[i]; i++)
        if (!strcasecmp(filename, types[i]))
            return types[i];
    return NULL;
}

// Keep different servers and books separate without putting addresses in filenames.
uint64_t folder_key(const char *url, const char *id) {
    uint64_t key = UINT64_C(14695981039346656037);
    const char *parts[] = {url, "/", id};
    for (int i = 0; i < 3; i++)
        for (const unsigned char *p = (const unsigned char *)parts[i]; *p; p++)
            key = (key ^ *p) * UINT64_C(1099511628211);
    return key;
}

static bool exists(const y2_music_file *files, int count, const char *path, int64_t size) {
    for (int i = 0; i < count; i++)
        if (!strcmp(files[i].path, path) &&
            ((!size && files[i].size > 0) || files[i].size == size ||
             (files[i].size > size && !strcmp(path + strlen(path) - 4, ".mp3") &&
              tagged_size(files[i].size - size))))
            return true;
    return false;
}

static bool book_folder(App *a, const y2_music_file *files, int count, bool check_only, char *folder,
                        size_t capacity) {
    char *title = y2_music_name(a->book.title);
    char *author = y2_music_name(*a->book.author ? a->book.author : "Unknown Author");
    if (!title || !author) {
        free(title);
        free(author);
        a->error = "Out of memory.";
        return false;
    }
    snprintf(folder, capacity, "%s/Audiobooks/%s/%s", a->account.storage, author, title);
    free(title);
    free(author);
    // Keep the first book's folder readable. Remember its owner privately across sign-outs.
    char identity[460];
    snprintf(identity, sizeof(identity), "%s/%s", a->account.service, a->account.url);
    uint64_t key = folder_key(identity, a->book.id);
    for (int pass = 0; pass < 2; pass++) {
        size_t n = strlen(folder);
        bool occupied = false;
        for (int i = 0; i < count; i++) {
            if (!strncasecmp(files[i].path, folder, n) && files[i].path[n] == '/') {
                occupied = true;
                break;
            }
        }
        char marker[40];
        snprintf(marker, sizeof(marker), "folder-%016" PRIx64, folder_key(folder, "owner"));
        size_t length = 0;
        char *owner = y2_load(a->p, marker, &length);
        bool same = owner && length == sizeof(key) && !memcmp(owner, &key, sizeof(key));
        free(owner);
        if (same || !occupied) {
            if (!check_only && !same && y2_save(a->p, marker, &key, sizeof(key))) {
                a->error = "Cannot save book folder choice.";
                return false;
            }
            return true;
        }
        if (!pass && capacity - n >= 20)
            snprintf(folder + n, capacity - n, " (%016" PRIx64 ")", key);
    }
    a->error = "Book folder already in use.";
    return false;
}

static bool load_part(App *a, const char *path, const Part *file, const Picture *art) {
    char url[640], bearer[4140];
    if (!service(a) || !service(a)->part_url(a, file, url, sizeof(url))) {
        a->error = "Address too long.";
        return false;
    }
    snprintf(bearer, sizeof(bearer), "Authorization: Bearer %s", a->account.token);
    const char *headers[] = {bearer, NULL};
    publish_progress(a->progress);
    int status = -1;
    for (int attempt = 0; attempt < 2; attempt++) {
        if (attempt) {
            if (status != 401 || !refresh_session(a))
                break;
            snprintf(bearer, sizeof(bearer), "Authorization: Bearer %s", a->account.token);
        }
        status = 0;
        if (art || file->size > RANGE_BYTES)
            status = ranged_download(a, url, bearer, path, file, art);
        if (!status && !atomic_load(&a->cancel))
            status = y2_music_load(a->p, url, headers, path, progress, a);
    }
    int reason = errno;
    if (status == 200) {
        a->progress.saved += a->progress.size;
        a->progress.current = 0;
        a->progress.updated = y2_ms();
        publish_progress(a->progress);
        a->saved++;
        return true;
    }
    if (atomic_load(&a->cancel))
        return false;
    a->failed++;
    if (status == 403)
        a->error = "Download permission denied.";
    else if (status == 401)
        a->error = "Session expired. Open the book again.";
    else if (status < 0 && (reason == ENODEV || reason == ENOSPC || reason == EROFS || reason == EBUSY ||
                            reason == EACCES || reason == EAGAIN)) {
        a->blocked = true;
        a->error = y2_music_problem(reason);
    }
    // Keep going after a bad file. Never count discarded bytes as completed.
    a->progress.current = 0;
    return !a->error;
}

typedef struct {
    y2_music_file *files;
    int count, missing_mp3;
    int64_t space;
    char folder[256];
    Picture art;
} Transfer;

static void destination(App *a, Transfer *t, bool check_only) {
    const char *storage = a->account.storage;
    a->blocked = true;
    locations(a);
    if (a->error)
        return;
    t->space = -1;
    for (int i = 0; i < a->count; i++) {
        if (strcmp(a->places[i].id, storage))
            continue;
        if (a->places[i].problem) {
            a->error = a->places[i].problem;
            return;
        }
        t->space = a->places[i].free;
    }
    if (t->space < 0) {
        a->error = "Storage missing. Choose another destination.";
        return;
    }

    t->count = y2_music_list(a->p, storage, &t->files);
    if (t->count < 0) {
        a->error = y2_music_problem(errno);
        return;
    }
    a->blocked = false;
    book_folder(a, t->files, t->count, check_only, t->folder, sizeof(t->folder));
}

static bool validate_part(App *a, int i) {
    const Part *f = &a->parts[i];
    if (!valid_id(f->id) || f->index < 0 || f->index > UINT32_MAX || f->size < 0) {
        a->error = "Incomplete or unsupported audio details.";
        return false;
    }
    for (int j = 0; j < i; j++) {
        if (f->index == a->parts[j].index || !strcmp(f->id, a->parts[j].id)) {
            a->error = "Duplicate audio part.";
            return false;
        }
    }
    if (f->size > INT64_MAX - a->progress.total) {
        a->error = "Invalid total book size.";
        return false;
    }
    return true;
}

// Validate every part before opening the first writer.
static void plan_book(App *a, Transfer *t, bool check_only) {
    BookProgress *b = &a->progress;
    b->parts = a->length;
    for (int i = 0; i < a->length; i++) {
        if (atomic_load(&a->cancel) || !validate_part(a, i))
            return;
        Part *f = &a->parts[i];
        const char *ext = extension(f->ext);
        if (!ext) {
            a->error = "Unsupported audio format.";
            return;
        }
        if (!f->size)
            b->unknown = true;
        b->total += f->size;
        char path[300];
        snprintf(path, sizeof(path), "%s/%010" PRId64 ".%s", t->folder, f->index, ext);
        f->present = exists(t->files, t->count, path, f->size);
        if (f->present) {
            b->existing += f->size;
            a->skipped++;
            continue;
        }
        if (check_only)
            continue;
        bool mp3 = f->size > 0 && !strcmp(ext, "mp3");
        if (mp3)
            t->missing_mp3++;
        int64_t extra = mp3 ? tag_space(0) : 0;
        if (f->size > t->space - extra) {
            a->blocked = true;
            a->error = "Not enough free space for this book.";
            return;
        }
        t->space -= f->size + extra;
    }
}

static void save_parts(App *a, Transfer *t) {
    if (t->missing_mp3) {
        t->art = fetch_picture(a, a->book.id);
        if (t->space < (tag_space(t->art.size) - tag_space(0)) * t->missing_mp3) {
            a->blocked = true;
            a->error = "Not enough space for artwork.";
            return;
        }
    }
    BookProgress *b = &a->progress;
    b->started = b->updated = y2_ms();
    for (int i = 0; i < a->length && !atomic_load(&a->cancel); i++) {
        const Part *f = &a->parts[i];
        if (f->present)
            continue;
        const char *ext = extension(f->ext);
        if (!ext) {
            a->error = "Unsupported audio format.";
            return;
        }
        char path[300];
        snprintf(path, sizeof(path), "%s/%010" PRId64 ".%s", t->folder, f->index, ext);
        b->part = i + 1;
        b->size = f->size;
        b->current = 0;
        bool mp3 = f->size > 0 && !strcmp(ext, "mp3");
        if (!load_part(a, path, f, mp3 ? &t->art : NULL))
            return;
    }
}

static void ensure_cover(App *a, Transfer *t) {
    size_t n = strlen(t->folder);
    for (int i = 0; i < t->count; i++) {
        const char *path = t->files[i].path;
        if (!strncmp(path, t->folder, n) &&
            (!strcmp(path + n, "/cover.png") || !strcmp(path + n, "/cover.jpg")))
            return;
    }
    if (!t->missing_mp3)
        t->art = fetch_picture(a, a->book.id);
    save_picture(a, &t->art, t->folder);
}

static void transfer_book(App *a, bool check_only) {
    Transfer t = {0};
    a->progress = (BookProgress){0};
    a->saved = a->failed = a->skipped = 0;
    destination(a, &t, check_only);
    if (!a->error)
        plan_book(a, &t, check_only);
    if (check_only)
        a->downloaded = !a->error && a->skipped == a->length;
    else if (!a->error && !atomic_load(&a->cancel))
        save_parts(a, &t);
    if ((!check_only || a->downloaded) && !a->failed && !a->error && !atomic_load(&a->cancel))
        ensure_cover(a, &t);
    free(t.art.data);
    free(t.files);
}

void download(App *a) {
    transfer_book(a, false);
}

void check_book(App *a) {
    transfer_book(a, true);
    // Only an authoritative match disables Add. Dispatch rechecks all errors.
    a->error = NULL;
}
