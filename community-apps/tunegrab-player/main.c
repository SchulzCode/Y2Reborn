/* TuneGrab Player: the music of both storages, by artist, album, song and cover, in the look of any skin.
 *   library.c  finds the songs and remembers their details     audio.c   plays them, in a thread
 *   look.c     draws a skin, compile.c reads one               pages.c   the wheel and the buttons
 *   media.c    decodes, with the player's own FFmpeg           work.c    decoding and skins in a process of their own */
#include "audio.h"
#include "compile.h"
#include "files.h"
#include "library.h"
#include "pages.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

/* ---- The songs, sorted ---- */
static struct { song all[SONGS]; int order[SONGS], count, group[SONGS + 1], groups; unsigned change; } shelf;
enum { BY_TITLE, BY_ARTIST, BY_ALBUM };
static const char *folded(const char *s) { return !strncasecmp(s, "the ", 4) && s[4] ? s + 4 : !strncasecmp(s, "a ", 2) && s[2] ? s + 2 : s; }
static const char *artist_of(const song *s) { return *s->owner ? s->owner : *s->artist ? s->artist : "Unknown artist"; }
static const char *album_of(const song *s) { return *s->album ? s->album : "Unknown album"; }
/* Albums of one name are the same one with the same album artist or, without one, in the same folder. */
static int same_album(const song *x, const song *y) {
    int c = strcasecmp(x->owner, y->owner);
    if (c || *x->owner || !*x->album) return c;
    const char *a = strrchr(x->file, '/'), *b = strrchr(y->file, '/');
    size_t m = (size_t)(a - x->file), n = (size_t)(b - y->file);
    c = strncmp(x->file, y->file, m < n ? m : n);
    return c ? c : (m > n) - (m < n);
}
static int compare(const void *a, const void *b) { return strcasecmp(folded(a), folded(b)); }
static int by_title(const void *a, const void *b) {
    const song *x = &shelf.all[*(const int *)a], *y = &shelf.all[*(const int *)b];
    int c = compare(x->title, y->title);
    return c ? c : strcmp(x->file, y->file);
}
static int by_album(const void *a, const void *b) {
    const song *x = &shelf.all[*(const int *)a], *y = &shelf.all[*(const int *)b];
    int c = compare(album_of(x), album_of(y));
    if (!c) c = same_album(x, y);
    if (!c) c = x->disc - y->disc;
    if (!c) c = x->track - y->track;
    return c ? c : by_title(a, b);
}
static int by_artist(const void *a, const void *b) {
    const song *x = &shelf.all[*(const int *)a], *y = &shelf.all[*(const int *)b];
    int c = compare(artist_of(x), artist_of(y));
    return c ? c : by_album(a, b);
}
static const char *group_name(int kind, const song *s) { return kind == BY_ALBUM ? album_of(s) : artist_of(s); }
static bool together(int kind, const song *x, const song *y) { return !strcasecmp(group_name(kind, x), group_name(kind, y)) && (kind != BY_ALBUM || !same_album(x, y)); }
/* Sort them; `only`: just that song's artist or album. Groups: where each artist or album begins. */
static void arrange(int kind, const song *only) {
    int n = 0;
    shelf.change = library_change();
    int all = library_songs(shelf.all, SONGS);
    for (int i = 0; i < all; i++) if (!only || together(kind, &shelf.all[i], only)) shelf.order[n++] = i;
    shelf.count = n;
    qsort(shelf.order, (size_t)n, sizeof(int), kind == BY_TITLE ? by_title : kind == BY_ARTIST ? by_artist : by_album);
    shelf.groups = 0;
    for (int i = 0; i < n; i++) if (!i || !together(kind, &shelf.all[shelf.order[i]], &shelf.all[shelf.order[i - 1]])) shelf.group[shelf.groups++] = i;
    shelf.group[shelf.groups] = n;
}
static bool start_songs(int first, bool shuffle) {
    char (*paths)[400] = shelf.count ? calloc((size_t)shelf.count, sizeof(*paths)) : NULL;
    if (!paths) return false;
    for (int i = 0; i < shelf.count; i++) snprintf(paths[i], sizeof(paths[i]), "%s", shelf.all[shelf.order[i]].file);
    audio_play(paths, shelf.count, first, shuffle);
    return true;
}
typedef struct { int kind; const song *only; char playing[400]; } view;
static void song_row(void *of, int i, look_row *r) {
    const view *v = of;
    const song *s = &shelf.all[shelf.order[i]];
    snprintf(r->label, sizeof(r->label), "%s", s->title);
    if (v->kind == BY_TITLE) snprintf(r->detail, sizeof(r->detail), "%s", s->artist);
    else if (s->seconds > 0) snprintf(r->detail, sizeof(r->detail), "%d:%02d", (int)s->seconds / 60, (int)s->seconds % 60);
    r->cover = s->cover < 0 ? COVERS : s->cover;    /* COVERS: none, but its place */ r->number = v->kind == BY_ALBUM ? s->track : 0; r->seconds = s->seconds; r->year = s->year;
    r->current = *v->playing && !strcmp(v->playing, s->file);
}
static void group_row(void *of, int i, look_row *r) {
    const view *v = of;
    int from = shelf.group[i], many = shelf.group[i + 1] - from;
    const song *s = &shelf.all[shelf.order[from]];
    snprintf(r->label, sizeof(r->label), "%s", group_name(v->kind, s));
    if (v->kind == BY_ALBUM) snprintf(r->detail, sizeof(r->detail), "%s", artist_of(s));
    else snprintf(r->detail, sizeof(r->detail), "%d song%s", many, many == 1 ? "" : "s");
    r->cover = s->cover < 0 ? COVERS : s->cover;    /* COVERS: none, but its place */ r->chevron = true; r->year = s->year;
    for (int k = from; k < from + many; k++) if (shelf.all[shelf.order[k]].cover >= 0) { r->cover = shelf.all[shelf.order[k]].cover; break; }
}
static void flow_row(void *of, int i, look_row *r, char *detail, size_t size) {
    group_row(of, i, r);
    int from = shelf.group[i], many = shelf.group[i + 1] - from;
    double seconds = 0;
    for (int k = from; k < from + many; k++) seconds += shelf.all[shelf.order[k]].seconds;
    if (detail) snprintf(detail, size, "%d song%s · %d min", many, many == 1 ? "" : "s", (int)(seconds + 59) / 60);
}
static void view_refresh(scene *s, bool groups) {
    view *v = s->of;
    if (shelf.change != library_change()) { arrange(v->kind, v->only); s->count = groups ? shelf.groups : shelf.count; if (s->focus >= s->count) s->focus = s->count ? s->count - 1 : 0; }
    audio_path(v->playing, sizeof(v->playing));
}
static void songs_refresh(scene *s) { view_refresh(s, false); }
static void groups_refresh(scene *s) { view_refresh(s, true); }
static const char nothing[] = "Copy music to the SD card or Internal Storage. New songs are found by themselves; that can take some minutes.";
static int songs_page(y2_program *p, int kind, const song *only, const char *title) {
    view v = {.kind = kind, .only = only};
    scene s = new_scene(!only ? L_songs : kind == BY_ALBUM ? L_album : L_artist, title);
    arrange(kind, only);
    s.count = shelf.count; s.row = song_row; s.of = &v; s.refresh = songs_refresh;
    s.empty_title = "No songs yet"; s.empty_body = nothing;
    for (;;) {
        int row = list_page(p, &s);
        if (row < 0) return row;
        if (start_songs(row, false) && playing_page(p) == Y2_MUST_END) return Y2_MUST_END;
        shelf.change = 0;
    }
}
static int groups_page(y2_program *p, int kind) {
    view v = {.kind = kind};
    scene s = new_scene(kind == BY_ALBUM ? L_albums : L_artists, kind == BY_ALBUM ? "Albums" : "Artists");
    s.row = group_row; s.of = &v; s.refresh = groups_refresh; s.empty_title = "No songs yet"; s.empty_body = nothing;
    for (;;) {
        song one;
        arrange(kind, NULL);
        s.count = shelf.groups;
        int row = list_page(p, &s);
        if (row < 0) return row;
        one = shelf.all[shelf.order[shelf.group[row]]];
        if (songs_page(p, kind, &one, group_name(kind, &one)) == Y2_MUST_END) return Y2_MUST_END;
    }
}
static int covers(y2_program *p) {
    view v = {.kind = BY_ALBUM};
    for (int at = 0;;) {
        song one;
        arrange(BY_ALBUM, NULL);
        if (!shelf.groups) return text_page(p, "Covers", nothing);
        at = flow_page(p, shelf.groups, at, flow_row, &v);
        if (at < 0) return at;
        one = shelf.all[shelf.order[shelf.group[at]]];
        if (songs_page(p, BY_ALBUM, &one, group_name(BY_ALBUM, &one)) == Y2_MUST_END) return Y2_MUST_END;
    }
}
/* ---- Menus ---- */
typedef struct { const char *label; char detail[64]; } entry;
static void entry_row(void *of, int i, look_row *r) {
    const entry *e = (const entry *)of + i;
    snprintf(r->label, sizeof(r->label), "%s", e->label); snprintf(r->detail, sizeof(r->detail), "%s", e->detail);
    r->chevron = true;
}
static int music(y2_program *p) {
    static const entry rows[] = {{"Covers", ""}, {"Artists", ""}, {"Albums", ""}, {"Songs", ""}};
    scene s = new_scene(L_music, "Music");
    s.count = 4; s.row = entry_row; s.of = (void *)rows;
    for (;;) {
        int row = list_page(p, &s);
        if (row < 0) return row;
        int done = row == 0 ? covers(p) : row == 1 ? groups_page(p, BY_ARTIST) : row == 2 ? groups_page(p, BY_ALBUM) : songs_page(p, BY_TITLE, NULL, "Songs");
        if (done == Y2_MUST_END) return done;
    }
}
static void choice_row(void *of, int i, look_row *r) {
    const look_choice *c = (const look_choice *)of + i;
    snprintf(r->label, sizeof(r->label), "%s", c->name);
    r->checked = !strcmp(c->name, look->name);
}
static int themes(y2_program *p) {
    static look_choice all[100];
    scene s = new_scene(L_list, "Theme");
    s.count = look_choices(all, 100); s.row = choice_row; s.of = all;
    for (int i = 0; i < s.count; i++) if (!strcmp(all[i].name, look->name)) s.focus = i;
    for (;;) {
        int row = list_page(p, &s);
        if (row < 0) return row;
        if (!look_choose(all[row].id) && text_page(p, "Theme", "This skin can't be read.") == Y2_MUST_END) return Y2_MUST_END;
    }
}
static void extras_refresh(scene *s) {
    entry *rows = s->of;
    int read, all;
    bool busy;
    library_state(&read, &all, &busy);
    snprintf(rows[0].detail, sizeof(rows[0].detail), "%s", look->name);
    if (busy) snprintf(rows[1].detail, sizeof(rows[1].detail), "%d of %d", read, all);
    else snprintf(rows[1].detail, sizeof(rows[1].detail), "%d song%s", all, all == 1 ? "" : "s");
}
static int extras(y2_program *p) {
    static entry rows[] = {{"Theme", ""}, {"Look for New Songs", ""}, {"How It Works", ""}, {"Licences", ""}};
    scene s = new_scene(L_list, "Extras");
    s.count = 4; s.row = entry_row; s.of = rows; s.refresh = extras_refresh;
    for (;;) {
        int row = list_page(p, &s), done = 0;
        if (row < 0) return row;
        if (row == 0) done = themes(p);
        if (row == 1) library_look();
        if (row == 2) done = text_page(p, "How It Works", "Wheel: through a list\nSelect: open\nBack: go back\nPlay: pause\nNext, Previous: other song\n\nNow Playing: the wheel is the volume. Press Select, turn the wheel "
                                       "to go through the song, and press Select again.\n\nMusic is found by itself on the SD card and Internal Storage. The first time, reading the details takes a while; you can listen meanwhile.\n\n"
                                       "It plays through the headphone jack or the speaker; apps can't use Bluetooth. The music ends when you leave the app.");
        if (row == 3) {
            char path[300];
            bytes b = {0};
            snprintf(path, sizeof(path), "%s/assets/LICENSES.txt", app_dir);
            if (files_read(path, 1u << 16, &b)) done = text_page(p, "Licences", (char *)b.data);
            free(b.data);
        }
        if (done == Y2_MUST_END) return done;
    }
}
static void home_refresh(scene *s) {         /* how many songs, and some song's cover beside the menu */
    entry *rows = s->of;
    if (shelf.change == library_change()) return;
    arrange(BY_TITLE, NULL);
    if (shelf.count) snprintf(rows[0].detail, sizeof(rows[0].detail), "%d", shelf.count); else *rows[0].detail = 0;
    if (s->cover >= 0) return;
    for (int tries = 0; shelf.count && tries < 20 && s->cover < 0; tries++) s->cover = shelf.all[shelf.order[random() % shelf.count]].cover;
}
static int home(y2_program *p) {
    static entry rows[5];
    scene s = new_scene(L_home, "TuneGrab");
    s.row = entry_row; s.of = rows; s.refresh = home_refresh;
    for (;;) {
        audio_state a = audio_now();
        memset(rows, 0, sizeof(rows));
        rows[0].label = "Music"; rows[1].label = "Covers"; rows[2].label = "Shuffle Songs"; rows[3].label = "Extras"; rows[4].label = "Now Playing";
        s.count = a.active ? 5 : 4;
        s.cover = -1; shelf.change = 0;
        int row = list_page(p, &s), done = 0;
        if (row < 0) return row;
        if (row == 0) done = music(p);
        else if (row == 1) done = covers(p);
        else if (row == 2) { arrange(BY_TITLE, NULL); done = start_songs(-1, true) ? playing_page(p) : text_page(p, "Shuffle Songs", nothing); }
        else if (row == 3) done = extras(p);
        else done = playing_page(p);
        if (done == Y2_MUST_END) return done;
    }
}
int main(int count, char **args) {
    /* The parts with a process of their own are this program too (work.c). */
    if (count == 2 && !strcmp(args[1], "--look")) _exit(compile_look());
    if (count == 4 && !strcmp(args[1], "--decode")) _exit(media_player(atoi(args[2]), atof(args[3])));
    y2_program *p = y2_open();
    if (!p) { perror("y2_open"); return 1; }
    if (!files_start(p) || !look_load(p)) { y2_message(p, "TuneGrab Player can't start", "Its files can't be read. Install it again."); y2_close(p); return 1; }
    srandom((unsigned)time(NULL));
    audio_start(p);
    library_start();
    while (home(p) != Y2_MUST_END) { }   /* Back on the first page does nothing; held, it leaves the app */
    audio_end();
    library_end();
    y2_close(p);
    return 0;
}
