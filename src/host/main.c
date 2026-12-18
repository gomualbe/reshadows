/* ReShadows -- host for Tenchu: Shadow Assassins (ULES01237) recompiled.
 *
 *   reshadows <path\to\BOOT.BIN> [disc root]
 *
 * The disc root is the folder holding the extracted UMD (PSP_GAME/...),
 * which is where the game's disc0:/ paths resolve. */
#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>
#include <psprecomp/hle.h>
#include <psprecomp/module.h>
#include <psprecomp/window.h>
#include <psprecomp/ctors.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void psp_recomp_register(void);

/* BOOT.BIN (ULES01237) is relocated ahead of time by `allegrexrecomp relocate`
 * to the standard user base; the result is a flat image (text, data, bss). */
#define RS_BASE        0x08804000u
#define RS_ENTRY_OFF   0x001E8B14u   /* module_start */
#define RS_MODINFO_OFF 0x0038EE8Cu   /* SceModuleInfo */
#define RS_TEXT_END    0x0038E428u   /* end of .text proper */
#define RS_IMAGE_SIZE  0x00469230u

static int load_image(const char *path, psp_module *m) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    static unsigned char buf[RS_IMAGE_SIZE];
    size_t n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    if (n != RS_IMAGE_SIZE) { fprintf(stderr, "%s: unexpected size %zu\n", path, n); return -1; }
    psp_mem_map_module(RS_BASE, RS_IMAGE_SIZE);
    if (psp_mem_write_block(RS_BASE, buf, RS_IMAGE_SIZE) != 0) return -1;
    memset(m, 0, sizeof *m);
    m->base = RS_BASE;
    m->image_end = RS_BASE + RS_IMAGE_SIZE;
    m->entry = RS_BASE + RS_ENTRY_OFF;
    m->gp = psp_read32(RS_BASE + RS_MODINFO_OFF + 32);
    uint32_t t; int count;
    if (psp_ctors_find(RS_BASE + 0x41C000u, RS_BASE + 0x41C680u, RS_BASE, RS_BASE + RS_TEXT_END, &t, &count) == 0) {
        m->ctors = t; m->nctors = count;
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: %s boot_reloc.elf [disc root]\n", argv[0]); return 2; }
    if (psp_mem_init() != 0) { fprintf(stderr, "memory init failed\n"); return 1; }
    psp_module m;
    if (load_image(argv[1], &m) != 0) { fprintf(stderr, "cannot load %s\n", argv[1]); return 1; }
    psp_cpu_reset();
    psp_hle_init();
    psp_io_set_root(argc > 2 ? argv[2] : ".");
    psp_recomp_register();
    if (psp_window_start("ReShadows", 0) != 0) { fprintf(stderr, "no window\n"); return 1; }
    fprintf(stderr, "ReShadows: base 0x%08X entry 0x%08X gp 0x%08X ctors %d\n", m.base, m.entry, m.gp, m.nctors);
    psp_module_start_args(&m, "disc0:/PSP_GAME/SYSDIR/EBOOT.BIN");
    while (!psp_window_closed()) psp_threadman_yield();
    fflush(stdout);
    _Exit(0);
}
