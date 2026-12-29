/* The storages and the app's own folder. Names of the storages are the SDK's: "sd/…" and "internal/…". */
#ifndef FILES_H
#define FILES_H
#include "util.h"
#include "y2program.h"
extern char app_dir[256], data_dir[256];
bool files_start(y2_program *);
/* Any thread may ask; the player answers one question at a time, so these wait for their turn. */
int files_open(const char *name);
int files_list(const char *name, y2_entry **entries);
bool files_stored(const char *name);     /* a name of the storages, not a path of the system */
int files_cover(const char *song);       /* cover.jpg or the like beside a song, or -1 */
bool files_read(const char *name, size_t most, bytes *);        /* a storage's name or a path */
#endif
