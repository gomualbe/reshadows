/* ReShadows -- ATRAC3plus music through FFmpeg (LGPL), loaded at run time if
 * present; without it tracks play as silence.
 *
 * FFmpeg is never linked: its headers give only types and constants, every
 * function is resolved from the shared libraries with SDL_LoadFunction. */
#include "atrac_ffmpeg.h"

#ifndef RS_HAVE_FFMPEG

int  rs_atrac_ffmpeg_init(const char *data_dir) { (void)data_dir; return 0; }
int  rs_ffmpeg_load(void) { return 0; }
void *rs_ffmpeg_func(const char *name) { (void)name; return 0; }
void rs_atrac_ffmpeg_shutdown(void) {}

#else

#include <SDL3/SDL.h>
#include <psprecomp/hle.h>

#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/frame.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>

#define HEAD_LEN     96
#define MAX_TRACKS   64
#define MAX_LOADED   3
#define MAX_OFFSET   8192

/* function pointer types: the real FFmpeg prototypes */
typedef unsigned (*fn_avcodec_version)(void);
typedef AVFrame *(*fn_av_frame_alloc)(void);
typedef void (*fn_av_frame_free)(AVFrame **);
typedef void (*fn_av_channel_layout_default)(AVChannelLayout *, int);
typedef const AVCodec *(*fn_avcodec_find_decoder)(enum AVCodecID);
typedef AVCodecContext *(*fn_avcodec_alloc_context3)(const AVCodec *);
typedef void (*fn_avcodec_free_context)(AVCodecContext **);
typedef int (*fn_avcodec_parameters_to_context)(AVCodecContext *, const AVCodecParameters *);
typedef int (*fn_avcodec_open2)(AVCodecContext *, const AVCodec *, AVDictionary **);
typedef int (*fn_avcodec_send_packet)(AVCodecContext *, const AVPacket *);
typedef int (*fn_avcodec_receive_frame)(AVCodecContext *, AVFrame *);
typedef AVPacket *(*fn_av_packet_alloc)(void);
typedef void (*fn_av_packet_free)(AVPacket **);
typedef void (*fn_av_packet_unref)(AVPacket *);
typedef int (*fn_avformat_open_input)(AVFormatContext **, const char *, const AVInputFormat *, AVDictionary **);
typedef int (*fn_avformat_find_stream_info)(AVFormatContext *, AVDictionary **);
typedef int (*fn_av_find_best_stream)(AVFormatContext *, enum AVMediaType, int, int, const AVCodec **, int);
typedef int (*fn_av_read_frame)(AVFormatContext *, AVPacket *);
typedef void (*fn_avformat_close_input)(AVFormatContext **);
typedef int (*fn_swr_alloc_set_opts2)(struct SwrContext **, const AVChannelLayout *, enum AVSampleFormat, int,
                                      const AVChannelLayout *, enum AVSampleFormat, int, int, void *);
typedef int (*fn_swr_init)(struct SwrContext *);
typedef int (*fn_swr_convert)(struct SwrContext *, uint8_t *const *, int, const uint8_t *const *, int);
typedef void (*fn_swr_free)(struct SwrContext **);

static struct {
    fn_avcodec_version avcodec_version;
    fn_av_frame_alloc av_frame_alloc;
    fn_av_frame_free av_frame_free;
    fn_av_channel_layout_default av_channel_layout_default;
    fn_avcodec_find_decoder avcodec_find_decoder;
    fn_avcodec_alloc_context3 avcodec_alloc_context3;
    fn_avcodec_free_context avcodec_free_context;
    fn_avcodec_parameters_to_context avcodec_parameters_to_context;
    fn_avcodec_open2 avcodec_open2;
    fn_avcodec_send_packet avcodec_send_packet;
    fn_avcodec_receive_frame avcodec_receive_frame;
    fn_av_packet_alloc av_packet_alloc;
    fn_av_packet_free av_packet_free;
    fn_av_packet_unref av_packet_unref;
    fn_avformat_open_input avformat_open_input;
    fn_avformat_find_stream_info avformat_find_stream_info;
    fn_av_find_best_stream av_find_best_stream;
    fn_av_read_frame av_read_frame;
    fn_avformat_close_input avformat_close_input;
    fn_swr_alloc_set_opts2 swr_alloc_set_opts2;
    fn_swr_init swr_init;
    fn_swr_convert swr_convert;
    fn_swr_free swr_free;
} F;

typedef struct {
    char path[1024];
    const char *name;               /* points into path */
    uint8_t head[HEAD_LEN];
    uint32_t fact_samples;          /* fact chunk, first u32 (0 = unknown) */
    uint32_t fact_delay;            /* fact chunk, second u32 (0 = none) */
    /* shared state, guarded by g_mx */
    int16_t *pcm;                   /* interleaved stereo */
    size_t frames, cap;
    int started, running, done;
    int offset;
    uint64_t last_use;
    int logged;
} Track;

static Track g_tr[MAX_TRACKS];
static int g_ntr;
static SDL_Mutex *g_mx;
static int g_quit;
static uint64_t g_tick;
static int g_last = -1;
static SDL_SharedObject *g_lib[4];

static SDL_SharedObject *load_lib(const char *name) {
    const char *base = SDL_GetBasePath();
    char p[1100];
    SDL_SharedObject *o = NULL;
    if (base) {
        SDL_snprintf(p, sizeof p, "%s%s", base, name);
        o = SDL_LoadObject(p);
#if !defined(_WIN32)
        if (!o) { SDL_snprintf(p, sizeof p, "%slib/%s", base, name); o = SDL_LoadObject(p); }
#endif
    }
    if (!o) o = SDL_LoadObject(name);
    return o;
}

static int load_ffmpeg_once(void) {
#if defined(_WIN32)
    static const char *const names[4] = { "avutil-60.dll", "swresample-6.dll", "avcodec-62.dll", "avformat-62.dll" };
#elif defined(__APPLE__)
    static const char *const names[4] = { "libavutil.60.dylib", "libswresample.6.dylib", "libavcodec.62.dylib", "libavformat.62.dylib" };
#else
    static const char *const names[4] = { "libavutil.so.60", "libswresample.so.6", "libavcodec.so.62", "libavformat.so.62" };
#endif
    for (int i = 0; i < 4; i++) {
        g_lib[i] = load_lib(names[i]);
        if (!g_lib[i]) { SDL_Log("atrac: FFmpeg not available (%s missing): music will be silent", names[i]); return 0; }
    }
    int ok = 1;
#define SYM(lib, n) do { F.n = (fn_##n)SDL_LoadFunction(g_lib[lib], #n); if (!F.n) { SDL_Log("atrac: FFmpeg symbol %s missing", #n); ok = 0; } } while (0)
    SYM(0, av_frame_alloc); SYM(0, av_frame_free); SYM(0, av_channel_layout_default);
    SYM(1, swr_alloc_set_opts2); SYM(1, swr_init); SYM(1, swr_convert); SYM(1, swr_free);
    SYM(2, avcodec_version); SYM(2, avcodec_find_decoder); SYM(2, avcodec_alloc_context3);
    SYM(2, avcodec_free_context); SYM(2, avcodec_parameters_to_context); SYM(2, avcodec_open2);
    SYM(2, avcodec_send_packet); SYM(2, avcodec_receive_frame);
    SYM(2, av_packet_alloc); SYM(2, av_packet_free); SYM(2, av_packet_unref);
    SYM(3, avformat_open_input); SYM(3, avformat_find_stream_info); SYM(3, av_find_best_stream);
    SYM(3, av_read_frame); SYM(3, avformat_close_input);
#undef SYM
    if (!ok) return 0;
    if ((F.avcodec_version() >> 16) != LIBAVCODEC_VERSION_MAJOR) {
        SDL_Log("atrac: FFmpeg avcodec major %u, expected %d: music will be silent",
                F.avcodec_version() >> 16, LIBAVCODEC_VERSION_MAJOR);
        return 0;
    }
    return 1;
}

/* Shared with the movie player: load once, then resolve further symbols by name. */
int rs_ffmpeg_load(void) {
    static int state;                       /* 0 untried, 1 loaded, -1 failed */
    if (!state) state = load_ffmpeg_once() ? 1 : -1;
    return state > 0;
}
void *rs_ffmpeg_func(const char *name) {
    if (!rs_ffmpeg_load()) return NULL;
    for (int i = 0; i < 4; i++) {
        void *f = (void *)SDL_LoadFunction(g_lib[i], name);
        if (f) return f;
    }
    return NULL;
}
#define load_ffmpeg rs_ffmpeg_load

static uint32_t rd32(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }

/* read the head and the fact chunk of a RIFF file */
static int index_track(Track *t) {
    SDL_IOStream *io = SDL_IOFromFile(t->path, "rb");
    if (!io) return 0;
    uint8_t buf[2048];
    size_t n = SDL_ReadIO(io, buf, sizeof buf);
    SDL_CloseIO(io);
    if (n < HEAD_LEN || SDL_memcmp(buf, "RIFF", 4) != 0) return 0;
    SDL_memcpy(t->head, buf, HEAD_LEN);
    size_t pos = 12;
    while (pos + 8 <= n) {
        uint32_t sz = rd32(buf + pos + 4);
        if (SDL_memcmp(buf + pos, "fact", 4) == 0) {
            if (sz >= 4 && pos + 12 <= n) t->fact_samples = rd32(buf + pos + 8);
            if (sz >= 8 && pos + 16 <= n) t->fact_delay = rd32(buf + pos + 12);
            break;
        }
        if (SDL_memcmp(buf + pos, "data", 4) == 0) break;
        pos += 8 + (size_t)sz + (sz & 1);
    }
    return 1;
}

/* append converted frames to the track under the lock */
static void publish(Track *t, const int16_t *src, size_t frames) {
    if (!frames) return;
    SDL_LockMutex(g_mx);
    if (t->frames + frames > t->cap) {
        size_t nc = t->cap ? t->cap * 2 : 44100 * 60;
        while (nc < t->frames + frames) nc *= 2;
        int16_t *np = (int16_t *)SDL_realloc(t->pcm, nc * 4);
        if (np) { t->pcm = np; t->cap = nc; }
    }
    if (t->frames + frames <= t->cap) {
        SDL_memcpy(t->pcm + t->frames * 2, src, frames * 4);
        t->frames += frames;
    }
    SDL_UnlockMutex(g_mx);
}

static int decode_thread(void *arg) {
    Track *t = (Track *)arg;
    AVFormatContext *fmt = NULL;
    AVCodecContext *cc = NULL;
    AVPacket *pkt = NULL;
    AVFrame *fr = NULL;
    struct SwrContext *swr = NULL;
    int16_t *out = NULL;
    const int OUTCAP = 16384;
    int stream;

    if (F.avformat_open_input(&fmt, t->path, NULL, NULL) < 0) { fmt = NULL; goto end; }
    if (F.avformat_find_stream_info(fmt, NULL) < 0) goto end;
    const AVCodec *codec = NULL;
    stream = F.av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, &codec, 0);
    if (stream < 0) goto end;
    if (!codec) codec = F.avcodec_find_decoder(fmt->streams[stream]->codecpar->codec_id);
    if (!codec) goto end;
    cc = F.avcodec_alloc_context3(codec);
    if (!cc || F.avcodec_parameters_to_context(cc, fmt->streams[stream]->codecpar) < 0) goto end;
    if (F.avcodec_open2(cc, codec, NULL) < 0) goto end;
    pkt = F.av_packet_alloc();
    fr = F.av_frame_alloc();
    out = (int16_t *)SDL_malloc((size_t)OUTCAP * 4);
    if (!pkt || !fr || !out) goto end;

    int eof = 0;
    while (!eof && !g_quit) {
        int r = F.av_read_frame(fmt, pkt);
        if (r < 0) { eof = 1; F.avcodec_send_packet(cc, NULL); }
        else {
            if (pkt->stream_index != stream) { F.av_packet_unref(pkt); continue; }
            r = F.avcodec_send_packet(cc, pkt);
            F.av_packet_unref(pkt);
            if (r < 0) continue;
        }
        while (!g_quit && F.avcodec_receive_frame(cc, fr) >= 0) {
            if (!swr) {
                AVChannelLayout stereo;
                SDL_memset(&stereo, 0, sizeof stereo);
                F.av_channel_layout_default(&stereo, 2);
                if (F.swr_alloc_set_opts2(&swr, &stereo, AV_SAMPLE_FMT_S16, fr->sample_rate,
                                          &fr->ch_layout, (enum AVSampleFormat)fr->format, fr->sample_rate, 0, NULL) < 0
                    || F.swr_init(swr) < 0) goto end;
            }
            uint8_t *op[1] = { (uint8_t *)out };
            int got = F.swr_convert(swr, op, OUTCAP, (const uint8_t *const *)fr->extended_data, fr->nb_samples);
            if (got < 0) goto end;
            publish(t, out, (size_t)got);
        }
    }
    if (swr) {                              /* flush buffered samples */
        for (;;) {
            uint8_t *op[1] = { (uint8_t *)out };
            int got = F.swr_convert(swr, op, OUTCAP, NULL, 0);
            if (got <= 0) break;
            publish(t, out, (size_t)got);
        }
    }
end:
    if (out) SDL_free(out);
    if (swr) F.swr_free(&swr);
    if (fr) F.av_frame_free(&fr);
    if (pkt) F.av_packet_free(&pkt);
    if (cc) F.avcodec_free_context(&cc);
    if (fmt) F.avformat_close_input(&fmt);
    SDL_LockMutex(g_mx);
    if (t->frames && t->fact_samples) {
        /* The decoder output is whole 2048-sample frames: it still carries the
         * encoder delay at the start and padding at the end, so decoded - fact
         * overestimates the offset. Untrimmed output holds at least
         * fact + delay frames: skip exactly the delay. Trimmed output is
         * shorter: nothing to skip. Without a delay, fall back to the excess. */
        long off;
        if (t->fact_delay) off = t->frames >= (size_t)t->fact_samples + t->fact_delay ? (long)t->fact_delay : 0;
        else off = (long)t->frames - (long)t->fact_samples;
        t->offset = off < 0 ? 0 : off > MAX_OFFSET ? MAX_OFFSET : (int)off;
    }
    SDL_Log("atrac: %s decoded %zu frames (fact %u, delay %u), sample offset %d",
            t->name, t->frames, t->fact_samples, t->fact_delay, t->offset);
    t->done = 1;
    t->running = 0;                         /* last touch of the track */
    SDL_UnlockMutex(g_mx);
    return 0;
}

/* g_mx held. Starts decoding a track, evicting the LRU finished one if needed. */
static void start_track(int idx) {
    Track *t = &g_tr[idx];
    int loaded = 0, lru = -1;
    for (int i = 0; i < g_ntr; i++) {
        if (!g_tr[i].started) continue;
        loaded++;
        if (!g_tr[i].running && (lru < 0 || g_tr[i].last_use < g_tr[lru].last_use)) lru = i;
    }
    if (loaded >= MAX_LOADED) {
        if (lru < 0) return;                /* all busy: silence for now */
        Track *e = &g_tr[lru];
        SDL_free(e->pcm);
        e->pcm = NULL; e->frames = e->cap = 0;
        e->started = e->done = 0; e->logged = 0;
    }
    t->started = 1; t->running = 1; t->done = 0;
    t->frames = 0;
    t->offset = t->fact_delay > MAX_OFFSET ? 0 : (int)t->fact_delay;
    SDL_Thread *th = SDL_CreateThread(decode_thread, "atrac-decode", t);
    if (!th) { t->started = 0; t->running = 0; return; }
    SDL_DetachThread(th);
}

static void provider(const uint8_t *head, uint32_t head_len, int32_t sample, int16_t *out, int n, int channels) {
    if (!head || !out || n <= 0) return;
    uint32_t hl = head_len < HEAD_LEN ? head_len : HEAD_LEN;
    if (!hl) return;
    SDL_LockMutex(g_mx);
    int idx = -1;
    if (g_last >= 0 && SDL_memcmp(g_tr[g_last].head, head, hl) == 0) idx = g_last;
    else {
        for (int i = 0; i < g_ntr; i++)
            if (SDL_memcmp(g_tr[i].head, head, hl) == 0) { idx = i; break; }
        if (idx >= 0) g_last = idx;
    }
    if (idx < 0) { SDL_UnlockMutex(g_mx); return; }
    Track *t = &g_tr[idx];
    t->last_use = ++g_tick;
    if (!t->started) start_track(idx);
    if (!t->logged) { t->logged = 1; SDL_Log("atrac: matched %s", t->name); }
    for (int i = 0; i < n; i++) {
        int64_t f = (int64_t)sample + i + t->offset;
        if (f < 0 || f >= (int64_t)t->frames) continue;
        int l = t->pcm[f * 2], r = t->pcm[f * 2 + 1];
        if (channels == 1) out[i] = (int16_t)((l + r) / 2);
        else { out[i * 2] = (int16_t)l; out[i * 2 + 1] = (int16_t)r; }
    }
    SDL_UnlockMutex(g_mx);
}

int rs_atrac_ffmpeg_init(const char *data_dir) {
    if (g_mx) return 1;
    if (!load_ffmpeg()) return 0;
    char dir[1024];
    SDL_snprintf(dir, sizeof dir, "%s/disc/PSP_GAME/USRDIR/CDImage/common/Sound/stream", data_dir);
    int count = 0;
    char **list = SDL_GlobDirectory(dir, "*.at3", SDL_GLOB_CASEINSENSITIVE, &count);
    for (int i = 0; list && i < count && g_ntr < MAX_TRACKS; i++) {
        Track *t = &g_tr[g_ntr];
        SDL_snprintf(t->path, sizeof t->path, "%s/%s", dir, list[i]);
        t->name = t->path + SDL_strlen(dir) + 1;
        if (index_track(t)) g_ntr++;
    }
    SDL_free(list);
    if (!g_ntr) { SDL_Log("atrac: no .at3 files under %s: music will be silent", dir); return 0; }
    g_mx = SDL_CreateMutex();
    if (!g_mx) return 0;
    psp_atrac_set_provider(provider);
    SDL_Log("atrac: FFmpeg loaded, %d music tracks indexed", g_ntr);
    return 1;
}

void rs_atrac_ffmpeg_shutdown(void) {
    if (!g_mx) return;
    psp_atrac_set_provider(NULL);
    g_quit = 1;
    for (int w = 0; w < 200; w++) {         /* let decode threads finish (max ~2 s) */
        int busy = 0;
        SDL_LockMutex(g_mx);
        for (int i = 0; i < g_ntr; i++) busy |= g_tr[i].running;
        SDL_UnlockMutex(g_mx);
        if (!busy) break;
        SDL_Delay(10);
    }
}

#endif
