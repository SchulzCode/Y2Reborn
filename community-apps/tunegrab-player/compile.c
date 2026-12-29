/* Reads a skin (docs/skins.md of Reborn) and writes it ready to draw. Runs in a process of its own: skins come from anywhere. */
#define _GNU_SOURCE
#include "compile.h"
#include "look_data.h"
#include "media.h"
#include "util.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define NODES 24000
static node nodes[NODES];
static int count;
static bytes text, pixels, glyphs;
static picture pictures[80];
static font fonts[40];
static int picture_count, font_count;
static struct { char name[200]; const uint8_t *data; size_t size; } files[200];
static int file_count;
static char picture_names[80][64], font_names[40][64];
static struct { char name[48]; uint32_t colour; } colours[200];
static int colour_count;
static const char *skin, *parts;           /* what is being read: the skin, or the app's own look */
static const char *const palette_names[P_count] = {"bg", "text", "muted", "dim", "accent", "glass", "scrim", "sheet", "track", "danger", "success", "warning", "on_accent"};
static head top;

static int which(const char *const *names, int many, const char *name) {
    for (int i = 0; i < many; i++) if (!strcmp(names[i], name)) return i;
    return -1;
}
static const uint8_t *file(const char *name, size_t *size) {
    for (int i = 0; i < file_count; i++) if (!strcmp(files[i].name, name)) { *size = files[i].size; return files[i].data; }
    return NULL;
}
/* ---- Fonts: TrueType outlines to coverage ---- */
typedef struct { const uint8_t *d; size_t size; uint32_t glyf, loca, hmtx, cmap; int units, wide, metrics, total, up, down, gap, kind; } face;
static unsigned u8(const face *f, size_t at) { return at < f->size ? f->d[at] : 0; }
static unsigned u16(const face *f, size_t at) { return u8(f, at) << 8 | u8(f, at + 1); }
static int s16(const face *f, size_t at) { return (int16_t)u16(f, at); }
static uint32_t u32(const face *f, size_t at) { return (uint32_t)u16(f, at) << 16 | u16(f, at + 2); }
static uint32_t table(const face *f, const char *tag) {
    unsigned n = u16(f, 4);
    for (unsigned i = 0; i < n && i < 64; i++) if (12 + 16 * i + 16 <= f->size && !memcmp(f->d + 12 + 16 * i, tag, 4)) return u32(f, 12 + 16 * i + 8);
    return 0;
}
static bool face_open(face *f, const uint8_t *data, size_t size) {
    memset(f, 0, sizeof(*f));
    f->d = data; f->size = size;
    if (!data) return false;
    uint32_t start = table(f, "head"), hhea = table(f, "hhea"), maxp = table(f, "maxp"), cmap = table(f, "cmap"), os2 = table(f, "OS/2");
    f->glyf = table(f, "glyf"); f->loca = table(f, "loca"); f->hmtx = table(f, "hmtx");
    if (!start || !hhea || !maxp || !cmap || !f->glyf || !f->loca || !f->hmtx) return false;
    f->units = (int)u16(f, start + 18); f->wide = s16(f, start + 50); f->metrics = (int)u16(f, hhea + 34); f->total = (int)u16(f, maxp + 4);
    f->up = s16(f, hhea + 4); f->down = s16(f, hhea + 6); f->gap = s16(f, hhea + 8);
    if (os2 && u16(f, os2 + 62) & 128) { f->up = s16(f, os2 + 68); f->down = s16(f, os2 + 70); f->gap = s16(f, os2 + 72); }
    for (unsigned i = 0, n = u16(f, cmap + 2); i < n && i < 64; i++) {
        uint32_t at = cmap + u32(f, cmap + 4 + 8 * i + 4);
        unsigned platform = u16(f, cmap + 4 + 8 * i), kind = u16(f, at);
        if ((platform == 0 || platform == 3) && (kind == 4 || kind == 12) && (int)kind > f->kind) { f->cmap = at; f->kind = (int)kind; }
    }
    return f->units > 0 && f->metrics > 0 && f->cmap;
}
static int glyph_of(const face *f, unsigned c) {
    if (f->kind == 12) {
        uint32_t n = u32(f, f->cmap + 12);
        for (uint32_t i = 0; i < n && i < 20000; i++) {
            size_t at = f->cmap + 16 + 12 * (size_t)i;
            if (c >= u32(f, at) && c <= u32(f, at + 4)) return (int)(u32(f, at + 8) + c - u32(f, at));
        }
        return 0;
    }
    unsigned n = u16(f, f->cmap + 6);
    for (unsigned i = 0; i < n; i += 2) {
        size_t end = f->cmap + 14 + i, start = end + n + 2, delta = start + n, range = delta + n;
        if (c > u16(f, end)) continue;
        if (c < u16(f, start)) return 0;
        if (!u16(f, range)) return (int)((c + u16(f, delta)) & 0xFFFF);
        unsigned g = u16(f, range + u16(f, range) + 2 * (c - u16(f, start)));
        return g ? (int)((g + u16(f, delta)) & 0xFFFF) : 0;
    }
    return 0;
}
typedef struct { float x, y; } spot;
static struct { spot a, b; } lines[20000];
static int line_count;
static void straight(spot a, spot b) { if (line_count < 20000) { lines[line_count].a = a; lines[line_count++].b = b; } }
static void curve(spot a, spot c, spot b) {
    float bend = fabsf(a.x - 2 * c.x + b.x) + fabsf(a.y - 2 * c.y + b.y);
    int steps = 1 + (int)sqrtf(bend * 2);
    if (steps > 24) steps = 24;
    spot from = a;
    for (int i = 1; i <= steps; i++) {
        float t = (float)i / (float)steps, u = 1 - t;
        spot to = {u * u * a.x + 2 * u * t * c.x + t * t * b.x, u * u * a.y + 2 * u * t * c.y + t * t * b.y};
        straight(from, to);
        from = to;
    }
}
static void outline(const face *f, int g, const float m[6], int depth) {
    if (g < 0 || g >= f->total || depth > 5) return;
    uint32_t at = f->wide ? u32(f, f->loca + 4 * (size_t)g) : 2 * u16(f, f->loca + 2 * (size_t)g);
    uint32_t end = f->wide ? u32(f, f->loca + 4 * (size_t)g + 4) : 2 * u16(f, f->loca + 2 * (size_t)g + 2);
    if (end <= at || (size_t)f->glyf + at + 10 > f->size) return;
    size_t p = (size_t)f->glyf + at;
    int contours = s16(f, p);
    p += 10;
    if (contours < 0) {
        for (int i = 0, more = 1; more && i < 16; i++) {
            unsigned flags = u16(f, p), part = u16(f, p + 2);
            float a = 1, b = 0, c = 0, d = 1, x, y;
            p += 4;
            if (flags & 1) { x = (float)s16(f, p); y = (float)s16(f, p + 2); p += 4; } else { x = (int8_t)u8(f, p); y = (int8_t)u8(f, p + 1); p += 2; }
            if (!(flags & 2)) x = y = 0;
            if (flags & 8) { a = d = (float)s16(f, p) / 16384; p += 2; }
            else if (flags & 64) { a = (float)s16(f, p) / 16384; d = (float)s16(f, p + 2) / 16384; p += 4; }
            else if (flags & 128) { a = (float)s16(f, p) / 16384; b = (float)s16(f, p + 2) / 16384; c = (float)s16(f, p + 4) / 16384; d = (float)s16(f, p + 6) / 16384; p += 8; }
            const float n[6] = {m[0] * a + m[2] * b, m[1] * a + m[3] * b, m[0] * c + m[2] * d, m[1] * c + m[3] * d, m[0] * x + m[2] * y + m[4], m[1] * x + m[3] * y + m[5]};
            outline(f, (int)part, n, depth + 1);
            more = flags & 32;
        }
        return;
    }
    static uint8_t on[2000];
    static spot points[2000];
    static int ends[300];
    if (!contours || contours > 300) return;
    for (int i = 0; i < contours; i++, p += 2) ends[i] = (int)u16(f, p);
    int n = ends[contours - 1] + 1;
    if (n > 2000) return;
    p += 2 + u16(f, p);
    for (int i = 0; i < n;) {
        unsigned flag = u8(f, p++), again = flag & 8 ? u8(f, p++) : 0;
        for (unsigned k = 0; k <= again && i < n; k++) on[i++] = (uint8_t)flag;
    }
    for (int axis = 0; axis < 2; axis++) {
        int v = 0, small = axis ? 4 : 2, same = axis ? 32 : 16;
        for (int i = 0; i < n; i++) {
            if (on[i] & small) { int d = (int)u8(f, p++); v += on[i] & same ? d : -d; }
            else if (!(on[i] & same)) { v += s16(f, p); p += 2; }
            if (axis) points[i].y = (float)v; else points[i].x = (float)v;
        }
    }
    for (int i = 0; i < n; i++) { spot q = points[i]; points[i] = (spot){m[0] * q.x + m[2] * q.y + m[4], m[1] * q.x + m[3] * q.y + m[5]}; }
    for (int c = 0, first = 0; c < contours; first = ends[c++] + 1) {
        int many = ends[c] - first + 1;
        if (many < 2 || ends[c] >= n || first < 0) continue;
#define AT(i) points[first + (i) % many]
#define ON(i) (on[first + (i) % many] & 1)
        int s = 0;
        while (s < many && !ON(s)) s++;
        spot start = s < many ? AT(s) : (spot){(AT(0).x + AT(1).x) / 2, (AT(0).y + AT(1).y) / 2}, from = start;
        if (s == many) s = 0;
        for (int i = 1; i <= many; i++) {
            if (ON(s + i)) { straight(from, AT(s + i)); from = AT(s + i); continue; }
            spot control = AT(s + i), to = ON(s + i + 1) ? AT(s + i + 1) : (spot){(control.x + AT(s + i + 1).x) / 2, (control.y + AT(s + i + 1).y) / 2};
            if (i == many) to = start;
            curve(from, control, to);
            from = to;
            if (ON(s + i + 1)) i++;
        }
        if (from.x != start.x || from.y != start.y) straight(from, start);
    }
}
/* Signed area under each edge, summed along the row: exact coverage (Raph Levien's font-rs). */
static void edge(float *sums, int w, int h, spot a, spot b) {
    float way = 1;
    if (a.y == b.y) return;
    if (a.y > b.y) { spot t = a; a = b; b = t; way = -1; }
    float slope = (b.x - a.x) / (b.y - a.y), x = a.x;
    for (int y = (int)a.y; y < h && (float)y < b.y; y++) {
        float *row = sums + y * w, dy = fminf((float)y + 1, b.y) - fmaxf((float)y, a.y), next = x + slope * dy, d = dy * way;
        float x0 = fminf(x, next), x1 = fmaxf(x, next);
        int i0 = (int)x0, i1 = (int)ceilf(x1);
        if (i0 < 0 || i1 + 1 >= w) return;
        if (i1 <= i0 + 1) { float mid = (x + next) / 2 - (float)i0; row[i0] += d - d * mid; row[i0 + 1] += d * mid; }
        else {
            float s = 1 / (x1 - x0), f0 = x0 - (float)i0, a0 = .5f * s * (1 - f0) * (1 - f0), f1 = x1 - (float)i1 + 1, am = .5f * s * f1 * f1;
            row[i0] += d * a0;
            if (i1 == i0 + 2) row[i0 + 1] += d * (1 - a0 - am);
            else {
                float a1 = s * (1.5f - f0);
                row[i0 + 1] += d * (a1 - a0);
                for (int i = i0 + 2; i < i1 - 1; i++) row[i] += d * s;
                row[i1 - 1] += d * (1 - (a1 + (float)(i1 - i0 - 3) * s) - am);
            }
            row[i1] += d * am;
        }
        x = next;
    }
}
static bool draw_glyph(const face *f, unsigned code, float scale, glyph *g) {
    static float sums[160 * 160];
    static uint8_t cover[160 * 160];
    int id = glyph_of(f, code);
    if (!id) return false;
    const float m[6] = {scale, 0, 0, -scale, 0, 0};
    size_t at = f->hmtx + 4 * (size_t)(id < f->metrics ? id : f->metrics - 1);
    *g = (glyph){.code = (int32_t)code, .advance = (float)u16(f, at) * scale, .at = (int32_t)pixels.size};
    line_count = 0;
    outline(f, id, m, 0);
    if (!line_count) return true;
    float left = 1e9f, up = 1e9f, right = -1e9f, down = -1e9f;
    for (int i = 0; i < line_count; i++) {
        left = fminf(left, fminf(lines[i].a.x, lines[i].b.x)); right = fmaxf(right, fmaxf(lines[i].a.x, lines[i].b.x));
        up = fminf(up, fminf(lines[i].a.y, lines[i].b.y)); down = fmaxf(down, fmaxf(lines[i].a.y, lines[i].b.y));
    }
    if (!(left > -500 && up > -500 && right < 500 && down < 500)) return true;
    int x = (int)floorf(left), y = (int)floorf(up), w = (int)ceilf(right) - x, h = (int)ceilf(down) - y, room = w + 3;
    if (w < 1 || h < 1 || room > 160 || h > 160) return true;
    memset(sums, 0, sizeof(float) * (size_t)(room * h));
    for (int i = 0; i < line_count; i++)
        edge(sums, room, h, (spot){lines[i].a.x - (float)x, lines[i].a.y - (float)y}, (spot){lines[i].b.x - (float)x, lines[i].b.y - (float)y});
    for (int j = 0; j < h; j++) {
        float sum = 0;
        for (int i = 0; i < w; i++) { sum += sums[j * room + i]; cover[j * w + i] = (uint8_t)(fminf(fabsf(sum), 1) * 255 + .5f); }
    }
    g->w = w; g->h = h; g->left = x; g->top = -y;
    return bytes_add(&pixels, cover, (size_t)(w * h));
}
static int add_font(const char *name, const char *path, float size, bool own, bool ascii) {
    static const uint16_t more[] = {0x2009, 0x2013, 0x2014, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2026, 0x20ac, 0x2122, 0x2190, 0x2192, 0x266a, 0xfffd};
    static const uint16_t ranges[][2] = {{0x20, 0x7e}, {0xa0, 0x17f}, {0x218, 0x21b}, {0x384, 0x3ce}, {0x400, 0x45f}, {0x490, 0x491}, {0x1e80, 0x1e85}, {0x1ea0, 0x1ef9}};
    if (font_count == 40 || !(size >= 6 && size <= 100)) return ROW_FONT;
    size_t bytes_of = 0;
    face mine, spare;
    const uint8_t *data = file(path, &bytes_of);
    bool good = face_open(&mine, data, bytes_of);
    size_t spare_size = 0;
    const uint8_t *spare_data = file(size >= 18 || strstr(path, "old") ? "/bold.ttf" : "/regular.ttf", &spare_size);
    bool fallback = face_open(&spare, spare_data, spare_size);
    if (!good) { if (!fallback) return ROW_FONT; mine = spare; }
    font *f = &fonts[font_count];
    float scale = size / (float)mine.units, up = (float)mine.up * scale, down = (float)mine.down * scale;
    *f = (font){.size = size, .first = (int32_t)(glyphs.size / sizeof(glyph))};
    f->middle = own ? roundf(size * .388f) : roundf((up + down) / 2);
    f->line = own ? roundf(size * 1.4f) : fmaxf(roundf(up - down + (float)mine.gap * scale), size);
    for (int r = 0; r < 9; r++) {
        int from = r < 8 ? ranges[r][0] : 0, to = r < 8 ? ranges[r][1] : (int)(sizeof(more) / sizeof(*more)) - 1;
        for (int i = from; i <= to; i++) {
            unsigned c = r < 8 ? (unsigned)i : more[i];
            glyph g;
            if (((!ascii || c < 0x7f) && draw_glyph(&mine, c, scale, &g)) || (fallback && draw_glyph(&spare, c, size / (float)spare.units, &g))) bytes_add(&glyphs, &g, sizeof(g));
        }
    }
    f->count = (int32_t)(glyphs.size / sizeof(glyph)) - f->first;
    snprintf(font_names[font_count], sizeof(font_names[0]), "%s", name);
    return font_count++;
}
static float number(const char *at, float other) {
    char s[32], *end;
    if (!json_text(at, s, sizeof(s))) return other;
    float v = strtof(s, &end);
    return end == s || !isfinite(v) || fabsf(v) > 4096 ? other : v;
}
static int font_named(const char *name) {
    for (int i = 0; i < font_count; i++) if (!strcmp(font_names[i], name)) return i;
    if (strchr("RLS", *name) && name[1] && strspn(name + 1, "0123456789") == strlen(name + 1))
        return add_font(name, *name == 'S' ? "/bold.ttf" : *name == 'L' ? "/light.ttf" : "/regular.ttf", (float)atoi(name + 1), true, false);
    const char *one = json_key(json_key(skin, "fonts"), name);
    char path[200], charset[16];
    if (!one || !json_text(json_key(one, "file"), path, sizeof(path))) return ROW_FONT;
    bool ascii = json_text(json_key(one, "charset"), charset, sizeof(charset)) && !strcmp(charset, "ascii");
    return add_font(name, path, number(json_key(one, "size"), 15), false, ascii);
}
static int picture_named(const char *name) {
    char path[200];
    size_t size;
    uint32_t *made;
    for (int i = 0; i < picture_count; i++) if (!strcmp(picture_names[i], name)) return i;
    if (picture_count == 80 || !json_text(json_key(json_key(skin, "images"), name), path, sizeof(path))) return -1;
    const uint8_t *data = file(path, &size);
    int w, h;
    if (!data || !(made = media_image(data, size, 480, 360, &w, &h))) return -1;
    while (pixels.size % 4) bytes_add(&pixels, "", 1);
    pictures[picture_count] = (picture){w, h, (int32_t)pixels.size};
    bytes_add(&pixels, made, (size_t)w * (size_t)h * 4);
    free(made);
    snprintf(picture_names[picture_count], sizeof(picture_names[0]), "%s", name);
    return picture_count++;
}
/* ---- Colours ---- */
static bool hex(const char *s, uint32_t *to) {
    size_t n = strlen(s);
    if (*s != '#' || (n != 7 && n != 9) || strspn(s + 1, "0123456789abcdefABCDEF") != n - 1) return false;
    *to = (uint32_t)strtoul(s + 1, NULL, 16);
    if (n == 7) *to = *to << 8 | 0xFF;
    return true;
}
static uint32_t paint(const char *at, uint32_t other) {
    char s[80];
    uint32_t c = other;
    if (!json_text(at, s, sizeof(s))) return other;
    char *part = strchr(s, '/');
    if (part) *part++ = 0;
    if (!hex(s, &c)) {
        int i = which(palette_names, P_count, s);
        if (i >= 0) c = top.palette[i];
        else for (i = 0; i < colour_count; i++) if (!strcmp(colours[i].name, s)) { c = colours[i].colour; break; }
    }
    if (part) { int p = atoi(part); p = p < 0 ? 0 : p > 100 ? 100 : p; c = (c & 0xFFFFFF00u) | ((c & 0xFF) * (uint32_t)p + 50) / 100; }
    return c;
}
/* ---- Elements ---- */
static int condition(const char *at) {
    static const char *const names[] = {FLAGS(AS_NAME)};
    char s[300];
    if (!json_text(at, s, sizeof(s))) return -1;
    int start = (int)text.size;
    for (char *c = s; *c;) {
        unsigned char not = 0;
        c += strspn(c, " &");
        if (*c == '|') { bytes_add(&text, "\x7f", 1); c++; continue; }
        while (*c == '!' || *c == ' ') { if (*c == '!') not ^= 0x80; c++; }
        size_t n = strcspn(c, " &|!");
        if (!n) break;
        char name[64];
        snprintf(name, sizeof(name), "%.*s", (int)n, c);
        int flag = !strcmp(name, "volume_buttons") ? -2 : which(names, F_total, name);
        if (flag == -2) { flag = F_volume_wheel; not ^= 0x80; }
        unsigned char term = (unsigned char)((flag < 0 ? F_never : flag) + 1) | not;
        bytes_add(&text, &term, 1);
        c += n;
    }
    bytes_add(&text, "", 1);
    return start;
}
static bool at_home;                      /* its own name stands on the skin's main menu */
static int words_of(const char *at) {
    static const char *const names[] = {WORDS(AS_NAME)};
    char s[600];
    if (!json_text(at, s, sizeof(s))) s[0] = 0;
    int start = (int)text.size;
    if (at_home && !strcasecmp(s, "reborn")) snprintf(s, sizeof(s), "TuneGrab");
    for (char *c = s; *c; c++) {
        char *end = *c == '{' ? strchr(c, '}') : NULL;
        if (!end) { if ((unsigned char)*c >= 32) bytes_add(&text, c, 1); continue; }
        *end = 0;
        int w = which(names, W_total, c + 1);
        unsigned char code[2] = {1, (unsigned char)(w + 2)};         /* an unknown one stays empty: 1 */
        bytes_add(&text, code, 2);
        c = end;
    }
    bytes_add(&text, "", 1);
    return start;
}
static int depth;
static int block(const char *array, bool row, int *many);
static void sliced(const char *e, node *n, int image) {
    const char *s = json_key(e, "slice");
    int v[4] = {0};
    for (int i = 0; s && i < 4; i++) { v[i] = (int)number(json_item(s, i), 0); if (v[i] < 0) return; }
    if (image >= 0 && v[0] + v[2] < pictures[image].w && v[1] + v[3] < pictures[image].h) for (int i = 0; i < 4; i++) n->slice[i] = v[i];
}
static void element(const char *e, node *to, bool row) {
    static const char *const kinds[] = {"", "rect", "gradient", "image", "text", "icon", "bar", "art", "list", "group", "native", "indicators"};
    static const char *const values[] = {VALUES(AS_NAME)}, *const icons[] = {ICONS(AS_NAME) "play_pause", "play_pause_large", "repeat_mode"};
    char s[80];
    node n = {.when = -1, .image = -1, .track = -1};
    *to = n;
    if (!json_text(json_key(e, "type"), s, sizeof(s))) return;
    bool part = !strcmp(s, "part");
    n.type = part ? N_GROUP : which(kinds, N_TYPES, s);
    if (n.type <= 0) return;
#define NUMBER(key, other) number(json_key(e, key), other)
#define NAMED(key) json_text(json_key(e, key), s, sizeof(s))
    n.x = NUMBER("x", 0); n.y = NUMBER("y", 0); n.w = NUMBER("w", 0); n.h = NUMBER("h", 0);
    n.radius = NUMBER("radius", 0);
    n.when = condition(json_key(e, "if"));
    n.paint = paint(json_key(e, "color"), top.palette[P_text]);
    switch (n.type) {
    case N_RECT: n.stroke = NUMBER("stroke", 0); break;
    case N_GRADIENT: n.paint = paint(json_key(e, "top"), 0); n.paint2 = paint(json_key(e, "bottom"), 0); break;
    case N_IMAGE:
        n.paint = paint(json_key(e, "tint"), 0xFFFFFFFF);
        if (!NAMED("image") || (n.image = picture_named(s)) < 0) return;
        sliced(e, &n, n.image);
        n.frames = (int)NUMBER("frames", 0); n.fps = NUMBER("fps", 8);
        if (n.frames < 2 || n.frames > 64 || pictures[n.image].w % n.frames || n.fps < .5f || n.fps > 15) n.frames = 0;
        break;
    case N_TEXT:
        n.font = font_named(NAMED("font") ? s : "R15");
        n.text = words_of(json_key(e, "text"));
        n.align = NAMED("align") ? !strcmp(s, "center") ? 1 : !strcmp(s, "right") ? 2 : 0 : 0;
        if (NAMED("case")) n.flags |= !strcmp(s, "upper") ? UPPER : !strcmp(s, "lower") ? LOWER : 0;
        n.lines = (int)NUMBER("lines", 1); n.lines = n.lines < 1 ? 1 : n.lines > 6 ? 6 : n.lines;
        n.line = NUMBER("line_height", 0); n.tracking = NUMBER("tracking", 0);
        if (json_true(json_key(e, "scroll")) && n.lines == 1) n.flags |= SCROLLS;
        if (at_home && !strcmp((char *)text.data + n.text, "TuneGrab") && n.w < 110 && !n.align) n.w = 110;      /* a longer name than Reborn */
        break;
    case N_ICON:
        n.w = n.h = NUMBER("size", 16);
        if (!NAMED("icon") || (n.icon = which(icons, I_all, s)) < 0) return;
        break;
    case N_BAR:
        if (!NAMED("value") || (n.value = which(values, V_total, s)) < 0) return;
        n.paint = paint(json_key(e, "fill"), top.palette[P_accent]);
        if (json_key(e, "track")) { n.flags |= HAS_TRACK; n.paint2 = paint(json_key(e, "track"), 0); }
        if (json_key(e, "knob")) { n.flags |= HAS_KNOB; n.knob = paint(json_key(e, "knob"), 0); n.stroke = NUMBER("knob_radius", 6); }
        if (json_true(json_key(e, "vertical"))) n.flags |= UPRIGHT;
        if (NAMED("track_image")) n.track = picture_named(s);
        if (NAMED("fill_image")) n.image = picture_named(s);
        if (NAMED("fill_mode")) n.flags |= !strcmp(s, "reveal") ? REVEAL : !strcmp(s, "tile") ? TILE : 0;
        sliced(e, &n, n.track >= 0 ? n.track : n.image);
        break;
    case N_ART:
        n.w = n.h = fminf(fmaxf(NUMBER("size", 0), 1), 360);
        if (NAMED("source")) n.flags |= !strcmp(s, "row") ? OF_ROW : !strcmp(s, "focused") ? OF_FOCUS : 0;
        break;
    case N_LIST: {
        const char *plain = json_key(e, "row"), *focus = json_key(e, "focused"), *rail = json_key(e, "scrollbar");
        n.rows = (int)NUMBER("rows", 1); n.row = NUMBER("row_height", 30);
        if (row || n.rows < 1 || n.rows > 24 || n.row < 8 || n.row > 360) return;
        if (NAMED("source")) n.flags |= !strcmp(s, "sheet") ? OF_SHEET : !strcmp(s, "facts") ? OF_FACTS : 0;
        if (rail && json_key(rail, "x")) {
            n.flags |= HAS_RAIL;
            n.rail_x = number(json_key(rail, "x"), 0); n.rail_w = number(json_key(rail, "w"), 4);
            n.thumb = paint(json_key(rail, "thumb"), top.palette[P_accent]);
            if (json_key(rail, "track")) { n.flags |= RAIL_TRACK; n.rail = paint(json_key(rail, "track"), 0); }
        }
        *to = n;                             /* the rows come after it */
        n.child = block(plain, true, &n.children);
        n.focus = json_item(focus, 0) ? block(focus, true, &n.focused) : n.child;
        if (!json_item(focus, 0)) n.focused = n.children;
        break;
    }
    case N_GROUP: {
        const char *inside = json_key(e, "elements");
        if (part && NAMED("name")) inside = json_key(parts, s);
        *to = n;
        n.child = block(inside, row, &n.children);
        break;
    }
    case N_NATIVE:
        if (json_key(e, "captions") && !json_true(json_key(e, "captions"))) n.flags |= NO_CAPTIONS;
        n.value = NAMED("part") && !strcmp(s, "status");
        break;
    case N_INDICATORS:
        n.w = NUMBER("size", 16); n.h = NUMBER("gap", 4); n.paint2 = paint(json_key(e, "charge"), top.palette[P_success]);
        break;
    }
    *to = n;
}
/* The elements of an array, side by side; what is inside them comes later. */
static int block(const char *array, bool row, int *many) {
    int start = count, n = 0;
    *many = 0;
    if (depth > 12) return start;
    for (const char *e = json_item(array, 0); e; e = json_next(e)) n++;
    if (count + n > NODES) return start;
    count += n;
    depth++;
    const char *e = json_item(array, 0);
    for (int i = 0; i < n; i++, e = json_next(e)) element(e, &nodes[start + i], row);
    depth--;
    *many = n;
    return start;
}
static float light(uint32_t c) {
    float sum = 0;
    static const float weight[3] = {.2126f, .7152f, .0722f};
    for (int i = 0; i < 3; i++) { float v = (float)(c >> (24 - 8 * i) & 0xFF) / 255; sum += weight[i] * (v <= .04045f ? v / 12.92f : powf((v + .055f) / 1.055f, 2.4f)); }
    return sum;
}
static bool put(const void *from, size_t size) {
    for (const char *at = from; size;) { ssize_t n = write(1, at, size); if (n <= 0) return false; at += n; size -= (size_t)n; }
    return true;
}
int compile_look(void) {
    static const char *const names[] = {LAYOUTS(AS_NAME)}, *const icons[] = {ICONS(AS_NAME)};
    static const uint32_t usual[P_count] = {0x06070AFF, 0xF6F6F8FF, 0xB4B8C2FF, 0x989CA8FF, 0x6EA0FFFF, 0xFFFFFFFF, 0x000000FF, 0x0E1014FF, 0x1E2023FF, 0xFF7864FF, 0x3CC878FF, 0xFFBE3CFF, 0};
    bytes in = {0};
    static char part[65536];
    size_t size;
    for (ssize_t n; (n = read(0, part, sizeof(part))) > 0;) if (in.size > (100u << 20) || !bytes_add(&in, part, (size_t)n)) return 2;
    for (size_t at = 0; at + sizeof(packed) <= in.size && file_count < 200;) {
        packed p;
        memcpy(&p, in.data + at, sizeof(p));
        at += sizeof(p);
        if (p.name >= sizeof(files[0].name) || p.name > in.size - at || p.size > in.size - at - p.name) return 2;
        memcpy(files[file_count].name, in.data + at, p.name);
        files[file_count].data = in.data + at + p.name; files[file_count++].size = p.size;
        at += p.name + p.size;
    }
    const uint8_t *data = file("skin.json", &size), *mine = file("/look.json", &size);
    char *own = mine ? strndup((const char *)mine, size) : NULL, *given = NULL, s[64];
    if (!own) return 3;
    if (data) { file("skin.json", &size); given = strndup((const char *)data, size); }
    if (given && !json_key(json_key(given, "palette"), "bg")) given = NULL;       /* not a skin */
    skin = given ? given : own;
    memcpy(top.palette, usual, sizeof(usual));
    for (int i = 0; i < P_on_accent; i++) if (json_text(json_key(json_key(skin, "palette"), palette_names[i]), s, sizeof(s))) hex(s, &top.palette[i]);
    top.palette[P_bg] |= 0xFF;
    float accent = light(top.palette[P_accent]);
    top.palette[P_on_accent] = accent > .4f ? 0x101010FF : 0xFFFFFFFF;
    const char *extra = json_key(skin, "colors");
    for (const char *k = extra ? strchr(extra, '{') : NULL; k && colour_count < 200;) {       /* name after name */
        char name[48];
        k += 1 + strspn(k + 1, " \t\r\n,");
        if (*k != '"' || !json_text(k, name, sizeof(name))) break;
        const char *value = json_key(extra, name);
        if (!value) break;
        if (json_text(value, s, sizeof(s)) && hex(s, &colours[colour_count].colour)) snprintf(colours[colour_count++].name, sizeof(colours[0].name), "%s", name);
        k = value;
        while (*k && *k != ',' && *k != '}') k++;
        if (*k != ',') break;
    }
    if (!json_text(json_key(skin, "name"), top.name, sizeof(top.name))) top.name[0] = 0;
    top.square = json_text(json_key(skin, "cover_shape"), s, sizeof(s)) && !strcmp(s, "square");
    font_named("R13"); font_named("S17"); font_named("S25");
    top.no_cover = picture_named("no_cover");
    for (int i = 0; i < I_total; i++) top.icon[i] = json_text(json_key(json_key(skin, "icons"), icons[i]), s, sizeof(s)) ? picture_named(s) : -1;
    const char *screens = json_key(skin, "screens");
    for (int i = 0; i < L_total; i++) {
        const char *of = json_key(screens, names[i]);
        parts = json_key(skin, "parts");
        at_home = i == L_home;
        if (!json_item(of, 0) && i == L_dialog) of = json_key(screens, "sheet");
        if (!json_item(of, 0) && (i == L_home || i > L_cover_flow)) of = json_key(screens, "list");
        if (!json_item(of, 0) && i == L_scrub && given) continue;     /* its Now Playing shows the place instead */
        if (!json_item(of, 0)) {              /* the app's own layout, in the skin's colours */
            const char *others = json_key(own, "screens");
            parts = json_key(own, "parts");
            of = json_key(others, names[i]);
            if (!of && i == L_dialog) of = json_key(others, "sheet");
            if (!of && i > L_cover_flow) of = json_key(others, "list");
        }
        top.layout[i][0] = block(of, false, &top.layout[i][1]);
    }
    while (text.size % 4) bytes_add(&text, "", 1);
    top.magic = LOOK_MAGIC; top.nodes = count; top.text = (int32_t)text.size; top.pictures = picture_count; top.fonts = font_count;
    top.glyphs = (int32_t)(glyphs.size / sizeof(glyph)); top.bytes = (int32_t)pixels.size;
    size_t all = sizeof(top) + (size_t)count * sizeof(node) + text.size + (size_t)picture_count * sizeof(picture) + (size_t)font_count * sizeof(font) + glyphs.size + pixels.size;
    top.size = (uint32_t)all;
    return put(&top, sizeof(top)) && put(nodes, (size_t)count * sizeof(node)) && put(text.data, text.size) && put(pictures, (size_t)picture_count * sizeof(picture))
        && put(fonts, (size_t)font_count * sizeof(font)) && put(glyphs.data, glyphs.size) && put(pixels.data, pixels.size) ? 0 : 1;
}
