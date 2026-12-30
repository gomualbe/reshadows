/* Reads every file of each image given, as the launcher does. Prints "path size sum" lines for tests/disc_images.py,
 * or "unreadable". */
#include "../src/platform/disc.h"

#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv) {
    for (int a = 1; a < argc; a++) {
        disc *d = disc_open(argv[a]);
        disc_entry *e = NULL;
        const int n = d ? disc_list(d, &e) : -1;
        int bad = n < 0;
        for (int i = 0; i < n && !bad; i++) {
            if (e[i].is_dir) { printf("%s/\n", e[i].path); continue; }
            static unsigned char buf[7001];         /* not a multiple of anything */
            uint32_t sum = 2166136261u;             /* FNV-1a */
            for (uint32_t at = 0; at < e[i].size && !bad;) {
                const uint32_t k = e[i].size - at < sizeof buf ? e[i].size - at : (uint32_t)sizeof buf;
                bad = disc_read(d, e[i].at + at, buf, k) != 0;
                for (uint32_t j = 0; j < k; j++) sum = (sum ^ buf[j]) * 16777619u;
                at += k;
            }
            if (!bad) printf("%s %u %08x\n", e[i].path, e[i].size, sum);
        }
        printf(bad ? "unreadable\n" : "end\n");
        free(e);
        disc_close(d);
    }
    return 0;
}
