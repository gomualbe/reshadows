/* psprecomp — sceUtilitySavedata, persisted to a host folder.
 *
 * A save is a directory <root>/<gameName><saveName>/ holding the game's data
 * file under its own name, plus the icon and picture files the dialog would
 * have written and a PARAM.TXT with the titles a save browser shows. Data is
 * stored as the game hands it over: the PSP's own save encryption is a
 * property of the memory stick, not of the game, so nothing is lost.
 *
 * The parameter block layout is the public SceUtilitySavedataParam. Only the
 * modes a game can tell apart by result are distinguished; the dialog modes
 * finish at once, choosing the first matching save as a player would. */

#include "psprecomp/hle.h"
#include "psprecomp/cpu.h"
#include "psprecomp/mem.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#include <io.h>
#define mkdir_one(p) _mkdir(p)
#else
#include <dirent.h>
#define mkdir_one(p) mkdir((p), 0755)
#endif

#define SD_ERR_LOAD_NO_DATA   0x80110307u
#define SD_ERR_LOAD_BROKEN    0x80110308u
#define SD_ERR_SAVE_NO_SPACE  0x80110383u   /* unused: the host is never full */
#define SD_ERR_DELETE_NO_DATA 0x80110347u
#define SD_ERR_SIZES_NO_DATA  0x801103C7u
#define SD_ERR_RW_NO_DATA     0x80110328u
#define SD_ERR_BAD_PARAMS     0x80110308u

/* SceUtilitySavedataParam offsets */
enum {
    P_RESULT = 0x1C, P_MODE = 0x30, P_OVERWRITE = 0x38,
    P_GAME = 0x3C, P_SAVE = 0x4C, P_LIST = 0x60, P_FILE = 0x64,
    P_BUF = 0x74, P_BUFSIZE = 0x78, P_DATASIZE = 0x7C,
    P_SFO = 0x80,           /* title[0x80] savedataTitle[0x80] detail[0x400] parental u8 */
    P_ICON0 = 0x604, P_ICON1 = 0x614, P_PIC1 = 0x624, P_SND0 = 0x634,
    P_MSFREE = 0x650, P_MSDATA = 0x654, P_UTILDATA = 0x658,
};

static char g_root[1024];
void psp_savedata_set_root(const char *root) {
    snprintf(g_root, sizeof g_root, "%s", root ? root : "");
}

static int g_trace = -1;
#define SD_LOG(...) do { if (g_trace) fprintf(stderr, __VA_ARGS__); } while (0)

static void gstr(uint32_t at, char *out, size_t n) {
    size_t i = 0;
    for (; i + 1 < n; i++) {
        char c = (char)psp_read8(at + (uint32_t)i);
        if (!c) break;
        /* Names become path components: keep them to a safe alphabet. */
        out[i] = (c == '/' || c == '\\' || c == ':' || (unsigned char)c < 0x20) ? '_' : c;
    }
    out[i] = 0;
    if (strstr(out, "..")) for (char *q = out; *q; q++) if (*q == '.') *q = '_';
}

static void save_dir(char *out, size_t n, const char *game, const char *save) {
    snprintf(out, n, "%s/%s%s", g_root, game, save);
}

static void mkdirs(const char *path) {
    char tmp[1200];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/' || *p == '\\') { char c = *p; *p = 0; mkdir_one(tmp); *p = c; }
    }
    mkdir_one(tmp);
}

static long file_size(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 ? (long)st.st_size : -1;
}

static int dir_exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && (st.st_mode & S_IFDIR);
}

/* Is there any save of this game, whatever its name? A game that does not
 * name a save in a SIZES probe is asking just that. */
static int any_save(const char *game) {
    const size_t gl = strlen(game);
    if (gl == 0) return 0;          /* a nameless game would match "." and ".." */
    int found = 0;
    char pat[1200];
#ifdef _WIN32
    struct _finddata_t fd;
    snprintf(pat, sizeof pat, "%s/%s*", g_root, game);
    intptr_t h = _findfirst(pat, &fd);
    if (h == -1) return 0;
    do { if (fd.attrib & _A_SUBDIR) found = 1; } while (!found && _findnext(h, &fd) == 0);
    _findclose(h);
#else
    DIR *d = opendir(g_root);
    if (!d) return 0;
    struct dirent *e;
    while (!found && (e = readdir(d)) != NULL) {
        if (strncmp(e->d_name, game, gl) != 0) continue;
        snprintf(pat, sizeof pat, "%s/%s", g_root, e->d_name);
        found = dir_exists(pat);
    }
    closedir(d);
#endif
    (void)gl;
    return found;
}

/* Guest buffer <-> host file. */
static int write_file(const char *path, uint32_t buf, uint32_t size) {
    if (!buf || !size) return 0;
    const void *src = psp_mem_ptr(buf, size);
    if (!src) return -1;
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    const int ok = fwrite(src, 1, size, f) == size;
    fclose(f);
    return ok ? 0 : -1;
}
static long read_file(const char *path, uint32_t buf, uint32_t cap) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    long n = 0;
    if (buf && cap) {
        void *dst = psp_mem_ptr(buf, cap);
        if (dst) n = (long)fread(dst, 1, cap, f);
    }
    fclose(f);
    return n;
}

/* The four PNG/AT3 side files share one 16-byte {buf, bufSize, size, ?} record. */
static void side_write(const char *dir, const char *name, uint32_t rec) {
    char path[1300];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    write_file(path, psp_read32(rec), psp_read32(rec + 8));
}
static void side_read(const char *dir, const char *name, uint32_t rec) {
    char path[1300];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    const uint32_t buf = psp_read32(rec), cap = psp_read32(rec + 4);
    long n = buf ? read_file(path, buf, cap) : -1;
    psp_write32(rec + 8, n > 0 ? (uint32_t)n : 0);
}

/* PARAM.TXT: the three SFO strings, raw, then the parental level. */
static void sfo_write(const char *dir, uint32_t p) {
    char path[1300];
    snprintf(path, sizeof path, "%s/PARAM.BIN", dir);
    write_file(path, p + P_SFO, 0x584);
}
static void sfo_read(const char *dir, uint32_t p) {
    char path[1300];
    snprintf(path, sizeof path, "%s/PARAM.BIN", dir);
    read_file(path, p + P_SFO, 0x584);
}

/* Pick the save a list dialog would land on: the named one if it is set,
 * otherwise the first entry of the list that exists (load) or the first
 * entry at all (save). The choice is written back, as the dialog does. */
static int pick_save(uint32_t p, const char *game, char *save, size_t n, int must_exist) {
    gstr(p + P_SAVE, save, n);
    if (save[0] && strcmp(save, "<>") != 0) {
        char d[1200];
        save_dir(d, sizeof d, game, save);
        if (!must_exist || dir_exists(d)) return 1;
    }
    const uint32_t list = psp_read32(p + P_LIST);
    if (!list) return 0;
    for (int i = 0; i < 64; i++) {
        char cand[24];
        gstr(list + (uint32_t)i * 20, cand, sizeof cand);
        if (!cand[0]) break;
        char d[1200];
        save_dir(d, sizeof d, game, cand);
        if (!must_exist || dir_exists(d)) {
            snprintf(save, n, "%s", cand);
            for (int k = 0; k < 20; k++)
                psp_write8(p + P_SAVE + (uint32_t)k, (uint8_t)(k < (int)strlen(cand) ? cand[k] : 0));
            return 1;
        }
    }
    return 0;
}

static uint32_t do_load(uint32_t p, const char *game, int list) {
    char save[24], file[16], dir[1200], path[1300];
    if (!(list ? pick_save(p, game, save, sizeof save, 1) : (gstr(p + P_SAVE, save, sizeof save), 1)))
        return SD_ERR_LOAD_NO_DATA;
    gstr(p + P_FILE, file, sizeof file);
    save_dir(dir, sizeof dir, game, save);
    snprintf(path, sizeof path, "%s/%s", dir, file);
    const long n = read_file(path, psp_read32(p + P_BUF), psp_read32(p + P_BUFSIZE));
    SD_LOG("savedata: load %s -> %ld\n", path, n);
    if (n < 0) return SD_ERR_LOAD_NO_DATA;
    psp_write32(p + P_DATASIZE, (uint32_t)n);
    sfo_read(dir, p);
    side_read(dir, "ICON0.PNG", p + P_ICON0);
    side_read(dir, "ICON1.PMF", p + P_ICON1);
    side_read(dir, "PIC1.PNG", p + P_PIC1);
    side_read(dir, "SND0.AT3", p + P_SND0);
    return 0;
}

static uint32_t do_save(uint32_t p, const char *game, int list) {
    char save[24], file[16], dir[1200], path[1300];
    if (list) { if (!pick_save(p, game, save, sizeof save, 0)) return SD_ERR_BAD_PARAMS; }
    else gstr(p + P_SAVE, save, sizeof save);
    gstr(p + P_FILE, file, sizeof file);
    save_dir(dir, sizeof dir, game, save);
    mkdirs(dir);
    snprintf(path, sizeof path, "%s/%s", dir, file);
    const int r = write_file(path, psp_read32(p + P_BUF), psp_read32(p + P_DATASIZE));
    SD_LOG("savedata: save %s (%u bytes) -> %d\n", path, psp_read32(p + P_DATASIZE), r);
    sfo_write(dir, p);
    side_write(dir, "ICON0.PNG", p + P_ICON0);
    side_write(dir, "ICON1.PMF", p + P_ICON1);
    side_write(dir, "PIC1.PNG", p + P_PIC1);
    side_write(dir, "SND0.AT3", p + P_SND0);
    return r == 0 ? 0 : SD_ERR_BAD_PARAMS;
}

static uint32_t do_delete(uint32_t p, const char *game, int list) {
    char save[24], file[16], dir[1200], path[1300];
    if (!(list ? pick_save(p, game, save, sizeof save, 1) : (gstr(p + P_SAVE, save, sizeof save), 1)))
        return SD_ERR_DELETE_NO_DATA;
    save_dir(dir, sizeof dir, game, save);
    if (!dir_exists(dir)) return SD_ERR_DELETE_NO_DATA;
    gstr(p + P_FILE, file, sizeof file);
    static const char *const side[] = { "PARAM.BIN", "ICON0.PNG", "ICON1.PMF", "PIC1.PNG", "SND0.AT3" };
    if (file[0]) { snprintf(path, sizeof path, "%s/%s", dir, file); remove(path); }
    for (int i = 0; i < 5; i++) { snprintf(path, sizeof path, "%s/%s", dir, side[i]); remove(path); }
    SD_LOG("savedata: delete %s\n", dir);
    return 0;
}

/* SIZES: free space (plenty), the size of an existing save, and the space a
 * new one needs. Sizes are in 32 KB clusters, as the memory stick counts. */
static void kb_str(uint32_t at, uint32_t kb) {
    char s[8];
    if (kb >= 1024 * 1024) snprintf(s, sizeof s, "%u GB", kb / (1024 * 1024));
    else if (kb >= 1024) snprintf(s, sizeof s, "%u MB", kb / 1024);
    else snprintf(s, sizeof s, "%u KB", kb);
    for (int i = 0; i < 8; i++) psp_write8(at + (uint32_t)i, (uint8_t)(i < (int)strlen(s) ? s[i] : 0));
}
static uint32_t do_sizes(uint32_t p, const char *game) {
    uint32_t r = 0;
    const uint32_t fr = psp_read32(p + P_MSFREE);
    if (fr) {
        psp_write32(fr, 32768);                 /* cluster size */
        psp_write32(fr + 4, 32768);             /* free clusters: 1 GB */
        psp_write32(fr + 8, 1024 * 1024);       /* free KB */
        kb_str(fr + 12, 1024 * 1024);
    }
    const uint32_t md = psp_read32(p + P_MSDATA);
    if (md) {
        char g[16], s[24], dir[1200];
        gstr(md, g, sizeof g);
        gstr(md + 16, s, sizeof s);
        if (!g[0]) snprintf(g, sizeof g, "%s", game);
        save_dir(dir, sizeof dir, g, s);
        if (dir_exists(dir)) {
            char path[1300], file[16];
            gstr(p + P_FILE, file, sizeof file);
            snprintf(path, sizeof path, "%s/%s", dir, file);
            long sz = file_size(path);
            const uint32_t kb = (uint32_t)((sz > 0 ? sz : 0) + 1023) / 1024 + 1;
            psp_write32(md + 36, (kb + 31) / 32);
            psp_write32(md + 40, kb);
            kb_str(md + 44, kb);
        } else {
            psp_write32(md + 36, 0);
            psp_write32(md + 40, 0);
            r = SD_ERR_SIZES_NO_DATA;
        }
    }
    if (!md) {
        /* No query block: the answer is about the save the params name. */
        char s[24], dir[1200];
        gstr(p + P_SAVE, s, sizeof s);
        save_dir(dir, sizeof dir, game, s);
        if (!(s[0] ? dir_exists(dir) : any_save(game))) r = SD_ERR_SIZES_NO_DATA;
    }
    const uint32_t ud = psp_read32(p + P_UTILDATA);
    if (ud) {
        const uint32_t kb = (psp_read32(p + P_DATASIZE) + 1023) / 1024 + 96;   /* data + icons + sfo */
        psp_write32(ud, (kb + 31) / 32);
        psp_write32(ud + 4, kb);
        kb_str(ud + 8, kb);
        psp_write32(ud + 16, (kb + 31) / 32 * 32);
        kb_str(ud + 20, (kb + 31) / 32 * 32);
    }
    return r;
}

uint32_t psp_savedata_exec(uint32_t p) {
    if (g_trace < 0) g_trace = getenv("PSPRECOMP_TRACE_SAVE") != NULL;
    if (!g_root[0]) snprintf(g_root, sizeof g_root, "savedata");
    char game[16];
    gstr(p + P_GAME, game, sizeof game);
    const uint32_t mode = psp_read32(p + P_MODE);
    uint32_t r;
    switch (mode) {
    case 0: case 2: case 15: case 16: r = do_load(p, game, 0); break;   /* AUTOLOAD LOAD READ* */
    case 4:                           r = do_load(p, game, 1); break;   /* LISTLOAD */
    case 1: case 3: case 13: case 14:
    case 17: case 18:                 r = do_save(p, game, 0); break;   /* AUTOSAVE SAVE MAKE* WRITE* */
    case 5:                           r = do_save(p, game, 1); break;   /* LISTSAVE */
    case 6:                           r = do_delete(p, game, 1); break; /* LISTDELETE */
    case 7: case 9: case 10: case 21: r = do_delete(p, game, 0); break;
    case 8:                           r = do_sizes(p, game); break;
    default:                          r = 0; break;
    }
    SD_LOG("savedata: mode %u game %s save %.20s msData %08X -> 0x%08X\n", mode, game,
           (const char *)psp_mem_ptr(p + P_SAVE, 20), psp_read32(p + P_MSDATA), r);
    return r;
}
