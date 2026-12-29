#define _GNU_SOURCE
#include "library.h"
#include "files.h"
#include "media.h"
#include "work.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#define SMALL ((size_t)THUMB * THUMB * 2)
#define FIRST 16
#define SONG_AT(i) ((off_t)(FIRST + (off_t)(i) * (off_t)sizeof(song)))
#define COVER_AT(i) ((off_t)(SONG_AT(SONGS) + (off_t)(i) * (off_t)(SMALL + 8)))
static const char mark[FIRST] = "Player songs 01";
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER;
static pthread_t thread;
static bool started, ending, wanted, busy;
static unsigned change = 1;
static song songs[SONGS];                /* a free place has no file name */
static bool here[SONGS], seen[SONGS];    /* its storage is there; found by this look */
static uint64_t hashes[COVERS];          /* albums share one cover; 0: free */
static int store = -1;

static bool stopping(void) { pthread_mutex_lock(&lock); bool e = ending; pthread_mutex_unlock(&lock); return e; }
static bool room_for(uint64_t megabytes) {       /* the player ends an app that fills its storage */
    struct statvfs s;
    return store >= 0 && !fstatvfs(store, &s) && (uint64_t)s.f_bavail * s.f_frsize > megabytes << 20;
}
static void keep(int i) {
    if (room_for(60) && pwrite(store, &songs[i], sizeof(song), SONG_AT(i)) != (ssize_t)sizeof(song)) fprintf(stderr, "library: %s\n", strerror(errno));
}
/* The place of a cover, new or the same picture's; -1 without room. */
static int keep_cover(const uint16_t *small) {
    static bool used[COVERS];
    uint64_t hash = 14695981039346656037ull;
    int place = -1;
    for (int i = 0; i < THUMB * THUMB; i++) hash = (hash ^ small[i]) * 1099511628211ull;
    hash += !hash;
    memset(used, 0, sizeof(used));
    pthread_mutex_lock(&lock);
    for (int i = 0; i < SONGS; i++) if (*songs[i].file && songs[i].ready && songs[i].cover >= 0) used[songs[i].cover] = true;
    pthread_mutex_unlock(&lock);
    for (int i = 0; i < COVERS; i++) if (hashes[i] == hash) return i;
    for (int i = 0; i < COVERS && place < 0; i++) if (!used[i]) place = i;
    if (place < 0 || !room_for(100)) return -1;
    if (pwrite(store, small, SMALL, COVER_AT(place) + 8) != (ssize_t)SMALL || pwrite(store, &hash, 8, COVER_AT(place)) != 8) { hashes[place] = 0; return -1; }
    hashes[place] = hash;
    return place;
}
/* One song's details, from the decoder in its own process. */
static bool read_song(const char *name, decoded *d, uint16_t *small) {
    static uint32_t art[ART * ART];
    char *const args[] = {"player", "--decode", "0", "0", NULL};
    work w;
    int fd = files_open(name), cover = fd < 0 ? -1 : files_cover(name);
    if (fd < 0) return false;
    bool runs = work_start(&w, args, fd, cover, true);
    close(fd);
    if (cover >= 0) close(cover);
    if (!runs) return false;
    size_t used = 0, all = sizeof(*d) + sizeof(art);
    for (int waits = 0; used < all && waits < 150 && !stopping();) {
        struct pollfd p = {.fd = w.out, .events = POLLIN};
        if (poll(&p, 1, 100) <= 0) { waits++; continue; }
        char *to = used < sizeof(*d) ? (char *)d + used : (char *)art + (used - sizeof(*d));
        ssize_t n = read(w.out, to, used < sizeof(*d) ? sizeof(*d) - used : all - used);
        if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        if (n <= 0) break;
        used += (size_t)n;
    }
    work_kill(&w);
    if (used < all || !decoded_good(d)) return false;
    for (int y = 0; y < THUMB; y++) for (int x = 0; x < THUMB; x++) {     /* the mean of what a small pixel covers */
        int x0 = x * ART / THUMB, y0 = y * ART / THUMB, sum[3] = {0};
        for (int j = 0; j < 2; j++) for (int i = 0; i < 2; i++) {
            uint32_t c = art[(y0 + j < ART ? y0 + j : y0) * ART + (x0 + i < ART ? x0 + i : x0)];
            sum[0] += c >> 16 & 255; sum[1] += c >> 8 & 255; sum[2] += c & 255;
        }
        small[y * THUMB + x] = (uint16_t)((sum[0] / 4 >> 3) << 11 | (sum[1] / 4 >> 2) << 5 | sum[2] / 4 >> 3);
    }
    return true;
}
static void name_by_file(song *s) {      /* a song without a title: its file's name */
    if (*s->title) return;
    const char *slash = strrchr(s->file, '/'), *name = slash ? slash + 1 : s->file, *dot = strrchr(name, '.');
    int length = dot && dot > name ? (int)(dot - name) : (int)strlen(name);
    while (length > 150 && (name[length] & 0xC0) == 0x80) length--;
    snprintf(s->title, sizeof(s->title), "%.*s", length > 156 ? 156 : length, name);
}
static bool is_song(const char *name) {
    static const char *const kinds[] = {"mp3", "m4a", "flac", "ogg", "opus", "wav", "aac", "aif", "aiff", "wma", "ape", "wv", "oga", "m4b", "dsf"};
    const char *dot = strrchr(name, '.');
    for (size_t i = 0; dot && i < sizeof(kinds) / sizeof(*kinds); i++) if (!strcasecmp(dot + 1, kinds[i])) return true;
    return false;
}
static void found(const char *name) {
    struct stat s;
    int fd = files_open(name), slot = -1, empty = -1, gone = -1;
    if (fd < 0) return;
    bool good = !fstat(fd, &s) && s.st_size > 0;
    close(fd);
    if (!good) return;
    pthread_mutex_lock(&lock);
    for (int i = 0; i < SONGS && slot < 0; i++) {
        if (!*songs[i].file) { if (empty < 0) empty = i; }
        else if (!strcmp(songs[i].file, name)) slot = i;
        else if (!here[i] && !seen[i] && gone < 0) gone = i;
    }
    bool fresh = slot < 0;
    if (fresh) slot = empty >= 0 ? empty : gone;
    if (slot >= 0) {
        song *one = &songs[slot];
        if (fresh) { memset(one, 0, sizeof(*one)); snprintf(one->file, sizeof(one->file), "%.319s", name); }
        if (fresh || one->size != s.st_size || one->when != s.st_mtime) {
            one->size = s.st_size; one->when = s.st_mtime; one->ready = 0; one->cover = -1; *one->title = 0;
            name_by_file(one);
            change++;
        }
        if (!here[slot]) change++;
        here[slot] = seen[slot] = true;
    }
    pthread_mutex_unlock(&lock);
}
/* Everything in a folder. False when the storage is not there. */
static bool look_in(const char *folder, int depth) {
    static const char *const others[] = {"Apps", "Skins", "Themes", "EQ", "Android", "Podcasts", "Audiobooks", "LOST.DIR", "System Volume Information"};
    y2_entry *all;
    char name[600];
    int count = files_list(folder, &all);
    if (count < 0) return false;
    for (int i = 0; i < count && !stopping(); i++) {
        bool skip = false;
        if (snprintf(name, sizeof(name), "%s/%s", folder, all[i].name) >= (int)sizeof(songs->file)) continue;
        if (!all[i].folder) { if (is_song(all[i].name)) found(name); continue; }
        for (size_t k = 0; !depth && k < sizeof(others) / sizeof(*others); k++) if (!strcasecmp(all[i].name, others[k])) skip = true;
        if (!skip && depth < 7) look_in(name, depth + 1);
    }
    free(all);
    return true;
}
static void look(void) {
    static uint16_t small[THUMB * THUMB];
    static decoded got;
    memset(seen, 0, sizeof(seen));
    bool sd = look_in("sd", 0), internal = look_in("internal", 0);
    if (stopping()) return;
    for (int i = 0; i < SONGS; i++) if (*songs[i].file && !seen[i]) {
        bool there = !strncmp(songs[i].file, "sd/", 3) ? sd : internal;
        pthread_mutex_lock(&lock);
        here[i] = false; change++;
        if (there) memset(&songs[i], 0, sizeof(song));       /* deleted; a card taken out keeps its songs' details */
        pthread_mutex_unlock(&lock);
        if (there) keep(i);
    }
    for (int i = 0; i < SONGS && !stopping(); i++) {
        if (!here[i] || songs[i].ready) continue;
        bool good = read_song(songs[i].file, &got, small);
        if (stopping()) break;
        int cover = good && got.pictured == 1 ? keep_cover(small) : -1;
        pthread_mutex_lock(&lock);
        song *s = &songs[i];
        if (good) {
            snprintf(s->title, sizeof(s->title), "%s", got.title); snprintf(s->artist, sizeof(s->artist), "%s", got.artist);
            snprintf(s->album, sizeof(s->album), "%s", got.album); snprintf(s->owner, sizeof(s->owner), "%s", got.owner);
            s->seconds = got.seconds > 0 && got.seconds < 1e6 ? got.seconds : 0; s->year = got.year; s->track = got.track; s->disc = got.disc;
        }
        name_by_file(s);
        s->cover = cover;
        s->ready = good ? 1 : 2;
        change++;
        pthread_mutex_unlock(&lock);
        keep(i);
    }
}
static void *run(void *nothing) {
    (void)nothing;
    pthread_mutex_lock(&lock);
    while (!ending) {
        if (!wanted) { if (busy) change++; busy = false; pthread_cond_wait(&wake, &lock); continue; }
        wanted = false; busy = true;
        pthread_mutex_unlock(&lock);
        look();
        pthread_mutex_lock(&lock);
    }
    pthread_mutex_unlock(&lock);
    return NULL;
}
static void remembered(void) {
    char path[300], first[FIRST];
    snprintf(path, sizeof(path), "%s/library", data_dir);
    store = open(path, O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (store < 0) return;
    if (pread(store, first, FIRST, 0) != FIRST || memcmp(first, mark, FIRST)) {
        if (ftruncate(store, 0) || pwrite(store, mark, FIRST, 0) != FIRST) { close(store); store = -1; }
        return;
    }
    for (int i = 0; i < COVERS; i++) if (pread(store, &hashes[i], 8, COVER_AT(i)) != 8) { hashes[i] = 0; break; }
    for (int i = 0; i < SONGS; i++) {
        song s;
        if (pread(store, &s, sizeof(s), SONG_AT(i)) != (ssize_t)sizeof(s)) break;
        s.file[sizeof(s.file) - 1] = s.title[sizeof(s.title) - 1] = s.artist[sizeof(s.artist) - 1] = s.album[sizeof(s.album) - 1] = s.owner[sizeof(s.owner) - 1] = 0;
        if (s.cover < -1 || s.cover >= COVERS || (*s.file && !files_stored(s.file))) continue;
        songs[i] = s;
        here[i] = *s.file;
    }
}
#ifndef __arm__
/* Without storages the simulator shows made-up albums, so the store's pictures show what the app is like. Never on a player. */
static void examples(void) {
    static const struct { const char *album, *artist; uint32_t from, to; } all[] = {
        {"Harbour Lights", "Paper Lanterns", 0x1B2A6B, 0xF08A4B}, {"Glasshouse", "Mira Solane", 0x0F6B5C, 0xD9F2A0}, {"Night Bus", "The Quiet Engines", 0x2B1055, 0xD53A9D},
        {"Saltwater", "Mira Solane", 0x0B3954, 0x8FE3F0}, {"Sunday Static", "The Long Afternoon", 0x7A1E1E, 0xFFD166}, {"Slow Weather", "Paper Lanterns", 0x33415C, 0xE0E6F0}};
    static const char *const titles[] = {"Amber Road", "Silver Tide", "Hollow Station", "Northern Letter", "Open Window"};
    static uint16_t small[THUMB * THUMB];
    for (int i = 0; i < 30; i++) {
        song *s = &songs[i];
        int a = i / 5;
        for (int y = 0; i % 5 == 0 && y < THUMB; y++) for (int x = 0; x < THUMB; x++) {
            int dx = x - 40 - 16 * a, dy = y - 90 + 8 * a, ring = (dx * dx + dy * dy) / 900 % 2, t = (x + y) * 200 / (2 * THUMB) + ring * 40, c[3];
            for (int k = 0; k < 3; k++) { int p = all[a].from >> (16 - 8 * k) & 255, q = all[a].to >> (16 - 8 * k) & 255; c[k] = p + (q - p) * t / 256; }
            small[y * THUMB + x] = (uint16_t)(c[0] >> 3 << 11 | c[1] >> 2 << 5 | c[2] >> 3);
        }
        int cover = i % 5 ? songs[i - 1].cover : keep_cover(small);
        *s = (song){.seconds = 150 + i * 37 % 120, .year = 2016 + a, .track = i % 5 + 1, .ready = 1, .cover = cover};
        snprintf(s->file, sizeof(s->file), "sd/Music/%s/%d.mp3", all[a].album, i);
        snprintf(s->title, sizeof(s->title), "%s", titles[(i + a) % 5]); snprintf(s->artist, sizeof(s->artist), "%s", all[a].artist); snprintf(s->album, sizeof(s->album), "%s", all[a].album);
        here[i] = true;
    }
}
#endif
void library_start(void) {
    remembered();
#ifndef __arm__
    if (!getenv("Y2_SIM_FILES")) { examples(); return; }
#endif
    wanted = busy = true;
    started = !pthread_create(&thread, NULL, run, NULL);
}
void library_end(void) {
    if (!started) return;
    pthread_mutex_lock(&lock); ending = true; pthread_cond_signal(&wake); pthread_mutex_unlock(&lock);
    pthread_join(thread, NULL);
    started = false;
}
void library_look(void) { pthread_mutex_lock(&lock); wanted = busy = true; pthread_cond_signal(&wake); pthread_mutex_unlock(&lock); }
unsigned library_change(void) { pthread_mutex_lock(&lock); unsigned c = change; pthread_mutex_unlock(&lock); return c; }
void library_state(int *read, int *all, bool *is_busy) {
    *read = *all = 0;
    pthread_mutex_lock(&lock);
    for (int i = 0; i < SONGS; i++) if (*songs[i].file && here[i] && songs[i].ready != 2) { ++*all; *read += songs[i].ready != 0; }
    *is_busy = busy;
    pthread_mutex_unlock(&lock);
}
int library_songs(song *to, int most) {
    int n = 0;
    pthread_mutex_lock(&lock);
    for (int i = 0; i < SONGS && n < most; i++) if (*songs[i].file && here[i] && songs[i].ready != 2) to[n++] = songs[i];
    pthread_mutex_unlock(&lock);
    return n;
}
bool library_cover(int cover, uint32_t *to) {
    static uint16_t small[THUMB * THUMB];
    if (cover < 0 || cover >= COVERS || store < 0 || pread(store, small, SMALL, COVER_AT(cover) + 8) != (ssize_t)SMALL) return false;
    for (int i = 0; i < THUMB * THUMB; i++) { unsigned c = small[i], r = c >> 11, g = c >> 5 & 63, b = c & 31; to[i] = 0xFF000000u | (r << 3 | r >> 2) << 16 | (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2); }
    return true;
}
