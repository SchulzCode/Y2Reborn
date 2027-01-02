/* What has to come and what may go, and loading it. It knows nothing of the pages. The rules:
 *  - nothing is removed unless the owner said yes;
 *  - an episode that was deleted from the player never comes back by itself;
 *  - a full or missing storage ends it at once, one bad episode doesn't.
 * The system does the rest: a file is there whole or not at all. SPDX-License-Identifier: MIT */
#ifndef LOAD_H
#define LOAD_H
#include "app.h"

typedef struct { show *of; episode *one; } item;
typedef struct { item *all; int count; int64_t size; } items;       /* `size` in bytes, about */

/* Add what should come of a show, or what is older than the newest it keeps. False: no memory. */
bool want_new(const app *, show *, items *);
bool find_old(const app *, show *, items *);

typedef struct {
    /* False to stop. `done` of all episodes, `part` of 1000 of all there is to load. */
    bool (*show)(void *with, const item *, int done, int part);
    void *with;
    int loaded, failed;
    char first_failed[200];
    const char *why_failed;
} load_job;
/* The oldest first, so the order is right also for episodes without a date. NULL when all was tried, or why it stopped; "" when the
 * owner did it. */
const char *load_items(app *, items *, load_job *);
#endif
