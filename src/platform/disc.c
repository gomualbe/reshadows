/* ReShadows — reading the player's disc image, compressed or not.
 *
 * The compressed kinds are cut into blocks that are unpacked one at a time; the last one is kept, since the
 * files are read from start to end. Nothing here trusts the image: a damaged one gives an error. */

#include "disc.h"

#include <libchdr/chd.h>
#include <miniz.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SECTOR 2048

enum { PLAIN, CSO, ZSO, CHD };

struct disc {
    int       kind;
    FILE     *f;
    uint32_t  block;            /* bytes in an unpacked block */
    uint64_t  size;             /* bytes on the disc */
    uint8_t  *buf, *packed;
    int64_t   have;             /* the block in buf, or -1 */
    /* CSO, ZSO */
    uint32_t *index;
    uint32_t  blocks;
    size_t    room;             /* bytes in packed */
    int       version, align;
    /* CHD */
    chd_file *chd;
    uint32_t  unit, skip;       /* bytes a sector takes there, and those before its data (a CD's sync and header) */
};

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static int seek_to(FILE *f, uint64_t at) {
#ifdef _WIN32
    return _fseeki64(f, (long long)at, SEEK_SET);
#else
    return fseeko(f, (off_t)at, SEEK_SET);
#endif
}

/* One LZ4 block. Stops when `out` is full, because padding may follow. The bytes written, or -1. */
static int64_t lz4_block(const uint8_t *in, size_t in_n, uint8_t *out, size_t out_n) {
    size_t i = 0, o = 0;
    while (i < in_n && o < out_n) {
        const uint8_t token = in[i++];
        size_t n = token >> 4;
        uint8_t more = 255;
        if (n == 15) while (more == 255) { if (i >= in_n) return -1; more = in[i++]; n += more; }
        if (n > in_n - i || n > out_n - o) return -1;
        memcpy(out + o, in + i, n);
        i += n; o += n;
        if (o == out_n || i == in_n) break;     /* the last sequence is literals only */
        if (in_n - i < 2) return -1;
        const size_t back = in[i] | in[i + 1] << 8;
        i += 2;
        n = token & 15;
        more = 255;
        if (n == 15) while (more == 255) { if (i >= in_n) return -1; more = in[i++]; n += more; }
        n += 4;
        if (back == 0 || back > o || n > out_n - o) return -1;
        for (; n; n--, o++) out[o] = out[o - back];
    }
    return (int64_t)o;
}

/* Unpacks block b of a CSO or ZSO into buf. */
static int cso_block(disc *d, uint32_t b) {
    const uint32_t entry = d->index[b];
    const uint64_t from = (uint64_t)(entry & 0x7FFFFFFF) << d->align;
    const uint64_t to = (uint64_t)(d->index[b + 1] & 0x7FFFFFFF) << d->align;
    const uint64_t left = d->size - (uint64_t)b * d->block;
    const size_t want = left < d->block ? (size_t)left : d->block;
    const int mark = entry >> 31;
    if (to < from) return -1;
    /* version 2: the mark means LZ4, and a block that did not shrink is stored as it is */
    const int stored = d->version < 2 ? mark : to - from >= d->block;
    size_t n = stored ? want : (size_t)(to - from);
    if (n > d->room || seek_to(d->f, from) != 0) return -1;
    uint8_t *in = stored ? d->buf : d->packed;
    if (fread(in, 1, n, d->f) != n) return -1;
    if (stored) return 0;
    if (d->kind == ZSO || (d->version >= 2 && mark)) return lz4_block(in, n, d->buf, want) == (int64_t)want ? 0 : -1;
    return tinfl_decompress_mem_to_mem(d->buf, want, in, n, 0) == want ? 0 : -1;
}

static int cso_open(disc *d, const uint8_t h[24]) {
    d->kind = h[0] == 'Z' ? ZSO : CSO;
    d->size = le32(h + 8) | (uint64_t)le32(h + 12) << 32;
    d->block = le32(h + 16);
    d->version = h[20];
    d->align = h[21];
    /* a UMD holds 1.8 GB */
    if (d->version > 2 || d->align > 16 || d->block < SECTOR || d->block > 1 << 20 || d->size == 0 || d->size > 1ull << 33) return -1;
    d->blocks = (uint32_t)((d->size + d->block - 1) / d->block);
    const size_t n = (size_t)d->blocks + 1;
    uint8_t *raw = malloc(n * 4);
    d->index = malloc(n * sizeof *d->index);
    d->room = d->block + 4096 + ((size_t)1 << d->align);      /* some that grew, and the padding */
    d->packed = malloc(d->room);
    d->buf = malloc(d->block);
    int ok = raw && d->index && d->packed && d->buf && seek_to(d->f, 24) == 0 && fread(raw, 4, n, d->f) == n;
    for (size_t i = 0; ok && i < n; i++) d->index[i] = le32(raw + i * 4);
    free(raw);
    return ok ? 0 : -1;
}

/* Reads from CHD data as it is stored, without looking for sectors. */
static int chd_raw(disc *d, uint64_t at, uint8_t *out, size_t n) {
    while (n) {
        const int64_t b = (int64_t)(at / d->block);
        const size_t in = (size_t)(at % d->block), can = d->block - in, take = n < can ? n : can;
        if (b >= (int64_t)d->blocks) return -1;
        if (b != d->have) {
            d->have = -1;
            if (chd_read(d->chd, (uint32_t)b, d->buf) != CHDERR_NONE) return -1;
            d->have = b;
        }
        memcpy(out, d->buf + in, take);
        out += take; at += take; n -= take;
    }
    return 0;
}

static int chd_kind(disc *d, const char *path) {
    d->kind = CHD;
    if (chd_open(path, CHD_OPEN_READ, NULL, &d->chd) != CHDERR_NONE) return -1;
    const chd_header *h = chd_get_header(d->chd);
    d->block = h->hunkbytes;
    d->blocks = h->totalhunks;
    if (d->block == 0 || d->block > 1 << 24 || !(d->buf = malloc(d->block))) return -1;
    /* Made as a DVD, the sectors follow one another. Made as a CD, each has a frame of its own, with the data at its
     * start or behind the sync and header. The volume descriptor in sector 16 says which it is. */
    static const struct { uint32_t unit, skip; } ways[] = { { SECTOR, 0 }, { 2448, 0 }, { 2448, 16 }, { 2448, 24 } };
    for (size_t i = 0; i < sizeof ways / sizeof *ways; i++) {
        uint8_t id[6];
        if (chd_raw(d, 16ull * ways[i].unit + ways[i].skip, id, 6) == 0 && !memcmp(id + 1, "CD001", 5)) {
            d->unit = ways[i].unit;
            d->skip = ways[i].skip;
            d->size = h->logicalbytes / d->unit * SECTOR;
            return 0;
        }
    }
    return -1;
}

disc *disc_open(const char *path) {
    disc *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    d->have = -1;
    uint8_t h[24] = {0};
    int rc = -1;
    if ((d->f = fopen(path, "rb")) != NULL) {
        const size_t n = fread(h, 1, sizeof h, d->f);
        if (n == sizeof h && (!memcmp(h, "CISO", 4) || !memcmp(h, "ZISO", 4))) rc = cso_open(d, h);
        else if (n == sizeof h && !memcmp(h, "MComprHD", 8)) rc = chd_kind(d, path);
        else { d->kind = PLAIN; d->size = UINT64_MAX; rc = 0; }
    }
    if (rc != 0) { disc_close(d); return NULL; }
    return d;
}

void disc_close(disc *d) {
    if (!d) return;
    if (d->chd) chd_close(d->chd);
    if (d->f) fclose(d->f);
    free(d->index); free(d->packed); free(d->buf);
    free(d);
}

int disc_read(disc *d, uint64_t at, void *out, size_t n) {
    uint8_t *o = out;
    if (at > d->size || n > d->size - at) return -1;
    if (d->kind == PLAIN) return seek_to(d->f, at) == 0 && fread(o, 1, n, d->f) == n ? 0 : -1;
    while (n) {
        const uint32_t piece = d->kind == CHD ? SECTOR : d->block;
        const uint64_t b = at / piece;
        const size_t in = (size_t)(at % piece), can = piece - in, take = n < can ? n : can;
        if (d->kind == CHD) {
            if (chd_raw(d, b * d->unit + d->skip + in, o, take) != 0) return -1;
        } else {
            if ((int64_t)b != d->have) {
                d->have = -1;
                if (cso_block(d, (uint32_t)b) != 0) return -1;
                d->have = (int64_t)b;
            }
            memcpy(o, d->buf + in, take);
        }
        o += take; at += take; n -= take;
    }
    return 0;
}

/* ---------- ISO 9660 ---------- */

typedef struct { disc_entry *e; int n, room; } listing;

static int walk(disc *d, uint32_t lba, uint32_t size, const char *prefix, listing *l, int depth) {
    if (depth > 8 || size > 1 << 24) return -1;         /* ISO 9660 stops at 8, and a loop must stop too */
    size = (size + SECTOR - 1) / SECTOR * SECTOR;
    uint8_t *buf = malloc(size ? size : 1);
    int rc = buf && disc_read(d, (uint64_t)lba * SECTOR, buf, size) == 0 ? 0 : -1;
    for (uint32_t off = 0; rc == 0 && off < size;) {
        const uint8_t *r = buf + off;
        if (r[0] == 0) { off = (off / SECTOR + 1) * SECTOR; continue; }     /* records do not cross sectors */
        if (r[0] < 34 || r[0] > size - off || r[32] > r[0] - 33) { rc = -1; break; }
        off += r[0];
        if (r[32] == 1 && r[33] <= 1) continue;         /* the folder itself, and the one above */
        char name[224];
        memcpy(name, r + 33, r[32] < sizeof name ? r[32] : sizeof name - 1);
        name[r[32] < sizeof name ? r[32] : sizeof name - 1] = 0;
        name[strcspn(name, ";")] = 0;                   /* the version */
        /* it becomes a file on the player's disk: nothing that leads elsewhere */
        if (!name[0] || strpbrk(name, "/\\:") || !strcmp(name, ".") || !strcmp(name, "..")) { rc = -1; break; }
        if (l->n == l->room) {
            const int room = l->room ? l->room * 2 : 256;
            disc_entry *e = room <= 1 << 16 ? realloc(l->e, (size_t)room * sizeof *e) : NULL;
            if (!e) { rc = -1; break; }
            l->e = e;
            l->room = room;
        }
        disc_entry *e = &l->e[l->n];
        if (snprintf(e->path, sizeof e->path, "%s/%s", prefix, name) >= (int)sizeof e->path) { rc = -1; break; }
        e->at = (uint64_t)le32(r + 2) * SECTOR;
        e->size = le32(r + 10);
        e->is_dir = (r[25] & 2) != 0;
        l->n++;
        if (e->is_dir) {
            char path[sizeof e->path];                  /* l->e may move */
            memcpy(path, e->path, sizeof path);
            rc = walk(d, le32(r + 2), e->size, path, l, depth + 1);
        }
    }
    free(buf);
    return rc;
}

int disc_list(disc *d, disc_entry **out) {
    uint8_t pvd[SECTOR];
    listing l = {0};
    *out = NULL;
    if (disc_read(d, 16 * SECTOR, pvd, sizeof pvd) != 0 || memcmp(pvd + 1, "CD001", 5) != 0) return -1;
    if (walk(d, le32(pvd + 156 + 2), le32(pvd + 156 + 10), "", &l, 0) != 0) { free(l.e); return -1; }
    *out = l.e;
    return l.n;
}
