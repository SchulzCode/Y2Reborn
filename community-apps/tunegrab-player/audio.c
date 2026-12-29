#define _GNU_SOURCE
#include "audio.h"
#include "files.h"
#include "media.h"
#include "work.h"
#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define RATE 44100
#define RATE_TEXT "44100"
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER;
static pthread_t thread;
static y2_program *program;
static bool started, ending;
/* Under `lock`: what is wanted, and what is. `order` grows with every wish that ends the running stream. */
static char (*list)[400];
static unsigned order;
static audio_state now;
static uint32_t art[ART * ART];
static void rest(int ms) { struct timespec t = {.tv_sec = ms / 1000, .tv_nsec = ms % 1000 * 1000000L}; nanosleep(&t, NULL); }

static bool stale(unsigned mine) { pthread_mutex_lock(&lock); bool s = ending || order != mine; pthread_mutex_unlock(&lock); return s; }

/* All frames, or how many until a new wish; -1 when the output is gone. */
static int put(y2_sound *o, const int16_t *samples, int frames, unsigned mine) {
    int done = 0;
    for (int idle = 0; done < frames && !stale(mine);) {
        int n = y2_sound_write(o, samples + 2 * done, frames - done);
        if (n < 0) return -1;
        done += n;
        idle = n ? 0 : idle + 1;
        if (idle > 250) return -1;       /* some 5 s without a frame taken */
        if (!n) rest(20);
    }
    return done;
}
/* Read all of it; false at the end, or with a new wish. */
static bool get(work *w, void *to, size_t size, size_t *used, unsigned mine) {
    for (*used = 0; *used < size;) {
        struct pollfd p = {.fd = w->out, .events = POLLIN};
        if (stale(mine)) return false;
        if (poll(&p, 1, 100) <= 0) continue;
        ssize_t n = read(w->out, (char *)to + *used, size - *used);
        if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        if (n <= 0) return false;
        *used += (size_t)n;
    }
    return true;
}
/* One song from `start`. 1: to its end, 0: a new wish, -1: it stopped (`trouble`). */
static int play(const char *path, double start, unsigned mine, const char **trouble) {
    static uint32_t fresh[ART * ART];
    static int16_t samples[2 * 2048];
    char from[32];
    work w;
    decoded d;
    size_t used;
    int song = files_open(path);
    if (song < 0) { *trouble = "The song isn't there."; return -1; }
    int cover = files_cover(path);
    snprintf(from, sizeof(from), "%.2f", start);
    char *const args[] = {"player", "--decode", RATE_TEXT, from, NULL};
    y2_sound *o = y2_sound_open(program, RATE, 2);
    bool runs = o && work_start(&w, args, song, cover, false);
    close(song);
    if (cover >= 0) close(cover);
    if (!o) { *trouble = "There is nothing to play on."; return -1; }
    if (!runs) { y2_sound_close(o); *trouble = "The song can't be read."; return -1; }
    int end = -1;
    double at = start;
    if (get(&w, &d, sizeof(d), &used, mine) && decoded_good(&d) && get(&w, fresh, sizeof(fresh), &used, mine)) {
        pthread_mutex_lock(&lock);
        now.seconds = d.seconds > 0 && d.seconds < 1e6 ? d.seconds : 0;
        strcpy(now.title, d.title); strcpy(now.artist, d.artist); strcpy(now.album, d.album); strcpy(now.quality, d.quality);
        now.year = d.year; now.track = d.track;
        now.pictured = d.pictured == 1;
        memcpy(art, fresh, sizeof(art));
        now.change++;
        pthread_mutex_unlock(&lock);
        audio_volume(0);
        bool any = false;
        for (bool more = true; more;) {
            more = get(&w, samples, sizeof(samples), &used, mine);
            int frames = (int)(used / 4), n = frames ? put(o, samples, frames, mine) : 0;
            if (n < 0) { *trouble = "The headphones are gone."; break; }
            any = any || n;
            at += (double)n / RATE;
            pthread_mutex_lock(&lock);
            if (order == mine) now.at = at;
            pthread_mutex_unlock(&lock);
        }
        if (!*trouble) { end = any ? 1 : -1; if (!any) *trouble = "The song can't be played."; }
        if (end == 1) for (int i = 0; i < 4 && !stale(mine); i++) rest(50);    /* the rest of it sounds */
    } else *trouble = "The song can't be played.";
    if (stale(mine)) { end = 0; *trouble = NULL; }
    work_kill(&w);
    y2_sound_close(o);
    return end;
}
static void name_of(int index) {                     /* under lock */
    const char *slash = strrchr(list[index], '/');
    snprintf(now.name, sizeof(now.name), "%.250s", slash ? slash + 1 : list[index]);
    char *dot = strrchr(now.name, '.');
    if (dot) *dot = 0;
    now.index = index;
    now.title[0] = now.artist[0] = now.album[0] = now.quality[0] = now.trouble[0] = 0;
    now.year = now.track = 0;
    now.at = now.seconds = 0;
    now.pictured = false;
    now.change++;
}
static void *run(void *nothing) {
    (void)nothing;
    int failed = 0;
    pthread_mutex_lock(&lock);
    while (!ending) {
        if (!now.playing) { pthread_cond_wait(&wake, &lock); continue; }
        char path[400];
        unsigned mine = order;
        double start = now.at;
        const char *trouble = NULL;
        strcpy(path, list[now.index]);
        pthread_mutex_unlock(&lock);
        int end = play(path, start, mine, &trouble);
        pthread_mutex_lock(&lock);
        if (order != mine || ending) continue;
        failed = end == 1 ? 0 : failed + 1;
        bool next = end == 1 || (failed < 5 && trouble && !strncmp(trouble, "The song", 8));       /* past a damaged one */
        if (next && now.index + 1 < now.count) name_of(now.index + 1);
        else {
            now.playing = false;
            if (end == 1) now.at = 0;
            if (trouble) snprintf(now.trouble, sizeof(now.trouble), "%s", trouble);
        }
    }
    pthread_mutex_unlock(&lock);
    return NULL;
}
void audio_start(y2_program *p) { program = p; now.volume = -1; started = !pthread_create(&thread, NULL, run, NULL); }
static void wish(void) { order++; now.trouble[0] = 0; pthread_cond_signal(&wake); }
void audio_end(void) {
    if (!started) return;
    pthread_mutex_lock(&lock); ending = true; wish(); pthread_mutex_unlock(&lock);
    pthread_join(thread, NULL);
    started = false;
}
void audio_play(char (*paths)[400], int count, int index, bool shuffle) {
    char one[400];
    if (shuffle) {
        srandom((unsigned)time(NULL) ^ (unsigned)getpid() ^ order);
        if (index < 0) index = (int)(random() % count);
        memcpy(one, paths[index], 400); memcpy(paths[index], paths[0], 400); memcpy(paths[0], one, 400);
        for (int i = count - 1; i > 1; i--) { int j = 1 + (int)(random() % i); memcpy(one, paths[i], 400); memcpy(paths[i], paths[j], 400); memcpy(paths[j], one, 400); }
        index = 0;
    }
    pthread_mutex_lock(&lock);
    free(list);
    list = paths; now.count = count; now.active = now.playing = true; now.shuffle = shuffle;
    name_of(index);
    wish();
    pthread_mutex_unlock(&lock);
}
void audio_seek(double at) {
    pthread_mutex_lock(&lock);
    if (now.active && now.seconds > 0) { now.at = at < 0 ? 0 : at > now.seconds - 1 ? now.seconds - 1 : at; wish(); }
    pthread_mutex_unlock(&lock);
}
void audio_path(char *to, size_t size) {
    pthread_mutex_lock(&lock);
    snprintf(to, size, "%s", now.active ? list[now.index] : "");
    pthread_mutex_unlock(&lock);
}
void audio_toggle(void) {
    pthread_mutex_lock(&lock);
    if (now.active) { now.playing = !now.playing; wish(); }
    pthread_mutex_unlock(&lock);
}
void audio_skip(int by) {
    pthread_mutex_lock(&lock);
    if (now.active) {
        int to = by < 0 && now.at > 3 ? now.index : now.index + by;      /* back: first to the start of this one */
        if (to >= 0 && to < now.count) { name_of(to); now.playing = true; wish(); }
    }
    pthread_mutex_unlock(&lock);
}
void audio_volume(int steps) {
    int v = y2_volume(program, steps * 2);
    pthread_mutex_lock(&lock); now.volume = v; pthread_mutex_unlock(&lock);
}
audio_state audio_now(void) { pthread_mutex_lock(&lock); audio_state s = now; pthread_mutex_unlock(&lock); return s; }
void audio_art(uint32_t *to) { pthread_mutex_lock(&lock); memcpy(to, art, sizeof(art)); pthread_mutex_unlock(&lock); }
