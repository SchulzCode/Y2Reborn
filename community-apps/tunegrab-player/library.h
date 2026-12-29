/* The music on both storages: its details and small covers, read once in the background and remembered. */
#ifndef LIBRARY_H
#define LIBRARY_H
#include <stdbool.h>
#include <stdint.h>
#define THUMB 160
#define SONGS 3000
#define COVERS 400
typedef struct {
    char file[320], title[160], artist[160], album[160], owner[160];     /* owner: the album's artist, when it names one */
    int64_t size, when;
    double seconds;
    int32_t year, track, disc, cover, ready;     /* cover: a number for library_cover, or -1; ready: read, or found unreadable */
} song;
void library_start(void);
void library_end(void);
void library_look(void);                 /* look again for new and changed songs */
unsigned library_change(void);           /* grows with every change */
void library_state(int *read, int *all, bool *busy);
int library_songs(song *to, int most);
bool library_cover(int cover, uint32_t *to);     /* THUMB x THUMB, 0xAARRGGBB */
#endif
