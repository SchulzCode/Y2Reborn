/* Finding a show by its name. SPDX-License-Identifier: MIT */
#ifndef DIRECTORY_H
#define DIRECTORY_H
#include "y2program.h"

#define FOUND 40
typedef struct {
    char title[120], author[100], url[1000];
    char image[1000];                /* its makers' own, or "" */
    char about[600];
} found_show;
typedef struct { found_show all[FOUND]; int count; } findings;

/* Ask all directories. NULL, or what to tell the owner. */
const char *directory_search(y2_program *, const char *words, findings *);
/* The feed's address of a link into Apple Podcasts, which people have at hand; false when it is none, or nothing was found. */
bool directory_link(y2_program *, const char *link, char *url, size_t size);
#endif
