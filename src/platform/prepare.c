/* ReShadows — preparing the game from the player's own UMD image.
 *
 * Everything happens in this process: the ISO's files are copied to
 * <data>/disc, and BOOT.BIN (plaintext on this disc) is relocated to the
 * address the recompiled code was built for and written as boot_reloc.elf.
 * The disc is identified by UMD_DATA.BIN, so a different region or game is
 * refused before anything is written. Then build.c makes the game's code. */

#include "prepare.h"
#include "game.h"
#include "build.h"

#include "container.h"   /* psprecomp's ISO9660 and PRX helpers */

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RS_DISC_ID  "ULES-01237"
#define RS_RELOC_AT 0x08804000u

static SDL_AtomicInt g_pct = { -1 };
int rs_prepare_progress(void) { return SDL_GetAtomicInt(&g_pct); }

static SDL_AtomicInt g_building;
int rs_prepare_building(void) { return SDL_GetAtomicInt(&g_building); }

static int g_print;
void rs_prepare_print_progress(int on) { g_print = on; }

static void set_pct(int pct) {
    if (SDL_SetAtomicInt(&g_pct, pct) == pct || !g_print) return;
    printf("progress %.2f %s\n", pct / 100.0, rs_prepare_building() ? "Building the game for this PC"
                                              : pct ? "Copying the game's files" : "Checking your copy");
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
        set_pct((int)(*done * 50 / (total ? total : 1)));
    }
    return fclose(o) == 0 ? 0 : -1;
}

static int copy_game(const char *iso_path, const char *data, char *err, size_t errn) {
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
    if (!rs_game_files_available(data)) return wrong(err, errn, "Versione del gioco diversa da quella supportata.");
    return 0;
}

/* <data>/copy.txt: the size and time of the ISO that <data>/disc came from, written once the copy is whole. */
static void copy_mark_path(char *out, size_t n, const char *data) { SDL_snprintf(out, n, "%s/copy.txt", data); }

static int copy_key(const char *iso_path, char *out, size_t n) {
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(iso_path, &info)) return -1;
    SDL_snprintf(out, n, "%" SDL_PRIu64 " %" SDL_PRIs64 "\n", info.size, info.modify_time);
    return 0;
}

static int copied_already(const char *iso_path, const char *data) {
    char p[1400], key[64];
    SDL_snprintf(p, sizeof p, "%s/disc/PSP_GAME/SYSDIR/BOOT.BIN", data);
    if (!SDL_GetPathInfo(p, NULL) || !rs_game_files_available(data) || copy_key(iso_path, key, sizeof key) != 0) return 0;
    copy_mark_path(p, sizeof p, data);
    char *was = SDL_LoadFile(p, NULL);
    const int same = was && !strcmp(was, key);
    SDL_free(was);
    return same;
}

static int g_from;       /* where the build starts on the bar */
static void build_pct(int pct) { set_pct(g_from + (99 - g_from) * pct / 100); }

static SDL_EnumerationResult SDLCALL old_mark(void *u, const char *dir, const char *name) {
    (void)u;
    char p[1400];
    SDL_snprintf(p, sizeof p, "%s%s", dir, name);
    if (!SDL_strncmp(name, "prepared-", 9)) SDL_RemovePath(p);
    return SDL_ENUM_CONTINUE;
}

int rs_prepare(const char *iso_path, const char *data, char *err, size_t errn) {
    SDL_SetAtomicInt(&g_building, 0);
    set_pct(0);
    char path[1400], key[64];
    const int copy = iso_path && !copied_already(iso_path, data), build = !rs_code_available(data);
    SDL_EnumerateDirectory(data, old_mark, NULL);       /* gone while the work lasts */
    if (copy) {
        copy_mark_path(path, sizeof path, data);
        SDL_RemovePath(path);
        const int rc = copy_game(iso_path, data, err, errn);
        if (rc) return rc;
        if (copy_key(iso_path, key, sizeof key) == 0) SDL_SaveFile(path, key, strlen(key));
    } else if (!rs_game_files_available(data)) {
        return fail(err, errn, "Premi Gioca e scegli la tua ISO (ULES01237).");
    }
    if (build) {
        g_from = copy ? 50 : 0;
        SDL_SetAtomicInt(&g_building, 1);
        if (rs_code_build(data, build_pct, err, errn) != 0) return -1;
    }
    /* RecompLauncher's "done" file: it carries the version, so an update runs this again. */
    SDL_snprintf(path, sizeof path, "%s/prepared-%s", data, RS_VERSION);
    if (!SDL_SaveFile(path, "", 0)) return fail(err, errn, "Scrittura dei file del gioco non riuscita (spazio su disco?).");
    if (!copy && !build && g_print) {       /* RecompLauncher then starts the game without showing a setup window */
        g_print = 0;
        printf("progress 1 Already built\n");
        fflush(stdout);
    }
    set_pct(100);
    return 0;
}
