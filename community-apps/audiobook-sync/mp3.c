// SPDX-License-Identifier: MIT
#include "resume.h"
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ID3v2.4 encodes frame and tag lengths in four seven-bit bytes.
static void synchsafe(unsigned char *out, size_t value) {
    for (int i = 3; i >= 0; i--) {
        out[i] = (unsigned char)(value & 127U);
        value >>= 7;
    }
}

static bool old_tag(const unsigned char *data, size_t n, size_t *skip) {
    *skip = 0;
    if (n < 3 || memcmp(data, "ID3", 3))
        return true;
    if (n < 10 || data[3] < 2 || data[3] > 4)
        return false;
    for (int i = 6; i < 10; i++) {
        if (data[i] > 127)
            return false;
        *skip = *skip * 128 + data[i];
    }
    *skip += data[3] == 4 && (data[5] & 16) ? 20U : 10U;
    return *skip <= 8U * 1024 * 1024;
}

// The SDK lists sizes but cannot read music back. Pad by a predictable amount
// relative to the source, including its original tag. Shared with repair-mp3.py.
int64_t tag_space(size_t picture) {
    return picture <= 120 * 1024 ? 131072 : picture <= 504 * 1024 ? 524288 : 4325376;
}

bool tagged_size(int64_t extra) {
    return extra == tag_space(0) || extra == tag_space(131072) || extra == tag_space(524288);
}

static void text_frame(unsigned char **at, const char *name, const char *value) {
    if (!*value)
        return;
    size_t len = strnlen(value, 1024);
    while (len && ((unsigned char)value[len] & 192U) == 128U)
        len--;
    unsigned char *frame = *at;
    memcpy(frame, name, 4);
    synchsafe(frame + 4, len + 1);
    frame[10] = 3; // UTF-8
    memcpy(frame + 11, value, len);
    *at += 11 + len;
}

static int write_tag(y2_music *out, const App *a, const Part *file, const Picture *art, size_t old) {
    size_t length = old + (size_t)tag_space(art->size);
    unsigned char *tag = calloc(1, length);
    if (!tag)
        return -1;
    memcpy(tag, "ID3\x04", 4);
    synchsafe(tag + 6, length - 10);
    unsigned char *at = tag + 10;
    const char *title = a->book.title, *author = a->book.author, *chapter = file->title;
    char track[32], label[64];
    int64_t index = file->index;
    snprintf(track, sizeof(track), "%" PRId64, index);
    snprintf(label, sizeof(label), "Part %s", track);
    text_frame(&at, "TALB", title);
    text_frame(&at, "TPE1", author);
    text_frame(&at, "TPE2", author);
    text_frame(&at, "TIT2", *chapter ? chapter : a->progress.parts == 1 ? title : label);
    text_frame(&at, "TRCK", track);
    // Let the desktop repair utility reuse the padding on subsequent edits.
    char marker[48];
    static const char key[] = "Y2 Sync tag bytes";
    snprintf(marker, sizeof(marker), "%s:%zu", key, length - old);
    unsigned char *description = at + 11;
    text_frame(&at, "TXXX", marker);
    description[sizeof(key) - 1] = 0;
    if (art->size) {
        const char *mime = art->data[1] == 'P' ? "image/png" : "image/jpeg";
        size_t n = strlen(mime);
        memcpy(at, "APIC", 4);
        synchsafe(at + 4, n + 4 + art->size);
        memcpy(at + 11, mime, n);
        at[12 + n] = 3; // Front cover, empty description
        memcpy(at + 14 + n, art->data, art->size);
    }
    int result = y2_music_write(out, tag, length);
    free(tag);
    return result;
}

static bool audio_start(const unsigned char *p, size_t size) {
    return size >= 3 && p[0] == 255 && (p[1] & 230U) == 226U && (p[2] & 12U) != 12U;
}

static bool write_audio(y2_music *out, unsigned char prefix[3], size_t *checked, const char *data,
                        size_t n) {
    if (*checked < 3) {
        size_t take = 3 - *checked;
        if (take > n)
            take = n;
        memcpy(prefix + *checked, data, take);
        *checked += take;
        if (*checked == 3 && !audio_start(prefix, *checked)) {
            errno = EBADMSG;
            return false;
        }
    }
    return y2_music_write(out, data, n) == 0;
}

y2_music *open_audio(App *a, const char *path, const Part *file, const Picture *art, const char *data,
                     size_t n, AudioWriter *w) {
    if (!art)
        return y2_music_add(a->p, path, file->size);
    if (!old_tag((const unsigned char *)data, n, &w->skip) || (int64_t)w->skip >= file->size) {
        errno = EBADMSG;
        return NULL;
    }
    y2_music *out = y2_music_add(a->p, path, file->size + tag_space(art->size));
    if (out && write_tag(out, a, file, art, w->skip)) {
        y2_music_drop(out);
        return NULL;
    }
    return out;
}

bool append_audio(AudioWriter *w, const char *data, size_t n, bool mp3) {
    if (!mp3)
        return y2_music_write(w->out, data, n) == 0;
    size_t start = w->skip < n ? w->skip : n;
    w->skip -= start;
    return start == n || write_audio(w->out, w->prefix, &w->checked, data + start, n - start);
}
