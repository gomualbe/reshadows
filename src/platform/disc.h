#pragma once
#include <stddef.h>
#include <stdint.h>

/* The player's disc image: .iso, .cso (CISO 1 and 2), .zso or .chd, told apart by what is in it. */
typedef struct disc disc;

typedef struct {
    char     path[256];     /* "/PSP_GAME/SYSDIR/BOOT.BIN" */
    uint64_t at;            /* where its bytes start on the disc */
    uint32_t size;
    int      is_dir;
} disc_entry;

disc *disc_open(const char *path);      /* NULL: cannot be read, or a kind that is not known */
void  disc_close(disc *d);
/* n bytes of the disc from `at`; 0 when all were read. */
int   disc_read(disc *d, uint64_t at, void *out, size_t n);
/* Every file and folder, a folder before what is in it. The number of entries, or -1 when this is no ISO 9660
 * disc or its folders cannot be read. *out is for free(). */
int   disc_list(disc *d, disc_entry **out);
