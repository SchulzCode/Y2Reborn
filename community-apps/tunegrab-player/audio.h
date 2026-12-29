/* Plays songs in a thread of its own, so the pages go on meanwhile. */
#ifndef AUDIO_H
#define AUDIO_H
#include "media.h"
#include <stddef.h>
#include "y2program.h"
typedef struct {
    bool active, playing;                /* a song is chosen; it sounds (or is about to) */
    int index, count, volume;            /* volume: 0 to 100, -1 while unknown */
    double at, seconds;
    char name[256], title[160], artist[160], album[160], quality[64], trouble[120];
    int year, track;
    bool shuffle;
    unsigned change;                     /* grows with every new song or picture */
    bool pictured;
} audio_state;

void audio_start(y2_program *);
void audio_end(void);
void audio_play(char (*paths)[400], int count, int index, bool shuffle);     /* takes the list over (malloc); shuffle: mixes it, `index` first (-1: any) */
void audio_seek(double at);
void audio_path(char *to, size_t size);  /* the song chosen now */
void audio_toggle(void);
void audio_skip(int by);
void audio_volume(int steps);
audio_state audio_now(void);
void audio_art(uint32_t *to);            /* ART x ART */
#endif
