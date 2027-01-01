/* SPDX-License-Identifier: MIT */
#include "themes.h"

static const theme themes[] = {
    {.name = "Classic",
     .pages = {.background = 0x101418, .text = 0xffffff, .dim = 0x8a949e, .accent = 0x4fd1c5, .on_accent = 0x101418},
     .faint = 0x2a323a, .strong = 0x4fd1c5, .bar = 0x2c6f6c,
     .row = 0x232c34, .row_text = 0xffffff, .row_note = 0x8a949e, .row_bar = 0x4fd1c5, .rail = 0x8a949e,
     .heat = {0x1b2228, 0x1f4a4a, 0x2f7f7a, 0x40aba1, 0x7fe8dc}},
    {.name = "Ransom Note", .style = CUT_OUT,
     .pages = {.background = 0x0c0b0d, .text = 0xf5f1e6, .dim = 0xa39e95, .accent = 0xe60012, .on_accent = 0xffffff},
     .faint = 0x2b292d, .strong = 0xffd400, .bar = 0xe60012,
     .row = 0xe60012, .row_text = 0xf5f1e6, .row_note = 0xffe3dd, .row_bar = 0xffd400, .rail = 0xa39e95,
     .heat = {0x1d1b1f, 0x560a11, 0x9a0410, 0xe60012, 0xff7a6b}},
    {.name = "Ruins", .style = TERMINAL,
     .pages = {.background = 0x20140e, .text = 0xc7c4c2, .dim = 0x978d73, .accent = 0xcfa865, .on_accent = 0x20140e},
     .faint = 0x4a3a2c, .strong = 0xcfa865, .bar = 0x96684a,
     .row = 0xcfa865, .row_text = 0x20140e, .row_note = 0x4b3520, .row_bar = 0x20140e, .rail = 0xcfa865,
     .heat = {0x17100b, 0x5e4026, 0x96684a, 0xcfa865, 0xf3deb4}},
};
const theme *look = themes;

int theme_count(void) { return sizeof(themes) / sizeof(*themes); }
void theme_use(int which) {
    look = &themes[which >= 0 && which < theme_count() ? which : 0];
    y2_style = look->pages;
}
