#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifdef TBX_NO_FFMPEG

int tbx_av_available(void) { return 0; }
void *tbx_enc_open_h264(int w, int h, int64_t b, int g) { (void)w; (void)h; (void)b; (void)g; return 0; }
void *tbx_enc_open_aac(int r, int c, int64_t b) { (void)r; (void)c; (void)b; return 0; }
void tbx_enc_close(void *e) { (void)e; }
int tbx_enc_send_video(void *e, const uint8_t *p, int s, int64_t t) { (void)e; (void)p; (void)s; (void)t; return -1; }
int tbx_enc_send_audio(void *e, const uint8_t *p, int c, int n, int64_t t) { (void)e; (void)p; (void)c; (void)n; (void)t; return -1; }
int tbx_enc_frame_size(void *e) { (void)e; return 0; }
void *tbx_dec_open_aac(const uint8_t *c, int n, int r, int ch) { (void)c; (void)n; (void)r; (void)ch; return 0; }
int tbx_dec_send(void *d, const uint8_t *p, int n, int64_t t) { (void)d; (void)p; (void)n; (void)t; return -1; }
int tbx_dec_receive(void *d, const float **o, int *s, int *c) { (void)d; (void)o; (void)s; (void)c; return -1; }
void tbx_dec_close(void *d) { (void)d; }
int tbx_enc_flush(void *e) { (void)e; return -1; }
int tbx_enc_receive(void *e, const uint8_t **d, int *s, int64_t *t, int *k) { (void)e; (void)d; (void)s; (void)t; (void)k; return -1; }
int tbx_enc_extradata(void *e, const uint8_t **d, int *s) { (void)e; (void)d; (void)s; return -1; }

#else

#include <dlfcn.h>
#include <stdio.h>
#include <unistd.h>
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libavutil/frame.h>
#include <libavutil/opt.h>

struct api {
    const AVCodec *(*find_encoder_by_name)(const char *);
    const AVCodec *(*find_decoder_by_name)(const char *);
    int (*send_packet)(AVCodecContext *, const AVPacket *);
    int (*receive_frame)(AVCodecContext *, AVFrame *);
    void (*frame_unref)(AVFrame *);
    AVCodecContext *(*alloc_context3)(const AVCodec *);
    int (*open2)(AVCodecContext *, const AVCodec *, AVDictionary **);
    void (*free_context)(AVCodecContext **);
    int (*send_frame)(AVCodecContext *, const AVFrame *);
    int (*receive_packet)(AVCodecContext *, AVPacket *);
    AVPacket *(*packet_alloc)(void);
    void (*packet_free)(AVPacket **);
    void (*packet_unref)(AVPacket *);
    AVFrame *(*frame_alloc)(void);
    void (*frame_free)(AVFrame **);
    int (*frame_get_buffer)(AVFrame *, int);
    int (*opt_set_int)(void *, const char *, int64_t, int);
    int (*opt_set)(void *, const char *, const char *, int);
    void *(*mallocz)(size_t);
};

static struct api api;
static int loaded;

/* The loader path does not carry the layer's own directory, so fall back to
   the libraries shipped beside this runtime. */
static void *open_library(const char *soname) {
    void *handle = dlopen(soname, RTLD_LAZY | RTLD_LOCAL);
    if (handle) {
        return handle;
    }
    char exe[4096];
    ssize_t len = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    if (len <= 0) {
        return NULL;
    }
    exe[len] = 0;
    char *slash = strrchr(exe, '/');
    if (!slash) {
        return NULL;
    }
    *slash = 0;
    char path[4096];
    int written = snprintf(path, sizeof(path), "%s/files/lib/x86_64-linux-gnu/%s", exe, soname);
    if (written <= 0 || (size_t)written >= sizeof(path)) {
        return NULL;
    }
    handle = dlopen(path, RTLD_LAZY | RTLD_LOCAL);
    if (!handle) {
        fprintf(stderr, "rosemary: avcodec: %s\n", dlerror());
    }
    return handle;
}

/* The layer ships these beside the runtime; absent means no recorder. */
static int load(void) {
    if (loaded) {
        return loaded > 0;
    }
    loaded = -1;
    /* libavcodec needs libavutil by soname, which only resolves once it is mapped. */
    void *util = open_library("libavutil.so.58");
    void *codec = util ? open_library("libavcodec.so.60") : NULL;
    if (!codec || !util) {
        return 0;
    }
#define BIND(handle, field, name) \
    *(void **)&api.field = dlsym(handle, name); \
    if (!api.field) { fprintf(stderr, "rosemary: avcodec: missing %s\n", name); return 0; }
    BIND(codec, find_encoder_by_name, "avcodec_find_encoder_by_name")
    BIND(codec, find_decoder_by_name, "avcodec_find_decoder_by_name")
    BIND(codec, send_packet, "avcodec_send_packet")
    BIND(codec, receive_frame, "avcodec_receive_frame")
    BIND(codec, alloc_context3, "avcodec_alloc_context3")
    BIND(codec, open2, "avcodec_open2")
    BIND(codec, free_context, "avcodec_free_context")
    BIND(codec, send_frame, "avcodec_send_frame")
    BIND(codec, receive_packet, "avcodec_receive_packet")
    BIND(codec, packet_alloc, "av_packet_alloc")
    BIND(codec, packet_free, "av_packet_free")
    BIND(codec, packet_unref, "av_packet_unref")
    BIND(util, frame_alloc, "av_frame_alloc")
    BIND(util, frame_free, "av_frame_free")
    BIND(util, frame_unref, "av_frame_unref")
    BIND(util, frame_get_buffer, "av_frame_get_buffer")
    BIND(util, opt_set_int, "av_opt_set_int")
    BIND(util, opt_set, "av_opt_set")
    BIND(util, mallocz, "av_mallocz")
#undef BIND
    loaded = 1;
    return 1;
}

struct TbxEnc;
void tbx_enc_close(struct TbxEnc *encoder);

struct TbxEnc {
    AVCodecContext *ctx;
    AVFrame *frame;
    AVPacket *packet;
    int audio;
};

int tbx_av_available(void) { return load(); }

static struct TbxEnc *finish(struct TbxEnc *e, const AVCodec *codec) {
    int rc = api.open2(e->ctx, codec, NULL);
    if (rc < 0) {
        fprintf(stderr, "rosemary: avcodec: encoder refused to open (%d)\n", rc);
        api.free_context(&e->ctx);
        free(e);
        return NULL;
    }
    e->frame = api.frame_alloc();
    e->packet = api.packet_alloc();
    if (!e->frame || !e->packet) {
        tbx_enc_close(e);
        return NULL;
    }
    return e;
}

struct TbxEnc *tbx_enc_open_h264(int width, int height, int64_t bitrate, int gop) {
    if (!load()) {
        return NULL;
    }
    const AVCodec *codec = api.find_encoder_by_name("h264_nvenc");
    if (!codec) {
        fprintf(stderr, "rosemary: avcodec: h264_nvenc is not in this build\n");
        return NULL;
    }
    struct TbxEnc *e = calloc(1, sizeof(*e));
    if (!e) {
        return NULL;
    }
    e->ctx = api.alloc_context3(codec);
    if (!e->ctx) {
        free(e);
        return NULL;
    }
    api.opt_set_int(e->ctx, "width", width, 0);
    api.opt_set_int(e->ctx, "height", height, 0);
    /* AV_PIX_FMT_BGRA: nvenc takes the capture buffer's bytes unconverted. */
    api.opt_set_int(e->ctx, "pix_fmt", AV_PIX_FMT_BGRA, 0);
    api.opt_set_int(e->ctx, "b", bitrate, 0);
    api.opt_set_int(e->ctx, "g", gop, 0);
    api.opt_set_int(e->ctx, "time_base", 0, 0);
    e->ctx->time_base.num = 1;
    e->ctx->time_base.den = 1000;
    e->ctx->width = width;
    e->ctx->height = height;
    e->ctx->pix_fmt = AV_PIX_FMT_BGRA;
    /* The parameter sets go in the extradata, which is what a muxer writes. */
    e->ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    return finish(e, codec);
}

struct TbxEnc *tbx_enc_open_aac(int sample_rate, int channels, int64_t bitrate) {
    if (!load()) {
        return NULL;
    }
    const AVCodec *codec = api.find_encoder_by_name("aac");
    if (!codec) {
        fprintf(stderr, "rosemary: avcodec: aac is not in this build\n");
        return NULL;
    }
    struct TbxEnc *e = calloc(1, sizeof(*e));
    if (!e) {
        return NULL;
    }
    e->ctx = api.alloc_context3(codec);
    if (!e->ctx) {
        free(e);
        return NULL;
    }
    e->audio = 1;
    e->ctx->sample_rate = sample_rate;
    e->ctx->sample_fmt = AV_SAMPLE_FMT_FLTP;
    e->ctx->bit_rate = bitrate;
    e->ctx->time_base.num = 1;
    e->ctx->time_base.den = sample_rate;
    api.opt_set(e->ctx, "ch_layout", channels == 1 ? "mono" : "stereo", 0);
    /* Roblox reads the magic cookie, which is this extradata. */
    e->ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    return finish(e, codec);
}

void tbx_enc_close(struct TbxEnc *e) {
    if (!e) {
        return;
    }
    if (e->packet) {
        api.packet_free(&e->packet);
    }
    if (e->frame) {
        api.frame_free(&e->frame);
    }
    if (e->ctx) {
        api.free_context(&e->ctx);
    }
    free(e);
}

int tbx_enc_send_video(struct TbxEnc *e, const uint8_t *bgra, int stride, int64_t pts) {
    if (!e || e->audio || !bgra) {
        return -1;
    }
    AVFrame *f = e->frame;
    f->format = AV_PIX_FMT_BGRA;
    f->width = e->ctx->width;
    f->height = e->ctx->height;
    f->data[0] = (uint8_t *)bgra;
    f->linesize[0] = stride;
    f->pts = pts;
    return api.send_frame(e->ctx, f);
}

int tbx_enc_frame_size(struct TbxEnc *e) {
    return e && e->audio ? e->ctx->frame_size : 0;
}

/* `planar` holds every channel's samples one after the other, as FLTP wants. */
int tbx_enc_send_audio(struct TbxEnc *e, const uint8_t *planar, int channels, int samples,
                       int64_t pts) {
    if (!e || !e->audio || !planar || channels < 1 || channels > AV_NUM_DATA_POINTERS ||
        samples < 1) {
        return -1;
    }
    AVFrame *f = e->frame;
    f->format = AV_SAMPLE_FMT_FLTP;
    f->nb_samples = samples;
    f->sample_rate = e->ctx->sample_rate;
    f->ch_layout = e->ctx->ch_layout;
    f->pts = pts;
    for (int channel = 0; channel < channels; channel++) {
        f->data[channel] = (uint8_t *)planar + (size_t)channel * samples * 4;
        f->linesize[channel] = samples * 4;
    }
    return api.send_frame(e->ctx, f);
}

int tbx_enc_flush(struct TbxEnc *e) {
    return e ? api.send_frame(e->ctx, NULL) : -1;
}

/* The decoder, which hands back interleaved float for the resampler. */
struct TbxDec {
    AVCodecContext *ctx;
    AVFrame *frame;
    AVPacket *packet;
    float *interleaved;
    int capacity;
};

void tbx_dec_close(struct TbxDec *d) {
    if (!d) {
        return;
    }
    if (d->packet) {
        api.packet_free(&d->packet);
    }
    if (d->frame) {
        api.frame_free(&d->frame);
    }
    if (d->ctx) {
        api.free_context(&d->ctx);
    }
    free(d->interleaved);
    free(d);
}

struct TbxDec *tbx_dec_open_aac(const uint8_t *config, int config_size, int sample_rate,
                                int channels) {
    if (!load()) {
        return NULL;
    }
    const AVCodec *codec = api.find_decoder_by_name("aac");
    if (!codec) {
        fprintf(stderr, "rosemary: avcodec: the aac decoder is not in this build\n");
        return NULL;
    }
    struct TbxDec *d = calloc(1, sizeof(*d));
    if (!d) {
        return NULL;
    }
    d->ctx = api.alloc_context3(codec);
    if (!d->ctx) {
        free(d);
        return NULL;
    }
    d->ctx->sample_rate = sample_rate;
    api.opt_set(d->ctx, "ch_layout", channels == 1 ? "mono" : "stereo", 0);
    /* The AudioSpecificConfig, without which a raw AAC stream says nothing. */
    if (config && config_size > 0) {
        d->ctx->extradata = api.mallocz(config_size + 64);
        if (!d->ctx->extradata) {
            tbx_dec_close(d);
            return NULL;
        }
        memcpy(d->ctx->extradata, config, config_size);
        d->ctx->extradata_size = config_size;
    }
    if (api.open2(d->ctx, codec, NULL) < 0) {
        fprintf(stderr, "rosemary: avcodec: the aac decoder refused to open\n");
        tbx_dec_close(d);
        return NULL;
    }
    d->frame = api.frame_alloc();
    d->packet = api.packet_alloc();
    if (!d->frame || !d->packet) {
        tbx_dec_close(d);
        return NULL;
    }
    return d;
}

int tbx_dec_send(struct TbxDec *d, const uint8_t *data, int size, int64_t pts) {
    if (!d || !data || size <= 0) {
        return -1;
    }
    d->packet->data = (uint8_t *)data;
    d->packet->size = size;
    d->packet->pts = pts;
    int rc = api.send_packet(d->ctx, d->packet);
    d->packet->data = NULL;
    d->packet->size = 0;
    return rc;
}

int tbx_dec_receive(struct TbxDec *d, const float **out, int *samples, int *channels) {
    if (!d || !out || !samples || !channels) {
        return -1;
    }
    api.frame_unref(d->frame);
    int rc = api.receive_frame(d->ctx, d->frame);
    if (rc < 0) {
        return rc;
    }
    int count = d->frame->nb_samples;
    int planes = d->frame->ch_layout.nb_channels;
    if (count <= 0 || planes <= 0 || planes > AV_NUM_DATA_POINTERS) {
        return -1;
    }
    int wanted = count * planes;
    if (wanted > d->capacity) {
        float *grown = realloc(d->interleaved, (size_t)wanted * sizeof(float));
        if (!grown) {
            return -1;
        }
        d->interleaved = grown;
        d->capacity = wanted;
    }
    for (int plane = 0; plane < planes; plane++) {
        const float *from = (const float *)d->frame->data[plane];
        for (int sample = 0; sample < count; sample++) {
            d->interleaved[sample * planes + plane] = from[sample];
        }
    }
    *out = d->interleaved;
    *samples = count;
    *channels = planes;
    return 0;
}

int tbx_enc_receive(struct TbxEnc *e, const uint8_t **data, int *size, int64_t *pts, int *keyframe) {
    if (!e) {
        return -1;
    }
    api.packet_unref(e->packet);
    int rc = api.receive_packet(e->ctx, e->packet);
    if (rc < 0) {
        return rc;
    }
    *data = e->packet->data;
    *size = e->packet->size;
    *pts = e->packet->pts;
    *keyframe = (e->packet->flags & AV_PKT_FLAG_KEY) != 0;
    return 0;
}

int tbx_enc_extradata(struct TbxEnc *e, const uint8_t **data, int *size) {
    if (!e || !e->ctx || !e->ctx->extradata) {
        return -1;
    }
    *data = e->ctx->extradata;
    *size = e->ctx->extradata_size;
    return 0;
}

#endif
