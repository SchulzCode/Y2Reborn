/* SPDX-License-Identifier: MIT */
#include "app.h"

void *xalloc(void *old, size_t size) {
    void *p = realloc(old, size ? size : 1);
    if (!p) { fprintf(stderr, "out of memory\n"); exit(1); }
    return p;
}
char *xstrdup(const char *s) {
    size_t n = strlen(s) + 1;
    return memcpy(xalloc(NULL, n), s, n);
}
/* Lower case for ASCII, Latin-1, Greek and Cyrillic; spaces at the ends go. */
void fold(char *to, size_t size, const char *from) {
    size_t n = 0;
    while (*from == ' ') from++;
    while (*from && n + 2 < size) {
        unsigned char a = (unsigned char)from[0], b = (unsigned char)from[1];
        if (a >= 'A' && a <= 'Z') { to[n++] = (char)(a + 32); from++; }
        else if (a == 0xC3 && b >= 0x80 && b <= 0x9E && b != 0x97) { to[n++] = (char)a; to[n++] = (char)(b + 32); from += 2; }
        else if (a == 0xCE && b >= 0x91 && b <= 0x9F) { to[n++] = (char)a; to[n++] = (char)(b + 32); from += 2; }
        else if (a == 0xCE && b >= 0xA0 && b <= 0xA9) { to[n++] = (char)0xCF; to[n++] = (char)(b - 32); from += 2; }
        else if (a == 0xD0 && b >= 0x90 && b <= 0x9F) { to[n++] = (char)a; to[n++] = (char)(b + 32); from += 2; }
        else if (a == 0xD0 && b >= 0xA0 && b <= 0xAF) { to[n++] = (char)0xD1; to[n++] = (char)(b - 32); from += 2; }
        else to[n++] = *from++;
    }
    while (n && to[n - 1] == ' ') n--;
    to[n] = 0;
}
uint64_t hash_str(const char *s) {
    uint64_t h = 0xcbf29ce484222325u;
    while (*s) h = (h ^ (unsigned char)*s++) * 0x100000001b3u;
    return h;
}
