/* Decoding with the player's own FFmpeg (libavformat 63). Runs in a process of its own (work.c). */
#define _GNU_SOURCE
#include "media.h"
#include <ctype.h>
#include <dlfcn.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "ff/libavcodec/avcodec.h"
#include "ff/libavformat/avformat.h"
#include "ff/libavutil/pixdesc.h"
#include "ff/libswresample/swresample.h"

#define FORMAT(X) X(avio_alloc_context) X(avformat_alloc_context) X(avformat_open_input) X(avformat_find_stream_info) \
    X(av_find_best_stream) X(av_read_frame) X(av_seek_frame)
#define CODEC(X) X(avcodec_find_decoder) X(avcodec_get_name) X(avcodec_alloc_context3) X(avcodec_free_context) X(avcodec_parameters_to_context) \
    X(avcodec_open2) X(avcodec_send_packet) X(avcodec_receive_frame) X(av_packet_alloc) X(av_packet_unref)
#define UTIL(X) X(av_malloc) X(av_frame_alloc) X(av_log_set_level) X(av_dict_get) X(av_channel_layout_default) X(av_pix_fmt_desc_get)
#define RESAMPLE(X) X(swr_alloc_set_opts2) X(swr_init) X(swr_convert) X(swr_free)
#define DECLARE(name) static __typeof__(name) *f_##name;
FORMAT(DECLARE) CODEC(DECLARE) UTIL(DECLARE) RESAMPLE(DECLARE)

struct media { int fd; AVFormatContext *file; int stream; };

static bool load(void) {
    void *util = dlopen("libavutil.so.61", RTLD_NOW), *resample = dlopen("libswresample.so.7", RTLD_NOW);
    void *codec = dlopen("libavcodec.so.63", RTLD_NOW), *format = dlopen("libavformat.so.63", RTLD_NOW);
    if (!util || !resample || !codec || !format) { printf("ERROR: %s\n", dlerror()); return false; }
#define FROM(library, name) if (!(*(void **)&f_##name = dlsym(library, #name))) { printf("ERROR: no " #name "\n"); return false; }
#define F(name) FROM(format, name)
#define C(name) FROM(codec, name)
#define U(name) FROM(util, name)
#define R(name) FROM(resample, name)
    FORMAT(F) CODEC(C) UTIL(U) RESAMPLE(R)
    f_av_log_set_level(AV_LOG_QUIET);
    return true;
}
static int give(void *of, uint8_t *to, int size) {
    ssize_t got;
    do got = read(((media *)of)->fd, to, (size_t)size); while (got < 0 && errno == EINTR);
    return got > 0 ? (int)got : got ? AVERROR(EIO) : AVERROR_EOF;
}
static int64_t move(void *of, int64_t to, int how) {
    struct stat s;
    if (how & AVSEEK_SIZE) return fstat(((media *)of)->fd, &s) ? AVERROR(EIO) : s.st_size;
    return lseek(((media *)of)->fd, to, how & ~AVSEEK_FORCE);
}
media *media_open(int fd) {
    media *m = calloc(1, sizeof(*m));
    if (!m || !load()) return NULL;
    m->fd = fd;
    m->file = f_avformat_alloc_context();
    unsigned char *room = f_av_malloc(32768);
    if (!m->file || !room) return NULL;
    m->file->pb = f_avio_alloc_context(room, 32768, 0, m, give, NULL, move);
    if (!m->file->pb || f_avformat_open_input(&m->file, "", NULL, NULL) < 0 || f_avformat_find_stream_info(m->file, NULL) < 0) return NULL;
    m->stream = f_av_find_best_stream(m->file, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
    return m->stream < 0 ? NULL : m;
}
double media_seconds(media *m) { return m->file->duration > 0 ? (double)m->file->duration / AV_TIME_BASE : 0; }

static AVCodecContext *decoder(const AVCodecParameters *kind) {
    const AVCodec *codec = f_avcodec_find_decoder(kind->codec_id);
    AVCodecContext *c = codec ? f_avcodec_alloc_context3(codec) : NULL;
    return c && f_avcodec_parameters_to_context(c, kind) >= 0 && f_avcodec_open2(c, codec, NULL) >= 0 ? c : NULL;
}
bool media_decode(media *m, int rate, int channels, double start, bool (*take)(void *, const int16_t *, int), void *to) {
    AVStream *stream = m->file->streams[m->stream];
    AVCodecContext *c = decoder(stream->codecpar);
    AVPacket *packet = f_av_packet_alloc();
    AVFrame *frame = f_av_frame_alloc();
    SwrContext *convert = NULL;
    AVChannelLayout wanted;
    int from_rate = 0, from_format = -1, from_channels = 0;
    double tick = av_q2d(stream->time_base), first = stream->start_time == AV_NOPTS_VALUE ? 0 : (double)stream->start_time * tick;
    static int16_t out[2 * 16384];
    bool more = c && packet && frame, any = false;
    if (!more) return false;
    f_av_channel_layout_default(&wanted, channels);
    if (start > 0) f_av_seek_frame(m->file, m->stream, (int64_t)((first + start) / tick), AVSEEK_FLAG_BACKWARD);
    for (bool end = false; more && !end;) {
        end = f_av_read_frame(m->file, packet) < 0;
        if (!end && packet->stream_index != m->stream) { f_av_packet_unref(packet); continue; }
        f_avcodec_send_packet(c, end ? NULL : packet);     /* a damaged packet is left out */
        if (!end) f_av_packet_unref(packet);
        while (more && f_avcodec_receive_frame(c, frame) >= 0) {
            double at = frame->best_effort_timestamp == AV_NOPTS_VALUE ? start : (double)frame->best_effort_timestamp * tick - first;
            if (frame->sample_rate <= 0 || at + (double)frame->nb_samples / frame->sample_rate <= start) continue;
            if (!convert || from_rate != frame->sample_rate || from_format != frame->format || from_channels != frame->ch_layout.nb_channels) {
                f_swr_free(&convert);
                if (f_swr_alloc_set_opts2(&convert, &wanted, AV_SAMPLE_FMT_S16, rate, &frame->ch_layout, (enum AVSampleFormat)frame->format, frame->sample_rate, 0, NULL) < 0
                    || f_swr_init(convert) < 0) { more = false; break; }
                from_rate = frame->sample_rate; from_format = frame->format; from_channels = frame->ch_layout.nb_channels;
            }
            uint8_t *room = (uint8_t *)out;
            int got = f_swr_convert(convert, &room, 16384, (const uint8_t *const *)frame->extended_data, frame->nb_samples);
            if (got > 0) { any = true; more = take(to, out, got); }
        }
    }
    f_avcodec_free_context(&c);
    f_swr_free(&convert);
    return any;
}
/* ---- For playing ---- */
static bool put(const void *from, size_t size) {
    for (const char *at = from; size;) {
        ssize_t n = write(1, at, size);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        at += n; size -= (size_t)n;
    }
    return true;
}
static bool samples(void *to, const int16_t *from, int frames) { (void)to; return put(from, (size_t)frames * 4); }
static void words(media *m, const char *key, char *to, size_t size) {
    const AVDictionaryEntry *e = f_av_dict_get(m->file->metadata, key, NULL, 0);
    if (!e) e = f_av_dict_get(m->file->streams[m->stream]->metadata, key, NULL, 0);     /* Ogg has them there */
    if (!e) return;
    snprintf(to, size, "%s", e->value);
    size_t used = strlen(to);            /* no half letter at the cut */
    if (used + 1 == size) { while (used && (to[used - 1] & 0xC0) == 0x80) used--; if (used && (unsigned char)to[used - 1] >= 0xC0) used--; to[used] = 0; }
}
static int clip(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }
/* One pixel of a decoded picture, 0xAARRGGBB. */
static uint32_t pixel(const AVFrame *f, const AVPixFmtDescriptor *d, int x, int y) {
    int v[4] = {0, 128, 128, 255}, n = d->nb_components, alpha = d->flags & AV_PIX_FMT_FLAG_ALPHA ? n - 1 : -1;
    if (d->flags & AV_PIX_FMT_FLAG_PAL) return ((const uint32_t *)(const void *)f->data[1])[f->data[0][y * f->linesize[0] + x]];
    bool rgb = d->flags & AV_PIX_FMT_FLAG_RGB;
    for (int i = 0; i < n && i < 4; i++) {
        const AVComponentDescriptor *part = &d->comp[i];
        bool colour = !rgb && i != 0 && i != alpha;
        const uint8_t *at = f->data[part->plane] + (y >> (colour ? d->log2_chroma_h : 0)) * f->linesize[part->plane] + (x >> (colour ? d->log2_chroma_w : 0)) * part->step + part->offset;
        int got = part->depth > 8 ? (d->flags & AV_PIX_FMT_FLAG_BE ? at[0] << 8 | at[1] : at[1] << 8 | at[0]) >> (part->depth - 8) : *at;
        v[i == alpha ? 3 : i] = got;
    }
    if (n < 3 && rgb) v[1] = v[2] = v[0];
    if (!rgb) {
        int l = v[0], a = v[1] - 128, b = v[2] - 128;
        v[0] = clip(l + 1436 * b / 1024); v[1] = clip(l - (352 * a + 731 * b) / 1024); v[2] = clip(l + 1815 * a / 1024);
    }
    return (uint32_t)v[3] << 24 | (uint32_t)v[0] << 16 | (uint32_t)v[1] << 8 | (uint32_t)v[2];
}
static const AVPixFmtDescriptor *readable(const AVFrame *f) {
    const AVPixFmtDescriptor *d = f_av_pix_fmt_desc_get((enum AVPixelFormat)f->format);
    if (!d || f->width < 1 || f->height < 1 || d->flags & (AV_PIX_FMT_FLAG_HWACCEL | AV_PIX_FMT_FLAG_BITSTREAM | AV_PIX_FMT_FLAG_FLOAT)) return NULL;
    for (int i = 0; i < d->nb_components; i++) if (d->comp[i].depth < 8 || d->comp[i].depth > 16) return NULL;
    return d;
}
uint32_t *media_image(const uint8_t *data, size_t size, int most_wide, int most_high, int *w, int *h) {
    static bool ready;
    if (!ready && !(ready = load())) return NULL;
    enum AVCodecID kind = size > 12 && !memcmp(data, "\x89PNG", 4) ? AV_CODEC_ID_PNG : size > 12 && data[0] == 0xFF && data[1] == 0xD8 ? AV_CODEC_ID_MJPEG
        : size > 12 && !memcmp(data, "RIFF", 4) && !memcmp(data + 8, "WEBP", 4) ? AV_CODEC_ID_WEBP : AV_CODEC_ID_NONE;
    const AVCodec *codec = kind == AV_CODEC_ID_NONE || size > (16u << 20) ? NULL : f_avcodec_find_decoder(kind);
    AVCodecContext *c = codec ? f_avcodec_alloc_context3(codec) : NULL;
    AVPacket *packet = f_av_packet_alloc();
    AVFrame *f = f_av_frame_alloc();
    uint8_t *room = calloc(1, size + AV_INPUT_BUFFER_PADDING_SIZE);
    uint32_t *made = NULL;
    if (c && packet && f && room && f_avcodec_open2(c, codec, NULL) >= 0) {
        memcpy(room, data, size);
        packet->data = room; packet->size = (int)size;
        const AVPixFmtDescriptor *d;
        bool sent = f_avcodec_send_packet(c, packet) >= 0;
        f_avcodec_send_packet(c, NULL);
        if (sent && f_avcodec_receive_frame(c, f) >= 0 && f->width <= most_wide && f->height <= most_high && (d = readable(f))
            && (made = malloc((size_t)f->width * (size_t)f->height * 4))) {
            *w = f->width; *h = f->height;
            for (int y = 0; y < *h; y++) for (int x = 0; x < *w; x++) made[y * *w + x] = pixel(f, d, x, y);
        }
    }
    f_avcodec_free_context(&c);              /* packet, frame and room go with this short process */
    return made;
}
/* The picture file beside the song. */
static bool beside(uint32_t *to) {
    struct stat s;
    int w, h;
    if (fstat(3, &s) || !S_ISREG(s.st_mode) || s.st_size < 1 || s.st_size > (8 << 20)) return false;
    uint8_t *data = malloc((size_t)s.st_size);
    size_t used = 0;
    for (ssize_t n; data && used < (size_t)s.st_size && (n = read(3, data + used, (size_t)s.st_size - used)) > 0;) used += (size_t)n;
    uint32_t *all = data && used == (size_t)s.st_size ? media_image(data, used, 3000, 3000, &w, &h) : NULL;
    free(data);
    if (!all) return false;
    int side = w < h ? w : h, left = (w - side) / 2, top = (h - side) / 2, each = side / ART < 1 ? 1 : side / ART > 4 ? 4 : side / ART;
    for (int y = 0; y < ART; y++) for (int x = 0; x < ART; x++) {
        unsigned sum[3] = {0}, count = (unsigned)(each * each);
        for (int j = 0; j < each; j++) for (int k = 0; k < each; k++) {
            uint32_t v = all[(top + (each * y + j) * side / (each * ART)) * w + left + (each * x + k) * side / (each * ART)];
            sum[0] += v >> 16 & 255; sum[1] += v >> 8 & 255; sum[2] += v & 255;
        }
        to[y * ART + x] = 0xFF000000u | sum[0] / count << 16 | sum[1] / count << 8 | sum[2] / count;
    }
    free(all);
    return true;
}
/* The middle square of the song's picture, ART pixels wide. */
static bool picture(media *m, uint32_t *to) {
    for (unsigned i = 0; i < m->file->nb_streams; i++) {
        AVStream *s = m->file->streams[i];
        if (!(s->disposition & AV_DISPOSITION_ATTACHED_PIC) || !s->attached_pic.size) continue;
        if (s->codecpar->width > 3000 || s->codecpar->height > 3000) return false;
        AVCodecContext *c = decoder(s->codecpar);
        AVFrame *f = f_av_frame_alloc();
        const AVPixFmtDescriptor *d;
        if (!c || !f || f_avcodec_send_packet(c, &s->attached_pic) < 0) return false;
        f_avcodec_send_packet(c, NULL);
        if (f_avcodec_receive_frame(c, f) < 0 || !(d = readable(f))) return false;
        int side = f->width < f->height ? f->width : f->height, left = (f->width - side) / 2, top = (f->height - side) / 2;
        int each = side / ART < 1 ? 1 : side / ART > 4 ? 4 : side / ART;
        for (int y = 0; y < ART; y++) for (int x = 0; x < ART; x++) {
            unsigned sum[3] = {0}, count = (unsigned)(each * each);
            for (int j = 0; j < each; j++) for (int k = 0; k < each; k++) {
                uint32_t v = pixel(f, d, left + (each * x + k) * side / (each * ART), top + (each * y + j) * side / (each * ART));
                sum[0] += v >> 16 & 255; sum[1] += v >> 8 & 255; sum[2] += v & 255;
            }
            to[y * ART + x] = 0xFF000000u | sum[0] / count << 16 | sum[1] / count << 8 | sum[2] / count;
        }
        return true;
    }
    return false;
}
bool decoded_good(decoded *d) {
    d->title[sizeof(d->title) - 1] = d->artist[sizeof(d->artist) - 1] = d->album[sizeof(d->album) - 1] = d->owner[sizeof(d->owner) - 1] = d->quality[sizeof(d->quality) - 1] = 0;
    return !memcmp(d->magic, DECODED, sizeof(d->magic));
}
int media_player(int rate, double start) {
    static uint32_t art[ART * ART];
    decoded d = {0};
    memcpy(d.magic, DECODED, sizeof(d.magic));
    media *m = media_open(0);
    if (!m) return 1;
    d.seconds = media_seconds(m);
    words(m, "title", d.title, sizeof(d.title));
    words(m, "artist", d.artist, sizeof(d.artist));
    words(m, "album", d.album, sizeof(d.album));
    words(m, "album_artist", d.owner, sizeof(d.owner));
    char some[16] = "";
    words(m, "date", some, sizeof(some)); d.year = atoi(some);
    some[0] = 0;
    words(m, "track", some, sizeof(some)); d.track = atoi(some);
    some[0] = 0;
    words(m, "disc", some, sizeof(some)); d.disc = atoi(some);
    const AVCodecParameters *kind = m->file->streams[m->stream]->codecpar;
    char codec[24];
    snprintf(codec, sizeof(codec), "%s", f_avcodec_get_name(kind->codec_id));
    if (!strncmp(codec, "pcm_", 4)) strcpy(codec, "pcm");
    for (char *c = codec; *c; c++) *c = (char)toupper((unsigned char)*c);
    snprintf(d.quality, sizeof(d.quality), "%s · %g kHz", codec, kind->sample_rate / 1000.0);
    d.pictured = picture(m, art) || beside(art);
    if (!put(&d, sizeof(d)) || !put(art, sizeof(art))) return 1;
    if (!rate) return 0;
    return media_decode(m, rate, 2, start, samples, NULL) ? 0 : 1;
}
