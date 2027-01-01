/* Drawing: smooth rounded shapes, scaled pictures, and text in Open Sans with a fallback for Japanese, Chinese
 * and Korean. SPDX-License-Identifier: MIT */
#include "app.h"
#include <math.h>
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"
#pragma GCC diagnostic pop

static uint32_t *screen;
static int clip_top, clip_bottom = H;

typedef struct { stbtt_fontinfo info; char *data; bool ok; } face;
static face faces[F_COUNT + 1];      /* the last: CJK */

typedef struct { uint32_t code; uint8_t font, size; short w, h, x, y; float advance; unsigned char *level; bool used; } glyph;
#define GLYPHS 2048
static glyph glyphs[GLYPHS];

bool gfx_start(y2_program *p) {
    static const char *const names[] = {"OpenSans-Light.ttf", "OpenSans-Regular.ttf", "OpenSans-SemiBold.ttf", "cjk.otf"};
    screen = y2_pixels(p);
    for (int i = 0; i <= F_COUNT; i++) {
        size_t size;
        faces[i].data = y2_asset(names[i], &size);
        if (faces[i].data)
            faces[i].ok = stbtt_InitFont(&faces[i].info, (unsigned char *)faces[i].data,
                                         stbtt_GetFontOffsetForIndex((unsigned char *)faces[i].data, 0));
    }
    return faces[F_REGULAR].ok;
}
void gfx_clip(int top, int bottom) {
    clip_top = top < 0 ? 0 : top;
    clip_bottom = bottom > H ? H : bottom;
}

static inline uint32_t mix(uint32_t under, uint32_t over, unsigned a) {   /* a: 0..256 */
    uint32_t rb = ((under & 0xFF00FF) * (256 - a) + (over & 0xFF00FF) * a) >> 8;
    uint32_t g = ((under & 0x00FF00) * (256 - a) + (over & 0x00FF00) * a) >> 8;
    return (rb & 0xFF00FF) | (g & 0x00FF00);
}
static inline void dot(int x, int y, uint32_t rgb, int alpha) {          /* alpha: 0..255 */
    uint32_t *to = &screen[y * W + x];
    *to = alpha >= 255 ? rgb & 0xFFFFFF : mix(*to, rgb, (unsigned)(alpha + (alpha >> 7)));
}

void gfx_rect(int x, int y, int w, int h, uint32_t argb) {
    int x1 = x + w > W ? W : x + w, y1 = y + h > clip_bottom ? clip_bottom : y + h;
    int a = (int)(argb >> 24);
    for (int j = y < clip_top ? clip_top : y; j < y1; j++)
        for (int i = x < 0 ? 0 : x; i < x1; i++) dot(i, j, argb, a);
}

/* How much of the pixel at px, py a rounded box covers, 0..1. */
static float inside(float px, float py, float x, float y, float w, float h, float r) {
    float dx = fmaxf(fmaxf(x + r - px, px - (x + w - r)), 0), dy = fmaxf(fmaxf(y + r - py, py - (y + h - r)), 0);
    float edge = fminf(fminf(px - x, x + w - px), fminf(py - y, y + h - py)) + .5f;
    float corner = dx > 0 && dy > 0 ? r - sqrtf(dx * dx + dy * dy) + .5f : 1;
    float c = fminf(edge, corner);
    return c < 0 ? 0 : c > 1 ? 1 : c;
}
void gfx_round(float x, float y, float w, float h, float r, uint32_t argb) {
    int alpha = (int)(argb >> 24);
    int x0 = (int)floorf(x), x1 = (int)ceilf(x + w), y0 = (int)floorf(y), y1 = (int)ceilf(y + h);
    if (x0 < 0) x0 = 0;
    if (x1 > W) x1 = W;
    if (y0 < clip_top) y0 = clip_top;
    if (y1 > clip_bottom) y1 = clip_bottom;
    for (int j = y0; j < y1; j++) {
        bool plain = j + .5f > y + r && j + .5f < y + h - r;
        for (int i = x0; i < x1; i++) {
            float c = plain && i > x + 1 && i < x + w - 2 ? 1 : inside(i + .5f, j + .5f, x, y, w, h, r);
            if (c > 0) dot(i, j, argb, (int)(c * alpha));
        }
    }
}

/* The picture scaled to w x h with rounded corners; four samples a pixel when it gets smaller. */
void gfx_image(float x, float y, float w, float h, float r, const uint32_t *src, int sw, int sh, int alpha) {
    if (w < 1 || h < 1) return;
    int x0 = (int)floorf(x), x1 = (int)ceilf(x + w), y0 = (int)floorf(y), y1 = (int)ceilf(y + h);
    if (x0 < 0) x0 = 0;
    if (x1 > W) x1 = W;
    if (y0 < clip_top) y0 = clip_top;
    if (y1 > clip_bottom) y1 = clip_bottom;
    float kx = sw / w, ky = sh / h;
    bool small = kx > 1.3f;
    for (int j = y0; j < y1; j++) {
        float v = (j + .5f - y) * ky;
        for (int i = x0; i < x1; i++) {
            float c = inside(i + .5f, j + .5f, x, y, w, h, r);
            if (c <= 0) continue;
            float u = (i + .5f - x) * kx;
            uint32_t colour = 0;
            if (small) {
                unsigned red = 0, green = 0, blue = 0;
                for (int s = 0; s < 4; s++) {
                    int a = (int)(u + (s & 1 ? kx : -kx) / 4), b = (int)(v + (s & 2 ? ky : -ky) / 4);
                    a = a < 0 ? 0 : a >= sw ? sw - 1 : a;
                    b = b < 0 ? 0 : b >= sh ? sh - 1 : b;
                    uint32_t q = src[b * sw + a];
                    red += q >> 16 & 255; green += q >> 8 & 255; blue += q & 255;
                }
                colour = (red / 4) << 16 | (green / 4) << 8 | blue / 4;
            } else {
                int a = (int)u, b = (int)v;
                colour = src[(b < 0 ? 0 : b >= sh ? sh - 1 : b) * sw + (a < 0 ? 0 : a >= sw ? sw - 1 : a)];
            }
            dot(i, j, colour, (int)(c * alpha));
        }
    }
}

/* One column of a COVER-wide picture stretched to `height`: for Cover Flow's turned covers. */
void gfx_column(int x, float top, float height, const uint32_t *src, int sx, int alpha, float shade) {
    if (x < 0 || x >= W || height < 1) return;
    int y0 = (int)floorf(top), y1 = (int)ceilf(top + height);
    for (int j = y0 < clip_top ? clip_top : y0; j < y1 && j < clip_bottom; j++) {
        float cover_of = fminf(fminf(j + 1 - top, top + height - j), 1);
        if (cover_of <= 0) continue;
        int v = (int)((j + .5f - top) * COVER / height);
        v = v < 0 ? 0 : v >= COVER ? COVER - 1 : v;
        dot(x, j, mix(src[v * COVER + sx], 0x06070A, (unsigned)(shade * 256)), (int)(cover_of * alpha));
    }
}
void gfx_mirror(int x, float top, float height, float reach, const uint32_t *src, int sx, int alpha) {
    if (x < 0 || x >= W || height < 1) return;
    int start = (int)ceilf(top + height) + 2;
    for (int j = start < clip_top ? clip_top : start; j < start + (int)reach && j < clip_bottom; j++) {
        int v = COVER - 1 - (int)((j - start) * COVER / height);
        if (v < 0) break;
        dot(x, j, src[v * COVER + sx], (int)(alpha * .28f * (1 - (j - start) / reach)));
    }
}

/* A soft round light added to a picture of the screen's size. */
void gfx_glow(uint32_t *to, float cx, float cy, float radius, uint32_t rgb, int strength) {
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            float d = ((x - cx) * (x - cx) + (y - cy) * (y - cy)) / (radius * radius);
            if (d >= 1) continue;
            float level = (1 - d) * (1 - d) * strength;
            /* A grain of noise keeps the slope from showing in steps. */
            unsigned a = (unsigned)(level + ((x * 7 + y * 13) % 8) / 8.f);
            to[y * W + x] = mix(to[y * W + x], rgb, a > 256 ? 256 : a);
        }
    }
}

void gfx_line(float x0, float y0, float x1, float y1, float width, uint32_t rgb) {
    float dx = x1 - x0, dy = y1 - y0, len = dx * dx + dy * dy, r = width / 2;
    int left = (int)floorf(fminf(x0, x1) - r - 1), right = (int)ceilf(fmaxf(x0, x1) + r + 1);
    int top = (int)floorf(fminf(y0, y1) - r - 1), bottom = (int)ceilf(fmaxf(y0, y1) + r + 1);
    for (int j = top < clip_top ? clip_top : top; j < bottom && j < clip_bottom; j++) {
        for (int i = left < 0 ? 0 : left; i < right && i < W; i++) {
            float px = i + .5f - x0, py = j + .5f - y0;
            float t = len > 0 ? (px * dx + py * dy) / len : 0;
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            float c = r + .5f - hypotf(px - t * dx, py - t * dy);
            if (c > 0) dot(i, j, rgb, (int)(fminf(c, 1) * 255));
        }
    }
}

static unsigned next(const char **s) {
    const unsigned char *p = (const unsigned char *)*s;
    unsigned c = *p++;
    int more = c < 0x80 ? 0 : (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : -1;
    if (more < 0) c = 0xFFFD;
    else if (more) {
        c &= 0x3F >> more;
        while (more--) {
            if ((*p & 0xC0) != 0x80) { c = 0xFFFD; break; }
            c = c << 6 | (*p++ & 0x3F);
        }
    }
    *s = (const char *)p;
    return c;
}

static const glyph *find(int font, int size, unsigned code) {
    glyph *g = &glyphs[(code * 31u + (unsigned)size * 977u + (unsigned)font * 7919u) % GLYPHS];
    if (g->used && g->code == code && g->font == font && g->size == size) return g;
    stbtt_FreeBitmap(g->level, NULL);
    *g = (glyph){.code = code, .font = (uint8_t)font, .size = (uint8_t)size, .used = true};
    face *f = &faces[font];
    int index = f->ok ? stbtt_FindGlyphIndex(&f->info, (int)code) : 0;
    if (!index && faces[F_COUNT].ok) {
        int other = stbtt_FindGlyphIndex(&faces[F_COUNT].info, (int)code);
        if (other) { f = &faces[F_COUNT]; index = other; }
    }
    if (!f->ok) return g;
    float scale = stbtt_ScaleForMappingEmToPixels(&f->info, (float)size);
    int advance = 0, bearing = 0, w = 0, h = 0, x = 0, y = 0;
    stbtt_GetGlyphHMetrics(&f->info, index, &advance, &bearing);
    g->advance = advance * scale;
    g->level = stbtt_GetGlyphBitmap(&f->info, scale, scale, index, &w, &h, &x, &y);
    g->w = (short)w; g->h = (short)h; g->x = (short)x; g->y = (short)y;
    return g;
}

int gfx_text_width(int font, int size, const char *s) {
    float width = 0;
    while (*s) width += find(font, size, next(&s))->advance;
    return (int)ceilf(width);
}

int gfx_text(int x, int y, int font, int size, uint32_t argb, const char *s, int max) {
    bool cut = max > 0 && gfx_text_width(font, size, s) > max;
    float limit = cut ? x + max - 3 * find(font, size, '.')->advance : 1e9f;
    float at = (float)x;
    int base = y + (int)lroundf(size * .36f), alpha = (int)(argb >> 24), dots = 0;
    while (*s || dots) {
        unsigned code;
        if (dots) { code = '.'; dots--; }
        else {
            code = next(&s);
            if (cut && at + find(font, size, code)->advance > limit) { s = ""; cut = false; dots = 2; code = '.'; }
        }
        const glyph *g = find(font, size, code);
        int left = (int)lroundf(at) + g->x, top = base + g->y;
        for (int j = 0; g->level && j < g->h; j++) {
            if (top + j < clip_top || top + j >= clip_bottom) continue;
            for (int i = 0; i < g->w; i++) {
                int level = g->level[j * g->w + i];
                if (level && left + i >= 0 && left + i < W) dot(left + i, top + j, argb, level * alpha / 255);
            }
        }
        at += g->advance;
    }
    return (int)lroundf(at);
}
