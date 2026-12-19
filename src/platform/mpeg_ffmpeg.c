/* ReShadows -- PSMF cutscenes through FFmpeg (LGPL), loaded at run time if
 * present (see atrac_ffmpeg.c for the loader); without it movies are skipped.
 *
 * Video (H.264) goes through libavformat/libavcodec. The audio (ATRAC3plus in
 * MPEG-PS private stream 1, which FFmpeg's demuxer ignores) is split out here
 * and decoded by libavcodec. Decoding happens on the guest's thread, one access
 * unit per call: at 480x272 that is cheap and needs no queue. */
#include "mpeg_ffmpeg.h"
#include "atrac_ffmpeg.h"

#ifndef RS_HAVE_FFMPEG

int  rs_mpeg_ffmpeg_init(const char *data_dir) { (void)data_dir; return 0; }
void rs_mpeg_ffmpeg_shutdown(void) {}

#else

#include <SDL3/SDL.h>
#include <psprecomp/hle.h>

#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/frame.h>
#include <libavutil/samplefmt.h>

#define MAX_MOVIES 96
#define HEADER     2048
#define AU_RATE    44100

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

static struct {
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
} F;

typedef struct {
    char path[1024];
    uint8_t head[HEADER];
} Entry;

static Entry *g_ent;
static int g_nent;

typedef struct {
    const Entry *e;
    /* video */
    AVFormatContext *fmt;
    AVCodecContext *vc;
    AVPacket *pkt;
    AVFrame *fr;
    int vstream;
    int vpkt_ok;                    /* pkt holds an AU not yet decoded */
    int64_t tb_num, tb_den;
    /* audio: own PS demux over the whole file in memory */
    uint8_t *data;
    size_t size, pos;
    uint8_t *acc;
    size_t acc_len, acc_cap;
    int64_t a_first_pts;
    int64_t a_count;
    uint32_t a_end;
    AVCodecContext *ac;
    AVFrame *afr;
    uint8_t au[4096];
    size_t au_len;
} Movie;

static uint32_t be16(const uint8_t *p) { return (uint32_t)p[0] << 8 | p[1]; }

static int load_all(void) {
    if (!rs_ffmpeg_load()) return 0;
    int ok = 1;
#define SYM(n) do { F.n = (fn_##n)rs_ffmpeg_func(#n); if (!F.n) { SDL_Log("mpeg: FFmpeg symbol %s missing", #n); ok = 0; } } while (0)
    SYM(av_frame_alloc); SYM(av_frame_free); SYM(av_channel_layout_default);
    SYM(avcodec_find_decoder); SYM(avcodec_alloc_context3); SYM(avcodec_free_context);
    SYM(avcodec_parameters_to_context); SYM(avcodec_open2); SYM(avcodec_send_packet);
    SYM(avcodec_receive_frame); SYM(av_packet_alloc); SYM(av_packet_free); SYM(av_packet_unref);
    SYM(avformat_open_input); SYM(avformat_find_stream_info); SYM(av_find_best_stream);
    SYM(av_read_frame); SYM(avformat_close_input);
#undef SYM
    return ok;
}

static void *m_open(const uint8_t *header, uint32_t len) {
    if (len < HEADER) return NULL;
    const Entry *hit = NULL;
    for (int i = 0; i < g_nent; i++)
        if (SDL_memcmp(g_ent[i].head, header, HEADER) == 0) { hit = &g_ent[i]; break; }
    if (!hit) { SDL_Log("mpeg: movie not found among %d files", g_nent); return NULL; }
    Movie *m = (Movie *)SDL_calloc(1, sizeof *m);
    if (!m) return NULL;
    m->e = hit;
    m->vstream = -1;
    if (F.avformat_open_input(&m->fmt, hit->path, NULL, NULL) < 0) { m->fmt = NULL; goto fail; }
    if (F.avformat_find_stream_info(m->fmt, NULL) < 0) goto fail;
    const AVCodec *codec = NULL;
    m->vstream = F.av_find_best_stream(m->fmt, AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0);
    if (m->vstream < 0) goto fail;
    if (!codec) codec = F.avcodec_find_decoder(m->fmt->streams[m->vstream]->codecpar->codec_id);
    if (!codec) goto fail;
    m->vc = F.avcodec_alloc_context3(codec);
    if (!m->vc || F.avcodec_parameters_to_context(m->vc, m->fmt->streams[m->vstream]->codecpar) < 0) goto fail;
    if (F.avcodec_open2(m->vc, codec, NULL) < 0) goto fail;
    m->tb_num = m->fmt->streams[m->vstream]->time_base.num;
    m->tb_den = m->fmt->streams[m->vstream]->time_base.den;
    m->pkt = F.av_packet_alloc();
    m->fr = F.av_frame_alloc();
    if (!m->pkt || !m->fr) goto fail;

    /* audio: the whole file, for the private-stream demux */
    SDL_IOStream *io = SDL_IOFromFile(hit->path, "rb");
    if (io) {
        m->data = (uint8_t *)SDL_LoadFile_IO(io, &m->size, true);
        m->pos = HEADER;
    }
    const AVCodec *ac = F.avcodec_find_decoder(AV_CODEC_ID_ATRAC3P);
    if (ac && m->data) {
        m->ac = F.avcodec_alloc_context3(ac);
        if (m->ac) {
            m->ac->sample_rate = AU_RATE;
            m->ac->block_align = 744;
            F.av_channel_layout_default(&m->ac->ch_layout, 2);
            if (F.avcodec_open2(m->ac, ac, NULL) < 0) F.avcodec_free_context(&m->ac);
        }
        m->afr = F.av_frame_alloc();
    }
    SDL_Log("mpeg: opened %s (audio %s)", hit->path, m->ac ? "ok" : "off");
    return m;
fail:
    SDL_Log("mpeg: could not open %s", hit->path);
    if (m->fr) F.av_frame_free(&m->fr);
    if (m->pkt) F.av_packet_free(&m->pkt);
    if (m->vc) F.avcodec_free_context(&m->vc);
    if (m->fmt) F.avformat_close_input(&m->fmt);
    SDL_free(m);
    return NULL;
}

static void m_close(void *h) {
    Movie *m = (Movie *)h;
    if (!m) return;
    if (m->pkt) F.av_packet_free(&m->pkt);
    if (m->fr) F.av_frame_free(&m->fr);
    if (m->afr) F.av_frame_free(&m->afr);
    if (m->vc) F.avcodec_free_context(&m->vc);
    if (m->ac) F.avcodec_free_context(&m->ac);
    if (m->fmt) F.avformat_close_input(&m->fmt);
    SDL_free(m->data);
    SDL_free(m->acc);
    SDL_free(m);
}

static int m_next_video(void *h, int64_t *pts, uint32_t *size, uint32_t *end_pos) {
    Movie *m = (Movie *)h;
    if (m->vpkt_ok) { F.av_packet_unref(m->pkt); m->vpkt_ok = 0; }
    for (;;) {
        if (F.av_read_frame(m->fmt, m->pkt) < 0) return 0;
        if (m->pkt->stream_index == m->vstream) break;
        F.av_packet_unref(m->pkt);
    }
    m->vpkt_ok = 1;
    int64_t t = m->pkt->pts != AV_NOPTS_VALUE ? m->pkt->pts : m->pkt->dts;
    if (t == AV_NOPTS_VALUE) t = 0;
    *pts = t * 90000 * m->tb_num / m->tb_den;
    *size = (uint32_t)m->pkt->size;
    int64_t e = (m->pkt->pos >= 0 ? m->pkt->pos : 0) + m->pkt->size - HEADER;
    *end_pos = e < 0 ? 0 : (uint32_t)e;
    return 1;
}

static uint8_t clamp8(int v) { return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }

static int m_decode_video(void *h, uint8_t *rgba, int *w, int *hh) {
    Movie *m = (Movie *)h;
    if (!m->vpkt_ok) return 0;
    int r = F.avcodec_send_packet(m->vc, m->pkt);
    F.av_packet_unref(m->pkt);
    m->vpkt_ok = 0;
    if (r < 0) return 0;
    if (F.avcodec_receive_frame(m->vc, m->fr) < 0) return 0;
    AVFrame *f = m->fr;
    if (f->format != AV_PIX_FMT_YUV420P && f->format != AV_PIX_FMT_YUVJ420P) return 0;
    int fw = f->width < *w ? f->width : *w, fh = f->height < *hh ? f->height : *hh;
    int full = f->format == AV_PIX_FMT_YUVJ420P || f->color_range == AVCOL_RANGE_JPEG;
    for (int y = 0; y < fh; y++) {
        const uint8_t *Y = f->data[0] + (size_t)y * f->linesize[0];
        const uint8_t *U = f->data[1] + (size_t)(y >> 1) * f->linesize[1];
        const uint8_t *V = f->data[2] + (size_t)(y >> 1) * f->linesize[2];
        uint8_t *o = rgba + (size_t)y * fw * 4;
        for (int x = 0; x < fw; x++, o += 4) {
            int u = U[x >> 1] - 128, v = V[x >> 1] - 128, c;
            int rr, gg, bb;
            if (full) {
                c = Y[x] << 8;
                rr = (c + 359 * v) >> 8; gg = (c - 88 * u - 183 * v) >> 8; bb = (c + 454 * u) >> 8;
            } else {
                c = (Y[x] - 16) * 298;
                rr = (c + 409 * v + 128) >> 8; gg = (c - 100 * u - 208 * v + 128) >> 8; bb = (c + 516 * u + 128) >> 8;
            }
            o[0] = clamp8(rr); o[1] = clamp8(gg); o[2] = clamp8(bb); o[3] = 255;
        }
    }
    *w = fw; *hh = fh;
    return 1;
}

/* Next audio AU out of the private-stream payloads: 0F D0 <size> <6 bytes> frame. */
static int m_next_audio(void *h, int64_t *pts, uint32_t *size, uint32_t *end_pos) {
    Movie *m = (Movie *)h;
    if (!m->data) return 0;
    for (;;) {
        while (m->acc_len >= 2 && !(m->acc[0] == 0x0F && m->acc[1] == 0xD0)) {
            SDL_memmove(m->acc, m->acc + 1, --m->acc_len);
        }
        if (m->acc_len >= 8) {
            size_t sz = (((size_t)(m->acc[2] << 8 | m->acc[3]) & 0x3FF) + 1) * 8 + 8;
            if (sz <= sizeof m->au && m->acc_len >= sz) {
                SDL_memcpy(m->au, m->acc, sz);
                m->au_len = sz;
                SDL_memmove(m->acc, m->acc + sz, m->acc_len - sz);
                m->acc_len -= sz;
                *pts = m->a_first_pts + m->a_count * 2048 * 90000 / AU_RATE;
                m->a_count++;
                *size = (uint32_t)sz;
                *end_pos = m->a_end;
                return 1;
            }
            if (sz > sizeof m->au) { SDL_memmove(m->acc, m->acc + 1, --m->acc_len); continue; }
        }
        /* need more bytes: next private-stream-1 PES */
        for (;;) {
            if (m->pos + 6 > m->size) return 0;
            const uint8_t *p = m->data + m->pos;
            if (p[0] || p[1] || p[2] != 1) { m->pos++; continue; }
            if (p[3] == 0xBA) { m->pos += 14 + (p[13] & 7); continue; }
            size_t len = be16(p + 4);
            size_t end = m->pos + 6 + len;
            if (end > m->size) return 0;
            if (p[3] == 0xBD && len >= 7) {
                size_t hl = p[8], off = 9 + hl + 4;
                if (m->a_count == 0 && m->acc_len == 0 && (p[7] & 0x80) && hl >= 5) {
                    const uint8_t *t = p + 9;
                    m->a_first_pts = ((int64_t)(t[0] >> 1 & 7) << 30) | (int64_t)t[1] << 22 | (int64_t)(t[2] >> 1) << 15
                                   | (int64_t)t[3] << 7 | (t[4] >> 1);
                }
                if (6 + len > off) {
                    size_t n = 6 + len - off;
                    if (m->acc_len + n > m->acc_cap) {
                        size_t nc = (m->acc_len + n) * 2 + 4096;
                        uint8_t *na = (uint8_t *)SDL_realloc(m->acc, nc);
                        if (!na) return 0;
                        m->acc = na; m->acc_cap = nc;
                    }
                    SDL_memcpy(m->acc + m->acc_len, p + off, n);
                    m->acc_len += n;
                }
                m->pos = end;
                m->a_end = end > HEADER ? (uint32_t)(end - HEADER) : 0;
                break;
            }
            m->pos = end;
        }
    }
}

static int m_decode_audio(void *h, int16_t *pcm, int max_frames) {
    Movie *m = (Movie *)h;
    if (!m->ac || !m->afr || m->au_len <= 8) return 0;
    AVPacket *pk = F.av_packet_alloc();
    if (!pk) return 0;
    pk->data = m->au + 8;
    pk->size = (int)m->au_len - 8;
    int r = F.avcodec_send_packet(m->ac, pk);
    pk->data = NULL; pk->size = 0;
    F.av_packet_free(&pk);
    if (r < 0 || F.avcodec_receive_frame(m->ac, m->afr) < 0) return 0;
    AVFrame *f = m->afr;
    int n = f->nb_samples < max_frames ? f->nb_samples : max_frames;
    int chs = f->ch_layout.nb_channels;
    for (int i = 0; i < n; i++) {
        float l, rr;
        if (f->format == AV_SAMPLE_FMT_FLTP) {
            l = ((const float *)f->extended_data[0])[i];
            rr = ((const float *)f->extended_data[chs > 1 ? 1 : 0])[i];
        } else if (f->format == AV_SAMPLE_FMT_FLT) {
            l = ((const float *)f->extended_data[0])[i * chs];
            rr = ((const float *)f->extended_data[0])[i * chs + (chs > 1)];
        } else if (f->format == AV_SAMPLE_FMT_S16P) {
            l = ((const int16_t *)f->extended_data[0])[i] / 32768.0f;
            rr = ((const int16_t *)f->extended_data[chs > 1 ? 1 : 0])[i] / 32768.0f;
        } else if (f->format == AV_SAMPLE_FMT_S16) {
            l = ((const int16_t *)f->extended_data[0])[i * chs] / 32768.0f;
            rr = ((const int16_t *)f->extended_data[0])[i * chs + (chs > 1)] / 32768.0f;
        } else { l = rr = 0; }
        int a = (int)(l * 32767.0f), b = (int)(rr * 32767.0f);
        pcm[i * 2] = (int16_t)(a < -32768 ? -32768 : a > 32767 ? 32767 : a);
        pcm[i * 2 + 1] = (int16_t)(b < -32768 ? -32768 : b > 32767 ? 32767 : b);
    }
    return n;
}

static const psp_mpeg_provider g_provider = { m_open, m_close, m_next_video, m_decode_video,
                                              m_next_audio, m_decode_audio };

int rs_mpeg_ffmpeg_init(const char *data_dir) {
    if (g_ent) return 1;
    if (!load_all()) { SDL_Log("mpeg: FFmpeg not available: movies are skipped"); return 0; }
    char dir[1024];
    SDL_snprintf(dir, sizeof dir, "%s/disc/PSP_GAME/USRDIR/CDImage/common/Movie", data_dir);
    int count = 0;
    char **list = SDL_GlobDirectory(dir, "*.pmf", SDL_GLOB_CASEINSENSITIVE, &count);
    g_ent = (Entry *)SDL_calloc(count > 0 ? (size_t)count : 1, sizeof(Entry));
    for (int i = 0; list && g_ent && i < count && g_nent < MAX_MOVIES; i++) {
        Entry *e = &g_ent[g_nent];
        SDL_snprintf(e->path, sizeof e->path, "%s/%s", dir, list[i]);
        SDL_IOStream *io = SDL_IOFromFile(e->path, "rb");
        if (!io) continue;
        size_t n = SDL_ReadIO(io, e->head, HEADER);
        SDL_CloseIO(io);
        if (n == HEADER && SDL_memcmp(e->head, "PSMF", 4) == 0) g_nent++;
    }
    SDL_free(list);
    if (!g_nent) { SDL_Log("mpeg: no .pmf files under %s: movies are skipped", dir); return 0; }
    psp_mpeg_set_provider(&g_provider);
    SDL_Log("mpeg: FFmpeg loaded, %d movies indexed", g_nent);
    return 1;
}

void rs_mpeg_ffmpeg_shutdown(void) { psp_mpeg_set_provider(NULL); }

#endif
