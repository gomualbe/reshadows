/* ReShadows -- making the game's code on the player's PC.
 *
 * No package holds the game's code. gamecode/ beside the program has psprecomp's recompiler, a small C compiler and the
 * headers: BOOT.BIN becomes C, the C becomes <data>/code/game-<id>.dll (.so, .dylib), and the rest is deleted. RS_CODE_ID
 * is a hash of everything that shapes the result, so an update makes it again only when it has to.
 *
 * Every program runs inside <data>/code/tmp and is given relative names only: the player's folder can have any name. */

#include "build.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

#if defined(_WIN32)
#  define EXE ".exe"
#  define LIB_EXT ".dll"
#elif defined(__APPLE__)
#  define EXE ""
#  define LIB_EXT ".dylib"
#else
#  define EXE ""
#  define LIB_EXT ".so"
#endif

#if defined(__APPLE__) && defined(__aarch64__)
#  define MAC_TARGET "--target=arm64-apple-macos11.0"
#elif defined(__APPLE__)
#  define MAC_TARGET "--target=x86_64-apple-macos11.0"
#endif

#define UNIT_FILES 16        /* generated files per compiler run: they share one big header */
#define MAX_UNITS 256
#define MAX_JOBS 32

static SDL_AtomicInt g_cancel;
void rs_code_cancel(void) { SDL_SetAtomicInt(&g_cancel, 1); }

static void lib_path(char *out, size_t n, const char *data) {
    SDL_snprintf(out, n, "%s/code/game-%s%s", data, RS_CODE_ID, LIB_EXT);
}

int rs_code_available(const char *data) {
    char p[1200];
    SDL_PathInfo info;
    lib_path(p, sizeof p, data);
    return SDL_GetPathInfo(p, &info) && info.type == SDL_PATHTYPE_FILE && info.size > 0;
}

rs_code_register_fn rs_code_load(const char *data) {
    char p[1200];
    lib_path(p, sizeof p, data);
    SDL_SharedObject *so = SDL_LoadObject(p);
    rs_code_register_fn fn = so ? (rs_code_register_fn)SDL_LoadFunction(so, "rs_module_register") : NULL;
    if (fn) return fn;
    fprintf(stderr, "code: %s\n", SDL_GetError());
    if (so) SDL_UnloadObject(so);
    SDL_RemovePath(p);
    return NULL;
}

/* ---- files ---- */

static SDL_EnumerationResult SDLCALL remove_entry(void *u, const char *dir, const char *name) {
    (void)u;
    char p[1400];
    SDL_PathInfo info;
    SDL_snprintf(p, sizeof p, "%s%s", dir, name);
    if (SDL_GetPathInfo(p, &info) && info.type == SDL_PATHTYPE_DIRECTORY) SDL_EnumerateDirectory(p, remove_entry, NULL);
    SDL_RemovePath(p);
    return SDL_ENUM_CONTINUE;
}
static void remove_tree(const char *dir) {
    SDL_EnumerateDirectory(dir, remove_entry, NULL);
    SDL_RemovePath(dir);
}

static SDL_EnumerationResult SDLCALL copy_entry(void *to, const char *dir, const char *name) {
    char from[1400], dst[1400];
    SDL_PathInfo info;
    SDL_snprintf(from, sizeof from, "%s%s", dir, name);
    SDL_snprintf(dst, sizeof dst, "%s/%s", (const char *)to, name);
    if (!SDL_GetPathInfo(from, &info)) return SDL_ENUM_FAILURE;
    if (info.type == SDL_PATHTYPE_DIRECTORY)
        return SDL_CreateDirectory(dst) && SDL_EnumerateDirectory(from, copy_entry, dst) ? SDL_ENUM_CONTINUE : SDL_ENUM_FAILURE;
    return SDL_CopyFile(from, dst) ? SDL_ENUM_CONTINUE : SDL_ENUM_FAILURE;
}

/* Older libraries; one in use on Windows stays until next time. */
static SDL_EnumerationResult SDLCALL remove_old(void *keep, const char *dir, const char *name) {
    char p[1400];
    SDL_snprintf(p, sizeof p, "%s%s", dir, name);
    if (!SDL_strncmp(name, "game-", 5) && SDL_strcmp(name, (const char *)keep)) SDL_RemovePath(p);
    return SDL_ENUM_CONTINUE;
}

/* ---- programs ---- */

typedef struct { SDL_Process *p; SDL_IOStream *log; char log_path[1300]; } job;

static int job_start(job *j, const char *const *args, const char *cwd, int id) {
    SDL_snprintf(j->log_path, sizeof j->log_path, "%s/%d.log", cwd, id);
    j->log = SDL_IOFromFile(j->log_path, "wb");
    SDL_PropertiesID pr = SDL_CreateProperties();
    SDL_SetPointerProperty(pr, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)args);
    SDL_SetStringProperty(pr, SDL_PROP_PROCESS_CREATE_WORKING_DIRECTORY_STRING, cwd);
    if (j->log) {
        SDL_SetNumberProperty(pr, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_REDIRECT);
        SDL_SetPointerProperty(pr, SDL_PROP_PROCESS_CREATE_STDOUT_POINTER, j->log);
        SDL_SetBooleanProperty(pr, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
    }
    j->p = SDL_CreateProcessWithProperties(pr);
    SDL_DestroyProperties(pr);
    if (j->p) return 0;
    fprintf(stderr, "code: cannot run %s: %s\n", args[0], SDL_GetError());
    if (j->log) SDL_CloseIO(j->log);
    j->log = NULL;
    return -1;
}

static void job_close(job *j, int failed) {
    SDL_DestroyProcess(j->p);
    j->p = NULL;
    if (j->log) SDL_CloseIO(j->log);
    j->log = NULL;
    if (!failed) return;
    size_t n = 0;
    char *t = (char *)SDL_LoadFile(j->log_path, &n);
    if (t) fprintf(stderr, "%.*s\n", (int)(n < 4000 ? n : 4000), t);
    SDL_free(t);
}

/* Run one program to its end. */
static int run(const char *const *args, const char *cwd) {
    job j = {0};
    int code = -1;
    if (job_start(&j, args, cwd, 0) != 0) return -1;
    while (!SDL_WaitProcess(j.p, false, &code)) {
        if (SDL_GetAtomicInt(&g_cancel)) { SDL_KillProcess(j.p, true); SDL_WaitProcess(j.p, true, NULL); code = -1; break; }
        SDL_Delay(10);
    }
    job_close(&j, code != 0 && !SDL_GetAtomicInt(&g_cancel));
    if (code) fprintf(stderr, "code: %s ended with %d\n", args[0], code);
    return code;
}

/* ---- the build ---- */

static const char *const CFLAGS[] = {
    "--no-default-config",
#if defined(_WIN32)
    "--target=x86_64-w64-windows-gnu", "-DPSP_IMPORT=__declspec(dllimport)", "-mno-stack-arg-probe",
    "-fasynchronous-unwind-tables",      /* a guest thread ends with longjmp, which on Windows walks these frames */
#else
    "-fPIC", "-DPSP_IMPORT=",
#endif
#if defined(__APPLE__)
    MAC_TARGET,
#endif
    "-O1", "-w", "-ffreestanding", "-fvisibility=hidden", "-Iinclude", "-Igen",
};
#define N_CFLAGS ((int)SDL_arraysize(CFLAGS))

static int fail(char *err, size_t n, const char *msg) {
    if (!SDL_GetAtomicInt(&g_cancel)) SDL_strlcpy(err, msg, n);
    else SDL_strlcpy(err, "Costruzione interrotta.", n);
    return -1;
}

/* Write unit files that include the generated C; the longest goes first. Returns how many. */
static int make_units(const char *tmp) {
    char dir[1300], path[1400], text[4096];
    int n = 0, units = 2;
    SDL_snprintf(dir, sizeof dir, "%s/gen", tmp);
    char **f = SDL_GlobDirectory(dir, "ts_funcs_*.c", 0, &n);
    if (!f || !n) { SDL_free(f); return 0; }
    for (int i = 0; i < 2; i++) {
        SDL_snprintf(path, sizeof path, "%s/u%03d.c", tmp, i);
        const char *t = i ? "#include \"ts_imports.c\"\n#include \"../module.c\"\n" : "#include \"ts_register.c\"\n";
        if (!SDL_SaveFile(path, t, SDL_strlen(t))) { SDL_free(f); return 0; }
    }
    for (int i = 0; i < n && units < MAX_UNITS; i += UNIT_FILES, units++) {
        text[0] = 0;
        for (int k = i; k < n && k < i + UNIT_FILES; k++) {
            SDL_strlcat(text, "#include \"", sizeof text);
            SDL_strlcat(text, f[k], sizeof text);
            SDL_strlcat(text, "\"\n", sizeof text);
        }
        SDL_snprintf(path, sizeof path, "%s/u%03d.c", tmp, units);
        if (!SDL_SaveFile(path, text, SDL_strlen(text))) { units = 0; break; }
    }
    SDL_free(f);
    return units;
}

static int compile_all(const char *cc, const char *tmp, int units, void (*progress)(int)) {
    int max = SDL_GetNumLogicalCPUCores();
    if (max > SDL_GetSystemRAM() / 1024) max = SDL_GetSystemRAM() / 1024;
    if (max > MAX_JOBS) max = MAX_JOBS;
    if (max < 1) max = 1;
    static job jobs[MAX_JOBS];
    int next = 0, done = 0, bad = 0, live = 0;
    while (done < units && !bad) {
        while (live < max && next < units && !bad) {
            char src[16], obj[16];
            const char *args[N_CFLAGS + 8];
            int a = 0, s = 0;
            SDL_snprintf(src, sizeof src, "u%03d.c", next);
            SDL_snprintf(obj, sizeof obj, "u%03d.o", next);
            args[a++] = cc;
            for (int i = 0; i < N_CFLAGS; i++) args[a++] = CFLAGS[i];
            args[a++] = "-c"; args[a++] = src; args[a++] = "-o"; args[a++] = obj; args[a] = NULL;
            while (jobs[s].p) s++;
            if (job_start(&jobs[s], args, tmp, ++next) != 0) bad = 1; else live++;
        }
        for (int i = 0; i < MAX_JOBS; i++) {
            int code = 0;
            if (!jobs[i].p || !SDL_WaitProcess(jobs[i].p, false, &code)) continue;
            job_close(&jobs[i], code != 0);
            live--; done++;
            if (code) bad = 1;
            progress(5 + 90 * done / units);
        }
        if (SDL_GetAtomicInt(&g_cancel)) bad = 1;
        SDL_Delay(10);
    }
    for (int i = 0; i < MAX_JOBS; i++)
        if (jobs[i].p) { SDL_KillProcess(jobs[i].p, true); SDL_WaitProcess(jobs[i].p, true, NULL); job_close(&jobs[i], 0); }
    return bad ? -1 : 0;
}

static int build(const char *data, const char *tmp, void (*progress)(int), char *err, size_t errn) {
    static const char *const NO_TOOLS = "Mancano i file della cartella gamecode.";
    static const char *const NO_ROOM = "Scrittura dei file del gioco non riuscita (spazio su disco?).";
    static const char *const FAILED = "Costruzione del gioco non riuscita: vedi reshadows.log.";
    char kit[1200], tool[1300], cc[1300], path[1400], lib[1300];
    SDL_PathInfo info;
    SDL_snprintf(kit, sizeof kit, "%sgamecode", SDL_GetBasePath());
    SDL_snprintf(tool, sizeof tool, "%s/allegrexrecomp" EXE, kit);
    SDL_snprintf(cc, sizeof cc, "%s/cc/bin/clang" EXE, kit);
    const bool own_cc = SDL_GetPathInfo(cc, &info);
    if (!own_cc) SDL_strlcpy(cc, "clang", sizeof cc);      /* the system's */
    (void)own_cc;
    if (!SDL_GetPathInfo(tool, &info)) return fail(err, errn, NO_TOOLS);

    /* the kit's small files, beside the generated ones */
    static const char *const FILES[] = { "hints.toml", "module.c",
#ifdef _WIN32
        "reshadows.lib",
#elif defined(__APPLE__)
        "libSystem.tbd",
#endif
    };
    for (size_t i = 0; i < SDL_arraysize(FILES); i++) {
        char from[1400];
        SDL_snprintf(from, sizeof from, "%s/%s", kit, FILES[i]);
        SDL_snprintf(path, sizeof path, "%s/%s", tmp, FILES[i]);
        if (!SDL_GetPathInfo(from, &info)) return fail(err, errn, NO_TOOLS);
        if (!SDL_CopyFile(from, path)) return fail(err, errn, NO_ROOM);
    }
    char from[1400];
    SDL_snprintf(from, sizeof from, "%s/include", kit);
    SDL_snprintf(path, sizeof path, "%s/include", tmp);
    if (!SDL_CreateDirectory(path) || !SDL_EnumerateDirectory(from, copy_entry, path)) return fail(err, errn, NO_ROOM);
    SDL_snprintf(path, sizeof path, "%s/gen", tmp);
    if (!SDL_CreateDirectory(path)) return fail(err, errn, NO_ROOM);

    const char *const emit[] = { tool, "emit", "../../disc/PSP_GAME/SYSDIR/BOOT.BIN", "gen", "ts", "--base", "0x08804000",
                                 "--hints", "hints.toml", NULL };
    if (run(emit, tmp) != 0) return fail(err, errn, FAILED);
    progress(5);
    const int units = make_units(tmp);
    if (!units) return fail(err, errn, NO_ROOM);
    if (compile_all(cc, tmp, units, progress) != 0) return fail(err, errn, FAILED);

    static char obj[MAX_UNITS][8];
    const char *args[MAX_UNITS + 16];
    int a = 0;
    args[a++] = cc;
    args[a++] = "--no-default-config";
#if defined(_WIN32)
    args[a++] = "--target=x86_64-w64-windows-gnu";
#endif
    args[a++] = "-shared"; args[a++] = "-nostdlib";
#if defined(__APPLE__)
    args[a++] = MAC_TARGET;
    if (own_cc) args[a++] = "-fuse-ld=lld";      /* Apple's clang comes with Apple's linker */
    args[a++] = "-undefined"; args[a++] = "dynamic_lookup";
    args[a++] = "libSystem.tbd";         /* macOS loads no library without it; the stub saves needing Apple's SDK */
#else
    args[a++] = "-fuse-ld=lld"; args[a++] = "-Wl,-s";
#endif
    for (int i = 0; i < units; i++) { SDL_snprintf(obj[i], sizeof obj[i], "u%03d.o", i); args[a++] = obj[i]; }
#if defined(_WIN32)
    args[a++] = "reshadows.lib";
#endif
    args[a++] = "-o"; args[a++] = "game" LIB_EXT; args[a] = NULL;
    if (run(args, tmp) != 0) return fail(err, errn, FAILED);

    SDL_snprintf(path, sizeof path, "%s/game" LIB_EXT, tmp);
    lib_path(lib, sizeof lib, data);
    if (!SDL_RenamePath(path, lib)) return fail(err, errn, NO_ROOM);
    return 0;
}

int rs_code_build(const char *data, void (*progress)(int), char *err, size_t errn) {
    char dir[1200], tmp[1240], keep[64];
    const Uint64 t0 = SDL_GetTicks();
    SDL_snprintf(dir, sizeof dir, "%s/code", data);
    SDL_snprintf(tmp, sizeof tmp, "%s/tmp", dir);
    remove_tree(tmp);                        /* what a build cut short left */
    int rc = SDL_CreateDirectory(tmp) ? build(data, tmp, progress, err, errn)
                                      : fail(err, errn, "Scrittura dei file del gioco non riuscita (spazio su disco?).");
    remove_tree(tmp);
    if (rc != 0) return rc;
    SDL_snprintf(keep, sizeof keep, "game-%s%s", RS_CODE_ID, LIB_EXT);
    SDL_EnumerateDirectory(dir, remove_old, keep);
    fprintf(stderr, "code: built in %.1f s\n", (SDL_GetTicks() - t0) / 1000.0);
    progress(100);
    return 0;
}
