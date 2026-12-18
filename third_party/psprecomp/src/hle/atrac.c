/* psprecomp — sceAtrac3plus: ATRAC3 / ATRAC3plus playback contexts.
 *
 * The firmware library owns the bookkeeping a game's audio engine relies on:
 * where the next frame comes from, how much of a streamed file is buffered,
 * when to loop and when the track has ended. This file implements that
 * contract fully. Decoding itself is delegated to a host provider
 * (psp_atrac_set_provider); with none installed a track plays as silence of
 * the right length, which is what a game needs to keep running.
 *
 * Written from the public API shape (pspsdk headers) and observed game
 * behaviour, not from any emulator's source.
 */

#include "psprecomp/hle.h"
#include "psprecomp/mem.h"
#include "psprecomp/cpu.h"

#include <stdio.h>
#include <string.h>

#define ATRAC_MAX                 6

#define ATRAC_ERR_NO_ID           0x80630003u
#define ATRAC_ERR_BAD_ID          0x80630005u
#define ATRAC_ERR_UNKNOWN_FORMAT  0x80630006u
#define ATRAC_ERR_NO_DATA         0x80630010u
#define ATRAC_ERR_ALL_DECODED     0x80630024u
#define ATRAC_ERR_BAD_SAMPLE      0x80630013u

typedef struct {
    int      used;
    int      plus;            /* ATRAC3plus (2048 samples/frame) or ATRAC3 (1024) */
    int      channels, out_channels;
    uint32_t rate, block;     /* sample rate, bytes per frame */
    uint32_t data_off, file_size;
    int32_t  end_sample;      /* last sample index */
    int32_t  loop_start, loop_end;   /* -1: no loop */
    int32_t  loop_num;        /* remaining loops, -1 forever */

    uint32_t buf, buf_size;   /* guest buffer */
    uint32_t streamed;        /* file bytes delivered into the buffer so far */
    uint32_t streamed_base;   /* file offset the buffer's first byte holds */
    int32_t  sample;          /* next sample to decode */
    uint8_t  head[96];        /* header bytes, for the provider to identify the track */
} atrac_ctx;

static atrac_ctx g_ctx[ATRAC_MAX];
static psp_atrac_provider g_provider;

void psp_atrac_set_provider(psp_atrac_provider p) { g_provider = p; }

static int frame_samples(const atrac_ctx *c) { return c->plus ? 2048 : 1024; }
static int all_in_buffer(const atrac_ctx *c) { return c->buf_size >= c->file_size; }

static uint32_t file_pos_of(const atrac_ctx *c, int32_t sample) {
    return c->data_off + (uint32_t)(sample / frame_samples(c)) * c->block;
}

static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t rd16(const uint8_t *p) { return p[0] | p[1] << 8; }

/* Parse the RIFF header the game hands over. Only the first `avail` bytes
 * of the file are in guest memory at this point. */
static int parse(atrac_ctx *c, uint32_t addr, uint32_t avail) {
    uint8_t h[0x400];
    uint32_t n = avail < sizeof h ? avail : (uint32_t)sizeof h;
    if (n < 12 || psp_mem_read_block(h, addr, n)) return -1;
    if (memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) return -1;
    memcpy(c->head, h, n < sizeof c->head ? n : sizeof c->head);
    c->file_size = rd32(h + 4) + 8;
    c->loop_start = c->loop_end = -1;
    c->end_sample = -1;
    int have_fmt = 0;
    uint32_t p = 12;
    while (p + 8 <= n) {
        uint32_t id = rd32(h + p), sz = rd32(h + p + 4);
        const uint8_t *b = h + p + 8;
        if (id == 0x20746D66u && p + 8 + 16 <= n) {                  /* "fmt " */
            uint32_t tag = rd16(b);
            c->channels = (int)rd16(b + 2);
            c->rate = rd32(b + 4);
            c->block = rd16(b + 12);
            c->plus = tag == 0xFFFE;                                  /* extensible: AT3+ GUID */
            if (tag != 0xFFFE && tag != 0x0270) return -1;
            have_fmt = 1;
        } else if (id == 0x74636166u && p + 8 + 4 <= n) {           /* "fact" */
            c->end_sample = (int32_t)rd32(b) - 1;
        } else if (id == 0x6C706D73u && p + 8 + 0x2C <= n && rd32(b + 0x1C)) {   /* "smpl" */
            c->loop_start = (int32_t)rd32(b + 0x2C);
            c->loop_end = (int32_t)rd32(b + 0x30);
        } else if (id == 0x61746164u) {                               /* "data" */
            c->data_off = p + 8;
            break;
        }
        p += 8 + sz + (sz & 1);
    }
    if (!have_fmt || !c->data_off || !c->block || c->channels < 1 || c->channels > 2) return -1;
    if (c->end_sample < 0)
        c->end_sample = (int32_t)((c->file_size - c->data_off) / c->block) * frame_samples(c) - 1;
    return 0;
}

static atrac_ctx *ctx(uint32_t id) {
    return id < ATRAC_MAX && g_ctx[id].used ? &g_ctx[id] : NULL;
}

static uint32_t set_data(atrac_ctx *c, uint32_t buf, uint32_t readsize, uint32_t bufsize, int mono_out) {
    if (parse(c, buf, readsize)) return ATRAC_ERR_UNKNOWN_FORMAT;
    c->buf = buf;
    c->buf_size = bufsize;
    c->streamed = readsize;
    c->streamed_base = 0;
    c->sample = 0;
    c->loop_num = 0;
    c->out_channels = mono_out ? 1 : 2;
    return 0;
}

static int alloc_id(void) {
    for (int i = 0; i < ATRAC_MAX; i++)
        if (!g_ctx[i].used) { memset(&g_ctx[i], 0, sizeof g_ctx[i]); g_ctx[i].used = 1; return i; }
    return -1;
}

static void hle_SetDataAndGetID(void) {
    int id = alloc_id();
    if (id < 0) { psp_ret(ATRAC_ERR_NO_ID); return; }
    uint32_t r = set_data(&g_ctx[id], psp_arg(0), psp_arg(1), psp_arg(1), 0);
    if (r) { g_ctx[id].used = 0; psp_ret(r); return; }
    psp_ret((uint32_t)id);
}

static void hle_SetData(void) {
    atrac_ctx *c = ctx(psp_arg(0));
    if (!c) { psp_ret(ATRAC_ERR_BAD_ID); return; }
    psp_ret(set_data(c, psp_arg(1), psp_arg(2), psp_arg(2), 0));
}

static void hle_SetMOutHalfwayBuffer(void) {
    atrac_ctx *c = ctx(psp_arg(0));
    if (!c) { psp_ret(ATRAC_ERR_BAD_ID); return; }
    psp_ret(set_data(c, psp_arg(1), psp_arg(2), psp_arg(3), 1));
}

static void hle_ReleaseAtracID(void) {
    atrac_ctx *c = ctx(psp_arg(0));
    if (!c) { psp_ret(ATRAC_ERR_BAD_ID); return; }
    c->used = 0;
    psp_ret(0);
}

static int32_t remain_frames(const atrac_ctx *c) {
    if (all_in_buffer(c)) return -1;                     /* all data on memory */
    if (c->streamed_base + c->streamed >= c->file_size && c->loop_num == 0) return -2;
    uint32_t pos = file_pos_of(c, c->sample), have = c->streamed_base + c->streamed;
    return have > pos ? (int32_t)((have - pos) / c->block) : 0;
}

static void hle_DecodeData(void) {
    atrac_ctx *c = ctx(psp_arg(0));
    const uint32_t out = psp_arg(1), p_n = psp_arg(2), p_end = psp_arg(3), p_remain = psp_arg(4);
    if (!c) { psp_ret(ATRAC_ERR_BAD_ID); return; }

    const int fs = frame_samples(c);
    if (c->sample > c->end_sample) {
        if (p_n) psp_write32(p_n, 0);
        if (p_end) psp_write32(p_end, 1);
        if (p_remain) psp_write32(p_remain, (uint32_t)remain_frames(c));
        psp_ret(ATRAC_ERR_ALL_DECODED);
        return;
    }

    int32_t limit = c->end_sample;
    if (c->loop_end >= 0 && c->loop_num != 0 && c->loop_end < limit) limit = c->loop_end;
    int32_t n = fs - c->sample % fs;
    if (c->sample + n - 1 > limit) n = limit - c->sample + 1;

    const uint32_t bytes = (uint32_t)n * (uint32_t)c->out_channels * 2u;
    int16_t pcm[2048 * 2];
    memset(pcm, 0, sizeof pcm);
    if (g_provider) g_provider(c->head, sizeof c->head, c->sample, pcm, n, c->out_channels);
    if (out) psp_mem_write_block(out, pcm, bytes);

    c->sample += n;
    int finished = 0;
    if (c->sample > limit) {
        if (limit == c->loop_end && c->loop_num != 0) {
            if (c->loop_num > 0) c->loop_num--;
            c->sample = c->loop_start;
            if (!all_in_buffer(c)) {                 /* the stream restarts at the loop */
                c->streamed_base = file_pos_of(c, c->sample);
                c->streamed = 0;
            }
        } else {
            finished = 1;
        }
    }
    if (p_n) psp_write32(p_n, (uint32_t)n);
    if (p_end) psp_write32(p_end, (uint32_t)finished);
    if (p_remain) psp_write32(p_remain, (uint32_t)remain_frames(c));
    psp_ret(0);
}

/* Where the game should put the next piece of a streamed file: a write
 * pointer into the guest buffer, how many bytes fit, and the file offset to
 * read them from. The buffer is treated as a ring of whole frames. */
static void hle_GetStreamDataInfo(void) {
    atrac_ctx *c = ctx(psp_arg(0));
    const uint32_t p_write = psp_arg(1), p_bytes = psp_arg(2), p_off = psp_arg(3);
    if (!c) { psp_ret(ATRAC_ERR_BAD_ID); return; }
    uint32_t have = c->streamed_base + c->streamed;
    uint32_t writable = 0, at = c->buf;
    if (!all_in_buffer(c) && have < c->file_size) {
        const uint32_t pos = file_pos_of(c, c->sample);
        const uint32_t used = have > pos ? have - pos : 0;
        const uint32_t ring = c->buf_size - c->buf_size % c->block;
        const uint32_t w = c->streamed % ring;
        writable = ring > used ? ring - used : 0;
        if (writable > ring - w) writable = ring - w;            /* no wrap within one write */
        if (writable > c->file_size - have) writable = c->file_size - have;
        at = c->buf + w;
    }
    if (p_write) psp_write32(p_write, at);
    if (p_bytes) psp_write32(p_bytes, writable);
    if (p_off) psp_write32(p_off, have);
    psp_ret(0);
}

static void hle_AddStreamData(void) {
    atrac_ctx *c = ctx(psp_arg(0));
    if (!c) { psp_ret(ATRAC_ERR_BAD_ID); return; }
    c->streamed += psp_arg(1);
    psp_ret(0);
}

static void hle_GetRemainFrame(void) {
    atrac_ctx *c = ctx(psp_arg(0));
    if (!c) { psp_ret(ATRAC_ERR_BAD_ID); return; }
    if (psp_arg(1)) psp_write32(psp_arg(1), (uint32_t)remain_frames(c));
    psp_ret(0);
}

static void hle_GetSoundSample(void) {
    atrac_ctx *c = ctx(psp_arg(0));
    if (!c) { psp_ret(ATRAC_ERR_BAD_ID); return; }
    if (psp_arg(1)) psp_write32(psp_arg(1), (uint32_t)c->end_sample);
    if (psp_arg(2)) psp_write32(psp_arg(2), (uint32_t)c->loop_start);
    if (psp_arg(3)) psp_write32(psp_arg(3), (uint32_t)c->loop_end);
    psp_ret(0);
}

static void hle_GetMaxSample(void) {
    atrac_ctx *c = ctx(psp_arg(0));
    if (!c) { psp_ret(ATRAC_ERR_BAD_ID); return; }
    if (psp_arg(1)) psp_write32(psp_arg(1), (uint32_t)frame_samples(c));
    psp_ret(0);
}

static void hle_GetChannel(void) {
    atrac_ctx *c = ctx(psp_arg(0));
    if (!c) { psp_ret(ATRAC_ERR_BAD_ID); return; }
    if (psp_arg(1)) psp_write32(psp_arg(1), (uint32_t)c->channels);
    psp_ret(0);
}

static void hle_GetBitrate(void) {
    atrac_ctx *c = ctx(psp_arg(0));
    if (!c) { psp_ret(ATRAC_ERR_BAD_ID); return; }
    uint32_t kbps = (uint32_t)((uint64_t)c->block * 8u * c->rate / (uint32_t)frame_samples(c) / 1000u);
    if (psp_arg(1)) psp_write32(psp_arg(1), kbps);
    psp_ret(0);
}

static void hle_SetLoopNum(void) {
    atrac_ctx *c = ctx(psp_arg(0));
    if (!c) { psp_ret(ATRAC_ERR_BAD_ID); return; }
    c->loop_num = c->loop_start >= 0 ? (int32_t)psp_arg(1) : 0;
    psp_ret(0);
}

/* (id, sample, info*): where to refill the buffer from to resume at `sample`.
 * The info block is two {writePos, writableBytes, minWriteBytes, filePos}. */
static void hle_GetBufferInfoForResetting(void) {
    atrac_ctx *c = ctx(psp_arg(0));
    const uint32_t sample = psp_arg(1), info = psp_arg(2);
    if (!c) { psp_ret(ATRAC_ERR_BAD_ID); return; }
    if ((int32_t)sample > c->end_sample) { psp_ret(ATRAC_ERR_BAD_SAMPLE); return; }
    if (info) {
        const uint32_t pos = all_in_buffer(c) ? 0 : file_pos_of(c, (int32_t)sample);
        const uint32_t ring = c->buf_size - c->buf_size % c->block;
        uint32_t w = all_in_buffer(c) ? 0 : ring;
        if (w > c->file_size - pos) w = c->file_size - pos;
        psp_write32(info + 0, c->buf);
        psp_write32(info + 4, w);
        psp_write32(info + 8, w < c->block ? w : c->block);
        psp_write32(info + 12, pos);
        for (uint32_t i = 16; i < 32; i += 4) psp_write32(info + i, 0);
    }
    psp_ret(0);
}

/* (id, sample, bytesFirst, bytesSecond): the game refilled the buffer as
 * GetBufferInfoForResetting described and wants playback from `sample`. */
static void hle_ResetPlayPosition(void) {
    atrac_ctx *c = ctx(psp_arg(0));
    const int32_t sample = (int32_t)psp_arg(1);
    if (!c) { psp_ret(ATRAC_ERR_BAD_ID); return; }
    if (sample > c->end_sample) { psp_ret(ATRAC_ERR_BAD_SAMPLE); return; }
    c->sample = sample;
    if (!all_in_buffer(c)) {
        c->streamed_base = file_pos_of(c, sample);
        c->streamed = psp_arg(2);
    }
    psp_ret(0);
}

static void hle_ok(void) { psp_ret(0); }

void psp_atrac_register(void) {
    memset(g_ctx, 0, sizeof g_ctx);
    psp_hle_register(0x7A20E7AF, "sceAtrac3plus", "sceAtracSetDataAndGetID",         hle_SetDataAndGetID);
    psp_hle_register(0x0E2A73AB, "sceAtrac3plus", "sceAtracSetData",                 hle_SetData);
    psp_hle_register(0x5CF9D852, "sceAtrac3plus", "sceAtracSetMOutHalfwayBuffer",    hle_SetMOutHalfwayBuffer);
    psp_hle_register(0x61EB33F5, "sceAtrac3plus", "sceAtracReleaseAtracID",          hle_ReleaseAtracID);
    psp_hle_register(0x6A8C3CD5, "sceAtrac3plus", "sceAtracDecodeData",              hle_DecodeData);
    psp_hle_register(0x5D268707, "sceAtrac3plus", "sceAtracGetStreamDataInfo",       hle_GetStreamDataInfo);
    psp_hle_register(0x7DB31251, "sceAtrac3plus", "sceAtracAddStreamData",           hle_AddStreamData);
    psp_hle_register(0x9AE849A7, "sceAtrac3plus", "sceAtracGetRemainFrame",          hle_GetRemainFrame);
    psp_hle_register(0xA2BBA8BE, "sceAtrac3plus", "sceAtracGetSoundSample",          hle_GetSoundSample);
    psp_hle_register(0xD6A5F2F7, "sceAtrac3plus", "sceAtracGetMaxSample",            hle_GetMaxSample);
    psp_hle_register(0x31668BAA, "sceAtrac3plus", "sceAtracGetChannel",              hle_GetChannel);
    psp_hle_register(0xA554A158, "sceAtrac3plus", "sceAtracGetBitrate",              hle_GetBitrate);
    psp_hle_register(0x868120B5, "sceAtrac3plus", "sceAtracSetLoopNum",              hle_SetLoopNum);
    psp_hle_register(0x2DD3E298, "sceAtrac3plus", "sceAtracGetBufferInfoForResetting", hle_GetBufferInfoForResetting);
    psp_hle_register(0x644E5607, "sceAtrac3plus", "sceAtracResetPlayPosition",       hle_ResetPlayPosition);
    psp_hle_register(0x132F1ECA, "sceAtrac3plus", "sceAtracReinit",                  hle_ok);
}
