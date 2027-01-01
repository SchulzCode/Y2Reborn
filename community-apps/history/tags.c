/* Tags and embedded pictures: ID3v2/v1 (MP3, AAC, WAV, AIFF), FLAC, Ogg Vorbis and Opus, MP4, APEv2 (APE, WavPack).
 * Every length in a file is taken as untrue until checked. SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "app.h"
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define PICTURE_MAX (16u << 20)

static bool get(int fd, int64_t at, void *to, size_t n) {
    unsigned char *o = to;
    while (n) {
        ssize_t r = pread(fd, o, n, (off_t)at);
        if (r <= 0) return false;
        o += r; at += r; n -= (size_t)r;
    }
    return true;
}
static unsigned char *grab(int fd, int64_t at, size_t n) {
    if (n > PICTURE_MAX + 65536) return NULL;
    unsigned char *d = xalloc(NULL, n + 2);
    if (!get(fd, at, d, n)) { free(d); return NULL; }
    d[n] = d[n + 1] = 0;
    return d;
}
static uint32_t be32(const unsigned char *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint32_t le32(const unsigned char *p) { return (uint32_t)p[3] << 24 | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0]; }
static uint32_t safe32(const unsigned char *p) { return (uint32_t)(p[0] & 127) << 21 | (uint32_t)(p[1] & 127) << 14 | (uint32_t)(p[2] & 127) << 7 | (p[3] & 127); }

/* Add one character as UTF-8, if there is room. */
static size_t put(char *to, size_t used, size_t size, uint32_t c) {
    int n = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
    if (used + (size_t)n >= size) return used;
    if (n == 1) to[used++] = (char)c;
    else {
        to[used++] = (char)((0xF0 << (4 - n)) | (c >> (6 * (n - 1))));
        for (int i = n - 2; i >= 0; i--) to[used++] = (char)(0x80 | ((c >> (6 * i)) & 63));
    }
    return used;
}
/* The first value of a text in one of ID3's encodings, if `to` has none yet. */
static void text(char *to, size_t size, const unsigned char *d, size_t n, int encoding) {
    if (*to) return;
    size_t used = 0;
    if (encoding == 1 || encoding == 2) {
        bool big = encoding == 2;
        if (n >= 2 && ((d[0] == 0xFF && d[1] == 0xFE) || (d[0] == 0xFE && d[1] == 0xFF))) { big = d[0] == 0xFE; d += 2; n -= 2; }
        for (size_t i = 0; i + 1 < n; i += 2) {
            uint32_t c = big ? (uint32_t)d[i] << 8 | d[i + 1] : (uint32_t)d[i + 1] << 8 | d[i];
            if (!c) break;
            if (c >= 0xD800 && c < 0xDC00 && i + 3 < n) {
                uint32_t e = big ? (uint32_t)d[i + 2] << 8 | d[i + 3] : (uint32_t)d[i + 3] << 8 | d[i + 2];
                if (e >= 0xDC00 && e < 0xE000) { c = 0x10000 + ((c - 0xD800) << 10) + (e - 0xDC00); i += 2; }
            }
            used = put(to, used, size, c);
        }
    } else {
        for (size_t i = 0; i < n && d[i]; i++) {
            if (encoding == 0) used = put(to, used, size, d[i]);
            else if (used + 1 < size) to[used++] = (char)d[i];
        }
    }
    to[used] = 0;
}

static void embedded(tags *t, int64_t at, size_t n, bool front) {
    if (n && n <= PICTURE_MAX && (front || (!t->art_at && !t->art_data))) {
        free(t->art_data);
        t->art_data = NULL;
        t->art_at = at;
        t->art_size = n;
    }
}

/* ---- ID3v2 ---- */

static size_t unsync(unsigned char *d, size_t n) {
    size_t o = 0;
    for (size_t i = 0; i < n; i++) {
        d[o++] = d[i];
        if (d[i] == 0xFF && i + 1 < n && d[i + 1] == 0) i++;
    }
    return o;
}
/* The tag at `start`; its size with the header, or 0 when there is none. */
static int64_t id3(int fd, int64_t start, tags *t) {
    unsigned char h[10];
    if (!get(fd, start, h, 10) || memcmp(h, "ID3", 3) || h[3] < 2 || h[3] > 4) return 0;
    int version = h[3];
    size_t size = safe32(h + 6);
    int64_t whole = 10 + (int64_t)size;
    int64_t at = start + 10, end = start + whole;
    if ((h[5] & 0x40) && version > 2) {
        unsigned char e[4];
        if (!get(fd, at, e, 4)) return whole;
        at += version == 4 ? (int64_t)safe32(e) : (int64_t)be32(e) + 4;
    }
    for (int frames = 0; frames < 500; frames++) {
        int head = version == 2 ? 6 : 10;
        unsigned char f[10];
        if (at + head > end || !get(fd, at, f, (size_t)head) || !f[0]) break;
        size_t n = version == 2 ? (size_t)f[3] << 16 | (size_t)f[4] << 8 | f[5] : version == 4 ? safe32(f + 4) : be32(f + 4);
        int64_t body = at + head;
        if (!n || n > (size_t)(end - body)) break;
        at = body + (int64_t)n;
        bool odd = version > 2 && (f[9] & (version == 4 ? 0x0C : 0xC0));   /* packed or locked */
        if (odd) continue;
        bool coded = (version == 4 && (f[9] & 2)) || (version < 4 && (h[5] & 0x80));
        size_t extra = version == 4 && (f[9] & 1) ? 4 : 0;
        char id[5] = {0};
        memcpy(id, f, version == 2 ? 3 : 4);
        char *to = !strcmp(id, "TPE1") || !strcmp(id, "TP1") ? t->artist :
                   !strcmp(id, "TPE2") || !strcmp(id, "TP2") ? t->album_artist :
                   !strcmp(id, "TALB") || !strcmp(id, "TAL") ? t->album :
                   !strcmp(id, "TIT2") || !strcmp(id, "TT2") ? t->title : NULL;
        bool picture = !strcmp(id, "APIC") || !strcmp(id, "PIC");
        if ((!to && !picture) || n <= extra) continue;
        if (to && n > 4096) continue;
        if (n > PICTURE_MAX) continue;
        unsigned char *d = grab(fd, body, n);
        if (!d) continue;
        size_t len = coded ? unsync(d, n) : n;
        if (len > extra + 1) {
            unsigned char *c = d + extra;
            len -= extra;
            if (to) text(to, 256, c + 1, len - 1, c[0]);
            else {
                size_t i = 1;
                if (version == 2) i += 3;
                else { while (i < len && c[i]) i++; i++; }
                if (i < len) {
                    int type = c[i++];
                    if (c[0] == 1 || c[0] == 2) { while (i + 1 < len && (c[i] || c[i + 1])) i += 2; i += 2; }
                    else { while (i < len && c[i]) i++; i++; }
                    if (i < len) {
                        bool front = type == 3;
                        if (!coded) embedded(t, body + (int64_t)(extra + i), len - i, front);
                        else if (front || (!t->art_at && !t->art_data)) {
                            free(t->art_data);
                            t->art_size = len - i;
                            t->art_data = memcpy(xalloc(NULL, len - i), c + i, len - i);
                            t->art_at = 0;
                        }
                    }
                }
            }
        }
        free(d);
    }
    return whole + (h[5] & 0x10 ? 10 : 0);
}
static void id3v1(int fd, int64_t size, tags *t) {
    unsigned char d[128];
    if (size < 128 || !get(fd, size - 128, d, 128) || memcmp(d, "TAG", 3)) return;
    char *to[3] = {t->title, t->artist, t->album};
    for (int i = 0; i < 3; i++) {
        size_t n = 30;
        while (n && (d[3 + i * 30 + n - 1] == ' ' || !d[3 + i * 30 + n - 1])) n--;
        text(to[i], 256, d + 3 + i * 30, n, 0);
    }
}

/* ---- Vorbis comments and FLAC pictures ---- */

/* A FLAC PICTURE block in memory: where the picture begins in it, or 0. */
static size_t picture_block(const unsigned char *d, size_t n, size_t *size, int *type) {
    if (n < 32) return 0;
    *type = (int)be32(d);
    size_t at = 4;
    for (int i = 0; i < 2; i++) {                /* kind, description */
        if (at + 4 > n) return 0;
        size_t len = be32(d + at);
        at += 4;
        if (len > n - at) return 0;
        at += len;
    }
    at += 16;
    if (at + 4 > n) return 0;
    *size = be32(d + at);
    at += 4;
    return *size <= n - at ? at : 0;
}
static int sextet(int c) {
    return c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 :
           c == '+' ? 62 : c == '/' ? 63 : -1;
}
static void comments(const unsigned char *d, size_t n, tags *t) {
    if (n < 8) return;
    size_t at = le32(d);
    if (at > n - 8) return;
    at += 4;
    uint32_t count = le32(d + at);
    at += 4;
    for (uint32_t i = 0; i < count && at + 4 <= n; i++) {
        size_t len = le32(d + at);
        at += 4;
        if (len > n - at) return;
        const unsigned char *c = d + at;
        at += len;
        const unsigned char *eq = memchr(c, '=', len);
        if (!eq) continue;
        size_t key = (size_t)(eq - c), value = len - key - 1;
#define IS(k) (key == sizeof(k) - 1 && !strncasecmp((const char *)c, k, key))
        if (IS("ARTIST")) text(t->artist, 256, eq + 1, value, 3);
        else if (IS("ALBUMARTIST") || IS("ALBUM ARTIST")) text(t->album_artist, 256, eq + 1, value, 3);
        else if (IS("ALBUM")) text(t->album, 256, eq + 1, value, 3);
        else if (IS("TITLE")) text(t->title, 256, eq + 1, value, 3);
        else if (IS("METADATA_BLOCK_PICTURE") && !t->art_at && !t->art_data && value <= PICTURE_MAX) {
            unsigned char *raw = xalloc(NULL, value / 4 * 3 + 4);
            size_t o = 0;
            uint32_t bits = 0;
            int have = 0;
            for (size_t j = 0; j < value; j++) {
                int v = sextet(eq[1 + j]);
                if (v < 0) continue;
                bits = bits << 6 | (uint32_t)v;
                if ((have += 6) >= 8) raw[o++] = (unsigned char)(bits >> (have -= 8));
            }
            size_t size;
            int type;
            size_t from = picture_block(raw, o, &size, &type);
            if (from && size) {
                memmove(raw, raw + from, size);
                t->art_data = raw;
                t->art_size = size;
            } else free(raw);
        }
#undef IS
    }
}
static void flac(int fd, int64_t at, tags *t) {
    at += 4;
    for (int blocks = 0; blocks < 128; blocks++) {
        unsigned char h[4];
        if (!get(fd, at, h, 4)) return;
        size_t n = (size_t)h[1] << 16 | (size_t)h[2] << 8 | h[3];
        int kind = h[0] & 127;
        if ((kind == 4 || kind == 6) && n) {
            unsigned char *d = grab(fd, at + 4, n);
            if (d && kind == 4) comments(d, n, t);
            if (d && kind == 6) {
                size_t size;
                int type;
                size_t from = picture_block(d, n, &size, &type);
                if (from) embedded(t, at + 4 + (int64_t)from, size, type == 3);
            }
            free(d);
        }
        if (h[0] & 128) return;
        at += 4 + (int64_t)n;
    }
}
/* The second packet of the first stream holds the comments. */
static void ogg(int fd, tags *t) {
    unsigned char *packet = NULL;
    size_t used = 0;
    int64_t at = 0;
    int number = 0;
    uint32_t serial = 0;
    for (int pages = 0; pages < 4000; pages++) {
        unsigned char h[27], lace[255];
        if (!get(fd, at, h, 27) || memcmp(h, "OggS", 4) || !get(fd, at + 27, lace, h[26])) break;
        if (!pages) serial = le32(h + 14);
        int64_t body = at + 27 + h[26];
        size_t total = 0;
        for (int i = 0; i < h[26]; i++) total += lace[i];
        at = body + (int64_t)total;
        if (le32(h + 14) != serial) continue;
        for (int i = 0; i < h[26]; i++) {
            if (number == 1) {
                if (used + lace[i] > PICTURE_MAX * 3 / 2) goto done;
                packet = xalloc(packet, used + lace[i] + 1);
                if (!get(fd, body, packet + used, lace[i])) goto done;
                used += lace[i];
            }
            body += lace[i];
            if (lace[i] < 255) {
                if (number == 1) {
                    if (used > 7 && !memcmp(packet, "\003vorbis", 7)) comments(packet + 7, used - 7, t);
                    else if (used > 8 && !memcmp(packet, "OpusTags", 8)) comments(packet + 8, used - 8, t);
                    goto done;
                }
                number++;
            }
        }
    }
done:
    free(packet);
}

/* ---- MP4 ---- */

static void mp4(int fd, int64_t at, int64_t end, int depth, const char *inside, tags *t) {
    for (int boxes = 0; boxes < 1000 && at + 8 <= end; boxes++) {
        unsigned char h[16];
        if (!get(fd, at, h, 8)) return;
        uint64_t n = be32(h);
        int head = 8;
        if (n == 1) {
            if (!get(fd, at + 8, h + 8, 8)) return;
            n = (uint64_t)be32(h + 8) << 32 | be32(h + 12);
            head = 16;
        } else if (!n) n = (uint64_t)(end - at);
        if (n < (uint64_t)head || n > (uint64_t)(end - at)) return;
        const char *type = (const char *)h + 4;
        int64_t body = at + head, stop = at + (int64_t)n;
        if (depth < 6) {
            if (!memcmp(type, "moov", 4) || !memcmp(type, "udta", 4) || !memcmp(type, "ilst", 4)) mp4(fd, body, stop, depth + 1, "", t);
            else if (!memcmp(type, "meta", 4)) mp4(fd, body + 4, stop, depth + 1, "", t);
            else if (!memcmp(type, "\251nam", 4) || !memcmp(type, "\251ART", 4) || !memcmp(type, "\251alb", 4) ||
                     !memcmp(type, "aART", 4) || !memcmp(type, "covr", 4)) {
                char name[5];
                memcpy(name, type, 4);
                name[4] = 0;
                mp4(fd, body, stop, depth + 1, name, t);
            } else if (!memcmp(type, "data", 4) && *inside && stop - body > 8) {
                size_t len = (size_t)(stop - body - 8);
                if (!strcmp(inside, "covr")) embedded(t, body + 8, len, false);
                else if (len < 4096) {
                    unsigned char *d = grab(fd, body + 8, len);
                    char *to = !strcmp(inside, "\251nam") ? t->title : !strcmp(inside, "\251ART") ? t->artist :
                               !strcmp(inside, "\251alb") ? t->album : t->album_artist;
                    if (d) text(to, 256, d, len, 3);
                    free(d);
                }
            }
        }
        at = stop;
    }
}

/* ---- APEv2 ---- */

static void ape(int fd, int64_t size, tags *t) {
    unsigned char f[32];
    int64_t end = size;
    unsigned char old[3];
    if (end >= 128 && get(fd, end - 128, old, 3) && !memcmp(old, "TAG", 3)) end -= 128;
    if (end < 32 || !get(fd, end - 32, f, 32) || memcmp(f, "APETAGEX", 8)) return;
    int64_t n = le32(f + 12);
    uint32_t count = le32(f + 16);
    if (n < 32 || n > end) return;
    int64_t at = end - n;
    for (uint32_t i = 0; i < count && i < 200 && at + 8 < end - 32; i++) {
        unsigned char h[8 + 64] = {0};
        size_t have = (size_t)(end - at) < sizeof(h) - 1 ? (size_t)(end - at) : sizeof(h) - 1;
        if (!get(fd, at, h, have)) return;
        size_t len = le32(h);
        const char *key = (const char *)h + 8;
        size_t k = strlen(key);
        int64_t body = at + 8 + (int64_t)k + 1;
        if (body > end || (int64_t)len > end - body) return;
        at = body + (int64_t)len;
        char *to = !strcasecmp(key, "Artist") ? t->artist : !strcasecmp(key, "Album") ? t->album :
                   !strcasecmp(key, "Title") ? t->title : !strcasecmp(key, "Album Artist") ? t->album_artist : NULL;
        if (to && len < 4096) {
            unsigned char *d = grab(fd, body, len);
            if (d) text(to, 256, d, len, 3);
            free(d);
        } else if (!strncasecmp(key, "Cover Art", 9)) {
            unsigned char name[260];
            size_t m = len < sizeof(name) ? len : sizeof(name);
            if (!get(fd, body, name, m)) return;
            unsigned char *zero = memchr(name, 0, m);
            if (zero) embedded(t, body + (zero - name) + 1, len - (size_t)(zero - name) - 1, !strcasecmp(key, "Cover Art (Front)"));
        }
    }
}

/* ---- WAV and AIFF: chunks ---- */

static void chunks(int fd, int64_t size, bool big, tags *t) {
    int64_t at = 12;
    for (int i = 0; i < 200 && at + 8 <= size; i++) {
        unsigned char h[12];
        if (!get(fd, at, h, 8)) return;
        size_t n = big ? be32(h + 4) : le32(h + 4);
        if (!memcmp(h, "id3 ", 4) || !memcmp(h, "ID3 ", 4)) id3(fd, at + 8, t);
        else if (!big && !memcmp(h, "LIST", 4) && n >= 4 && n < 65536) {
            unsigned char *d = grab(fd, at + 8, n);
            for (size_t o = 4; d && !memcmp(d, "INFO", 4) && o + 8 <= n;) {
                size_t len = le32(d + o + 4);
                if (len > n - o - 8) break;
                char *to = !memcmp(d + o, "IART", 4) ? t->artist : !memcmp(d + o, "INAM", 4) ? t->title :
                           !memcmp(d + o, "IPRD", 4) ? t->album : NULL;
                if (to) text(to, 256, d + o + 8, len, 3);
                o += 8 + len + (len & 1);
            }
            free(d);
        }
        at += 8 + (int64_t)n + (int64_t)(n & 1);
    }
}

bool tags_is_audio(const char *name) {
    static const char *const known[] = {"mp3", "flac", "m4a", "m4b", "mp4", "aac", "ogg", "oga", "opus", "wav", "aif",
                                        "aiff", "ape", "wv", "alac"};
    const char *dot = strrchr(name, '.');
    for (size_t i = 0; dot && i < sizeof(known) / sizeof(*known); i++)
        if (!strcasecmp(dot + 1, known[i])) return true;
    return false;
}

void tags_read(int fd, const char *name, tags *t) {
    memset(t, 0, sizeof(*t));
    struct stat found;
    unsigned char h[12];
    if (fstat(fd, &found) || !get(fd, 0, h, 12)) return;
    int64_t size = found.st_size, at = 0;
    const char *dot = strrchr(name, '.');
    if (!memcmp(h, "ID3", 3)) {
        at = id3(fd, 0, t);
        if (!at || !get(fd, at, h, 12)) return;
    }
    if (!memcmp(h, "fLaC", 4)) {
        /* FLAC's own comments count more than an ID3 tag stuck before them. */
        tags own = {0};
        flac(fd, at, &own);
        if (*own.artist) memcpy(t->artist, own.artist, 256);
        if (*own.album_artist) memcpy(t->album_artist, own.album_artist, 256);
        if (*own.album) memcpy(t->album, own.album, 256);
        if (*own.title) memcpy(t->title, own.title, 256);
        if (own.art_at || own.art_data) {
            free(t->art_data);
            t->art_at = own.art_at; t->art_data = own.art_data; t->art_size = own.art_size;
        }
    } else if (!memcmp(h, "OggS", 4)) ogg(fd, t);
    else if (!memcmp(h + 4, "ftyp", 4)) mp4(fd, 0, size, 0, "", t);
    else if (!memcmp(h, "RIFF", 4) && !memcmp(h + 8, "WAVE", 4)) chunks(fd, size, false, t);
    else if (!memcmp(h, "FORM", 4)) chunks(fd, size, true, t);
    else if (dot && (!strcasecmp(dot, ".ape") || !strcasecmp(dot, ".wv"))) ape(fd, size, t);
    else {
        if (!*t->title) ape(fd, size, t);
        id3v1(fd, size, t);
    }
}

unsigned char *tags_picture(int fd, const tags *t, size_t *size) {
    *size = t->art_size;
    if (t->art_data) return memcpy(xalloc(NULL, t->art_size), t->art_data, t->art_size);
    return t->art_at ? grab(fd, t->art_at, t->art_size) : NULL;
}
