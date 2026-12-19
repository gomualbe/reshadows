/* psprecomp -- sceMpeg: PSMF movie playback.
 *
 * The firmware library parses the stream, decodes H.264 video and ATRAC3plus
 * audio, and keeps the ringbuffer a game feeds with the file. Decoding is
 * delegated to a host provider (psp_mpeg_set_provider); this file implements the
 * contract around it: the ringbuffer accounting (what has been "read" from the
 * file and what the decoders have consumed), access units, the YCbCr stage and
 * the colour conversion to a pixel format of the game's choosing.
 *
 * The ringbuffer's read callback is not run: the host reads the file itself, so
 * the game's own reads of the movie never happen. Put reports packets as read
 * as long as there is room and file left, and room comes back as the decoders
 * consume. With no provider sceMpegCreate fails and a game skips its movies.
 *
 * Written from the public API shape (pspsdk headers) and observed game
 * behaviour, not from any emulator's source.
 */

#include "psprecomp/hle.h"
#include "psprecomp/render.h"
#include "psprecomp/mem.h"
#include "psprecomp/cpu.h"
#include "psprecomp/dispatch.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define E_NO_DATA     0x80618001u
#define E_NO_MEMORY   0x80618005u
#define E_BAD_PARAM   0x806101feu
#define PACKET        2048u
#define MAX_W         480
#define MAX_H         272

static const psp_mpeg_provider *g_prov;
static int g_trace = -1;

void psp_mpeg_set_provider(const psp_mpeg_provider *p) { g_prov = p; }

typedef struct {
    int      used;
    uint32_t rb;                 /* guest SceMpegRingbuffer */
    void    *movie;              /* provider handle */
    uint32_t stream_size;        /* bytes after the header */
    uint32_t total_packets;
    uint32_t written;            /* packets "read" from the file */
    int      v_reg, a_reg;
    int      v_have, a_have;     /* an AU got from the provider, not yet delivered */
    int64_t  v_pts, a_pts;
    uint32_t v_size, a_size, v_end, a_end;
    uint32_t v_done, a_done;     /* end offset of the last delivered AU */
    int      v_eof, a_eof;
    int      pix;                /* pixel format the game asked for */
    int      frame_ok;           /* rgba holds a decoded frame */
    int      frames;
    int      w, h;
    uint8_t  rgba[MAX_W * MAX_H * 4];
    uint32_t es_buf;
} mpeg_ctx;

static mpeg_ctx g_m;

#define TR(name) do { if (g_trace < 0) g_trace = getenv("PSPRECOMP_TRACE_MPEG") != NULL; \
    if (g_trace) fprintf(stderr, "mpeg: %-28s %08x %08x %08x %08x %08x %08x ra=%08x\n", name, \
        psp_arg(0), psp_arg(1), psp_arg(2), psp_arg(3), psp_arg(4), psp_arg(5), psp_cpu.r[PSP_REG_RA]); } while (0)
static void RET(uint32_t v) {
    if (g_trace > 0) fprintf(stderr, "mpeg:   -> %08x\n", v);
    psp_ret(v);
}

/* SceMpegRingbuffer: packets, read, written, free, packetSize, data, cb, cbArg, upper, sema, mpeg */
static void rb_sync(void) {
    mpeg_ctx *m = &g_m;
    if (!m->rb) return;
    uint32_t consumed = 0, lo = 0xFFFFFFFFu;
    if (m->v_reg && !m->v_eof) lo = m->v_done;
    if (m->a_reg && !m->a_eof && m->a_done < lo) lo = m->a_done;
    if (lo != 0xFFFFFFFFu) consumed = lo / PACKET;
    else consumed = m->written;                     /* everything drained */
    if (consumed > m->written) consumed = m->written;
    uint32_t cap = psp_read32(m->rb);
    uint32_t used = m->written - consumed;
    psp_write32(m->rb + 4, consumed);
    psp_write32(m->rb + 8, m->written);
    psp_write32(m->rb + 12, used >= cap ? 0 : cap - used);
}
static uint32_t rb_free(void) { rb_sync(); return psp_read32(g_m.rb + 12); }

/* ---- creation ------------------------------------------------------------ */
static void h_QueryMemSize(void)  { TR("QueryMemSize"); RET(0x10000); }
static void h_RbQueryMemSize(void) { TR("RbQueryMemSize"); RET(psp_arg(0) * (PACKET + 104)); }

static void h_Create(void) {
    TR("Create");
    uint32_t mp = psp_arg(0), data = psp_arg(1), rb = psp_arg(3);
    if (!g_prov) { RET(E_NO_MEMORY); return; }
    memset(&g_m, 0, sizeof g_m);
    g_m.used = 1;
    g_m.rb = rb;
    g_m.pix = 3;
    if (mp) psp_write32(mp, data);
    if (rb) psp_write32(rb + 40, data);
    RET(0);
}

static void close_movie(void) {
    if (g_m.movie && g_prov) g_prov->close(g_m.movie);
    g_m.movie = NULL;
}
static void h_Delete(void) { TR("Delete"); close_movie(); g_m.used = 0; RET(0); }

static void h_RbConstruct(void) {
    TR("RbConstruct");
    uint32_t rb = psp_arg(0), packets = psp_arg(1), data = psp_arg(2);
    if (!rb) { RET(E_BAD_PARAM); return; }
    psp_write32(rb + 0, packets);
    psp_write32(rb + 4, 0);
    psp_write32(rb + 8, 0);
    psp_write32(rb + 12, packets);
    psp_write32(rb + 16, PACKET);
    psp_write32(rb + 20, data);
    psp_write32(rb + 24, psp_arg(4));
    psp_write32(rb + 28, psp_arg(5));
    psp_write32(rb + 32, data + packets * PACKET);
    psp_write32(rb + 36, 0);
    psp_write32(rb + 40, 0);
    RET(0);
}
static void h_RbDestruct(void) { TR("RbDestruct"); RET(0); }

/* ---- the file ------------------------------------------------------------- */
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

static void h_QueryStreamOffset(void) {
    TR("QueryStreamOffset");
    uint32_t hdr = psp_arg(1), out = psp_arg(2);
    const uint8_t *p = (const uint8_t *)psp_mem_ptr(hdr, 16);
    if (!p || memcmp(p, "PSMF", 4) != 0) { RET(0x806101ffu); return; }
    if (out) psp_write32(out, be32(p + 8));
    RET(0);
}
static void h_QueryStreamSize(void) {
    TR("QueryStreamSize");
    uint32_t hdr = psp_arg(0), out = psp_arg(1);
    const uint8_t *p = (const uint8_t *)psp_mem_ptr(hdr, 2048);
    if (!p || memcmp(p, "PSMF", 4) != 0) { RET(0x806101ffu); return; }
    /* The header is complete here: this is where the movie is identified. */
    close_movie();
    g_m.v_have = g_m.a_have = g_m.v_eof = g_m.a_eof = 0;
    g_m.v_done = g_m.a_done = 0;
    g_m.frame_ok = g_m.frames = g_m.w = g_m.h = 0;
    g_m.stream_size = be32(p + 12);
    g_m.total_packets = (g_m.stream_size + PACKET - 1) / PACKET;
    g_m.written = 0;
    if (g_prov) g_m.movie = g_prov->open(p, 2048);
    if (g_trace > 0) fprintf(stderr, "mpeg:   movie %s, %u packets\n", g_m.movie ? "found" : "NOT found", g_m.total_packets);
    if (!g_m.movie) { g_m.v_eof = g_m.a_eof = 1; }
    if (out) psp_write32(out, g_m.stream_size);
    RET(0);
}

static void h_RegistStream(void) {
    TR("RegistStream");
    uint32_t type = psp_arg(1);
    if (type == 0) g_m.v_reg = 1;
    else if (type == 1) g_m.a_reg = 1;
    RET(0x100 + type);
}
static void h_UnRegistStream(void) {
    TR("UnRegistStream");
    uint32_t h = psp_arg(1);
    if (h == 0x100) g_m.v_reg = 0;
    if (h == 0x101) g_m.a_reg = 0;
    RET(0);
}
static void h_Flush(void) { TR("Flush"); RET(0); }

/* Put runs the game's read callback, as the firmware does: it is the game's
 * file layer (and its end-of-file flag) that the rest of the game waits on. */
static int32_t run_read_cb(uint32_t cb, uint32_t data, uint32_t n, uint32_t arg) {
    uint32_t ra = psp_cpu.r[PSP_REG_RA];
    psp_cpu.r[PSP_REG_A0] = data;
    psp_cpu.r[PSP_REG_A1] = n;
    psp_cpu.r[PSP_REG_A2] = arg;
    psp_call_from_host(cb);
    int32_t r = (int32_t)psp_cpu.r[PSP_REG_V0];
    psp_cpu.r[PSP_REG_RA] = ra;
    return r;
}

static void h_RbPut(void) {
    TR("RbPut");
    mpeg_ctx *m = &g_m;
    uint32_t rb = psp_arg(0), num = psp_arg(1);
    uint32_t cap = psp_read32(rb), data = psp_read32(rb + 20);
    uint32_t cb = psp_read32(rb + 24), arg = psp_read32(rb + 28);
    uint32_t fr = rb_free();
    uint32_t n = num < fr ? num : fr, total = 0;
    while (n && cb) {
        uint32_t wpos = m->written % cap, chunk = n < cap - wpos ? n : cap - wpos;
        int32_t r = run_read_cb(cb, data + wpos * PACKET, chunk, arg);
        if (r < 0) { if (!total) { RET((uint32_t)r); return; } break; }
        if (r > (int32_t)chunk) r = (int32_t)chunk;
        m->written += (uint32_t)r; total += (uint32_t)r; n -= (uint32_t)r;
        if ((uint32_t)r < chunk) break;
    }
    rb_sync();
    RET(total);
}
static void h_RbAvailable(void) {
    static int n;
    if (++n < 40 || n % 2000 == 0) TR("RbAvailable");
    uint32_t v = rb_free();
    /* A player polls this while the threads it feeds wait for the CPU; with one
     * cooperative CPU that wait never ends unless the poll lets them run. */
    psp_threadman_yield();
    if (g_trace > 0 && (n < 40 || n % 2000 == 0)) fprintf(stderr, "mpeg:   -> %08x (call %d)\n", v, n);
    psp_ret(v);
}

/* ---- access units ---------------------------------------------------------- */
static void h_MallocAvcEsBuf(void) {
    TR("MallocAvcEsBuf");
    if (!g_m.es_buf) g_m.es_buf = psp_sysmem_alloc(0x1000, 0);
    RET(g_m.es_buf);
}
static void h_FreeAvcEsBuf(void) { TR("FreeAvcEsBuf"); RET(0); }
static void h_QueryAtracEsSize(void) {
    TR("QueryAtracEsSize");
    if (psp_arg(1)) psp_write32(psp_arg(1), 2112);
    if (psp_arg(2)) psp_write32(psp_arg(2), 8192);
    RET(0);
}

static void h_InitAu(void) {
    TR("InitAu");
    uint32_t au = psp_arg(2);
    if (au) {
        psp_write32(au + 0, 0xFFFFFFFFu); psp_write32(au + 4, 0xFFFFFFFFu);
        psp_write32(au + 8, 0xFFFFFFFFu); psp_write32(au + 12, 0xFFFFFFFFu);
        psp_write32(au + 16, psp_arg(1));
        psp_write32(au + 20, 0);
    }
    RET(0);
}

static void put_au(uint32_t au, int64_t pts, uint32_t size) {
    if (!au) return;
    psp_write32(au + 0, (uint32_t)((uint64_t)pts >> 32));
    psp_write32(au + 4, (uint32_t)pts);
    psp_write32(au + 8, (uint32_t)((uint64_t)pts >> 32));
    psp_write32(au + 12, (uint32_t)pts);
    psp_write32(au + 20, size);
}

static void h_GetAvcAu(void) {
    TR("GetAvcAu");
    mpeg_ctx *m = &g_m;
    uint32_t au = psp_arg(2), unk = psp_arg(3);
    if (!m->movie || m->v_eof) { RET(E_NO_DATA); return; }
    if (!m->v_have) {
        if (!g_prov->next_video(m->movie, &m->v_pts, &m->v_size, &m->v_end)) { m->v_eof = 1; rb_sync(); RET(E_NO_DATA); return; }
        m->v_have = 1;
    }
    if ((uint64_t)m->written * PACKET < m->v_end && m->written < m->total_packets) { RET(E_NO_DATA); return; }
    put_au(au, m->v_pts, m->v_size);
    if (unk) psp_write32(unk, 0);
    m->v_have = 0;
    m->v_done = m->v_end;
    rb_sync();
    RET(0);
}

static void h_GetAtracAu(void) {
    TR("GetAtracAu");
    mpeg_ctx *m = &g_m;
    uint32_t au = psp_arg(2), unk = psp_arg(3);
    if (!m->movie || m->a_eof) { RET(E_NO_DATA); return; }
    if (!m->a_have) {
        if (!g_prov->next_audio(m->movie, &m->a_pts, &m->a_size, &m->a_end)) { m->a_eof = 1; rb_sync(); RET(E_NO_DATA); return; }
        m->a_have = 1;
    }
    if ((uint64_t)m->written * PACKET < m->a_end && m->written < m->total_packets) { RET(E_NO_DATA); return; }
    put_au(au, m->a_pts, m->a_size);
    if (unk) psp_write32(unk, 0);
    m->a_have = 0;
    m->a_done = m->a_end;
    rb_sync();
    RET(0);
}

static void h_AtracDecode(void) {
    TR("AtracDecode");
    mpeg_ctx *m = &g_m;
    uint32_t buf = psp_arg(2);
    int16_t *pcm = (int16_t *)psp_mem_ptr(buf, 8192);
    if (!m->movie || !pcm) { RET(0); return; }
    memset(pcm, 0, 8192);
    int n = g_prov->decode_audio(m->movie, pcm, 2048);
    if (g_trace > 0) {
        int pk = 0;
        for (int i = 0; i < n * 2; i++) { int v = pcm[i] < 0 ? -pcm[i] : pcm[i]; if (v > pk) pk = v; }
        fprintf(stderr, "mpeg:   atrac frames=%d peak=%d\n", n, pk);
    }
    RET(0);
}

/* ---- video ------------------------------------------------------------------ */
static void h_DecodeMode(void) {
    TR("AvcDecodeMode");
    uint32_t mode = psp_arg(1);
    if (mode) g_m.pix = (int)psp_read32(mode + 4);
    RET(0);
}
static void h_QueryYCbCrSize(void) {
    TR("AvcQueryYCbCrSize");
    uint32_t w = psp_arg(2), h = psp_arg(3), out = psp_arg(4);
    uint32_t sz = ((w + 15) & ~15u) * ((h + 15) & ~15u) * 3 / 2;
    if (out) psp_write32(out, sz);
    RET(0);
}
static void h_InitYCbCr(void) { TR("AvcInitYCbCr"); RET(0); }

static void h_DecodeYCbCr(void) {
    TR("AvcDecodeYCbCr");
    mpeg_ctx *m = &g_m;
    uint32_t init = psp_arg(3);
    int got = 0;
    if (m->movie) {
        int w = MAX_W, h = MAX_H;
        got = g_prov->decode_video(m->movie, m->rgba, &w, &h);
        if (got) { m->w = w; m->h = h; m->frame_ok = 1; m->frames++; }
        if (g_trace > 0) {
            uint64_t sum = 0;
            for (int i = 0; got && i < w * h * 4; i += 61) sum += m->rgba[i];
            fprintf(stderr, "mpeg:   frame %d got=%d %dx%d mean=%u\n", m->frames, got, w, h, got ? (unsigned)(sum / (((unsigned)w * h * 4) / 61 + 1)) : 0);
        }
    }
    if (init) psp_write32(init, got ? 1 : 0);
    RET(0);
}
static void h_DecodeStopYCbCr(void) {
    TR("AvcDecodeStopYCbCr");
    if (psp_arg(2)) psp_write32(psp_arg(2), 0);
    RET(0);
}
static void h_DecodeFlush(void) { TR("AvcDecodeFlush"); RET(0); }

/* (mpeg, detail*): result, frame status, width, height. The game hands the
 * last two to sceMpegAvcCsc as the range to convert. */
static void h_DecodeDetail(void) {
    TR("AvcDecodeDetail");
    uint32_t d = psp_arg(1);
    if (d) {
        psp_write32(d + 0, g_m.frame_ok ? 1 : 0);
        psp_write32(d + 4, g_m.frame_ok ? 1 : 0);
        psp_write32(d + 8, (uint32_t)(g_m.w ? g_m.w : MAX_W));
        psp_write32(d + 12, (uint32_t)(g_m.h ? g_m.h : MAX_H));
    }
    RET(0);
}

static void put_px(uint32_t addr, int pix, int r, int g, int b) {
    switch (pix) {
    case 0: psp_write16(addr, (uint16_t)((r >> 3) | (g >> 2) << 5 | (b >> 3) << 11)); break;
    case 1: psp_write16(addr, (uint16_t)((r >> 3) | (g >> 3) << 5 | (b >> 3) << 10 | 0x8000)); break;
    case 2: psp_write16(addr, (uint16_t)((r >> 4) | (g >> 4) << 4 | (b >> 4) << 8 | 0xF000)); break;
    default: psp_write32(addr, (uint32_t)r | (uint32_t)g << 8 | (uint32_t)b << 16 | 0xFF000000u); break;
    }
}

/* (mpeg, source, range*, frameWidth, dest): the decoded frame, converted. */
static void h_Csc(void) {
    TR("AvcCsc");
    mpeg_ctx *m = &g_m;
    uint32_t range = psp_arg(2), stride = psp_arg(3), dest = psp_arg(4);
    if (!m->frame_ok || !dest) { RET(0); return; }
    int x0 = 0, y0 = 0, rw = m->w, rh = m->h;
    if (g_trace > 0 && range) fprintf(stderr, "mpeg:   range %08x %08x %08x %08x\n", psp_read32(range), psp_read32(range + 4), psp_read32(range + 8), psp_read32(range + 12));
    if (range) {
        x0 = (int)psp_read32(range); y0 = (int)psp_read32(range + 4);
        rw = (int)psp_read32(range + 8); rh = (int)psp_read32(range + 12);
        if (rw <= 0 || rh <= 0 || rw > m->w || rh > m->h) { x0 = y0 = 0; rw = m->w; rh = m->h; }
        if (x0 < 0 || y0 < 0) x0 = y0 = 0;
    }
    int bpp = m->pix == 3 ? 4 : 2;
    for (int y = 0; y < rh && y0 + y < m->h; y++)
        for (int x = 0; x < rw && x0 + x < m->w; x++) {
            const uint8_t *s = m->rgba + ((size_t)(y0 + y) * m->w + x0 + x) * 4;
            put_px(dest + ((uint32_t)y * stride + (uint32_t)x) * (uint32_t)bpp, m->pix, s[0], s[1], s[2]);
        }
    psp_render_vram_write(dest, stride, m->pix, rw, rh);
    if (g_trace > 0) {
        int nz = 0;
        for (int y = 0; y < rh; y += 2) for (int x = 0; x < rw; x += 2)
            if (psp_read32(dest + ((uint32_t)y * stride + (uint32_t)x) * (uint32_t)bpp) & 0xFFFFFF) nz++;
        fprintf(stderr, "mpeg:   csc range %d,%d %dx%d stride %u nonblack=%d pix=%d\n", x0, y0, rw, rh, stride, nz, m->pix);
    }
    RET(0);
}

static void h_ok(void) { TR("ok"); RET(0); }

void psp_mpeg_register(void) {
    memset(&g_m, 0, sizeof g_m);
#define R(nid, name, fn) psp_hle_register(nid, "sceMpeg", name, fn)
    R(0x682A619B, "sceMpegInit", h_ok);
    R(0x874624D6, "sceMpegFinish", h_ok);
    R(0xC132E22F, "sceMpegQueryMemSize", h_QueryMemSize);
    R(0xD8C5F121, "sceMpegCreate", h_Create);
    R(0x606A4649, "sceMpegDelete", h_Delete);
    R(0xD7A29F46, "sceMpegRingbufferQueryMemSize", h_RbQueryMemSize);
    R(0x37295ED8, "sceMpegRingbufferConstruct", h_RbConstruct);
    R(0x13407F13, "sceMpegRingbufferDestruct", h_RbDestruct);
    R(0xB240A59E, "sceMpegRingbufferPut", h_RbPut);
    R(0xB5F6DC87, "sceMpegRingbufferAvailableSize", h_RbAvailable);
    R(0x21FF80E4, "sceMpegQueryStreamOffset", h_QueryStreamOffset);
    R(0x611E9E11, "sceMpegQueryStreamSize", h_QueryStreamSize);
    R(0x42560F23, "sceMpegRegistStream", h_RegistStream);
    R(0x591A4AA2, "sceMpegUnRegistStream", h_UnRegistStream);
    R(0x707B7629, "sceMpegFlushAllStream", h_Flush);
    R(0xA780CF7E, "sceMpegMallocAvcEsBuf", h_MallocAvcEsBuf);
    R(0xCEB870B1, "sceMpegFreeAvcEsBuf", h_FreeAvcEsBuf);
    R(0xF8DCB679, "sceMpegQueryAtracEsSize", h_QueryAtracEsSize);
    R(0x167AFD9E, "sceMpegInitAu", h_InitAu);
    R(0xFE246728, "sceMpegGetAvcAu", h_GetAvcAu);
    R(0xE1CE83A7, "sceMpegGetAtracAu", h_GetAtracAu);
    R(0x800C44DF, "sceMpegAtracDecode", h_AtracDecode);
    R(0xA11C7026, "sceMpegAvcDecodeMode", h_DecodeMode);
    R(0x211A057C, "sceMpegAvcQueryYCbCrSize", h_QueryYCbCrSize);
    R(0x67179B1B, "sceMpegAvcInitYCbCr", h_InitYCbCr);
    R(0xF0EB1125, "sceMpegAvcDecodeYCbCr", h_DecodeYCbCr);
    R(0xF2930C9C, "sceMpegAvcDecodeStopYCbCr", h_DecodeStopYCbCr);
    R(0x4571CC64, "sceMpegAvcDecodeFlush", h_DecodeFlush);
    R(0x0F6C18D7, "sceMpegAvcDecodeDetail", h_DecodeDetail);
    R(0x31BD0272, "sceMpegAvcCsc", h_Csc);
#undef R
}
