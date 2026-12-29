#ifndef MEDIA_H
#define MEDIA_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define ART 240
#define DECODED "PLdec01\n"
/* What the decoder says before the samples. */
typedef struct { char magic[8]; double seconds; char title[160], artist[160], album[160], owner[160], quality[64]; int32_t pictured, year, track, disc; } decoded;
bool decoded_good(decoded *);            /* it is one; its texts end */

typedef struct media media;
media *media_open(int fd);
double media_seconds(media *);
/* 16 bit samples from `start` on, until `take` says false. */
bool media_decode(media *, int rate, int channels, double start, bool (*take)(void *, const int16_t *, int frames), void *);
int media_player(int rate, double start);      /* stdin: the song, 3: a picture beside it or closed; stdout: `decoded`, the picture, stereo samples (rate 0: none) */
/* A PNG, JPEG or WebP picture as 0xAARRGGBB pixels, to free(); NULL when it is none or larger. */
uint32_t *media_image(const uint8_t *data, size_t size, int most_wide, int most_high, int *w, int *h);
#endif
