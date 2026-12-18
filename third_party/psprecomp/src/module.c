/* psprecomp -- loading and starting a recompiled module. See module.h. */

#include "psprecomp/module.h"
#include "psprecomp/mem.h"
#include "psprecomp/cpu.h"
#include "psprecomp/ctors.h"
#include "psprecomp/dispatch.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

int psp_module_load(const char *path, uint32_t span, psp_module *m) {
    memset(m, 0, sizeof *m);
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "psprecomp: cannot open %s\n", path); return -1; }
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    rewind(f);
    uint8_t *b = (n > 52) ? (uint8_t *)malloc((size_t)n) : NULL;
    if (!b || fread(b, 1, (size_t)n, f) != (size_t)n) {
        fclose(f); free(b);
        fprintf(stderr, "psprecomp: cannot read %s\n", path);
        return -1;
    }
    fclose(f);

    /* A decrypted PRX is an ELF with one PT_LOAD. Its p_paddr is not a
     * physical address: it holds the file offset of the module info. */
    const uint32_t phoff = rd32(b + 28);
    if (memcmp(b, "\x7F" "ELF", 4) != 0 || (size_t)phoff + 32 > (size_t)n) {
        free(b);
        fprintf(stderr, "psprecomp: %s is not a decrypted ELF module\n", path);
        return -1;
    }
    const uint8_t *ph = b + phoff;
    const uint32_t off = rd32(ph + 4), vaddr = rd32(ph + 8), paddr = rd32(ph + 12);
    const uint32_t filesz = rd32(ph + 16);
    if ((size_t)off + filesz > (size_t)n || filesz > span ||
        psp_mem_map_module(vaddr, span) != 0 ||
        psp_mem_write_block(vaddr, b + off, filesz) != 0) {
        free(b);
        fprintf(stderr, "psprecomp: cannot place %s at 0x%08X\n", path, vaddr);
        return -1;
    }

    m->base = vaddr;
    m->image_end = vaddr + filesz;
    /* Further PT_LOADs (e.g. .cplinit/.ctors/.bss in a second segment). */
    {
        const uint32_t phnum = (uint32_t)b[44] | ((uint32_t)b[45] << 8);
        const uint32_t phent = (uint32_t)b[42] | ((uint32_t)b[43] << 8);
        for (uint32_t i = 1; i < phnum; i++) {
            const uint8_t *p = b + phoff + i * phent;
            if ((size_t)(p - b) + 32 > (size_t)n || rd32(p) != 1) continue;
            const uint32_t o2 = rd32(p + 4), v2 = rd32(p + 8);
            const uint32_t fs2 = rd32(p + 16), ms2 = rd32(p + 20);
            if (v2 + ms2 > vaddr + span || (size_t)o2 + fs2 > (size_t)n ||
                psp_mem_write_block(v2, b + o2, fs2) != 0) {
                free(b);
                fprintf(stderr, "psprecomp: cannot place segment %u of %s\n", i, path);
                return -1;
            }
            if (v2 + fs2 > m->image_end) m->image_end = v2 + fs2;
        }
    }
    m->entry = rd32(b + 24);
    /* SceModuleInfo: u16 attr, u16 version, char name[28], then gp. */
    const uint32_t info = (paddr & 0x7FFFFFFFu) - off + vaddr;
    m->gp = psp_read32(info + 32);
    free(b);

    /* The constructor table and the constructors sit together at the end of
     * the image; a vtable elsewhere has the same shape, so only that region
     * is searched, and the entries must point into it too.
     * ponytail: right for WTF's modules (8 constructors just below .bss);
     * widen the window if another title keeps them elsewhere. */
    const uint32_t lo = m->image_end > vaddr + 0x10000u ? m->image_end - 0x10000u : vaddr;
    uint32_t t;
    int count;
    if (psp_ctors_find(lo, m->image_end, lo, m->image_end, &t, &count) == 0) {
        m->ctors = t;
        m->nctors = count;
    }
    return 0;
}

/* The loader's leftovers. $k0 is the thread pointer: libc reaches its
 * per-thread reent, and through it the heap, at *(k0 + 4). The stack is only
 * module_start's, which returns once it has started the game's threads.
 * ponytail: fixed addresses, proven on WTF; take them from sysmem if a title
 * minds. */
#define START_STACK 0x08F00000u
#define TCB_ADDR    0x08800000u
#define REENT_ADDR  0x08800100u

#define ARGS_ADDR   0x08800200u

uint32_t psp_module_start(const psp_module *m) {
    return psp_module_start_args(m, NULL);
}

/* The firmware starts a module with (args, argp) = the length and address of
 * its own path, NUL included; titles that walk argv need it. */
uint32_t psp_module_start_args(const psp_module *m, const char *path) {
    uint32_t args = 0, argp = 0;
    if (path) {
        args = (uint32_t)strlen(path) + 1;
        argp = ARGS_ADDR;
        psp_mem_write_block(argp, path, args);
    }
    psp_cpu.r[PSP_REG_GP] = m->gp;
    psp_cpu.r[PSP_REG_SP] = START_STACK;
    psp_cpu.r[PSP_REG_A0] = args;
    psp_cpu.r[PSP_REG_A1] = argp;
    psp_cpu.r[26] = TCB_ADDR;                   /* $k0 */
    psp_write32(TCB_ADDR + 4, REENT_ADDR);
    if (m->ctors) psp_ctors_run(m->ctors);
    /* The constructors are guest code too and leave the argument registers
     * (and $sp) clobbered: set the entry's arguments only now. */
    psp_cpu.r[PSP_REG_GP] = m->gp;
    psp_cpu.r[PSP_REG_SP] = START_STACK;
    psp_cpu.r[PSP_REG_A0] = args;
    psp_cpu.r[PSP_REG_A1] = argp;
    psp_call_from_host(m->entry);
    return psp_cpu.r[PSP_REG_V0];
}
