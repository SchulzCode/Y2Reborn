// SPDX-License-Identifier: MIT
#pragma once
#include "shelf.h"
typedef struct {
    y2_music *out;
    size_t skip, checked;
    unsigned char prefix[3];
} AudioWriter;
y2_music *open_audio(App *a, const char *path, const Part *file, const Picture *art, const char *data,
                     size_t n, AudioWriter *w);
bool append_audio(AudioWriter *w, const char *data, size_t n, bool mp3);
