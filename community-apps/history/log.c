/* The plays: `.scrobbler.log` (AUDIOSCROBBLER/1.1) and the app's own copy of what it has seen, so that the
 * history stays when the log is uploaded and deleted. SPDX-License-Identifier: MIT */
#include "app.h"

/* ---- Ids: a table from a text to a number ---- */
typedef struct { char **keys; int *ids; int room, count; } ids;
static int id_of(ids *t, const char *key) {
    if (t->count * 2 >= t->room) {
        ids n = {.room = t->room ? t->room * 2 : 1024, .count = t->count};
        n.keys = xalloc(NULL, (size_t)n.room * sizeof(char *));
        n.ids = xalloc(NULL, (size_t)n.room * sizeof(int));
        memset(n.keys, 0, (size_t)n.room * sizeof(char *));
        for (int i = 0; i < t->room; i++) {
            if (!t->keys[i]) continue;
            int at = (int)(hash_str(t->keys[i]) % (unsigned)n.room);
            while (n.keys[at]) at = (at + 1) % n.room;
            n.keys[at] = t->keys[i];
            n.ids[at] = t->ids[i];
        }
        free(t->keys); free(t->ids);
        *t = n;
    }
    int at = (int)(hash_str(key) % (unsigned)t->room);
    while (t->keys[at]) {
        if (!strcmp(t->keys[at], key)) return t->ids[at];
        at = (at + 1) % t->room;
    }
    t->keys[at] = xstrdup(key);
    t->ids[at] = t->count;
    return t->count++;
}
static void ids_free(ids *t) {
    for (int i = 0; i < t->room; i++) free(t->keys[i]);
    free(t->keys); free(t->ids);
}

/* The copy is tab separated lines: nothing from a server may break them. */
static char *clean(const char *s) {
    char *c = xstrdup(s ? s : "");
    for (unsigned char *at = (unsigned char *)c; *at; at++) if (*at < 32 || *at == 127) *at = ' ';
    return c;
}
static char *clean_id(const char *s) {          /* a MusicBrainz id, or "" */
    bool good = s && strlen(s) == 36 && strspn(s, "0123456789abcdefABCDEF-") == 36;
    return xstrdup(good ? s : "");
}

static char *clean_web(const char *s) {      /* a release id, maybe with "/picture number" */
    size_t n = s ? strlen(s) : 0;
    bool good = n >= 36 && n <= 60 && strspn(s, "0123456789abcdefABCDEF-") == 36 &&
                (n == 36 || (n > 37 && s[36] == '/' && strspn(s + 37, "0123456789") == n - 37));
    return xstrdup(good ? s : "");
}

void history_add(history *h, const play *from) {
    if (h->count == h->room) h->plays = xalloc(h->plays, (size_t)(h->room = h->room ? h->room * 2 : 256) * sizeof(play));
    h->plays[h->count++] = (play){.ts = from->ts, .artist = clean(from->artist), .album = clean(from->album),
                                  .title = clean(from->title), .duration = from->duration, .track = from->track,
                                  .mbid = clean_id(from->mbid), .web = clean_web(from->web), .flags = from->flags};
}

/* Lines: artist, album, title, track, length, rating, time, id - separated by tabs. Skipped plays ("S") and
 * damaged lines are left out. `text` is changed. */
static void parse(history *h, char *text, int offset_minutes) {
    bool local = false;
    if (!strncmp(text, "\xEF\xBB\xBF", 3)) text += 3;
    for (char *line = text, *next; line && *line; line = next) {
        next = strchr(line, '\n');
        if (next) *next++ = 0;
        line[strcspn(line, "\r")] = 0;
        if (*line == '#') {
            if (!strncmp(line, "#TZ/", 4)) local = strcmp(line + 4, "UTC") != 0;
            continue;
        }
        /* Reborn writes eight fields; the app's own copy has two more: flags and cover id. */
        char *f[10] = {0};
        int n = 0;
        for (char *at = line; at && n < 10; n++) {
            f[n] = at;
            at = strchr(at, '\t');
            if (at) *at++ = 0;
        }
        if (n < 7 || !*f[0] || !*f[2] || strcmp(f[5], "L")) continue;
        char *end;
        long long ts = strtoll(f[6], &end, 10);
        long length = strtol(f[4], NULL, 10), track = strtol(f[3], NULL, 10);
        if (end == f[6] || ts <= 0 || ts > 4102444800LL) continue;
        if (local) ts -= (long long)offset_minutes * 60;
        if (length < 0 || length > 86400) length = 0;
        if (track < 0 || track > 9999) track = 0;
        history_add(h, &(play){.ts = ts, .artist = f[0], .album = f[1], .title = f[2], .duration = (int)length,
                               .track = (int)track, .mbid = f[7], .flags = f[8] ? (uint8_t)(atoi(f[8]) & 3) : 0,
                               .web = f[9]});
    }
}

static int newest(const void *a, const void *b) {
    const play *x = a, *y = b;
    if (x->ts != y->ts) return x->ts < y->ts ? 1 : -1;
    int c = strcmp(x->title, y->title);
    return c ? c : strcmp(x->artist, y->artist);
}

static void free_play(play *p) {
    free((char *)p->artist); free((char *)p->album); free((char *)p->title); free((char *)p->mbid); free((char *)p->web);
}

void history_save(y2_program *p, history *h) {
    if (h->count) qsort(h->plays, (size_t)h->count, sizeof(play), newest);
    char *out = NULL;
    size_t size = 0;
    FILE *f = open_memstream(&out, &size);
    if (!f) return;
    fprintf(f, "#AUDIOSCROBBLER/1.1\n#TZ/UTC\n");
    /* At most the newest 100,000 plays: some 10 MB, well under what y2_read takes. */
    for (int i = 0; i < h->count && i < 100000; i++) {
        const play *s = &h->plays[i];
        char track[16] = "";
        if (s->track) snprintf(track, sizeof(track), "%d", s->track);
        fprintf(f, "%s\t%s\t%s\t%s\t%d\tL\t%lld\t%s\t%d\t%s\n", s->artist, s->album, s->title, track, s->duration,
                (long long)s->ts, s->mbid, s->flags, s->web);
    }
    if (!fclose(f) && y2_save(p, "history.log", out, size)) perror("history.log");
    free(out);
}

static void unload(history *h) {
    for (int i = 0; i < h->count; i++) free_play(&h->plays[i]);
    for (int i = 0; i < h->group_count; i++) {
        free((char *)h->groups[i].artist); free((char *)h->groups[i].album); free((char *)h->groups[i].title);
        free((char *)h->groups[i].web);
    }
    free(h->plays); free(h->groups);
    memset(h, 0, sizeof(*h));
}

void history_load(y2_program *p, history *h, int offset_minutes) {
    unload(h);
    char *hidden = y2_load(p, "hidden", NULL);
    if (hidden) h->hidden_before = strtoll(hidden, NULL, 10);
    free(hidden);

    char *kept = y2_load(p, "history.log", NULL);
    if (kept) parse(h, kept, offset_minutes);
    free(kept);
    int before = h->count;

    int fd = y2_open_file(p, "internal/.scrobbler.log");
    h->log_found = fd >= 0;
    char *log = fd >= 0 ? y2_read(fd, NULL) : NULL;
    if (log) parse(h, log, offset_minutes);
    free(log);

    if (h->count) qsort(h->plays, (size_t)h->count, sizeof(play), newest);
    /* One play is one start time of one song: the log and the copy say many twice. */
    int n = 0;
    for (int i = 0; i < h->count; i++) {
        play *s = &h->plays[i];
        play *last = n ? &h->plays[n - 1] : NULL;
        if (s->ts <= h->hidden_before ||
            (last && last->ts == s->ts && !strcmp(last->title, s->title) && !strcmp(last->artist, s->artist))) {
            /* what either of the two knows is kept */
            if (s->ts > h->hidden_before) {
                last->flags |= s->flags;
                if (!*last->web) { const char *t = last->web; last->web = s->web; s->web = t; }
                if (!*last->mbid) { const char *t = last->mbid; last->mbid = s->mbid; s->mbid = t; }
                if (!last->track) last->track = s->track;
                if (!last->duration) last->duration = s->duration;
            }
            free_play(s);
            continue;
        }
        h->plays[n++] = *s;
    }
    h->count = n;
    if (n != before) history_save(p, h);

    ids songs = {0}, records = {0}, performers = {0};
    int group_room = 0;
    for (int i = 0; i < h->count; i++) {
        play *s = &h->plays[i];
        char artist[256], album[256], title[256], key[800];
        fold(artist, sizeof(artist), s->artist);
        fold(album, sizeof(album), s->album);
        fold(title, sizeof(title), s->title);
        snprintf(key, sizeof(key), "%s\x1f%s", artist, title);
        s->song = id_of(&songs, key);
        s->performer = id_of(&performers, artist);
        snprintf(key, sizeof(key), "%s\x1f%s\x1f%s", artist, album, *album ? "" : title);
        s->record = id_of(&records, key);
        if (s->record == h->group_count) {
            if (h->group_count == group_room)
                h->groups = xalloc(h->groups, (size_t)(group_room = group_room ? group_room * 2 : 64) * sizeof(group));
            h->groups[h->group_count++] = (group){xstrdup(s->artist), xstrdup(s->album), xstrdup(s->title), xstrdup("")};
        }
        if (*s->web && !*h->groups[s->record].web) {
            free((char *)h->groups[s->record].web);
            h->groups[s->record].web = xstrdup(s->web);
        }
    }
    h->song_count = songs.count;
    h->performer_count = performers.count;
    ids_free(&songs); ids_free(&records); ids_free(&performers);
}

void history_clear(y2_program *p, history *h, int64_t now) {
    /* The log may hold plays stamped later than a clock that runs behind. */
    if (h->count && h->plays[0].ts > now && h->plays[0].ts < now + 2 * 86400) now = h->plays[0].ts;
    char text[32];
    int n = snprintf(text, sizeof(text), "%lld", (long long)now);
    y2_save(p, "hidden", text, (size_t)n);
    y2_save(p, "history.log", "", 0);
}
