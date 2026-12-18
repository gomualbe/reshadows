/* psprecomp — small firmware services whose whole contract is a status value.
 *
 * Everything here is either honest (the UMD is always inserted, the clock
 * change always succeeds) or a documented refusal (no network, no media
 * decoder yet) that a game is already written to survive, because real
 * hardware can refuse it too. */

#include "psprecomp/hle.h"
#include "psprecomp/cpu.h"
#include "psprecomp/mem.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void ok(void) { psp_ret(0); }

/* ---- sceUmdUser: the disc is always in, spun up and readable -------------- */
#define UMD_READY 0x32u   /* PRESENT | READY | READABLE */
static void umd_check(void)     { psp_ret(1); }
static void umd_drivestat(void) { psp_ret(UMD_READY); }

/* ---- sceUtility ----------------------------------------------------------
 * Dialogs complete immediately. Status runs NONE(0) -> FINISHED(3) on
 * InitStart, SHUTDOWN(4) on ShutdownStart, then NONE again once read.
 * Saves persist to a host folder (savedata.c). */
enum { DLG_SAVE, DLG_MSG, DLG_N };
static int g_dlg_status[DLG_N];

uint32_t psp_savedata_exec(uint32_t param);   /* savedata.c */

static void savedata_init(void) {
    uint32_t p = psp_arg(0);
    if (p) psp_write32(p + 0x1C, psp_savedata_exec(p));
    g_dlg_status[DLG_SAVE] = 3;
    psp_ret(0);
}

static void msg_init(void) {
    uint32_t p = psp_arg(0);
    if (p) {
        char msg[128] = {0};
        psp_str(p + 0x3C, msg, sizeof msg);
        fprintf(stderr, "sceUtilityMsgDialog: \"%s\"\n", msg);
        psp_write32(p + 0x1C, 0);       /* common.result */
        psp_write32(p + 0x30, 0);       /* result */
        psp_write32(p + 0x240, 1);      /* buttonPressed = YES */
    }
    g_dlg_status[DLG_MSG] = 3;
    psp_ret(0);
}

static int dlg_get(int d) {
    int s = g_dlg_status[d];
    if (s == 4) g_dlg_status[d] = 0;
    return s;
}
static void save_status(void)   { psp_ret((uint32_t)dlg_get(DLG_SAVE)); }
static void msg_status(void)    { psp_ret((uint32_t)dlg_get(DLG_MSG)); }
static void save_shutdown(void) { g_dlg_status[DLG_SAVE] = 4; psp_ret(0); }
static void msg_shutdown(void)  { g_dlg_status[DLG_MSG] = 4; psp_ret(0); }

/* PSP_SYSTEMPARAM_ID_INT_*: 1 adhoc ch, 2 wlan ps, 3 date fmt, 4 time fmt,
 * 5 timezone, 6 daylight, 7 language, 8 button (0 = circle confirms, JP). */
static int g_language = 1;   /* English; the launcher may override */
void psp_utility_set_language(int lang) { g_language = lang; }

static void sysparam_int(void) {
    uint32_t id = psp_arg(0), out = psp_arg(1);
    uint32_t v = 0;
    switch (id) {
    /* PSP_SYSTEMPARAM_ID_INT_* (1 is the nickname string, not an int) */
    case 2:  v = 0; break;          /* ad hoc channel: automatic */
    case 3:  v = 0; break;          /* WLAN power save off */
    case 4:  v = 2; break;          /* date format DD/MM/YYYY */
    case 5:  v = 0; break;          /* 24 h clock */
    case 6:  v = 60; break;         /* timezone, minutes east of UTC */
    case 7:  v = 0; break;          /* daylight saving off */
    case 8:  v = (uint32_t)g_language; break;
    case 9:  v = 1; break;          /* cross confirms */
    case 10: v = 0; break;          /* parental level off */
    default: psp_ret(0x80110103u); return;
    }
    if (out) psp_write32(out, v);
    psp_ret(0);
}

/* ---- sceImpose ------------------------------------------------------------ */
static void impose_getlang(void) {
    uint32_t l = psp_arg(0), b = psp_arg(1);
    if (l) psp_write32(l, (uint32_t)g_language);
    if (getenv("PSPRECOMP_TRACE_LANG")) fprintf(stderr, "impose: language %d\n", g_language);
    if (b) psp_write32(b, 1);
    psp_ret(0);
}

/* ---- sceRtc --------------------------------------------------------------- */
static void rtc_localtime(void) {
    uint32_t p = psp_arg(0);
    time_t t = time(NULL);
    struct tm tm;
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    if (p) {
        psp_write16(p + 0, (uint16_t)(tm.tm_year + 1900));
        psp_write16(p + 2, (uint16_t)(tm.tm_mon + 1));
        psp_write16(p + 4, (uint16_t)tm.tm_mday);
        psp_write16(p + 6, (uint16_t)tm.tm_hour);
        psp_write16(p + 8, (uint16_t)tm.tm_min);
        psp_write16(p + 10, (uint16_t)tm.tm_sec);
        psp_write32(p + 12, 0);
    }
    psp_ret(0);
}

static void rtc_time_t(void) {
    uint32_t p = psp_arg(0), out = psp_arg(1);
    struct tm tm;
    memset(&tm, 0, sizeof tm);
    tm.tm_year = psp_read16(p + 0) - 1900;
    tm.tm_mon  = psp_read16(p + 2) - 1;
    tm.tm_mday = psp_read16(p + 4);
    tm.tm_hour = psp_read16(p + 6);
    tm.tm_min  = psp_read16(p + 8);
    tm.tm_sec  = psp_read16(p + 10);
#ifdef _WIN32
    time_t t = _mkgmtime(&tm);
#else
    time_t t = timegm(&tm);
#endif
    if (out) psp_write32(out, (uint32_t)t);
    psp_ret(0);
}

/* ---- media decoders: not yet. The error codes are the "no resource" ones a
 * game already handles when, e.g., the Media Engine is busy. ---------------- */
static void mpeg_fail(void)  { psp_ret(0x80618005u); }   /* MPEG_NO_MEMORY */
static void atrac_fail(void) { psp_ret(0x80630006u); }   /* ATRAC_NO_ATRACID */
static void mp3_fail(void)   { psp_ret(0x80671002u); }   /* MP3: no resource */

/* ---- networking: the radio is off -----------------------------------------
 * Init calls succeed (games init unconditionally at boot); anything that
 * would need a connection reports it is not connected. */
static void net_errno(void) { psp_ret(0); }

typedef struct { uint32_t nid; const char *lib; const char *name; psp_hle_fn fn; } stub;

static const stub g_stubs[] = {
    /* UMD */
    { 0xC6183D47, "sceUmdUser", "sceUmdActivate",            ok },
    { 0x46EBB729, "sceUmdUser", "sceUmdCheckMedium",         umd_check },
    { 0x6B4A146C, "sceUmdUser", "sceUmdGetDriveStat",        umd_drivestat },
    { 0x8EF08FCE, "sceUmdUser", "sceUmdWaitDriveStat",       ok },
    { 0x4A9E5E29, "sceUmdUser", "sceUmdWaitDriveStatCB",     ok },
    { 0x6AF9B50A, "sceUmdUser", "sceUmdCancelWaitDriveStat", ok },
    /* Utility */
    { 0x2A2B3DE0, "sceUtility", "sceUtilityLoadModule",            ok },
    { 0xE49BFE92, "sceUtility", "sceUtilityUnloadModule",          ok },
    { 0xA5DA2406, "sceUtility", "sceUtilityGetSystemParamInt",     sysparam_int },
    { 0x50C4CD57, "sceUtility", "sceUtilitySavedataInitStart",     savedata_init },
    { 0x9790B33C, "sceUtility", "sceUtilitySavedataShutdownStart", save_shutdown },
    { 0xD4B95FFB, "sceUtility", "sceUtilitySavedataUpdate",        ok },
    { 0x8874DBE0, "sceUtility", "sceUtilitySavedataGetStatus",     save_status },
    { 0x2AD8E239, "sceUtility", "sceUtilityMsgDialogInitStart",    msg_init },
    { 0x67AF3428, "sceUtility", "sceUtilityMsgDialogShutdownStart",msg_shutdown },
    { 0x95FC253B, "sceUtility", "sceUtilityMsgDialogUpdate",       ok },
    { 0x9A1C91D7, "sceUtility", "sceUtilityMsgDialogGetStatus",    msg_status },
    /* Impose / Ctrl / Suspend / Utils / SAS */
    { 0x24FD7BCF, "sceImpose", "sceImposeGetLanguageMode",     impose_getlang },
    { 0x36AA6E91, "sceImpose", "sceImposeSetLanguageMode",     ok },
    { 0xA7144800, "sceCtrl",   "sceCtrlSetIdleCancelThreshold",ok },
    { 0x3E0271D3, "sceSuspendForUser", "sceKernelVolatileMemLock",   NULL },
    { 0xA569E425, "sceSuspendForUser", "sceKernelVolatileMemUnlock", ok },
    { 0x3EE30821, "UtilsForUser", "sceKernelDcacheWritebackRange", ok },
    /* RTC */
    { 0xE7C27D1B, "sceRtc", "sceRtcGetCurrentClockLocalTime", rtc_localtime },
    { 0x27C4594C, "sceRtc", "sceRtcGetTime_t",                rtc_time_t },
    /* Net: init ok, everything else "not connected" */
    { 0x281928A9, "sceNet",         "sceNetTerm",              ok },
    { 0xB3EDD0EC, "sceNetApctl",    "sceNetApctlTerm",         ok },
    { 0x24FE91A1, "sceNetApctl",    "sceNetApctlDisconnect",   ok },
    { 0x5963991B, "sceNetApctl",    "sceNetApctlDelHandler",   ok },
    { 0xA9ED66B9, "sceNetInet",     "sceNetInetTerm",          ok },
    { 0xFBABE411, "sceNetInet",     "sceNetInetGetErrno",      net_errno },
    { 0x6138194A, "sceNetResolver", "sceNetResolverTerm",      ok },
    { 0xF213BE65, "sceNetApDialogDummy", "sceNetApDialogDummyTerm", ok },
};

/* Volatile memory (the 4 MB at 0x08400000 the PSP-2000 frees for games):
 * (unk, void **ptr, int *size). */
static void volatile_lock(void) {
    uint32_t pp = psp_arg(1), ps = psp_arg(2);
    if (pp) psp_write32(pp, 0x08400000u);
    if (ps) psp_write32(ps, 0x00400000u);
    psp_ret(0);
}

/* Media libraries: register every NID of the library to its refusal. */
static const uint32_t g_mpeg[] = {
    0x0F6C18D7,0x13407F13,0x167AFD9E,0x211A057C,0x21FF80E4,0x31BD0272,0x37295ED8,0x42560F23,
    0x4571CC64,0x591A4AA2,0x606A4649,0x611E9E11,0x67179B1B,0x707B7629,0x800C44DF,
    0xA11C7026,0xA780CF7E,0xB240A59E,0xB5F6DC87,0xC132E22F,0xCEB870B1,0xD7A29F46,0xD8C5F121,
    0xE1CE83A7,0xF0EB1125,0xF2930C9C,0xF8DCB679,0xFE246728 };
static const uint32_t g_atrac[] = {
    0x0E2A73AB,0x132F1ECA,0x2DD3E298,0x31668BAA,0x5CF9D852,0x5D268707,0x61EB33F5,0x644E5607,
    0x6A8C3CD5,0x7A20E7AF,0x7DB31251,0x868120B5,0x9AE849A7,0xA2BBA8BE,0xA554A158,0xD6A5F2F7 };
static const uint32_t g_mp3[] = {
    0x07EC321A,0x0DB149F4,0x35750070,0x3C2FA058,0x3CEF484F,0x44E07129,0xA703FE0F,0xD021C0FB,
    0xD0A56296,0xF5478233 };

void psp_stubs_register(void) {
    for (size_t i = 0; i < sizeof g_stubs / sizeof g_stubs[0]; i++)
        psp_hle_register(g_stubs[i].nid, g_stubs[i].lib, g_stubs[i].name,
                         g_stubs[i].fn ? g_stubs[i].fn : volatile_lock);

    /* Init/teardown entry points succeed so a game's boot does not abort;
     * the rest refuse. Names come from the NID self-check list. */
    for (size_t i = 0; i < sizeof g_mpeg / sizeof g_mpeg[0]; i++)
        psp_hle_register_unnamed(g_mpeg[i], "sceMpeg",
            (g_mpeg[i] == 0x682A619B || g_mpeg[i] == 0x874624D6) ? ok : mpeg_fail);
    psp_hle_register(0x682A619B, "sceMpeg", "sceMpegInit",   ok);
    psp_hle_register(0x874624D6, "sceMpeg", "sceMpegFinish", ok);
    for (size_t i = 0; i < sizeof g_atrac / sizeof g_atrac[0]; i++)
        psp_hle_register_unnamed(g_atrac[i], "sceAtrac3plus", atrac_fail);
    for (size_t i = 0; i < sizeof g_mp3 / sizeof g_mp3[0]; i++)
        psp_hle_register_unnamed(g_mp3[i], "sceMp3",
            (g_mp3[i] == 0x35750070 || g_mp3[i] == 0x3C2FA058) ? ok : mp3_fail);

    /* Observed aliases whose NIDs are not SHA-1 of a name (firmware-randomised). */
    psp_hle_register_unnamed(0xEBD5C3E6, "SysMemUserForUser", ok); /* SetCompiledSdkVersion395 */
    psp_hle_register_unnamed(0xEBD177D6, "scePower", ok);          /* SetClockFrequency (3.50) */
}
