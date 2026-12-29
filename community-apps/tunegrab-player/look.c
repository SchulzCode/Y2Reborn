#define _GNU_SOURCE
#include "look.h"
#include "audio.h"
#include "icons.h"
#include "files.h"
#include "library.h"
#include "work.h"
#include <errno.h>
#include <fcntl.h>
#include <dirent.h>
#include <math.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

uint32_t canvas[WIDE * HIGH];
const head *look;
static const node *nodes;
static const unsigned char *text;
static const picture *pictures;
static const font *fonts;
static const glyph *glyphs;
static const uint8_t *blob;
static uint8_t icons[ICON_BYTES];
double clock_now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + (double)t.tv_nsec / 1e9; }

/* ---- Finding the skins ---- */
#ifdef __arm__
static const char players[] = "/usr/share/reborn/skins";       /* those that come with the player */
#else                                    /* the simulator on a computer */
#define players getenv("PLAYER_SKINS")
#endif
static y2_program *program;

static int entries_of(const char *folder, y2_entry **all) {
    if (files_stored(folder)) return files_list(folder, all);
    DIR *d = opendir(folder);
    int count = 0;
    *all = d ? calloc(200, sizeof(**all)) : NULL;
    for (struct dirent *e; *all && count < 200 && (e = readdir(d));) {
        struct stat s;
        if (*e->d_name == '.' || fstatat(dirfd(d), e->d_name, &s, AT_SYMLINK_NOFOLLOW) || !(S_ISDIR(s.st_mode) || S_ISREG(s.st_mode))) continue;
        snprintf((*all)[count].name, sizeof((*all)->name), "%s", e->d_name);
        (*all)[count++].folder = S_ISDIR(s.st_mode);
    }
    if (d) closedir(d);
    return *all ? count : -1;
}
static int by_name(const void *a, const void *b) { return strcasecmp(((const look_choice *)a)->name, ((const look_choice *)b)->name); }
/* A skin that is in two places is listed once: a newer one from the skin store goes before the player's. */
int look_choices(look_choice *to, int most) {
    static const char *const stores[] = {"internal/Skins", "sd/Skins", "internal/Themes", "sd/Themes", NULL};
    int count = 0;
    to[count++] = (look_choice){"Dark", "dark"};
    to[count++] = (look_choice){"Light", "light"};
    for (int s = 0; s < 5; s++) {
        const char *from = stores[s] ? stores[s] : players;
        y2_entry *all = NULL;
        int many = from ? entries_of(from, &all) : -1;
        for (int i = 0; i < many && count < most; i++) {
            look_choice c;
            char path[600];
            bytes b = {0};
            bool twice = false;
            if (!all[i].folder || snprintf(c.id, sizeof(c.id), "%s/%s", from, all[i].name) >= (int)sizeof(c.id)) continue;
            for (int k = 2; k < count; k++) if (!strcasecmp(strrchr(to[k].id, '/') + 1, all[i].name)) twice = true;
            snprintf(path, sizeof(path), "%s/skin.json", c.id);
            if (!twice && files_read(path, 2u << 20, &b)) {
                if (!json_text(json_key((char *)b.data, "name"), c.name, sizeof(c.name)) || !*c.name) snprintf(c.name, sizeof(c.name), "%.60s", all[i].name);
                to[count++] = c;
            }
            free(b.data);
        }
        free(all);
    }
    qsort(to + 2, (size_t)(count - 2), sizeof(*to), by_name);
    return count;
}
static bytes packed_files;
static char key[200];
static unsigned long long sum;
static int packed_count;
static bool pack(const char *name, const char *path, size_t most) {
    bytes b = {0};
    bool good = packed_count < 200 && files_read(path, most, &b) && packed_files.size + b.size < (60u << 20);
    if (good) {
        packed p = {(uint32_t)strlen(name), (uint32_t)b.size};
        good = bytes_add(&packed_files, &p, sizeof(p)) && bytes_add(&packed_files, name, p.name) && bytes_add(&packed_files, b.data, b.size);
        packed_count++;
    }
    free(b.data);
    return good;
}
/* The files of a skin: into `packed_files`, or only what tells whether they changed. */
static void walk(const char *root, const char *under, int depth, bool reading) {
    char folder[600], name[600], path[700];
    y2_entry *all = NULL;
    snprintf(folder, sizeof(folder), "%s%s%s", root, *under ? "/" : "", under);
    int many = entries_of(folder, &all);
    for (int i = 0; i < many; i++) {
        const char *dot = strrchr(all[i].name, '.');
        if (snprintf(name, sizeof(name), "%s%s%s", under, *under ? "/" : "", all[i].name) >= 190) continue;
        if (all[i].folder) { if (depth < 3) walk(root, name, depth + 1, reading); continue; }
        if (!dot || !strcasestr(".json.png.jpg.jpeg.webp.ttf.otf", dot)) continue;
        snprintf(path, sizeof(path), "%s/%s", root, name);
        if (reading) { pack(name, path, 8u << 20); continue; }
        struct stat s;
        int fd = files_stored(path) ? files_open(path) : open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        if (!fstat(fd, &s)) sum = (sum * 1099511628211ull) ^ (unsigned long long)s.st_size ^ (unsigned long long)s.st_mtime << 24;
        close(fd);
    }
    free(all);
}
/* The worker's block is only believed after every number in it was looked at. */
static bool sound(const uint8_t *b, size_t size) {
    const head *h = (const void *)b;
    if (size < sizeof(*h) || h->magic != LOOK_MAGIC || h->size != size) return false;
    const int32_t many[] = {h->nodes, h->text, h->pictures, h->fonts, h->glyphs, h->bytes};
    static const size_t each_is[] = {sizeof(node), 1, sizeof(picture), sizeof(font), sizeof(glyph), 1};
    size_t at = sizeof(*h), starts[6];
    for (int i = 0; i < 6; i++) {
        if (many[i] < 0 || (size_t)many[i] > size) return false;
        starts[i] = at;
        at += (size_t)many[i] * each_is[i];
        if (at > size) return false;
    }
    if (at != size || h->text % 4 || h->fonts < OWN_FONTS || h->text < 4 || b[starts[2] - 1]) return false;
    const node *n = (const void *)(b + starts[0]);
    const picture *p = (const void *)(b + starts[2]);
    const font *f = (const void *)(b + starts[3]);
    const glyph *g = (const void *)(b + starts[4]);
#define IN(v, most) ((v) >= 0 && (v) < (most))
#define SPAN(from, count, most) ((from) >= 0 && (count) >= 0 && (from) <= (most) - (count))
    for (int i = 0; i < h->pictures; i++) if (p[i].w < 1 || p[i].h < 1 || p[i].w > 480 || p[i].h > 480 || p[i].at % 4 || !SPAN(p[i].at, p[i].w * p[i].h * 4, h->bytes)) return false;
    for (int i = 0; i < h->fonts; i++) if (!SPAN(f[i].first, f[i].count, h->glyphs) || !(f[i].size > 0 && f[i].size < 200 && f[i].line > 0 && f[i].line < 400 && fabsf(f[i].middle) < 200)) return false;
    for (int i = 0; i < h->glyphs; i++) if (g[i].w < 0 || g[i].h < 0 || g[i].w > 200 || g[i].h > 200 || !SPAN(g[i].at, g[i].w * g[i].h, h->bytes) || g[i].left < -1000 || g[i].left > 1000 || g[i].top < -1000 || g[i].top > 1000 || !(fabsf(g[i].advance) < 1000)) return false;
    for (int i = 0; i < L_total; i++) if (!SPAN(h->layout[i][0], h->layout[i][1], h->nodes)) return false;
    for (int i = 0; i < I_total; i++) if (h->icon[i] != -1 && !IN(h->icon[i], h->pictures)) return false;
    if (h->no_cover != -1 && !IN(h->no_cover, h->pictures)) return false;
    if (!memchr(h->name, 0, sizeof(h->name))) return false;
    for (int i = 0; i < h->nodes; i++) {
        const node *e = &n[i];
        const float *v = &e->x;
        for (int k = 0; k < 12; k++) if (!(fabsf(v[k]) <= 4096)) return false;
        if (!IN(e->type, N_TYPES) || (e->when != -1 && !IN(e->when, h->text)) || !IN(e->text, h->text) || !IN(e->font, h->fonts)) return false;
        if ((e->image != -1 && !IN(e->image, h->pictures)) || (e->track != -1 && !IN(e->track, h->pictures)) || !IN(e->icon, I_all) || !IN(e->value, V_total)) return false;
        /* What is inside stands further on, so no element holds itself. */
        if ((e->children && e->child <= i) || (e->focused && e->focus <= i) || !SPAN(e->child, e->children, h->nodes) || !SPAN(e->focus, e->focused, h->nodes)) return false;
        for (int k = 0; k < 4; k++) if (e->slice[k] < 0 || e->slice[k] > 480) return false;
        if (e->type == N_LIST && (e->rows < 1 || e->rows > 24 || !(e->row >= 8))) return false;
        if (e->type == N_IMAGE && (e->image < 0 || e->frames < 0 || e->frames > 64)) return false;
        if (e->type == N_TEXT && (e->lines < 1 || e->lines > 6)) return false;
    }
    free((void *)blob);
    look = h; nodes = n; text = b + starts[1]; pictures = p; fonts = f; glyphs = g; blob = b;
    return true;
}
#define BYTES (blob + look->size - look->bytes)
static bool make(const char *folder, bool light, bytes *made) {
    static const char *const own[] = {"regular.ttf", "bold.ttf", "light.ttf"};
    char path[600], name[40];
    snprintf(path, sizeof(path), "%s/assets/%s.json", app_dir, light ? "light" : "dark");
    packed_files.size = 0; packed_count = 0;
    bool good = pack("/look.json", path, 1u << 20);
    for (int i = 0; good && i < 3; i++) { snprintf(path, sizeof(path), "%s/assets/%s", app_dir, own[i]); snprintf(name, sizeof(name), "/%s", own[i]); good = pack(name, path, 2u << 20); }
    if (good && folder) walk(folder, "", 0, true);
    int fd = good ? memfd_create("skin", MFD_CLOEXEC) : -1;
    good = fd >= 0;
    for (size_t at = 0; good && at < packed_files.size;) { ssize_t n = write(fd, packed_files.data + at, packed_files.size - at); if (n > 0) at += (size_t)n; else good = errno == EINTR; }
    char *const args[] = {"player", "--look", NULL};
    work w;
    if (good) lseek(fd, 0, SEEK_SET);
    good = good && work_start(&w, args, fd, -1, false);
    if (fd >= 0) close(fd);
    free(packed_files.data);
    packed_files = (bytes){0};
    if (!good) return false;
    static char part[65536];
    for (double until = clock_now() + 20;;) {
        struct pollfd p = {.fd = w.out, .events = POLLIN};
        if (clock_now() > until || made->size > (40u << 20)) { work_kill(&w); return false; }
        if (poll(&p, 1, 200) <= 0) continue;
        ssize_t n = read(w.out, part, sizeof(part));
        if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        if (n <= 0) break;
        if (!bytes_add(made, part, (size_t)n)) { work_kill(&w); return false; }
    }
    return work_end(&w) == 0;
}
static bool kept(const char *path, bytes *b) {
    size_t length = sizeof(key);
    if (!files_read(path, 45u << 20, b) || b->size < length || memcmp(b->data, key, length)) return false;
    memmove(b->data, b->data + length, b->size - length);
    b->size -= length;
    return true;
}
/* Draw as `id` says from now on. False: it can't be read, and the look stays as it was. */
static bool take(const char *id) {
    char path[600], temporary[610];
    bytes made = {0};
    bool light = !strcmp(id, "light"), own = light || !strcmp(id, "dark");
    sum = 14695981039346656037ull;
    if (!own) walk(id, "", 0, false);
    memset(key, 0, sizeof(key));
    snprintf(key, sizeof(key), "look 1 %llx %.150s", sum, id);
    snprintf(path, sizeof(path), "%s/look", data_dir);
    if (kept(path, &made) && sound(made.data, made.size)) return true;
    free(made.data); made = (bytes){0};
    if (!make(own ? NULL : id, light, &made) || !sound(made.data, made.size)) { free(made.data); return false; }
    snprintf(temporary, sizeof(temporary), "%s.new", path);      /* the next start is quicker */
    int fd = open(temporary, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    bool whole = fd >= 0 && write(fd, key, sizeof(key)) == (ssize_t)sizeof(key) && write(fd, made.data, made.size) == (ssize_t)made.size;
    if (fd >= 0) close(fd);
    if (!whole || rename(temporary, path)) unlink(temporary);
    return true;
}
bool look_choose(const char *id) { return take(id) && (y2_save(program, "skin", id, strlen(id)), true); }
bool look_load(y2_program *p) {
    char path[600];
    bytes marks = {0};
    program = p;
    snprintf(path, sizeof(path), "%s/assets/icons.bin", app_dir);
    if (files_read(path, ICON_BYTES, &marks) && marks.size == ICON_BYTES) memcpy(icons, marks.data, ICON_BYTES);
    free(marks.data);
    char *id = y2_load(p, "skin", NULL);
    bool good = (id && *id && take(id)) || take("dark");
    free(id);
    return good;
}

/* ---- Drawing ---- */
static int cut_left, cut_top, cut_right = WIDE, cut_bottom = HIGH;
static inline void blend(uint32_t *to, uint32_t colour, unsigned a) {      /* a: 0 to 255 */
    if (a >= 255) { *to = colour >> 8; return; }
    if (!a) return;
    uint32_t c = colour >> 8, d = *to, rb = d & 0xFF00FF, g = d & 0xFF00;
    a += a >> 7;
    *to = ((rb + (((c & 0xFF00FF) - rb) * a >> 8)) & 0xFF00FF) | ((g + (((c & 0xFF00) - g) * a >> 8)) & 0xFF00);
}
static inline void dot(int x, int y, uint32_t colour, unsigned cover) {
    if (x < cut_left || y < cut_top || x >= cut_right || y >= cut_bottom) return;
    blend(&canvas[y * WIDE + x], colour, (colour & 255) * cover / 255);
}
void put_rect(int x, int y, int w, int h, uint32_t colour) {
    int left = x < cut_left ? cut_left : x, up = y < cut_top ? cut_top : y, right = x + w > cut_right ? cut_right : x + w, down = y + h > cut_bottom ? cut_bottom : y + h;
    for (int j = up; j < down; j++) for (int i = left; i < right; i++) blend(&canvas[j * WIDE + i], colour, colour & 255);
}
static int whole(float v) { return (int)lroundf(v); }
static float corner(float x, float y, float w, float h, float r) {     /* how much of the pixel at x, y is inside */
    float dx = fmaxf(fmaxf(r - x, x - (w - r)), 0), dy = fmaxf(fmaxf(r - y, y - (h - r)), 0);
    if (x < 0 || y < 0 || x > w || y > h) return 0;
    if (dx <= 0 || dy <= 0) return 1;
    return fminf(fmaxf(r - sqrtf(dx * dx + dy * dy) + .5f, 0), 1);
}
void put_round(float fx, float fy, float fw, float fh, float radius, float stroke, uint32_t colour) {
    int x = whole(fx), y = whole(fy), w = whole(fx + fw) - x, h = whole(fy + fh) - y;
    float r = fminf(radius, fminf((float)w, (float)h) / 2);
    if (r < 1.5f) {
        int s = whole(stroke);
        if (!s) { put_rect(x, y, w, h, colour); return; }
        put_rect(x, y, w, s, colour); put_rect(x, y + h - s, w, s, colour); put_rect(x, y + s, s, h - 2 * s, colour); put_rect(x + w - s, y + s, s, h - 2 * s, colour);
        return;
    }
    int edge = (int)ceilf(r);
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
        if (stroke <= 0 && i == edge && w > 2 * edge) { put_rect(x + edge, y + j, w - 2 * edge, 1, colour); i = w - edge; }
        float c = corner((float)i + .5f, (float)j + .5f, (float)w, (float)h, r);
        if (stroke > 0) c -= corner((float)i + .5f - stroke, (float)j + .5f - stroke, (float)w - 2 * stroke, (float)h - 2 * stroke, fmaxf(r - stroke, 0));
        if (c > 0) dot(x + i, y + j, colour, (unsigned)(c * 255));
    }
}
static uint32_t between(uint32_t a, uint32_t b, float t) {
    uint32_t c = 0;
    for (int s = 0; s < 32; s += 8) c |= (uint32_t)lroundf((float)(a >> s & 255) + ((float)(b >> s & 255) - (float)(a >> s & 255)) * t) << s;
    return c;
}
/* Between two pixels, all four parts at once; t: 0 to 255. */
static inline uint32_t mix(uint32_t a, uint32_t b, unsigned t) {
    uint32_t low = ((a & 0xFF00FF) * (256 - t) + (b & 0xFF00FF) * t) >> 8 & 0xFF00FF;
    return low | (((a >> 8 & 0xFF00FF) * (256 - t) + (b >> 8 & 0xFF00FF) * t) & 0xFF00FF00u);
}
/* A part of a picture into a box, smoothly; `tint` multiplies. */
static void put_picture(const uint32_t *from, int stride, int sx, int sy, int sw, int sh, float fx, float fy, float fw, float fh, uint32_t tint, float radius) {
    int x = whole(fx), y = whole(fy), w = whole(fx + fw) - x, h = whole(fy + fh) - y;
    if (w < 1 || h < 1 || sw < 1 || sh < 1 || w > 2000 || h > 2000) return;
    int stepx = (sw << 16) / w, stepy = (sh << 16) / h;
    for (int j = 0; j < h; j++) {
        if (y + j < cut_top || y + j >= cut_bottom) continue;
        int v = stepy * j + stepy / 2 - 32768;
        v = v < 0 ? 0 : v;
        int v0 = v >> 16, fv = v >> 8 & 255, v1 = v0 + 1 < sh ? v0 + 1 : sh - 1;
        if (v0 >= sh) v0 = sh - 1;
        const uint32_t *a = from + (sy + v0) * stride + sx, *b = from + (sy + v1) * stride + sx;
        for (int i = 0; i < w; i++) {
            if (x + i < cut_left || x + i >= cut_right) continue;
            int u = stepx * i + stepx / 2 - 32768;
            u = u < 0 ? 0 : u;
            int u0 = u >> 16, fu = u >> 8 & 255, u1 = u0 + 1 < sw ? u0 + 1 : sw - 1;
            if (u0 >= sw) u0 = sw - 1;
            uint32_t c = a[u0];
            if (fu | fv) {
                uint32_t p = a[u1], q = b[u0], r = b[u1];
                if (c != p || c != q || c != r) c = mix(mix(c, p, (unsigned)fu), mix(q, r, (unsigned)fu), (unsigned)fv);
            }
            unsigned alpha = c >> 24;
            if (!alpha) continue;
            if (tint != 0xFFFFFFFF) {
                alpha = alpha * (tint & 255) / 255;
                c = ((c >> 16 & 255) * (tint >> 24) / 255) << 16 | ((c >> 8 & 255) * (tint >> 16 & 255) / 255) << 8 | (c & 255) * (tint >> 8 & 255) / 255;
            }
            if (radius >= 1.5f) alpha = (unsigned)((float)alpha * corner((float)i + .5f, (float)j + .5f, (float)w, (float)h, radius));
            blend(&canvas[(y + j) * WIDE + x + i], c << 8, alpha);
        }
    }
}
static void put_sliced(int image, const int32_t s[4], int frame, int frames, float x, float y, float w, float h, uint32_t tint) {
    const picture *p = &pictures[image];
    const uint32_t *from = (const void *)(BYTES + p->at);
    int pw = p->w / (frames > 1 ? frames : 1), left = pw * frame;
    if (!(s[0] | s[1] | s[2] | s[3]) || s[0] + s[2] >= pw || s[1] + s[3] >= p->h) { put_picture(from, p->w, left, 0, pw, p->h, x, y, w, h, tint, 0); return; }
    float l = fminf((float)s[0], w / 2), r = fminf((float)s[2], w / 2), t = fminf((float)s[1], h / 2), b = fminf((float)s[3], h / 2);
    const int sx[3] = {0, s[0], pw - s[2]}, sw[3] = {s[0], pw - s[0] - s[2], s[2]}, sy[3] = {0, s[1], p->h - s[3]}, sh[3] = {s[1], p->h - s[1] - s[3], s[3]};
    const float dx[3] = {x, x + l, x + w - r}, dw[3] = {l, w - l - r, r}, dy[3] = {y, y + t, y + h - b}, dh[3] = {t, h - t - b, b};
    for (int j = 0; j < 3; j++) for (int i = 0; i < 3; i++) put_picture(from, p->w, sx[i], sy[j], sw[i], sh[j], dx[i], dy[j], dw[i], dh[j], tint, 0);
}
/* ---- Words ---- */
static unsigned letter(const char **s) {
    const unsigned char *c = (const void *)*s;
    unsigned v = *c++;
    int more = v < 0xC0 ? 0 : v < 0xE0 ? 1 : v < 0xF0 ? 2 : 3;
    if (more) v &= 0x3Fu >> more;
    while (more-- && (*c & 0xC0) == 0x80) v = v << 6 | (*c++ & 63);
    *s = (const char *)c;
    return v;
}
static const glyph *shape(int f, unsigned c) {
    const glyph *g = glyphs + fonts[f].first;
    if (c >= 0x20 && c < 0x7F && (int)(c - 0x20) < fonts[f].count && g[c - 0x20].code == (int32_t)c) return &g[c - 0x20];
    int last = -1;
    for (int i = 0; i < fonts[f].count; i++) { if (g[i].code == (int32_t)c) return &g[i]; if (g[i].code == 0xFFFD) last = i; }
    if (c == 0x200B || c == 0x200D || c == 0xFE0F) return NULL;
    return last < 0 ? NULL : &g[last];
}
float text_wide(int f, const char *s, float tracking) {
    float wide = 0;
    int n = 0;
    while (*s) { const glyph *g = shape(f, letter(&s)); if (g) wide += g->advance; n++; }
    return wide + tracking * (float)(n > 1 ? n - 1 : 0);
}
static void write_at(float x, float base, const char *s, int f, uint32_t colour, float tracking) {
    int y = whole(base);
    while (*s) {
        const glyph *g = shape(f, letter(&s));
        if (!g) continue;
        int left = whole(x) + g->left, up = y - g->top;
        const uint8_t *from = BYTES + g->at;
        if (left < cut_right && left + g->w > cut_left) for (int j = 0; j < g->h; j++) for (int i = 0; i < g->w; i++) if (from[j * g->w + i]) dot(left + i, up + j, colour, from[j * g->w + i]);
        x += g->advance + tracking;
    }
}
static void fit(char *to, size_t size, const char *s, int f, float wide, float tracking) {
    snprintf(to, size, "%s", s);
    if (wide <= 0 || text_wide(f, to, tracking) <= wide) return;
    const char *at = to;
    float used = text_wide(f, "…", 0);
    char *end = to;
    while (*at) {
        const char *from = at;
        const glyph *g = shape(f, letter(&at));
        used += (g ? g->advance : 0) + tracking;
        if (used > wide || (size_t)(at - to) + 4 > size) break;
        end = to + (at - to);
        (void)from;
    }
    while (end > to && end[-1] == ' ') end--;
    memcpy(end, "…", 4);
}
/* The next line of `s`; returns where the rest begins. */
static const char *wrap(char *to, size_t size, const char *s, int f, float wide, float tracking) {
    const char *at = s, *space = NULL;
    float used = 0;
    while (*at && *at != '\n') {
        const char *from = at;
        unsigned c = letter(&at);
        const glyph *g = shape(f, c);
        used += (g ? g->advance : 0) + tracking;
        if (c == ' ') space = from;
        if ((used > wide && from > s) || (size_t)(at - s) + 1 >= size) { at = space && space > s ? space : from; break; }
    }
    size_t n = (size_t)(at - s);
    memcpy(to, s, n);
    while (n && to[n - 1] == ' ') n--;
    to[n] = 0;
    if (*at == '\n') return at + 1;
    return at + strspn(at, " ");
}
void put_text(float x, float y, float w, float h, const char *s, int f, uint32_t colour, int align) {
    char cut[600];
    fit(cut, sizeof(cut), s, f, w, 0);
    float wide = text_wide(f, cut, 0);
    write_at(roundf(align == 1 ? x + (w - wide) / 2 : align == 2 ? x + w - wide : x), y + h / 2 + fonts[f].middle, cut, f, colour, 0);
}
int put_lines(float x, float y, float w, const char *s, int f, uint32_t colour, int align, int from, int most) {
    char one[600];
    int n = 0;
    for (; *s; n++) {
        s = wrap(one, sizeof(one), s, f, w, 0);
        if (n >= from && n < from + most) put_text(x, y + (float)(n - from) * fonts[f].line, w, fonts[f].line, one, f, colour, align);
    }
    return n;
}
void put_icon(int icon, float x, float y, float size, uint32_t colour) {
    int s = whole(size), left = whole(x), up = whole(y), best = 0;
    if (icon < 0 || icon >= I_total || s < 1) return;
    if (look->icon[icon] >= 0) { static const int32_t none[4]; put_sliced(look->icon[icon], none, 0, 1, x, y, size, size, colour); return; }
    while (best < 2 && icon_at[icon][best][0] < s && icon_at[icon][best + 1][0]) best++;
    int w = icon_at[icon][best][0];
    const uint8_t *from = icons + icon_at[icon][best][1];
    int parts = w > s ? 3 : 1;           /* smaller: the mean of nine places */
    for (int j = 0; j < s; j++) for (int i = 0; i < s; i++) {
        unsigned total = 0;
        for (int b = 0; b < parts; b++) for (int a = 0; a < parts; a++) {
            float u = ((float)i + ((float)a + .5f) / (float)parts) * (float)w / (float)s - .5f, v = ((float)j + ((float)b + .5f) / (float)parts) * (float)w / (float)s - .5f;
            u = u < 0 ? 0 : u; v = v < 0 ? 0 : v;
            int u0 = (int)u, v0 = (int)v, u1 = u0 + 1 < w ? u0 + 1 : u0, v1 = v0 + 1 < w ? v0 + 1 : v0;
            float p = u - (float)u0, q = v - (float)v0;
            total += (unsigned)(((float)from[v0 * w + u0] * (1 - p) + (float)from[v0 * w + u1] * p) * (1 - q) + ((float)from[v1 * w + u0] * (1 - p) + (float)from[v1 * w + u1] * p) * q);
        }
        dot(left + i, up + j, colour, total / (unsigned)(parts * parts));
    }
}
uint32_t over(uint32_t c) { return (c >> 24) * 299 + (c >> 16 & 255) * 587 + (c >> 8 & 255) * 114 > 150000 ? 0x101010FF : 0xFFFFFFFF; }

/* The covers seen last; read again once the library changed. */
const uint32_t *cover_of(int slot) {
    static struct { int slot; unsigned used; bool has; uint32_t pixels[THUMB * THUMB]; } seen[24];
    static unsigned change, tick;
    int oldest = 0;
    if (change != library_change()) { change = library_change(); for (int i = 0; i < 24; i++) seen[i].used = 0; }
    for (int i = 0; i < 24; i++) {
        if (seen[i].used && seen[i].slot == slot) { seen[i].used = ++tick; return seen[i].has ? seen[i].pixels : NULL; }
        if (seen[i].used < seen[oldest].used) oldest = i;
    }
    seen[oldest].slot = slot; seen[oldest].used = ++tick;
    seen[oldest].has = library_cover(slot, seen[oldest].pixels);
    return seen[oldest].has ? seen[oldest].pixels : NULL;
}
/* ---- What the layouts ask ---- */
static bool flags[F_total];
static char words[W_total][300];
static float values[V_total];
static uint32_t art[ART * ART];
static unsigned art_of;
static bool art_known;
static double marquee_since;
static char marquee_of[300];
static float label_end;
static double battery_read = -100;

static int number_in(const char *path, int other) {
    char s[32];
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    ssize_t n = fd < 0 ? -1 : read(fd, s, sizeof(s) - 1);
    if (fd >= 0) close(fd);
    if (n <= 0) return other;
    s[n] = 0;
    return *s >= '0' && *s <= '9' ? atoi(s) : *s == 'C' || *s == 'u' ? 1 : 0;         /* "Charging", "up" */
}
static void minutes(char *to, double seconds, const char *sign) {
    int s = seconds > 0 && seconds < 360000 ? (int)seconds : 0;
    if (s >= 3600) snprintf(to, 300, "%s%d:%02d:%02d", sign, s / 3600, s / 60 % 60, s % 60);
    else snprintf(to, 300, "%s%d:%02d", sign, s / 60, s % 60);
}
#define WORD(w, ...) snprintf(words[W_##w], sizeof(words[0]), __VA_ARGS__)
static void ask(scene *s) {
    audio_state a = audio_now();
    static int percent = -1, charging, wifi;
    memset(flags, 0, sizeof(flags));
    for (int i = 0; i < W_total; i++) words[i][0] = 0;
    if (clock_now() - battery_read > 10) {
        battery_read = clock_now();
        percent = number_in("/sys/class/power_supply/BAT0/capacity", -1); charging = number_in("/sys/class/power_supply/BAT0/status", 0);
        wifi = number_in("/sys/class/net/wlan0/operstate", 0);
    }
    if (percent >= 0 && percent <= 100) WORD(battery, "%d", percent);
    values[V_battery] = percent < 0 ? 0 : fminf((float)percent / 100, 1);
    flags[F_battery_low] = percent >= 0 && percent <= 15; flags[F_charging] = charging;
    flags[F_wifi] = flags[F_wifi_connected] = wifi;
    flags[F_output_headphones] = true;      /* no clock: an app isn't told the time zone */
    flags[F_has_track] = a.active; flags[F_playing] = a.active && a.playing; flags[F_paused] = a.active && !a.playing;
    flags[F_has_art] = a.active && a.pictured; flags[F_shuffle] = a.active && a.shuffle;
    if (a.active) {
        double at = s->seek >= 0 ? s->seek : a.at;
        if (!art_known || art_of != a.change) { audio_art(art); art_of = a.change; art_known = true; }
        WORD(title, "%s", *a.title ? a.title : a.name); WORD(artist, "%s", a.artist); WORD(album_artist, "%s", a.artist); WORD(album, "%s", a.album);
        WORD(quality, "%s", a.quality); WORD(queue_index, "%d", a.index + 1); WORD(queue_length, "%d", a.count);
        if (a.year > 0) WORD(year, "%d", a.year);
        if (a.track > 0) WORD(track_number, "%d", a.track);
        minutes(words[W_elapsed], at, ""); minutes(words[W_duration], a.seconds, ""); minutes(words[W_remaining], a.seconds - at, "-");
        values[V_progress] = a.seconds > 0 ? (float)fmin(fmax(at / a.seconds, 0), 1) : 0;
        WORD(output, "%s", *a.trouble ? a.trouble : "Headphone Jack");
    } else values[V_progress] = 0;
    WORD(playback, "%s", !a.active ? "Stopped" : a.playing ? "Playing" : "Paused");
    values[V_volume] = a.volume < 0 ? 0 : fminf((float)a.volume / 100, 1); values[V_brightness] = 1;
    if (a.volume >= 0) WORD(volume, "%d", a.volume);
    WORD(skin, "%s", look->name);
    scene *base = s->under ? s->under : s;
    int l = base->layout;
    static const int of[L_total] = {[L_home] = F_screen_home, [L_list] = F_screen_list, [L_now_playing] = F_screen_now_playing, [L_cover_flow] = F_screen_cover_flow, [L_music] = F_screen_music,
        [L_artists] = F_screen_artists, [L_albums] = F_screen_albums, [L_songs] = F_screen_songs, [L_album] = F_screen_album, [L_artist] = F_screen_artist, [L_search] = F_screen_search};
    if (of[l]) flags[of[l]] = true;
    if (l > L_cover_flow) flags[F_screen_list] = true;
    flags[F_back] = l != L_home; flags[F_interactive] = !s->message; flags[F_volume_wheel] = true;
    bool sheet = s->layout == L_sheet || s->layout == L_dialog;
    flags[F_empty] = !sheet && s->count == 0 && s->empty_title;
    const char *title = l == L_home ? "" : base->title ? base->title : "";
    if (l == L_home && look->palette[0] && !*look->name) title = "TuneGrab";
    WORD(screen, "%s", l == L_home && (!strcmp(look->name, "Dark") || !strcmp(look->name, "Light")) ? "TuneGrab" : title);
    WORD(page_title, "%s", title);
    flags[F_has_title] = *words[W_screen];
    if (s->count > 0) WORD(position, "%d of %d", s->focus + 1, s->count);
    if (s->empty_title) { WORD(empty_title, "%s", s->empty_title); WORD(empty_body, "%s", s->empty_body ? s->empty_body : ""); }
    if (sheet || s->layout == L_keyboard) { WORD(sheet_title, "%s", s->title ? s->title : ""); WORD(sheet_body, "%s", s->body ? s->body : ""); flags[F_has_body] = s->body && *s->body; }
    if (s->message) WORD(message, "%s", s->message);
    for (int i = 0; i < 3; i++) if (s->flow[i]) snprintf(words[W_flow_title + i], sizeof(words[0]), "%s", s->flow[i]);
}
static bool holds(int32_t when) {
    if (when < 0) return true;
    bool all = true;
    for (const unsigned char *c = text + when; *c; c++) {
        if (*c == 0x7F) { if (all) return true; all = true; continue; }
        int f = (*c & 0x7F) - 1;
        if (f < 0 || f >= F_total || flags[f] == !!(*c & 0x80)) all = false;
    }
    return all;
}
static bool only(const node *n, int word) { return text[n->text] == 1 && text[n->text + 1] == word + 2 && !text[n->text + 2]; }
static void put_cover(const uint32_t *from, int side, float x, float y, float size, float radius) {
    if (from) { put_picture(from, side, 0, 0, side, side, x, y, size, size, 0xFFFFFFFF, radius); return; }
    if (look->no_cover >= 0 && size > 60) { const picture *p = &pictures[look->no_cover]; put_picture((const void *)(BYTES + p->at), p->w, 0, 0, p->w, p->h, x, y, size, size, 0xFFFFFFFF, radius); return; }
    uint32_t bg = look->palette[P_bg], c = between(bg, look->palette[P_text] | 0xFF, .14f) | 0xFF;
    put_round(x, y, size, size, radius, 0, c);
    float note = size * .4f;
    put_icon(I_note, x + (size - note) / 2, y + (size - note) / 2, note, (look->palette[P_dim] & 0xFFFFFF00u) | 0xE0);
}
static void draw(scene *s, int from, int many, float ox, float oy, int depth, bool row, const look_row *r);
static void words_into(scene *s, const node *n, float x, float y, bool row) {
    char value[700], one[700];
    size_t used = 0;
    for (const unsigned char *c = text + n->text; *c && used + 1 < sizeof(value); c++) {
        if (*c != 1) { value[used++] = (char)*c; continue; }
        int w = *++c - 2;
        if (*c == 0) break;
        if (w >= 0 && w < W_total) for (const char *v = words[w]; *v && used + 1 < sizeof(value); v++) value[used++] = *v;
    }
    value[used] = 0;
    if (!value[strspn(value, " ")]) return;
    for (char *c = value; n->flags & (UPPER | LOWER) && *c; c++) {       /* plain letters, and those of Latin-1 */
        if (n->flags & UPPER) { if (*c >= 'a' && *c <= 'z') *c -= 32; else if (*c == '\xC3' && (unsigned char)c[1] >= 0xA0 && (unsigned char)c[1] != 0xB7 && (unsigned char)c[1] != 0xBF) *++c -= 32; }
        else { if (*c >= 'A' && *c <= 'Z') *c += 32; else if (*c == '\xC3' && (unsigned char)c[1] >= 0x80 && (unsigned char)c[1] <= 0x9E && (unsigned char)c[1] != 0x97) *++c += 32; }
    }
    const font *f = &fonts[n->font];
    float w = n->w;
    if (row && n->lines == 1 && n->align == 2 && only(n, W_detail) && label_end >= 0 && label_end + 12 < x) { w += x - (label_end + 12); x = label_end + 12; }
    if (n->flags & SCROLLS && w > 0 && text_wide(n->font, value, n->tracking) > w) {
        if (strcmp(marquee_of, value) && (row || !flags[F_never])) { snprintf(marquee_of, sizeof(marquee_of), "%.299s", value); marquee_since = clock_now(); }
        float round = text_wide(n->font, value, n->tracking) + 48, moved = 0;
        double t = fmod(clock_now() - marquee_since, 2 + (double)round / 45);
        if (t > 2) moved = (float)(t - 2) * 45;
        int l = cut_left, right = cut_right;
        cut_left = whole(x) > l ? whole(x) : l; cut_right = whole(x + w) < right ? whole(x + w) : right;
        write_at(x - moved, y + n->h / 2 + f->middle, value, n->font, n->paint, n->tracking);
        write_at(x - moved + round, y + n->h / 2 + f->middle, value, n->font, n->paint, n->tracking);
        cut_left = l; cut_right = right;
        s->moving = true;
        if (row && only(n, W_label)) label_end = x + w;
        return;
    }
    char lines[6][700];
    int count = 0;
    float pitch = n->line > 0 ? n->line : f->line;
    if (n->lines > 1 && w > 0) {
        for (const char *rest = value; *rest && count < n->lines; count++) {
            if (count + 1 == n->lines) { fit(lines[count], sizeof(one), rest, n->font, w, n->tracking); count++; break; }
            rest = wrap(lines[count], sizeof(one), rest, n->font, w, n->tracking);
        }
    } else { fit(lines[0], sizeof(one), value, n->font, w, n->tracking); count = 1; }
    float up = y + fmaxf((n->h - pitch * (float)count) / 2, 0);
    for (int i = 0; i < count; i++) {
        float middle = n->lines > 1 ? up + pitch * ((float)i + .5f) : y + n->h / 2, wide = text_wide(n->font, lines[i], n->tracking);
        float left = n->align == 1 ? x + (w - wide) / 2 : n->align == 2 ? x + w - wide : x;
        if (row && only(n, W_label)) label_end = left + wide;
        write_at(roundf(left), middle + f->middle, lines[i], n->font, n->paint, n->tracking);
    }
}
static void put_bar(const node *n, float x, float y) {
    float v = values[n->value], w = n->w, h = n->h;
    if (n->track >= 0) put_sliced(n->track, n->slice, 0, 1, x, y, w, h, 0xFFFFFFFF);
    else if (n->flags & HAS_TRACK) put_round(x, y, w, h, n->radius, 0, n->paint2);
    bool up = n->flags & UPRIGHT;
    float full = roundf((up ? h : w) * v), fx = x, fy = up ? y + h - full : y, fw = up ? w : full, fh = up ? full : h;
    if (fw >= 1 && fh >= 1) {
        static const int32_t none[4];
        if (n->image >= 0 && n->flags & (REVEAL | TILE)) {
            int l = cut_left, t = cut_top, r = cut_right, b = cut_bottom;
            int nl = whole(fx), nt = whole(fy), nr = whole(fx + fw), nb = whole(fy + fh);
            cut_left = nl > l ? nl : l; cut_top = nt > t ? nt : t; cut_right = nr < r ? nr : r; cut_bottom = nb < b ? nb : b;
            const picture *p = &pictures[n->image];
            float tile = up ? w * (float)p->h / (float)p->w : h * (float)p->w / (float)p->h;
            if (n->flags & REVEAL) put_sliced(n->image, none, 0, 1, x, y, w, h, 0xFFFFFFFF);
            else if (tile >= 1) for (float at = 0; at < full; at += tile) { if (up) put_sliced(n->image, none, 0, 1, x, y + h - at - tile, w, tile, 0xFFFFFFFF); else put_sliced(n->image, none, 0, 1, x + at, y, tile, h, 0xFFFFFFFF); }
            cut_left = l; cut_top = t; cut_right = r; cut_bottom = b;
        } else if (n->image >= 0) put_sliced(n->image, n->slice, 0, 1, fx, fy, fw, fh, 0xFFFFFFFF);
        else put_round(fx, fy, fw, fh, fminf(n->radius, fminf(fw, fh) / 2), 0, n->paint);
    }
    if (n->flags & HAS_KNOB) { float r = n->stroke, cx = up ? x + w / 2 : fx + fw, cy = up ? fy : y + h / 2; put_round(cx - r, cy - r, 2 * r, 2 * r, r, 0, n->knob); }
}
static void put_list(scene *s, const node *n, float ox, float oy, int depth) {
    float x = n->x + ox, y = n->y + oy;
    if (n->flags & OF_FACTS) return;
    bool sheet = s->layout == L_sheet || s->layout == L_dialog;
    if (sheet != !!(n->flags & OF_SHEET)) return;
    s->shown = n->rows;
    s->x = whole(x); s->y = whole(y); s->w = whole(n->w); s->h = whole(n->row * (float)n->rows);
    if (s->focus >= s->count) s->focus = s->count ? s->count - 1 : 0;
    if (s->first > s->focus) s->first = s->focus;
    if (s->focus >= s->first + n->rows) s->first = s->focus - n->rows + 1;
    if (s->first + n->rows > s->count) s->first = s->count - n->rows;
    if (s->first < 0) s->first = 0;
    bool rail = n->flags & HAS_RAIL && s->count > n->rows;
    for (int i = s->first; i < s->count && i < s->first + n->rows; i++) {
        static look_row r;
        memset(&r, 0, sizeof(r)); r.cover = -1;
        s->row(s->of, i, &r);
        WORD(label, "%s", r.label); WORD(detail, "%s", r.detail); WORD(number, "%d", i + 1); WORD(count, "%d", s->count);
        char playing_number[16], playing_year[16];
        snprintf(playing_number, sizeof(playing_number), "%.15s", words[W_track_number]); snprintf(playing_year, sizeof(playing_year), "%.15s", words[W_year]);
        words[W_track_number][0] = words[W_year][0] = words[W_row_duration][0] = 0;
        if (r.number > 0) WORD(track_number, "%d", r.number);
        if (r.year > 0) WORD(year, "%d", r.year);
        if (r.seconds > 0) minutes(words[W_row_duration], r.seconds, "");
        flags[F_focused] = i == s->focus; flags[F_disabled] = r.disabled; flags[F_check] = flags[F_checked] = r.checked; flags[F_chevron] = r.chevron;
        flags[F_has_detail] = *r.detail; flags[F_row_art] = r.cover >= 0; flags[F_numbered] = r.number > 0 && s->layout == L_album; flags[F_current] = r.current;
        flags[F_first] = i == 0; flags[F_last] = i + 1 == s->count; flags[F_odd] = i % 2; flags[F_scrollbar] = rail;
        label_end = -1;
        bool on = i == s->focus;
        draw(s, on ? n->focus : n->child, on ? n->focused : n->children, x, y + (float)(i - s->first) * n->row, depth + 1, true, &r);
        for (int f = F_focused; f < F_total; f++) flags[f] = false;
        WORD(track_number, "%s", playing_number); WORD(year, "%s", playing_year);
    }
    if (rail) {
        float high = n->row * (float)n->rows, size = fmaxf(high * (float)n->rows / (float)s->count, 16), at = (high - size) * (float)s->first / (float)(s->count - n->rows);
        if (n->flags & RAIL_TRACK) put_round(x + n->rail_x, y, n->rail_w, high, n->rail_w / 2, 0, n->rail);
        put_round(x + n->rail_x, y + at, n->rail_w, size, n->rail_w / 2, 0, n->thumb);
    }
}
static void draw(scene *s, int from, int many, float ox, float oy, int depth, bool row, const look_row *r) {
    if (depth > 24) return;
    for (int i = from; i < from + many; i++) {
        const node *n = &nodes[i];
        float x = n->x + ox, y = n->y + oy;
        if (!n->type || !holds(n->when)) continue;
        switch (n->type) {
        case N_RECT: put_round(x, y, n->w, n->h, n->radius, n->stroke, n->paint); break;
        case N_GRADIENT: {
            int left = whole(x), up = whole(y), w = whole(x + n->w) - left, h = whole(y + n->h) - up;
            for (int j = 0; j < h && j < HIGH; j++) put_rect(left, up + j, w, 1, between(n->paint, n->paint2, h > 1 ? (float)j / (float)(h - 1) : 0));
            break;
        }
        case N_IMAGE: {
            int frame = n->frames > 1 ? (int)fmod(clock_now() * (double)n->fps, n->frames) : 0;
            if (n->frames > 1) s->moving = true;
            put_sliced(n->image, n->slice, frame, n->frames, x, y, n->w, n->h, n->paint);
            break;
        }
        case N_TEXT: words_into(s, n, x, y, row); break;
        case N_ICON: {
            bool plays = flags[F_playing];
            int icon = n->icon == I_play_pause ? plays ? I_pause : I_play : n->icon == I_play_pause_large ? plays ? I_pause_large : I_play_large : n->icon == I_repeat_mode ? I_repeat : n->icon;
            put_icon(icon, x, y, n->w, n->paint);
            break;
        }
        case N_BAR: put_bar(n, x, y); break;
        case N_ART: {
            const uint32_t *cover = NULL;
            if (n->flags & OF_ROW) { put_cover(r && r->cover >= 0 ? cover_of(r->cover) : NULL, THUMB, x, y, n->w, n->radius); break; }
            if (n->flags & OF_FOCUS || !flags[F_has_track]) {
                look_row focus = {.cover = -1};
                if (s->count > 0 && s->row) s->row(s->of, s->focus, &focus);
                int song = focus.cover >= 0 ? focus.cover : flags[F_has_art] ? -1 : s->cover;
                if (song >= 0 && (cover = cover_of(song))) { put_cover(cover, THUMB, x, y, n->w, n->radius); break; }
            }
            put_cover(flags[F_has_art] ? art : NULL, ART, x, y, n->w, n->radius);
            break;
        }
        case N_LIST: if (!row) put_list(s, n, ox, oy, depth); break;
        case N_GROUP: draw(s, n->child, n->children, x, y, depth + 1, row, r); break;
        case N_NATIVE: if (!n->value && s->native) { s->captions = !(n->flags & NO_CAPTIONS); s->native(s); } break;
        case N_INDICATORS: {
            const int icon[] = {I_bolt, I_bluetooth, I_wifi}, on[] = {flags[F_charging], flags[F_bluetooth_connected], flags[F_wifi_connected]};
            float right = x;
            for (int k = 0; k < 3; k++) if (on[k]) { put_icon(icon[k], right - n->w, y, n->w, k ? n->paint : n->paint2); right -= n->w + n->h; }
            break;
        }
        }
    }
}
double look_took;
void look_draw(scene *s) {
    double start = clock_now();
    if (s->under) look_draw(s->under);
    else put_rect(0, 0, WIDE, HIGH, look->palette[P_bg]);
    s->moving = false;
    ask(s);
    draw(s, look->layout[s->layout][0], look->layout[s->layout][1], 0, 0, 0, false, NULL);
    if (s->under && s->under->moving) s->moving = true;
    look_took = clock_now() - start;
}
static const node *row_node(int from, int many, int word, int depth) {
    for (int i = from; depth < 24 && i < from + many; i++) {
        const node *n = &nodes[i], *in = NULL;
        if (n->type == N_TEXT && only(n, word)) return n;
        if (n->type == N_GROUP || (n->type == N_LIST && !(n->flags & (OF_SHEET | OF_FACTS)))) in = row_node(n->child, n->children, word, depth + 1);
        if (in) return in;
    }
    return NULL;
}
float text_line(int f) { return fonts[f].line; }
int row_font(uint32_t *colour) {
    const node *n = row_node(look->layout[L_list][0], look->layout[L_list][1], W_label, 0);
    if (colour) *colour = look->palette[P_text];
    return n && fonts[n->font].size <= 24 ? n->font : ROW_FONT;
}
int page_font(void) {
    const node *n = row_node(look->layout[L_list][0], look->layout[L_list][1], W_empty_body, 0);
    return n && fonts[n->font].size >= 12 && fonts[n->font].size <= 18 ? n->font : row_font(NULL);
}
/* ---- To the screen ---- */
static void send(y2_program *p, const uint32_t *from) {
    uint32_t *to = y2_pixels(p);
    int w = y2_width(p), h = y2_height(p);
    for (int y = 0; y < HIGH && y < h; y++) memcpy(to + y * w, from + y * WIDE, (size_t)(w < WIDE ? w : WIDE) * 4);
    y2_present(p);
}
void look_show(y2_program *p, int slide) {
    static uint32_t last[WIDE * HIGH], mixed[WIDE * HIGH];
    static bool any;
    if (slide && any && y2_lit(p)) {
        double start = clock_now(), part;
        while ((part = (clock_now() - start) / .22) < 1) {
            int by = (int)(WIDE * (1 - (1 - part) * (1 - part)));      /* fast, then slower */
            for (int y = 0; y < HIGH; y++) {
                uint32_t *to = mixed + y * WIDE;
                const uint32_t *old = last + y * WIDE, *new = canvas + y * WIDE;
                if (slide > 0) { memcpy(to, old + by, (size_t)(WIDE - by) * 4); memcpy(to + WIDE - by, new, (size_t)by * 4); }
                else { memcpy(to, new + WIDE - by, (size_t)by * 4); memcpy(to + by, old, (size_t)(WIDE - by) * 4); }
            }
            send(p, mixed);
            struct timespec t = {.tv_nsec = 8000000};
            nanosleep(&t, NULL);
        }
    }
    send(p, canvas);
    memcpy(last, canvas, sizeof(last));
    any = true;
}
