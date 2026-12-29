#define _GNU_SOURCE
#include "util.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

bool bytes_add(bytes *b, const void *from, size_t size) {
    if (b->size + size + 1 > b->room) {
        size_t room = (b->size + size) * 2 + 64;
        unsigned char *more = realloc(b->data, room);
        if (!more) return false;
        b->data = more; b->room = room;
    }
    if (size) memcpy(b->data + b->size, from, size);
    b->size += size;
    b->data[b->size] = 0;                /* text can be read as text */
    return true;
}
/* ---- JSON ---- */
static const char *space(const char *s) { return s + strspn(s, " \t\r\n"); }
static const char *string_end(const char *s) {     /* s: after the first quote */
    for (; *s && *s != '"'; s++) if (*s == '\\' && s[1]) s++;
    return *s ? s + 1 : NULL;
}
static const char *skip(const char *s) {            /* after this value; no recursion */
    int depth = 0;
    do {
        s = space(s);
        if (*s == '"') { if (!(s = string_end(s + 1))) return NULL; }
        else if (*s == '{' || *s == '[') { depth++; s++; }
        else if (*s == '}' || *s == ']') { if (--depth < 0) return NULL; s++; }
        else if (*s == ',' || *s == ':') { if (!depth) return NULL; s++; }
        else { size_t n = strcspn(s, ",:]}\" \t\r\n"); if (!n) return NULL; s += n; }
    } while (depth);
    return s;
}
const char *json_key(const char *s, const char *key) {
    size_t length = strlen(key);
    if (!s || *(s = space(s)) != '{') return NULL;
    for (s = space(s + 1); *s == '"';) {
        const char *name = s + 1, *end = string_end(name);
        if (!end || *(s = space(end)) != ':') return NULL;
        s = space(s + 1);
        if ((size_t)(end - 1 - name) == length && !memcmp(name, key, length)) return s;
        if (!(s = skip(s)) || *(s = space(s)) != ',') return NULL;
        s = space(s + 1);
    }
    return NULL;
}
const char *json_item(const char *s, int index) {
    if (!s || *(s = space(s)) != '[' || *(s = space(s + 1)) == ']') return NULL;
    while (index-- > 0) {
        if (!(s = skip(s)) || *(s = space(s)) != ',') return NULL;
        s = space(s + 1);
    }
    return *s ? s : NULL;
}
const char *json_next(const char *s) {
    if (!s || !(s = skip(s)) || *(s = space(s)) != ',') return NULL;
    return space(s + 1);
}
static void letter(char *to, size_t size, size_t *used, unsigned c) {
    char out[4];
    size_t n = 0;
    if (c < 0x80) out[n++] = (char)(c < 32 ? ' ' : c);
    else if (c < 0x800) { out[n++] = (char)(0xC0 | c >> 6); out[n++] = (char)(0x80 | (c & 63)); }
    else if (c < 0x10000) { out[n++] = (char)(0xE0 | c >> 12); out[n++] = (char)(0x80 | (c >> 6 & 63)); out[n++] = (char)(0x80 | (c & 63)); }
    else { out[n++] = (char)(0xF0 | c >> 18); out[n++] = (char)(0x80 | (c >> 12 & 63)); out[n++] = (char)(0x80 | (c >> 6 & 63)); out[n++] = (char)(0x80 | (c & 63)); }
    if (*used + n < size) { memcpy(to + *used, out, n); *used += n; }
}
static bool hex4(const char *s, unsigned *c) {
    *c = 0;
    for (int i = 0; i < 4; i++) {
        char h = s[i];
        int v = h >= '0' && h <= '9' ? h - '0' : h >= 'a' && h <= 'f' ? h - 'a' + 10 : h >= 'A' && h <= 'F' ? h - 'A' + 10 : -1;
        if (v < 0) return false;
        *c = *c << 4 | (unsigned)v;
    }
    return true;
}
bool json_text(const char *s, char *to, size_t size) {
    size_t used = 0;
    to[0] = 0;
    if (!s) return false;
    s = space(s);
    if (*s != '"') {
        size_t n = strcspn(s, ",]} \t\r\n");
        if (!n || *s == '{' || *s == '[' || n >= size || !strncmp(s, "null", 4)) return false;
        memcpy(to, s, n); to[n] = 0;
        return true;
    }
    for (s++; *s && *s != '"'; s++) {
        if (*s != '\\') {                /* whole letters, also at the end of the room */
            size_t n = 1;
            while ((s[n] & 0xC0) == 0x80) n++;
            if (used + n >= size) break;
            for (size_t i = 0; i < n; i++) to[used++] = (unsigned char)s[i] < 32 ? ' ' : s[i];
            s += n - 1;
            continue;
        }
        unsigned c, low;
        s++;
        if (*s == 'u') {
            if (!hex4(s + 1, &c)) return false;
            s += 4;
            if (c >= 0xD800 && c < 0xDC00 && s[1] == '\\' && s[2] == 'u' && hex4(s + 3, &low) && low >= 0xDC00 && low < 0xE000) {
                c = 0x10000 + ((c - 0xD800) << 10) + (low - 0xDC00);
                s += 6;
            } else if (c >= 0xD800 && c < 0xE000) c = 0xFFFD;
            letter(to, size, &used, c);
        } else if (!*s) break;
        else letter(to, size, &used, strchr("bfnrt", *s) ? ' ' : (unsigned char)*s);
    }
    to[used] = 0;
    return true;
}
bool json_true(const char *s) { return s && !strncmp(space(s), "true", 4); }
