/* The way into the game's library, and what the compiler may call without a C library. Built on the player's PC
 * together with the C made from their copy (src/platform/build.c). */
#include <stddef.h>
#undef memcpy      /* our string.h makes them the compiler's own */
#undef memmove
#undef memset

#ifdef _WIN32
#  define EXPORT __declspec(dllexport)
int DllMainCRTStartup(void *module, unsigned reason, void *reserved) { (void)module; (void)reason; (void)reserved; return 1; }
#else
#  define EXPORT __attribute__((visibility("default")))
#endif

void psp_recomp_register(void);
EXPORT void rs_module_register(void) { psp_recomp_register(); }

#if defined(__x86_64__)
void *memcpy(void *d, const void *s, size_t n) {
    void *r = d;
    __asm__ volatile("rep movsb" : "+D"(d), "+S"(s), "+c"(n) : : "memory");
    return r;
}
void *memset(void *d, int c, size_t n) {
    void *r = d;
    __asm__ volatile("rep stosb" : "+D"(d), "+c"(n) : "a"(c) : "memory");
    return r;
}
#else
void *memcpy(void *d, const void *s, size_t n) { for (size_t i = 0; i < n; i++) ((volatile char *)d)[i] = ((const char *)s)[i]; return d; }
void *memset(void *d, int c, size_t n) { for (size_t i = 0; i < n; i++) ((volatile char *)d)[i] = (char)c; return d; }
#endif
void *memmove(void *d, const void *s, size_t n) {
    char *a = d; const char *b = s;
    if (a <= b || a >= b + n) return memcpy(d, s, n);
    while (n--) ((volatile char *)a)[n] = b[n];
    return d;
}
