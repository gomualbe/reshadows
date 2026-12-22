/* ReShadows — preparing the game from the player's own UMD image.
 *
 * Everything happens in this process: the ISO's files are copied to
 * <data>/disc, and BOOT.BIN (plaintext on this disc) is relocated to the
 * address the recompiled code was built for and written as boot_reloc.elf.
 * The disc is identified by UMD_DATA.BIN, so a different region or game is
 * refused before anything is written. */

#include "prepare.h"
#include "game.h"

#include "container.h"   /* psprecomp's ISO9660 and PRX helpers */

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RS_DISC_ID  "ULES-01237"
#define RS_RELOC_AT 0x08804000u

static SDL_AtomicInt g_pct = { -1 };
int rs_prepare_progress(void) { return SDL_GetAtomicInt(&g_pct); }

static int g_print;
void rs_prepare_print_progress(int on) { g_print = on; }

static void set_pct(int pct) {
    if (SDL_SetAtomicInt(&g_pct, pct) == pct || !g_print) return;
    printf("progress %.2f Copying the game's files\n", pct / 100.0);
    fflush(stdout);
}

static int wrong(char *err, size_t n, const char *msg) {
    SDL_snprintf(err, n, "%s", msg);
    return RS_PREPARE_WRONG_FILE;
}

static int fail(char *err, size_t n, const char *msg) {
    SDL_snprintf(err, n, "%s", msg);
    return -1;
}

static int copy_extent(FILE *iso, const iso_entry *e, const char *dst, uint64_t *done, uint64_t total) {
    SDL_PathInfo info;
    if (SDL_GetPathInfo(dst, &info) && info.size == e->size) { *done += e->size; return 0; }
    FILE *o = fopen(dst, "wb");
    if (!o) return -1;
    if (fseek(iso, (long)e->lba * ISO_SECTOR, SEEK_SET) != 0) { fclose(o); return -1; }
    static unsigned char buf[1 << 20];
    uint32_t left = e->size;
    while (left) {
        size_t want = left < sizeof buf ? left : sizeof buf;
        size_t got = fread(buf, 1, want, iso);
        if (got != want || fwrite(buf, 1, got, o) != got) { fclose(o); return -1; }
        left -= (uint32_t)got;
        *done += got;
        set_pct((int)(*done * 95 / (total ? total : 1)));
    }
    return fclose(o) == 0 ? 0 : -1;
}

int rs_prepare(const char *iso_path, const char *data, char *err, size_t errn) {
    set_pct(0);
    FILE *iso = fopen(iso_path, "rb");
    if (!iso) return fail(err, errn, "Impossibile aprire il file ISO.");

    int n = iso_list(iso, NULL, 0);
    if (n <= 0) { fclose(iso); return wrong(err, errn, "Il file non è un'immagine ISO valida."); }
    iso_entry *ents = calloc((size_t)n, sizeof *ents);
    if (!ents) { fclose(iso); return fail(err, errn, "Memoria insufficiente."); }
    n = iso_list(iso, ents, n);

    /* Identify the disc before writing anything. */
    int ok_id = 0;
    uint64_t total = 0;
    for (int i = 0; i < n; i++) {
        if (ents[i].is_dir) continue;
        total += ents[i].size;
        if (!SDL_strcasecmp(ents[i].path, "/UMD_DATA.BIN") && ents[i].size >= 10) {
            char id[11] = {0};
            if (fseek(iso, (long)ents[i].lba * ISO_SECTOR, SEEK_SET) == 0 && fread(id, 1, 10, iso) == 10)
                ok_id = !strcmp(id, RS_DISC_ID);
        }
    }
    if (!ok_id) {
        free(ents); fclose(iso);
        return wrong(err, errn, "Questa non è Tenchu: Shadow Assassins europea (ULES01237).");
    }

    char path[1400];
    SDL_snprintf(path, sizeof path, "%s/disc", data);
    SDL_CreateDirectory(path);
    uint64_t done = 0;
    for (int i = 0; i < n; i++) {
        SDL_snprintf(path, sizeof path, "%s/disc%s", data, ents[i].path);
        if (ents[i].is_dir) { SDL_CreateDirectory(path); continue; }
        char *slash = strrchr(path, '/');
        if (slash) { *slash = 0; SDL_CreateDirectory(path); *slash = '/'; }
        if (copy_extent(iso, &ents[i], path, &done, total) != 0) {
            free(ents); fclose(iso);
            return fail(err, errn, "Scrittura dei file del gioco non riuscita (spazio su disco?).");
        }
    }
    free(ents);
    fclose(iso);

    /* BOOT.BIN -> boot_reloc.elf */
    SDL_snprintf(path, sizeof path, "%s/disc/PSP_GAME/SYSDIR/BOOT.BIN", data);
    psp_blob b = {0};
    if (psp_blob_read(path, &b) != 0) return wrong(err, errn, "BOOT.BIN mancante nell'immagine.");
    elf_info e;
    uint8_t *img = NULL;
    size_t img_sz = 0;
    if (b.size < 4 || memcmp(b.data, "\x7F" "ELF", 4) != 0 || elf_parse(b.data, b.size, &e) != 0 ||
        prx_relocate(b.data, b.size, &e, RS_RELOC_AT, &img, &img_sz) != 0) {
        psp_blob_free(&b);
        return wrong(err, errn, "BOOT.BIN non riconosciuto.");
    }
    psp_blob_free(&b);
    SDL_snprintf(path, sizeof path, "%s/boot_reloc.elf", data);
    const bool wrote = SDL_SaveFile(path, img, img_sz);
    free(img);
    if (!wrote) return fail(err, errn, "Scrittura di boot_reloc.elf non riuscita.");
    if (!rs_game_available(data)) return wrong(err, errn, "Versione del gioco diversa da quella supportata.");
    set_pct(100);
    return 0;
}
