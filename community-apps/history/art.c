/* Covers. A thread of its own looks through the music for the files of each played record, chooses the picture as
 * Reborn does (the folder's cover, else the file's; the file's first in a folder of several albums) and makes a
 * small copy that is kept in the app's data. SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "app.h"
#include <dirent.h>
#include <pthread.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define MEMORY 96                     /* covers held in memory */
#define DISK_MAX 320                  /* covers kept on the player, some 41 MB */
#define WEB_MAX 400                   /* covers kept from the web, some 52 MB */
#define PATH 1024

typedef struct {
    char *artist, *album, *title;     /* folded */
    char *path;                       /* "" : looked for and not found; NULL: not looked for yet */
    char web[64];                     /* the cover the web has, see app.h; "" unknown */
    int quality;                      /* 0 none, 1 album alone, 2 album and artist */
    bool shared;                      /* its folder holds other albums too */
    bool wanted, failed;
    cover *image;
    unsigned used;
} entry;

static struct {
    y2_program *p;
    entry *list;
    int count;
    pthread_t thread;
    pthread_mutex_t lock;
    pthread_cond_t wake;
    bool running, stop, scanning, rescan;
    unsigned revision, clock;
    int read, held, on_disk, from_web;
} a = {.lock = PTHREAD_MUTEX_INITIALIZER, .wake = PTHREAD_COND_INITIALIZER};

static bool stopping(void) {
    pthread_mutex_lock(&a.lock);
    bool stop = a.stop || a.rescan;
    pthread_mutex_unlock(&a.lock);
    return stop;
}

/* ---- Which file belongs to which record: kept from start to start ---- */

/* Lines: hash of the record, quality, shared, path. */
static uint64_t key_of(const entry *e) {
    char key[800];
    snprintf(key, sizeof(key), "%s\x1f%s\x1f%s", e->artist, e->album, *e->album ? "" : e->title);
    return hash_str(key);
}
static void save_index(void) {
    char *out = NULL;
    size_t size = 0;
    FILE *f = open_memstream(&out, &size);
    if (!f) return;
    pthread_mutex_lock(&a.lock);
    for (int i = 0; i < a.count; i++) {
        entry *e = &a.list[i];
        if (e->path && !strchr(e->path, '\n') && !(a.stop && e->quality < 2))
            fprintf(f, "%016llx\t%d\t%d\t%s\n", (unsigned long long)key_of(e), e->quality, e->shared, e->path);
    }
    pthread_mutex_unlock(&a.lock);
    if (!fclose(f)) y2_save(a.p, "index", out, size);
    free(out);
}
typedef struct { uint64_t key; const char *line; } line;
static int by_key(const void *x, const void *y) {
    uint64_t l = ((const line *)x)->key, r = ((const line *)y)->key;
    return l < r ? -1 : l > r;
}
static void load_index(void) {
    char *text = y2_load(a.p, "index", NULL);
    if (!text) return;
    line *lines = NULL;
    int n = 0, room = 0;
    for (char *at = text, *next; *at; at = next) {
        next = strchr(at, '\n');
        if (!next) break;
        *next++ = 0;
        if (n == room) lines = xalloc(lines, (size_t)(room = room ? room * 2 : 64) * sizeof(*lines));
        lines[n++] = (line){strtoull(at, NULL, 16), at};
    }
    if (n) qsort(lines, (size_t)n, sizeof(*lines), by_key);
    for (int i = 0; n && i < a.count; i++) {
        entry *e = &a.list[i];
        line want = {key_of(e), NULL}, *found = bsearch(&want, lines, (size_t)n, sizeof(*lines), by_key);
        if (!found) continue;
        const char *q = strchr(found->line, '\t'), *s = q ? strchr(q + 1, '\t') : NULL, *path = s ? strchr(s + 1, '\t') : NULL;
        if (!path) continue;
        e->quality = atoi(q + 1);
        e->shared = atoi(s + 1);
        e->path = xstrdup(path + 1);
    }
    free(lines);
    free(text);
}

/* ---- Looking through the music ---- */

/* How well a file's tags fit a record. */
static int fits(const entry *e, const char *artist, const char *album_artist, const char *album, const char *title) {
    bool same_artist = !strcmp(e->artist, artist) || !strcmp(e->artist, album_artist);
    /* The log has the first of several artists. */
    size_t n = strlen(e->artist);
    if (!same_artist && n && !strncmp(artist, e->artist, n) && strchr(";,/", artist[n] ? artist[n] : 'x')) same_artist = true;
    if (*e->album) {
        if (strcmp(e->album, album)) return 0;
        return same_artist ? 2 : 1;
    }
    return !strcmp(e->title, title) && same_artist ? 2 : 0;
}

typedef struct { char album[256], artist[256], album_artist[256], title[256], *path; } song;

static void folder(const y2_entry *list, int count, const char *path) {
    song *songs = NULL;
    int n = 0, room = 0;
    for (int i = 0; i < count && !stopping(); i++) {
        if (list[i].folder || !tags_is_audio(list[i].name)) continue;
        char full[PATH];
        if ((size_t)snprintf(full, sizeof(full), "%s/%s", path, list[i].name) >= sizeof(full)) continue;
        int fd = y2_open_file(a.p, full);
        if (fd < 0) continue;
        tags t;
        tags_read(fd, list[i].name, &t);
        close(fd);
        if (n == room) songs = xalloc(songs, (size_t)(room = room ? room * 2 : 16) * sizeof(*songs));
        song *s = &songs[n++];
        fold(s->album, 256, t.album);
        fold(s->artist, 256, t.artist);
        fold(s->album_artist, 256, t.album_artist);
        fold(s->title, 256, t.title);
        s->path = xstrdup(full);
        free(t.art_data);
        pthread_mutex_lock(&a.lock);
        a.read++;
        pthread_mutex_unlock(&a.lock);
    }
    bool shared = false;
    const char *first = NULL;
    for (int i = 0; i < n; i++) {
        if (!*songs[i].album) continue;
        if (!first) first = songs[i].album;
        else if (strcmp(first, songs[i].album)) shared = true;
    }
    pthread_mutex_lock(&a.lock);
    for (int k = 0; k < a.count; k++) {
        entry *e = &a.list[k];
        if (e->quality == 2) continue;
        for (int i = 0; i < n; i++) {
            int q = fits(e, songs[i].artist, songs[i].album_artist, songs[i].album, songs[i].title);
            if (q <= e->quality) continue;
            free(e->path);
            e->path = xstrdup(songs[i].path);
            e->quality = q;
            e->shared = shared;
            e->failed = false;
            a.revision++;
            if (q == 2) break;
        }
    }
    pthread_mutex_unlock(&a.lock);
    for (int i = 0; i < n; i++) free(songs[i].path);
    free(songs);
}

static bool all_found(void) {
    bool all = true;
    pthread_mutex_lock(&a.lock);
    for (int i = 0; i < a.count && all; i++) all = a.list[i].quality == 2;
    pthread_mutex_unlock(&a.lock);
    return all;
}

/* ---- Making the small copy ---- */

static uint32_t colour_of(const uint32_t *p) {
    uint64_t r = 0, g = 0, b = 0, total = 0;
    for (int i = 0; i < COVER * COVER; i += 7) {
        int cr = p[i] >> 16 & 255, cg = p[i] >> 8 & 255, cb = p[i] & 255;
        int hi = cr > cg ? cr : cg, lo = cr < cg ? cr : cg;
        hi = hi > cb ? hi : cb;
        lo = lo < cb ? lo : cb;
        uint64_t weight = (uint64_t)(hi - lo) * (uint64_t)hi / 256 + 1;
        r += (uint64_t)cr * weight; g += (uint64_t)cg * weight; b += (uint64_t)cb * weight;
        total += weight;
    }
    r /= total; g /= total; b /= total;
    uint64_t hi = r > g ? r : g;
    hi = hi > b ? hi : b;
    if (hi < 190 && hi) { r = r * 190 / hi; g = g * 190 / hi; b = b * 190 / hi; }
    return (uint32_t)(r << 16 | g << 8 | b);
}

/* The middle square of a picture file, COVER wide. */
static cover *shrink(const unsigned char *data, size_t size) {
    int w, h;
    uint32_t *full = y2_picture(data, size, &w, &h);
    if (!full) return NULL;
    int side = w < h ? w : h;
    for (int y = 0; y < side; y++)        /* crop in place: rows only move towards the start */
        memmove(full + (size_t)y * side, full + (size_t)(y + (h - side) / 2) * w + (w - side) / 2, (size_t)side * 4);
    uint32_t *small = y2_resize(full, side, side, COVER, COVER);
    free(full);
    if (!small) return NULL;
    cover *c = xalloc(NULL, sizeof(*c));
    for (int i = 0; i < COVER * COVER; i++) c->pixels[i] = small[i] | 0xFF000000u;
    free(small);
    c->colour = colour_of(c->pixels);
    return c;
}

static cover *from_folder(const char *path) {
    char dir[PATH];
    snprintf(dir, sizeof(dir), "%s", path);
    char *slash = strrchr(dir, '/');
    if (!slash) return NULL;
    *slash = 0;
    y2_entry *list;
    int count = y2_list(a.p, dir, &list);
    if (count < 0) return NULL;
    static const char *const stems[] = {"cover", "folder", "front", "album", "albumart", "artwork"};
    static const char *const ends[] = {"jpg", "jpeg", "png"};
    int images = 0, only = -1;
    int *rank = xalloc(NULL, (size_t)(count ? count : 1) * sizeof(int));
    for (int i = 0; i < count; i++) {
        rank[i] = -1;
        const char *name = list[i].name, *dot = strrchr(name, '.');
        if (list[i].folder || !dot) continue;
        int e = -1;
        for (int k = 0; k < 3; k++) if (!strcasecmp(dot + 1, ends[k])) e = k;
        if (e < 0) continue;
        images++;
        only = i;
        size_t stem = (size_t)(dot - name);
        for (int k = 0; k < 6; k++)
            if (strlen(stems[k]) == stem && !strncasecmp(name, stems[k], stem)) rank[i] = k * 3 + e;
        if (!strncasecmp(name, "albumart_{", 10) && stem > 7 && !strncasecmp(dot - 7, "}_large", 7)) rank[i] = 18 + e;
        if (!strncasecmp(name, "albumartsmall", stem) && stem == 13) rank[i] = 21 + e;
    }
    bool named = false;
    for (int i = 0; i < count; i++) if (rank[i] >= 0) named = true;
    if (!named && images == 1) rank[only] = 0;
    cover *c = NULL;
    for (int want = 0; want < 24 && !c; want++) {
        for (int i = 0; i < count && !c; i++) {
            if (rank[i] != want) continue;
            char full[PATH];
            if ((size_t)snprintf(full, sizeof(full), "%s/%s", dir, list[i].name) >= sizeof(full)) continue;
            int fd = y2_open_file(a.p, full);
            if (fd < 0) continue;
            size_t size;
            char *data = y2_read(fd, &size);
            if (data) c = shrink((unsigned char *)data, size);
            free(data);
        }
    }
    free(rank);
    free(list);
    return c;
}

static cover *from_file(const char *path) {
    int fd = y2_open_file(a.p, path);
    if (fd < 0) return NULL;
    tags t;
    tags_read(fd, path, &t);
    size_t size;
    unsigned char *data = tags_picture(fd, &t, &size);
    close(fd);
    cover *c = data ? shrink(data, size) : NULL;
    free(data);
    free(t.art_data);
    return c;
}

/* The copy on the player is named after the song file and its size, so a changed file gets a new one. */
static void count_copies(void) {
    const char *dir = getenv("Y2_PROGRAM_DATA");
    DIR *d = dir ? opendir(dir) : NULL;
    a.on_disk = a.from_web = 0;
    for (struct dirent *e; d && (e = readdir(d));) {
        a.on_disk += !strncmp(e->d_name, "c-", 2);
        a.from_web += !strncmp(e->d_name, "w-", 2);
    }
    if (d) closedir(d);
}
/* Rescan: forget the copies, so that a replaced cover.jpg shows. */
static void drop_copies(void) {
    const char *dir = getenv("Y2_PROGRAM_DATA");
    DIR *d = dir ? opendir(dir) : NULL;
    for (struct dirent *e; d && (e = readdir(d));) {
        struct stat found;
        /* and the notes that the web had no cover: it may have one by now */
        if (!strncmp(e->d_name, "c-", 2) ||
            (!strncmp(e->d_name, "w-", 2) && !fstatat(dirfd(d), e->d_name, &found, 0) && !found.st_size))
            unlinkat(dirfd(d), e->d_name, 0);
    }
    if (d) closedir(d);
    a.on_disk = 0;
}

static cover *make(const char *path, bool shared) {
    int fd = y2_open_file(a.p, path);
    if (fd < 0) return NULL;
    struct stat found;
    int bad = fstat(fd, &found);
    close(fd);
    if (bad) return NULL;
    char name[64];
    snprintf(name, sizeof(name), "c-%016llx-%llx", (unsigned long long)hash_str(path), (unsigned long long)found.st_size);
    size_t size;
    char *kept = y2_load(a.p, name, &size);
    if (kept && size == sizeof(cover)) {
        cover *c = xalloc(NULL, sizeof(cover));
        memcpy(c, kept, sizeof(cover));
        free(kept);
        return c;
    }
    free(kept);
    cover *c = shared ? from_file(path) : NULL;
    if (!c) c = from_folder(path);
    if (!c && !shared) c = from_file(path);
    if (c && a.on_disk < DISK_MAX && !y2_save(a.p, name, c, sizeof(*c))) a.on_disk++;
    return c;
}

/* The name of the copy of a web cover: no "/" in a file name. */
static void web_name(const char *web, char *name, size_t size) {
    snprintf(name, size, "w-%s", web);
    for (char *at = name; *at; at++) if (*at == '/') *at = '_';
}

/* A cover that a sync has fetched. */
static cover *from_web(const char *web) {
    if (!*web) return NULL;
    char name[80];
    web_name(web, name, sizeof(name));
    size_t size;
    char *kept = y2_load(a.p, name, &size);
    cover *c = NULL;
    if (kept && size == sizeof(cover)) {
        c = xalloc(NULL, sizeof(cover));
        memcpy(c, kept, sizeof(cover));
    }
    free(kept);
    return c;
}

/* The wanted record that was drawn last; -1 when none waits. Lock held. */
static int next_wanted(void) {
    int best = -1;
    for (int i = 0; i < a.count; i++) {
        entry *e = &a.list[i];
        if (e->wanted && !e->image && !e->failed && e->path && (*e->path || *e->web) && (best < 0 || e->used > a.list[best].used)) best = i;
    }
    return best;
}

static void decode_waiting(void) {
    for (;;) {
        pthread_mutex_lock(&a.lock);
        int i = a.stop || a.rescan ? -1 : next_wanted();
        if (i < 0) { pthread_mutex_unlock(&a.lock); return; }
        char *path = xstrdup(a.list[i].path);
        bool shared = a.list[i].shared;
        char web[64];
        memcpy(web, a.list[i].web, sizeof(web));
        pthread_mutex_unlock(&a.lock);
        cover *c = *path ? make(path, shared) : NULL;
        if (!c) c = from_web(web);      /* your own pictures come first */
        pthread_mutex_lock(&a.lock);
        entry *e = &a.list[i];
        e->wanted = false;
        if (!a.rescan && e->path && !strcmp(e->path, path)) {
            if (c) {
                e->image = c;
                a.held++;
                c = NULL;
            } else e->failed = true;
        }
        a.revision++;
        pthread_mutex_unlock(&a.lock);
        free(c);
        free(path);
    }
}

typedef struct folders { char *path; struct folders *next; } folders;

static void scan(void) {
    folders *todo = NULL;
    const char *const roots[] = {"sd", "internal"};
    for (int i = 0; i < 2; i++) {
        folders *f = xalloc(NULL, sizeof(*f));
        *f = (folders){xstrdup(roots[i]), todo};
        todo = f;
    }
    int seen = 0;
    while (todo) {
        folders *f = todo;
        todo = f->next;
        if (!stopping() && seen < 20000 && !all_found()) {
            y2_entry *list;
            int count = y2_list(a.p, f->path, &list);
            if (count >= 0) {
                seen++;
                folder(list, count, f->path);
                for (int i = count - 1; i >= 0; i--) {
                    char full[PATH];
                    int depth = 0;
                    for (const char *s = f->path; *s; s++) depth += *s == '/';
                    if (!list[i].folder || depth > 12 || !strcasecmp(list[i].name, "Apps")) continue;
                    if ((size_t)snprintf(full, sizeof(full), "%s/%s", f->path, list[i].name) >= sizeof(full)) continue;
                    folders *n = xalloc(NULL, sizeof(*n));
                    *n = (folders){xstrdup(full), todo};
                    todo = n;
                }
                free(list);
                decode_waiting();       /* what is on the screen comes first */
            }
        }
        free(f->path);
        free(f);
    }
}

static void *work(void *unused) {
    (void)unused;
    load_index();
    count_copies();
    for (;;) {
        pthread_mutex_lock(&a.lock);
        bool unknown = false;
        for (int i = 0; i < a.count; i++) unknown |= !a.list[i].path;
        a.scanning = unknown;
        a.read = 0;
        a.revision++;
        pthread_mutex_unlock(&a.lock);
        if (unknown) {
            decode_waiting();
            scan();
            /* When the app is being ended every request fails: that is not "no such music". */
            y2_entry *probe;
            bool whole = y2_list(a.p, "internal", &probe) >= 0;
            if (whole) free(probe);
            pthread_mutex_lock(&a.lock);
            if (whole && !a.stop && !a.rescan)
                for (int i = 0; i < a.count; i++)
                    if (!a.list[i].path) a.list[i].path = xstrdup("");
            pthread_mutex_unlock(&a.lock);
            save_index();
        }
        pthread_mutex_lock(&a.lock);
        a.scanning = false;
        a.revision++;
        pthread_mutex_unlock(&a.lock);
        bool again = false;
        while (!again) {
            decode_waiting();
            pthread_mutex_lock(&a.lock);
            while (!a.stop && !a.rescan && next_wanted() < 0) pthread_cond_wait(&a.wake, &a.lock);
            bool stop = a.stop;
            if (a.rescan) {
                a.rescan = false;
                again = true;
                for (int i = 0; i < a.count; i++) {
                    free(a.list[i].path);
                    a.list[i].path = NULL;
                    a.list[i].quality = 0;
                    a.list[i].failed = false;
                }
            }
            pthread_mutex_unlock(&a.lock);
            if (stop) return NULL;
            if (again) drop_copies();
        }
    }
}

void art_start(y2_program *p, const group *groups, int count) {
    a.p = p;
    a.count = count;
    a.list = xalloc(NULL, (size_t)count * sizeof(entry));
    memset(a.list, 0, (size_t)count * sizeof(entry));
    for (int i = 0; i < count; i++) {
        char text[256];
        fold(text, sizeof(text), groups[i].artist); a.list[i].artist = xstrdup(text);
        fold(text, sizeof(text), groups[i].album); a.list[i].album = xstrdup(text);
        fold(text, sizeof(text), groups[i].title); a.list[i].title = xstrdup(text);
        snprintf(a.list[i].web, sizeof(a.list[i].web), "%s", groups[i].web);
    }
    a.stop = a.rescan = false;
    a.held = 0;
    a.scanning = count > 0;
    a.running = count > 0 && !pthread_create(&a.thread, NULL, work, NULL);
    if (!a.running) a.scanning = false;
}
void art_stop(void) {
    if (a.running) {
        pthread_mutex_lock(&a.lock);
        a.stop = true;
        pthread_cond_signal(&a.wake);
        pthread_mutex_unlock(&a.lock);
        pthread_join(a.thread, NULL);
        a.running = false;
    }
    for (int i = 0; i < a.count; i++) {
        free(a.list[i].artist); free(a.list[i].album); free(a.list[i].title);
        free(a.list[i].path); free(a.list[i].image);
    }
    free(a.list);
    a.list = NULL;
    a.count = 0;
}
void art_rescan(void) {
    pthread_mutex_lock(&a.lock);
    a.rescan = true;
    for (int i = 0; i < a.count; i++) {
        free(a.list[i].image);
        a.list[i].image = NULL;
    }
    a.held = 0;
    pthread_cond_signal(&a.wake);
    pthread_mutex_unlock(&a.lock);
}
/* Only the screen's thread frees covers, so what this returns stays good until the next call. */
const cover *art_get(int i) {
    if (i < 0 || i >= a.count) return NULL;
    pthread_mutex_lock(&a.lock);
    entry *e = &a.list[i];
    e->used = ++a.clock;
    if (!e->image && !e->failed && !e->wanted) {
        e->wanted = true;
        pthread_cond_signal(&a.wake);
    }
    while (a.held > MEMORY) {
        int oldest = -1;
        for (int k = 0; k < a.count; k++)
            if (a.list[k].image && (oldest < 0 || a.list[k].used < a.list[oldest].used)) oldest = k;
        if (oldest < 0 || oldest == i) break;
        free(a.list[oldest].image);
        a.list[oldest].image = NULL;
        a.held--;
    }
    const cover *c = e->image;
    pthread_mutex_unlock(&a.lock);
    return c;
}
uint64_t art_folder(int i) {
    uint64_t h = 0;
    pthread_mutex_lock(&a.lock);
    if (i >= 0 && i < a.count && a.list[i].path && *a.list[i].path && !a.list[i].shared && a.list[i].quality == 2) {
        char dir[PATH];
        snprintf(dir, sizeof(dir), "%s", a.list[i].path);
        char *slash = strrchr(dir, '/');
        if (slash) *slash = 0;
        h = hash_str(dir);
    }
    pthread_mutex_unlock(&a.lock);
    return h;
}
unsigned art_revision(void) {
    pthread_mutex_lock(&a.lock);
    unsigned r = a.revision;
    pthread_mutex_unlock(&a.lock);
    return r;
}
bool art_busy(int *files_read) {
    pthread_mutex_lock(&a.lock);
    bool busy = a.scanning;
    for (int i = 0; i < a.count && !busy; i++) busy = a.list[i].wanted && !a.list[i].failed && a.list[i].path && (*a.list[i].path || *a.list[i].web);
    if (files_read) *files_read = a.scanning ? a.read : -1;
    pthread_mutex_unlock(&a.lock);
    return busy;
}
int art_state(int i) {
    if (art_get(i)) return 1;
    if (i < 0 || i >= a.count || !a.running) return 2;
    pthread_mutex_lock(&a.lock);
    const entry *e = &a.list[i];
    int state = e->failed || (e->path && !*e->path && !*e->web) ? 2 : 0;
    pthread_mutex_unlock(&a.lock);
    return state;
}
bool art_web_wanted(int i) {
    if (i < 0 || i >= a.count || !*a.list[i].web || a.from_web >= WEB_MAX) return false;
    char name[80];
    web_name(a.list[i].web, name, sizeof(name));
    char *kept = y2_load(a.p, name, NULL);
    free(kept);
    return !kept;
}
void art_web_set(int i, const char *web) {
    if (i < 0 || i >= a.count) return;
    pthread_mutex_lock(&a.lock);
    snprintf(a.list[i].web, sizeof(a.list[i].web), "%s", web);
    a.list[i].failed = false;
    pthread_mutex_unlock(&a.lock);
}
void art_web_store(int i, const void *data, size_t size) {
    if (i < 0 || i >= a.count || !*a.list[i].web) return;
    cover *c = size ? shrink(data, size) : NULL;
    char name[80];
    web_name(a.list[i].web, name, sizeof(name));
    if (!y2_save(a.p, name, c ? (const void *)c : "", c ? sizeof(*c) : 0)) a.from_web++;
    free(c);
    pthread_mutex_lock(&a.lock);
    a.list[i].failed = false;
    a.revision++;
    pthread_mutex_unlock(&a.lock);
}
