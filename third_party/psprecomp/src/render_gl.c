/* psprecomp -- OpenGL 3.3 core render backend.
 *
 * The GE interpreter (src/hle/ge.c) has already transformed, lit and
 * viewport-mapped every vertex; this backend only turns screen-space
 * primitives into GPU work. Two halves, split by thread:
 *
 *   producer (GE thread, or the guest thread when the GE is synchronous):
 *     gl_draw / gl_set_target / gl_present. Decodes textures to RGBA8 with the
 *     shared psp_tex_fetch(), caches them by content, and appends commands and
 *     vertices to a queue. Never touches GL.
 *   consumer (the host's main thread, inside psp_gl_frame):
 *     swaps the queue out, executes it against the GL context, blits the
 *     displayed framebuffer into a 480x272 FBO and reads it back.
 *
 * One FBO per guest framebuffer address (colour RGBA8 + depth32f), scaled by
 * S = RS_GL_SCALE (default 1). Everything is in guest pixels until the vertex
 * shader, so S is only ever applied to viewport/scissor/FBO sizes.
 * No GL headers: the entry points come from the host's loader. */

#include <stddef.h>
#include "psprecomp/render.h"
#include "psprecomp/render_gl.h"
#include "psprecomp/hle.h"
#include "psprecomp/mem.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- widescreen helpers (written by the local Qwen, reviewed) --------------- */
#include <math.h>
enum { WS_3D, WS_CENTER, WS_STRETCH, WS_PLAIN };   /* WS_PLAIN: centred, no edge bleed (textured 2D) */

/* Parse an aspect-ratio string ("16:9", "21:9", "1.78", "orig"); clamped to [480/272, 2.35]. */
static float ws_aspect_parse(const char *s) {
    const float def = 480.0f / 272.0f;
    if (!s || !*s) return def;
    if ((s[0] | 32) == 'o' && (s[1] | 32) == 'r' && (s[2] | 32) == 'i' && (s[3] | 32) == 'g') return def;
    float ratio;
    const char *colon = strchr(s, ':');
    if (colon) {
        char *endw, *endh;
        const float w = strtof(s, &endw), h = strtof(colon + 1, &endh);
        if (endw != colon || endh == colon + 1 || h <= 0.0f || w <= 0.0f) return def;
        ratio = w / h;
    } else {
        char *end;
        ratio = strtof(s, &end);
        if (end == s || *end != '\0' || ratio <= 0.0f) return def;
    }
    return ratio < def ? def : (ratio > 2.35f ? 2.35f : ratio);   /* 272*4*2.35 <= 2560: the app frame buffer */
}

/* The float's bits as the lui / ori halves the game builds it from. */
static void ws_aspect_bits(float a, uint32_t *hi, uint32_t *lo) {
    uint32_t bits;
    memcpy(&bits, &a, sizeof bits);
    *hi = bits & 0xFFFF0000u;
    *lo = bits & 0xFFFFu;
}

/* 3D (and clears): scale with the picture. 2D through-mode: centred 1:1, unless the primitive spans the
 * whole 480 width (fades, tints, letterbox bars), which stretches. */
static int ws_prim_mode(int through, int clear, const psp_vertex *v, int n) {
    if (clear != 0 || through == 0) return WS_3D;
    int min_x = v[0].x, max_x = v[0].x;
    for (int i = 1; i < n; i++) {
        if (v[i].x < min_x) min_x = v[i].x;
        if (v[i].x > max_x) max_x = v[i].x;
    }
    return (min_x <= 0 && max_x >= 480) ? WS_STRETCH : WS_CENTER;
}

/* x in original guest pixels -> x in the widened frame (same units), Wu = visible width in those units. */
static float ws_map_x(int mode, float x, float Wu) {
    if (mode == WS_3D || mode == WS_STRETCH) return x * Wu / 480.0f;
    /* centred, but a primitive bleeding off the left/right edge (masks, bars) is carried on to the screen edge */
    if (mode == WS_PLAIN) return x + (Wu - 480.0f) * 0.5f;
    if (x <= 0.0f) return x;
    if (x >= 480.0f) return x + (Wu - 480.0f);
    return x + (Wu - 480.0f) * 0.5f;
}

extern uint32_t psp_aspect_hi, psp_aspect_lo;
static float g_wu = 480.0f;           /* visible width in guest-pixel units (480 = original) */
static int   g_wpx = 480;             /* visible width in pixels = psp_gl_width() */
static int   g_fwpx = 512;            /* FBO width in pixels: visible width + the 32 guest columns the PSP's 512-wide buffers carry */

#if defined(PSPRECOMP_REAL_THREADS) && PSPRECOMP_REAL_THREADS
#include "hle/host_thread.h"
#define QL() host_mutex_lock(&g_qm)
#define QU() host_mutex_unlock(&g_qm)
static host_mutex g_qm;
static host_cond  g_qspace;
#define HAVE_THREADS 1
#else
#define QL() ((void)0)
#define QU() ((void)0)
#define HAVE_THREADS 0
#endif

/* ---- minimal GL ---------------------------------------------------------- */

#ifdef _WIN32
#define GLCALL __stdcall
#else
#define GLCALL
#endif
typedef unsigned int GLenum, GLuint, GLbitfield;
typedef int GLint, GLsizei;
typedef unsigned char GLboolean;
typedef float GLfloat;
typedef double GLdouble;
typedef char GLchar;
typedef ptrdiff_t GLsizeiptr, GLintptr;

#define GL_FALSE 0
#define GL_TRUE 1
#define GL_TRIANGLES 4
#define GL_FLOAT 0x1406
#define GL_UNSIGNED_BYTE 0x1401
#define GL_RGBA 0x1908
#define GL_RGBA8 0x8058
#define GL_DEPTH_COMPONENT 0x1902
#define GL_DEPTH_COMPONENT32F 0x8CAC
#define GL_TEXTURE_2D 0x0DE1
#define GL_TEXTURE0 0x84C0
#define GL_TEXTURE1 0x84C1
#define GL_TEXTURE_MIN_FILTER 0x2801
#define GL_TEXTURE_MAG_FILTER 0x2800
#define GL_TEXTURE_WRAP_S 0x2802
#define GL_TEXTURE_WRAP_T 0x2803
#define GL_NEAREST 0x2600
#define GL_LINEAR 0x2601
#define GL_REPEAT 0x2901
#define GL_CLAMP_TO_EDGE 0x812F
#define GL_FRAMEBUFFER 0x8D40
#define GL_READ_FRAMEBUFFER 0x8CA8
#define GL_DRAW_FRAMEBUFFER 0x8CA9
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_DEPTH_ATTACHMENT 0x8D00
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#define GL_COLOR_BUFFER_BIT 0x4000
#define GL_DEPTH_BUFFER_BIT 0x0100
#define GL_ARRAY_BUFFER 0x8892
#define GL_STREAM_DRAW 0x88E0
#define GL_STREAM_READ 0x88E1
#define GL_PIXEL_PACK_BUFFER 0x88EB
#define GL_MAP_READ_BIT 1
#define GL_VERTEX_SHADER 0x8B31
#define GL_FRAGMENT_SHADER 0x8B30
#define GL_COMPILE_STATUS 0x8B81
#define GL_LINK_STATUS 0x8B82
#define GL_BLEND 0x0BE2
#define GL_DEPTH_TEST 0x0B71
#define GL_SCISSOR_TEST 0x0C11
#define GL_UNPACK_ALIGNMENT 0x0CF5
#define GL_PACK_ALIGNMENT 0x0D05
#define GL_LAST_VERTEX_CONVENTION 0x8E4E
#define GL_FUNC_ADD 0x8006
#define GL_FUNC_SUBTRACT 0x800A
#define GL_FUNC_REVERSE_SUBTRACT 0x800B
#define GL_MIN 0x8007
#define GL_MAX 0x8008
#define GL_ZERO 0
#define GL_ONE 1
#define GL_SRC_COLOR 0x0300
#define GL_ONE_MINUS_SRC_COLOR 0x0301
#define GL_SRC_ALPHA 0x0302
#define GL_ONE_MINUS_SRC_ALPHA 0x0303
#define GL_DST_ALPHA 0x0304
#define GL_ONE_MINUS_DST_ALPHA 0x0305
#define GL_DST_COLOR 0x0306
#define GL_ONE_MINUS_DST_COLOR 0x0307
#define GL_CONSTANT_COLOR 0x8001
#define GL_NEVER 0x0200
#define GL_VERSION 0x1F02

#define GLFUNCS(X) \
    X(void, glGenTextures, (GLsizei, GLuint *)) \
    X(void, glDeleteTextures, (GLsizei, const GLuint *)) \
    X(void, glBindTexture, (GLenum, GLuint)) \
    X(void, glActiveTexture, (GLenum)) \
    X(void, glTexImage2D, (GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *)) \
    X(void, glTexSubImage2D, (GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void *)) \
    X(void, glTexParameteri, (GLenum, GLenum, GLint)) \
    X(void, glCopyTexSubImage2D, (GLenum, GLint, GLint, GLint, GLint, GLint, GLsizei, GLsizei)) \
    X(void, glPixelStorei, (GLenum, GLint)) \
    X(void, glGenSamplers, (GLsizei, GLuint *)) \
    X(void, glSamplerParameteri, (GLuint, GLenum, GLint)) \
    X(void, glBindSampler, (GLuint, GLuint)) \
    X(void, glGenFramebuffers, (GLsizei, GLuint *)) \
    X(void, glBindFramebuffer, (GLenum, GLuint)) \
    X(void, glFramebufferTexture2D, (GLenum, GLenum, GLenum, GLuint, GLint)) \
    X(GLenum, glCheckFramebufferStatus, (GLenum)) \
    X(void, glBlitFramebuffer, (GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum)) \
    X(GLuint, glCreateShader, (GLenum)) \
    X(void, glShaderSource, (GLuint, GLsizei, const GLchar *const *, const GLint *)) \
    X(void, glCompileShader, (GLuint)) \
    X(void, glGetShaderiv, (GLuint, GLenum, GLint *)) \
    X(void, glGetShaderInfoLog, (GLuint, GLsizei, GLsizei *, GLchar *)) \
    X(GLuint, glCreateProgram, (void)) \
    X(void, glAttachShader, (GLuint, GLuint)) \
    X(void, glLinkProgram, (GLuint)) \
    X(void, glGetProgramiv, (GLuint, GLenum, GLint *)) \
    X(void, glGetProgramInfoLog, (GLuint, GLsizei, GLsizei *, GLchar *)) \
    X(void, glUseProgram, (GLuint)) \
    X(GLint, glGetUniformLocation, (GLuint, const GLchar *)) \
    X(void, glUniform1i, (GLint, GLint)) \
    X(void, glUniform1f, (GLint, GLfloat)) \
    X(void, glUniform2f, (GLint, GLfloat, GLfloat)) \
    X(void, glUniform4f, (GLint, GLfloat, GLfloat, GLfloat, GLfloat)) \
    X(void, glUniform3f, (GLint, GLfloat, GLfloat, GLfloat)) \
    X(void, glUniform4i, (GLint, GLint, GLint, GLint, GLint)) \
    X(void, glGenVertexArrays, (GLsizei, GLuint *)) \
    X(void, glBindVertexArray, (GLuint)) \
    X(void, glGenBuffers, (GLsizei, GLuint *)) \
    X(void, glBindBuffer, (GLenum, GLuint)) \
    X(void *, glMapBufferRange, (GLenum, GLintptr, GLsizeiptr, GLbitfield)) \
    X(GLboolean, glUnmapBuffer, (GLenum)) \
    X(void, glBufferData, (GLenum, GLsizeiptr, const void *, GLenum)) \
    X(void, glEnableVertexAttribArray, (GLuint)) \
    X(void, glVertexAttribPointer, (GLuint, GLint, GLenum, GLboolean, GLsizei, const void *)) \
    X(void, glDrawArrays, (GLenum, GLint, GLsizei)) \
    X(void, glEnable, (GLenum)) \
    X(void, glDisable, (GLenum)) \
    X(void, glBlendFuncSeparate, (GLenum, GLenum, GLenum, GLenum)) \
    X(void, glBlendEquationSeparate, (GLenum, GLenum)) \
    X(void, glBlendColor, (GLfloat, GLfloat, GLfloat, GLfloat)) \
    X(void, glDepthFunc, (GLenum)) \
    X(void, glDepthMask, (GLboolean)) \
    X(void, glColorMask, (GLboolean, GLboolean, GLboolean, GLboolean)) \
    X(void, glScissor, (GLint, GLint, GLsizei, GLsizei)) \
    X(void, glViewport, (GLint, GLint, GLsizei, GLsizei)) \
    X(void, glClearColor, (GLfloat, GLfloat, GLfloat, GLfloat)) \
    X(void, glClearDepth, (GLdouble)) \
    X(void, glClear, (GLbitfield)) \
    X(void, glReadPixels, (GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *)) \
    X(void, glProvokingVertex, (GLenum)) \
    X(const unsigned char *, glGetString, (GLenum))

#define X(r, n, a) typedef r (GLCALL *PFN_##n) a; static PFN_##n n;
GLFUNCS(X)
#undef X

/* ---- shaders ------------------------------------------------------------- */

static const char *const VS =
    "#version 330 core\n"
    "layout(location=0) in vec3 a_pos;\n"
    "layout(location=1) in vec3 a_uvq;\n"
    "layout(location=2) in vec4 a_col;\n"
    "uniform vec2 u_inv;\n"                       /* 1/FBO size in guest pixels */
    "smooth out vec3 v_uvq; smooth out vec4 v_col; flat out vec4 f_col;\n"
    "void main(){\n"
    "  gl_Position = vec4(a_pos.x*u_inv.x*2.0-1.0, a_pos.y*u_inv.y*2.0-1.0, a_pos.z*(2.0/65535.0)-1.0, 1.0);\n"
    "  v_uvq = a_uvq; v_col = a_col; f_col = a_col;\n"
    "}\n";

static const char *const FS =
    "#version 330 core\n"
    "smooth in vec3 v_uvq; smooth in vec4 v_col; flat in vec4 f_col;\n"
    "out vec4 o_col;\n"
    "uniform sampler2D u_tex;\n"
    "uniform int u_ten, u_func, u_ta, u_dbl, u_gour, u_clear, u_amode;\n"
    "uniform ivec4 u_atest;\n"                    /* enable, func, ref, mask */
    "uniform vec3 u_env;\n"
    "uniform vec4 u_fog;\n"                      /* colour, w = 1 when on */
    "uniform vec2 u_fogr;\n"                     /* end, slope */
    "uniform vec4 u_sfix;\n"                     /* rgb * factor when the source factor is SFIX; w = 0 when unused */
    "uniform int u_sb, u_bsrc, u_bdst, u_bop;\n"  /* shader blend: needs the destination, read from a copy */
    "uniform sampler2D u_dst;\n"
    "uniform vec3 u_sfixc, u_dfixc;\n"
    "vec3 bfac(int code, bool is_src, vec4 s, vec4 d, vec3 fix){\n"
    "  vec3 o = is_src ? d.rgb : s.rgb;\n"
    "  if (code==0) return o; if (code==1) return 1.0-o;\n"
    "  if (code==2) return vec3(s.a); if (code==3) return vec3(1.0-s.a);\n"
    "  if (code==4) return vec3(d.a); if (code==5) return vec3(1.0-d.a);\n"
    "  if (code==6) return vec3(min(2.0*s.a,1.0)); if (code==7) return vec3(max(1.0-2.0*s.a,0.0));\n"
    "  if (code==8) return vec3(min(2.0*d.a,1.0)); if (code==9) return vec3(max(1.0-2.0*d.a,0.0));\n"
    "  return fix;\n"
    "}\n"
    "void main(){\n"
    "  vec4 c = (u_gour != 0) ? v_col : f_col;\n"
    "  if (u_clear == 0) {\n"
    "    if (u_ten != 0) {\n"
    "      vec2 uv = v_uvq.xy / v_uvq.z;\n"
    "      vec4 t = texture(u_tex, uv);\n"
    "      vec3 rgb; float a;\n"
    "      if (u_func == 0)      { rgb = t.rgb*c.rgb; a = (u_ta!=0) ? t.a*c.a : c.a; }\n"
    "      else if (u_func == 1) { rgb = (u_ta!=0) ? mix(c.rgb, t.rgb, t.a) : t.rgb; a = c.a; }\n"
    "      else if (u_func == 2) { rgb = mix(c.rgb, u_env, t.rgb); a = (u_ta!=0) ? t.a*c.a : c.a; }\n"
    "      else if (u_func == 3) { rgb = t.rgb; a = (u_ta!=0) ? t.a : c.a; }\n"
    "      else                  { rgb = t.rgb + c.rgb; a = (u_ta!=0) ? t.a*c.a : c.a; }\n"
    "      if (u_dbl != 0) rgb *= 2.0;\n"
    "      c = vec4(rgb, a);\n"
    "    }\n"
    "    if (u_fog.w != 0.0) c.rgb = mix(u_fog.rgb, clamp(c.rgb,0.0,1.0), clamp((u_fogr.x - 1.0/v_uvq.z)*u_fogr.y, 0.0, 1.0));\n"
    "    if (u_atest.x != 0) {\n"
    "      int a8 = int(clamp(c.a,0.0,1.0)*255.0+0.5) & u_atest.w; int r8 = u_atest.z & u_atest.w;\n"
    "      bool ok;\n"
    "      int f = u_atest.y;\n"
    "      if (f==0) ok=false; else if (f==1) ok=true; else if (f==2) ok=(a8==r8); else if (f==3) ok=(a8!=r8);\n"
    "      else if (f==4) ok=(a8<r8); else if (f==5) ok=(a8<=r8); else if (f==6) ok=(a8>r8); else ok=(a8>=r8);\n"
    "      if (!ok) discard;\n"
    "    }\n"
    "    if (u_amode == 1) c.a = min(2.0*c.a, 1.0); else if (u_amode == 2) c.a = max(1.0-2.0*c.a, 0.0);\n"
    "  }\n"
    "  if (u_sb != 0 && u_clear == 0) {\n"
    "    vec4 d = texelFetch(u_dst, ivec2(gl_FragCoord.xy), 0);\n"
    "    vec3 sv = c.rgb * bfac(u_bsrc, true, c, d, u_sfixc), dv = d.rgb * bfac(u_bdst, false, c, d, u_dfixc), o;\n"
    "    if (u_bop==0) o = sv+dv; else if (u_bop==1) o = sv-dv; else if (u_bop==2) o = dv-sv;\n"
    "    else if (u_bop==3) o = min(c.rgb,d.rgb); else if (u_bop==4) o = max(c.rgb,d.rgb); else o = abs(c.rgb-d.rgb);\n"
    "    c = vec4(clamp(o,0.0,1.0), c.a);\n"
    "  } else if (u_sfix.w != 0.0 && u_clear == 0) c.rgb *= u_sfix.rgb;\n"
    "  o_col = c;\n"
    "}\n";

/* ---- command queue ------------------------------------------------------- */

typedef struct {                 /* one draw's GL-relevant state; memcmp-able */
    uint32_t tex;                /* consumer texture id, 0 none */
    uint32_t fbo_tex;            /* guest address of the framebuffer sampled as texture, 0 none */
    uint32_t env, sfix, dfix;
    int16_t  sc[4];
    uint8_t  ten, clamp_u, clamp_v, linear, func, talpha, tdouble, gouraud;
    uint8_t  clear, clear_color, clear_alpha, clear_depth;
    uint8_t  blend, bsrc, bdst, bop;
    uint8_t  atest, afunc, aref, amask;
    uint8_t  ztest, zfunc, zwrite, fog;
    float    fog_end, fog_slope; /* 0 when fog is off, so the state still batches */
    uint32_t fog_color;
} gl_state;

typedef struct { float x, y, z, u, v, q; uint32_t col; } gl_vert;

enum { C_TARGET, C_DRAW, C_TEXUP, C_TEXFREE, C_PRESENT, C_UPLOAD };
typedef struct {
    int      type;
    uint32_t a, b, c;            /* TARGET: addr stride fmt | DRAW: first count | TEXUP: id w h | TEXFREE: id */
    void    *p;                  /* TEXUP: malloc'd RGBA8, owned by the consumer */
    gl_state st;
} gl_cmd;

typedef struct {
    gl_cmd  *cmd;  size_t ncmd, ccap;
    gl_vert *vert; size_t nvert, vcap;
    size_t   bytes;              /* queued weight, for back-pressure */
} gl_queue;

static gl_queue g_in, g_out;
static uint64_t g_prod_us, g_cons_us;       /* RS_GL_PROF: time recording draws / executing them */
#if HAVE_THREADS
#define NOWUS() host_deadline_us()
#else
#define NOWUS() 0
#endif
#define QUEUE_LIMIT ((size_t)96 << 20)

static int g_attached, g_scale = 1, g_tee;
static double g_tee_thr = 4.0;

static gl_cmd *q_cmd(void) {
    if (g_in.ncmd == g_in.ccap) {
        g_in.ccap = g_in.ccap ? g_in.ccap * 2 : 4096;
        g_in.cmd = (gl_cmd *)realloc(g_in.cmd, g_in.ccap * sizeof(gl_cmd));
    }
    gl_cmd *c = &g_in.cmd[g_in.ncmd++];
    memset(c, 0, sizeof *c);
    g_in.bytes += sizeof *c;
    return c;
}
static gl_vert *q_verts(size_t n) {
    if (g_in.nvert + n > g_in.vcap) {
        while (g_in.nvert + n > g_in.vcap) g_in.vcap = g_in.vcap ? g_in.vcap * 2 : 65536;
        g_in.vert = (gl_vert *)realloc(g_in.vert, g_in.vcap * sizeof(gl_vert));
    }
    gl_vert *v = g_in.vert + g_in.nvert;
    g_in.nvert += n;
    g_in.bytes += n * sizeof(gl_vert);
    return v;
}

/* Wait (bounded) for the consumer to drain when too much is queued. */
static void q_backpressure(void) {
#if HAVE_THREADS
    uint64_t waited = 0;
    while (g_in.bytes > QUEUE_LIMIT && waited < 2000) {   /* 2 s, then carry on rather than deadlock */
        host_cond_until(&g_qspace, &g_qm, host_deadline_us() + 5000);
        waited += 5;
    }
#endif
}

/* ---- producer: texture cache -------------------------------------------- */

typedef struct { uint64_t key, stamp; uint32_t id, w, h; int next; int live; } tex_ent;
#define TC_MAX 4096
#define TC_BUCKETS 8192
#define TC_BYTES ((uint64_t)256 << 20)
static tex_ent  g_tc[TC_MAX];
static int      g_tc_head[TC_BUCKETS];          /* index+1, 0 empty */
static uint64_t g_tc_bytes, g_tc_clock;
static uint32_t g_tc_nextid = 1;
static int      g_tc_used;

static uint64_t h64(const void *vp, size_t n, uint64_t h) {
    const uint8_t *p = (const uint8_t *)vp;
    size_t i = 0;
    for (; i + 8 <= n; i += 8) { uint64_t w; memcpy(&w, p + i, 8); h = (h ^ w) * 0x9E3779B97F4A7C15ull; h ^= h >> 29; }
    for (; i < n; i++) h = (h ^ p[i]) * 0x100000001B3ull;
    return h;
}

static void tc_evict_one(void) {
    int best = -1;
    for (int i = 0; i < g_tc_used; i++)
        if (g_tc[i].live && (best < 0 || g_tc[i].stamp < g_tc[best].stamp)) best = i;
    if (best < 0) return;
    tex_ent *e = &g_tc[best];
    int *pp = &g_tc_head[e->key % TC_BUCKETS];
    while (*pp && *pp - 1 != best) pp = &g_tc[*pp - 1].next;
    if (*pp) *pp = e->next;
    g_tc_bytes -= (uint64_t)e->w * e->h * 4;
    gl_cmd *c = q_cmd(); c->type = C_TEXFREE; c->a = e->id;
    e->live = 0;
}

static struct memo { uint64_t mk, content; uint32_t epoch; } g_memo[512];
static uint32_t g_epoch = 1;

static const uint8_t BPP[11] = { 16, 16, 16, 32, 4, 8, 16, 32, 4, 8, 8 };

/* Returns the consumer texture id for the draw's texture, decoding on a miss.
 * Called with the queue lock NOT held; takes it to emit commands. */
static uint32_t tex_get(const psp_draw_state *st) {
    const int w = st->tex_w, h = st->tex_h;
    uint64_t key = 0x1234567ull;
    uint32_t meta[10] = { st->tex_addr, (uint32_t)st->tex_fmt, (uint32_t)w, (uint32_t)h, (uint32_t)st->tex_bw,
                          (uint32_t)st->tex_swizzle, (uint32_t)st->clut_fmt, (uint32_t)st->clut_shift,
                          (uint32_t)st->clut_mask, (uint32_t)st->clut_start };
    /* Hashing a texture's bytes on every draw costs more than drawing it, so the
     * content hash is memoised per texture state until the next frame boundary. */
    if (st->tex_host) meta[0] = 0;
    uint64_t ch = 77u;
    if (!st->tex_host && st->tex_fmt >= PSP_TPSM_T4 && st->tex_fmt <= PSP_TPSM_T32 && st->clut) ch = h64(st->clut, 1024, 99u);
    const uint64_t mk = h64(meta, sizeof meta, st->tex_host ? (uint64_t)(uintptr_t)st->tex_host ^ ch : ch);
    struct memo *mm = &g_memo[mk % 512];
    if (mm->epoch == g_epoch && mm->mk == mk) key = mm->content;
    else {
        if (st->tex_host) {
            key = h64(st->tex_host, (size_t)w * (size_t)h * 4, key ^ 0xABCDEFull);
        } else {
            const uint32_t rowb = (uint32_t)st->tex_bw * BPP[st->tex_fmt] / 8;
            uint32_t rows = (uint32_t)h;
            if (st->tex_swizzle) rows = (rows + 7u) & ~7u;
            uint32_t n = rowb * rows;
            const uint8_t *p = NULL;
            for (uint32_t i = 16; i >= 1 && n; i--) {          /* a 512-row buffer holding a 272-row picture: longest mapped prefix */
                uint32_t r = (rows * i / 16 + 7u) & ~7u;
                if (r == 0) break;
                n = rowb * r;
                p = (const uint8_t *)psp_mem_ptr(st->tex_addr, n);
                if (p) break;
            }
            if (p) key = h64(p, n, key);
            key = h64(&ch, sizeof ch, key);
        }
        mm->epoch = g_epoch; mm->mk = mk; mm->content = key;
    }
    key = h64(meta, sizeof meta, key);
    if (!key) key = 1;

    for (int i = g_tc_head[key % TC_BUCKETS]; i; i = g_tc[i - 1].next)
        if (g_tc[i - 1].key == key && g_tc[i - 1].live) { g_tc[i - 1].stamp = ++g_tc_clock; return g_tc[i - 1].id; }

    uint32_t *px = (uint32_t *)malloc((size_t)w * (size_t)h * 4);
    if (!px) return 0;
    if (st->tex_host) memcpy(px, st->tex_host, (size_t)w * (size_t)h * 4);
    else {
        psp_draw_state t = *st;
        t.tex_clamp_u = t.tex_clamp_v = 1;                 /* in range: wrap never matters while decoding */
        /* A 512-row buffer holding a 272-row picture (the movie frame at 0x04110000) runs off the end of VRAM:
         * decode only the rows that exist, like the software renderer; the rest stays black. */
        int vh = h;
        const uint32_t rowb = (uint32_t)st->tex_bw * BPP[st->tex_fmt] / 8;
        if (rowb && st->tex_fmt < PSP_TPSM_DXT1)
            while (vh > 0 && !psp_mem_ptr(st->tex_addr, rowb * (uint32_t)vh)) vh = vh > 8 ? (vh - 1) & ~7 : 0;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) px[y * w + x] = y < vh ? psp_tex_fetch(&t, x, y) : 0;
    }

    QL();
    while (g_tc_bytes + (uint64_t)w * h * 4 > TC_BYTES) { uint64_t before = g_tc_bytes; tc_evict_one(); if (g_tc_bytes == before) break; }
    int slot = -1;
    for (int i = 0; i < g_tc_used; i++) if (!g_tc[i].live) { slot = i; break; }
    if (slot < 0 && g_tc_used == TC_MAX) { tc_evict_one(); for (int i = 0; i < g_tc_used; i++) if (!g_tc[i].live) { slot = i; break; } }
    if (slot < 0) slot = g_tc_used++;
    tex_ent *e = &g_tc[slot];
    e->key = key; e->id = g_tc_nextid++; e->w = (uint32_t)w; e->h = (uint32_t)h; e->stamp = ++g_tc_clock; e->live = 1;
    e->next = g_tc_head[key % TC_BUCKETS];
    g_tc_head[key % TC_BUCKETS] = slot + 1;
    g_tc_bytes += (uint64_t)w * h * 4;
    gl_cmd *c = q_cmd();
    c->type = C_TEXUP; c->a = e->id; c->b = (uint32_t)w; c->c = (uint32_t)h; c->p = px;
    g_in.bytes += (size_t)w * h * 4;
    const uint32_t id = e->id;
    QU();
    return id;
}

/* ---- producer: backend entry points -------------------------------------- */

static uint32_t g_target, g_fbo_seen[16];
static int      g_nfbo_seen;

static int fbo_known(uint32_t a) {
    for (int i = 0; i < g_nfbo_seen; i++) if (g_fbo_seen[i] == a) return 1;
    return 0;
}

static int gl_init(int w, int h) { return g_tee ? psp_render_software.init(w, h) : 0; }
static void gl_shutdown(void) { }

static void gl_set_target(uint32_t addr, uint32_t stride, int fmt) {
    if (g_tee) psp_render_software.set_target(addr, stride, fmt);
    if (!g_attached || addr == g_target) return;        /* stride/format changes do not change the FBO */
    g_target = addr;
    if (!fbo_known(addr) && g_nfbo_seen < 16) g_fbo_seen[g_nfbo_seen++] = addr;
    QL();
    gl_cmd *c = q_cmd(); c->type = C_TARGET; c->a = addr; c->b = stride; c->c = (uint32_t)fmt;
    QU();
}

static char g_shot_path[640];

/* Attached to a C_PRESENT when the frame is to be saved and/or compared with the software renderer. */
typedef struct { char path[640]; uint32_t *sw; } present_aux;
static uint32_t g_tee_pa, g_tee_ps, g_tee_pf;

static void gl_present(void) {
    g_epoch++;
    if (g_tee) psp_render_software.present();
    if (!g_attached) return;
    uint32_t a, s, f;
    psp_display_info(&a, &s, &f);
    if (!a) return;
    present_aux *aux = NULL;
    if (g_shot_path[0] || g_tee) {
        aux = (present_aux *)calloc(1, sizeof *aux);
        if (aux) {
            memcpy(aux->path, g_shot_path, sizeof aux->path);
            g_shot_path[0] = 0;
            /* The GE may still be finishing the frame being shown, so the software copy of the *previous*
             * frame is read now (a double-buffered game leaves it alone until it flips back). */
            if (g_tee && g_tee_pa) {
                aux->sw = (uint32_t *)malloc(480 * 272 * 4);
                if (aux->sw) {
                    const uint32_t bpp = g_tee_pf == 3 ? 4u : 2u;
                    for (uint32_t y = 0; y < 272; y++)
                        for (uint32_t x = 0; x < 480; x++) {
                            const uint32_t at = g_tee_pa + (y * g_tee_ps + x) * bpp;
                            aux->sw[y * 480 + x] = psp_color_expand(bpp == 4 ? psp_read32(at) : psp_read16(at), (int)g_tee_pf) | 0xFF000000u;
                        }
                }
            }
        }
    }
    g_tee_pa = a; g_tee_ps = s; g_tee_pf = f;
    QL();
    gl_cmd *c = q_cmd(); c->type = C_PRESENT; c->a = a; c->b = s; c->c = f; c->p = aux;
    QU();
}

void psp_gl_shot(const char *path) {
    uint32_t a, s, f;
    psp_display_info(&a, &s, &f);
    if (!g_attached || !fbo_known(a)) { psp_display_capture(path); return; }   /* CPU-drawn frame: VRAM is the truth */
    snprintf(g_shot_path, sizeof g_shot_path, "%s", path);
}

static void gl_finish(void) { if (g_tee) psp_render_software.finish(); }

static float zclamp(float z) { return z < 0.0f ? 0.0f : (z > 65535.0f ? 65535.0f : z); }

static void gl_draw_(int prim, const psp_vertex *v, int count, const psp_draw_state *st);
static void gl_draw(int prim, const psp_vertex *v, int count, const psp_draw_state *st) {
    if (g_tee) psp_render_software.draw(prim, v, count, st);
    const uint64_t t0 = NOWUS();
    gl_draw_(prim, v, count, st);
    g_prod_us += NOWUS() - t0;
}
static void gl_draw_(int prim, const psp_vertex *v, int count, const psp_draw_state *st) {
    if (!g_attached || !g_target) return;
    if (prim != PSP_PRIM_SPRITES && prim != PSP_PRIM_TRIANGLES && prim != PSP_PRIM_TRIANGLE_STRIP &&
        prim != PSP_PRIM_TRIANGLE_FAN) return;                 /* points, lines: not yet (the software path skips them too) */

    gl_state s;
    memset(&s, 0, sizeof s);
    float dw = 1.0f, dh = 1.0f;
    if (!st->clear && st->tex_enable && st->tex_w > 0 && st->tex_h > 0 && st->tex_bw > 0 && st->tex_fmt <= PSP_TPSM_DXT5) {
        if (!st->tex_host && fbo_known(st->tex_addr)) {         /* render-to-texture: sample the FBO itself */
            if (st->tex_addr == g_target) return;               /* feedback loop: undefined on a GPU */
            s.fbo_tex = st->tex_addr; s.ten = 1; dh = 272.0f;
            dw = ((float)g_fwpx / (float)g_scale) * 480.0f / g_wu;   /* FBO holds the widened picture: 480 guest texels span the visible width */
        } else {
            s.tex = tex_get(st);
            if (s.tex) { s.ten = 1; dw = (float)st->tex_w; dh = (float)st->tex_h; }
        }
    }
    s.clamp_u = (uint8_t)st->tex_clamp_u; s.clamp_v = (uint8_t)st->tex_clamp_v; s.linear = (uint8_t)(st->tex_linear != 0);
    s.func = (uint8_t)st->tex_func; s.talpha = (uint8_t)(st->tex_alpha != 0); s.tdouble = (uint8_t)(st->tex_double != 0);
    s.env = st->tex_env; s.gouraud = (uint8_t)(st->gouraud != 0);
    s.clear = (uint8_t)(st->clear != 0); s.clear_color = (uint8_t)(st->clear_color != 0);
    s.clear_alpha = (uint8_t)(st->clear_alpha != 0); s.clear_depth = (uint8_t)(st->clear_depth != 0);
    s.blend = (uint8_t)(st->blend != 0); s.bsrc = (uint8_t)st->blend_src; s.bdst = (uint8_t)st->blend_dst;
    s.bop = (uint8_t)st->blend_op; s.sfix = st->blend_sfix; s.dfix = st->blend_dfix;
    s.atest = (uint8_t)(st->atest != 0); s.afunc = (uint8_t)st->atest_func; s.aref = (uint8_t)st->atest_ref;
    s.amask = (uint8_t)st->atest_mask;
    s.ztest = (uint8_t)(st->ztest != 0); s.zfunc = (uint8_t)st->zfunc; s.zwrite = (uint8_t)(st->zwrite != 0);
    if (st->fog && !st->through && !st->clear) { s.fog = 1; s.fog_end = st->fog_end; s.fog_slope = st->fog_slope; s.fog_color = st->fog_color; }
    /* widescreen: how this draw's x maps into the frame (per primitive below); the scissor follows the draw's
     * widest mode. s.sc is in FBO pixels from here on. */
    int dmode = (st->through && !st->clear) ? WS_CENTER : WS_3D;
    if (dmode == WS_CENTER) {
        for (int i = 0; dmode == WS_CENTER && i + 1 < count && prim == PSP_PRIM_SPRITES; i += 2)
            if (ws_prim_mode(1, 0, &v[i], 2) == WS_STRETCH) dmode = WS_STRETCH;
        /* triangles (rings, vignettes, meshes) are classified as a whole: one triangle of a ring spans little */
        if (prim != PSP_PRIM_SPRITES && count > 0 && ws_prim_mode(1, 0, v, count) == WS_STRETCH) dmode = WS_STRETCH;
    }
    {
        const int xa = st->sc_x0 < 0 ? 0 : st->sc_x0, ya = st->sc_y0 < 0 ? 0 : st->sc_y0;
        const int xb = st->sc_x1 > 511 ? 511 : st->sc_x1, yb = st->sc_y1 > 271 ? 271 : st->sc_y1;
        s.sc[0] = (int16_t)floorf(ws_map_x(dmode, (float)xa, g_wu) * (float)g_scale + 0.001f);
        s.sc[2] = (int16_t)(ceilf(ws_map_x(dmode, (float)(xb + 1), g_wu) * (float)g_scale - 0.001f) - 1.0f);
        s.sc[1] = (int16_t)(ya * g_scale); s.sc[3] = (int16_t)((yb + 1) * g_scale - 1);
    }

    const float iu = 1.0f / dw, iv = 1.0f / dh;
#define MKV(o, p) do { const psp_vertex *pv_ = (p); const float q_ = pv_->w > 0.0f ? 1.0f / pv_->w : 1.0f; \
        (o).x = ws_map_x(pm_, (float)pv_->x, g_wu); (o).y = (float)pv_->y; (o).z = zclamp(pv_->z); \
        (o).u = pv_->u * iu * q_; (o).v = pv_->v * iv * q_; (o).q = q_; (o).col = pv_->rgba; } while (0)

    /* worst case 6 vertices per sprite pair, 3 per triangle */
    size_t maxv = prim == PSP_PRIM_SPRITES ? (size_t)(count / 2) * 6 : (size_t)(count > 2 ? count - 2 : 0) * 3;
    if (!maxv) return;
    gl_vert *tmp = (gl_vert *)malloc(maxv * sizeof(gl_vert));
    if (!tmp) return;
    size_t n = 0;
    int pm_ = WS_3D;
    if (prim == PSP_PRIM_SPRITES) {
        for (int i = 0; i + 1 < count; i += 2) {
            const psp_vertex *a = &v[i], *b = &v[i + 1];
            if (a->x == b->x || a->y == b->y) continue;
            pm_ = ws_prim_mode(st->through, st->clear, a, 2);
            if (pm_ == WS_CENTER && st->tex_enable) pm_ = WS_PLAIN;   /* only untextured masks/bars bleed to the edges */
            psp_vertex c0 = *b, c1 = *b, c2 = *a, c3 = *a;
            c0.x = a->x; c0.y = a->y; c0.u = a->u; c0.v = a->v;      /* top-left */
            c1.x = b->x; c1.y = a->y; c1.u = b->u; c1.v = a->v;      /* top-right */
            c2.x = b->x; c2.y = b->y; c2.u = b->u; c2.v = b->v;      /* bottom-right */
            c3.x = a->x; c3.y = b->y; c3.u = a->u; c3.v = b->v;      /* bottom-left */
            c0.w = c1.w = c2.w = c3.w = b->w;                         /* constant: still affine; the fog needs it */
            c0.z = c1.z = c2.z = c3.z = b->z;
            c0.rgba = c1.rgba = c2.rgba = c3.rgba = b->rgba;
            const psp_vertex *q[6] = { &c0, &c1, &c2, &c0, &c2, &c3 };
            for (int k = 0; k < 6; k++) MKV(tmp[n + (size_t)k], q[k]);
            n += 6;
        }
    } else {
        for (int i = 0; i + 2 < count; i++) {
            const psp_vertex *a, *b, *c;
            if (prim == PSP_PRIM_TRIANGLES)      { if (i % 3) continue; a = &v[i]; b = &v[i + 1]; c = &v[i + 2]; }
            else if (prim == PSP_PRIM_TRIANGLE_STRIP) { a = &v[i]; b = &v[i + 1]; c = &v[i + 2]; }
            else { a = &v[0]; b = &v[i + 1]; c = &v[i + 2]; if (i + 2 >= count) break; }
            if (a->behind || b->behind || c->behind) continue;
            pm_ = (dmode == WS_CENTER && st->tex_enable) ? WS_PLAIN : dmode;
            MKV(tmp[n], a); MKV(tmp[n + 1], b); MKV(tmp[n + 2], c);
            n += 3;
        }
    }
#undef MKV
    if (n) {
        QL();
        q_backpressure();
        gl_cmd *last = g_in.ncmd ? &g_in.cmd[g_in.ncmd - 1] : NULL;
        gl_vert *dst = q_verts(n);
        memcpy(dst, tmp, n * sizeof(gl_vert));
        if (last && last->type == C_DRAW && !memcmp(&last->st, &s, sizeof s)) last->b += (uint32_t)n;   /* batch: same state */
        else {
            gl_cmd *c = q_cmd();
            c->type = C_DRAW; c->a = (uint32_t)(g_in.nvert - n); c->b = (uint32_t)n; c->st = s;
        }
        QU();
    }
    free(tmp);
}

/* The movie decoder converts straight into a framebuffer: pick the pixels up
 * and hand them to the FBO that stands for that address. */
static void gl_vram_write(uint32_t addr, uint32_t stride, int fmt, int w, int h) {
    g_epoch++;
    /* (the software copy lives in VRAM, which the movie decoder has already written) */
    if (!g_attached || !fbo_known(addr) || w <= 0 || h <= 0 || w > 512 || h > 272) return;
    uint32_t *px = (uint32_t *)malloc((size_t)w * (size_t)h * 4);
    if (!px) return;
    const uint32_t bpp = fmt == 3 ? 4u : 2u;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const uint32_t at = addr + ((uint32_t)y * stride + (uint32_t)x) * bpp;
            px[y * w + x] = psp_color_expand(bpp == 4 ? psp_read32(at) : psp_read16(at), fmt) | 0xFF000000u;
        }
    QL();
    gl_cmd *c = q_cmd(); c->type = C_UPLOAD; c->a = addr; c->b = (uint32_t)w; c->c = (uint32_t)h; c->p = px;
    g_in.bytes += (size_t)w * h * 4;
    QU();
}

const psp_render_backend psp_render_gl = {
    "gl", gl_init, gl_shutdown, gl_set_target, gl_draw, gl_finish, gl_present, gl_vram_write
};

/* ---- consumer ------------------------------------------------------------ */

typedef struct { uint32_t addr; GLuint fbo, color, depth; } gl_fbo;
#define MAX_FBO 16
static gl_fbo   g_fbos[MAX_FBO];
static int      g_nfbos;
static GLuint   g_prog, g_vao, g_vbo, g_samp[8], g_pfbo, g_ptex, g_ufbo, g_utex;
static GLuint   g_dtex, g_pbo[2], g_wfbo, g_wtex;
static int      g_pbo_i, g_pbo_full;
static GLint    u_fog, u_fogr;
static GLint    u_sb, u_bsrc, u_bdst, u_bop, u_dst, u_sfixc, u_dfixc;
static GLint    u_inv, u_tex, u_ten, u_func, u_ta, u_dbl, u_gour, u_clear, u_amode, u_atest, u_env, u_sfix;
static GLuint  *g_gltex; static size_t g_gltex_n;
static uint32_t g_shown;
static int      g_gl_ready, g_gl_failed;
static gl_fbo  *g_cur;
static GLuint   g_bound_fbo = (GLuint)-1;

#define FW g_fwpx
#define FH (272 * g_scale)

static gl_fbo *fbo_get(uint32_t addr) {
    for (int i = 0; i < g_nfbos; i++) if (g_fbos[i].addr == addr) return &g_fbos[i];
    return NULL;
}

static gl_fbo *fbo_make(uint32_t addr) {
    if (g_nfbos == MAX_FBO) return NULL;
    gl_fbo *f = &g_fbos[g_nfbos];
    f->addr = addr;
    glGenTextures(1, &f->color); glGenTextures(1, &f->depth); glGenFramebuffers(1, &f->fbo);
    glBindTexture(GL_TEXTURE_2D, f->color);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, FW, FH, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glBindTexture(GL_TEXTURE_2D, f->depth);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT32F, FW, FH, 0, GL_DEPTH_COMPONENT, GL_FLOAT, NULL);
    glBindFramebuffer(GL_FRAMEBUFFER, f->fbo); g_bound_fbo = f->fbo;
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, f->color, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, f->depth, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) fprintf(stderr, "gl: framebuffer incomplete\n");
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE); glDepthMask(GL_TRUE);
    glClearColor(0, 0, 0, 0); glClearDepth(1.0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    g_nfbos++;
    return f;
}

static GLuint compile(GLenum type, const char *src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) { char log[2048]; glGetShaderInfoLog(s, sizeof log, NULL, log); fprintf(stderr, "gl: shader: %s\n", log); return 0; }
    return s;
}

static int gl_setup(void) {
    GLuint vs = compile(GL_VERTEX_SHADER, VS), fs = compile(GL_FRAGMENT_SHADER, FS);
    if (!vs || !fs) return -1;
    g_prog = glCreateProgram();
    glAttachShader(g_prog, vs); glAttachShader(g_prog, fs); glLinkProgram(g_prog);
    GLint ok = 0; glGetProgramiv(g_prog, GL_LINK_STATUS, &ok);
    if (!ok) { char log[2048]; glGetProgramInfoLog(g_prog, sizeof log, NULL, log); fprintf(stderr, "gl: link: %s\n", log); return -1; }
#define U(n) glGetUniformLocation(g_prog, n)
    u_inv = U("u_inv"); u_tex = U("u_tex"); u_ten = U("u_ten"); u_func = U("u_func"); u_ta = U("u_ta"); u_dbl = U("u_dbl");
    u_gour = U("u_gour"); u_clear = U("u_clear"); u_amode = U("u_amode"); u_atest = U("u_atest"); u_env = U("u_env"); u_sfix = U("u_sfix");
    u_fog = U("u_fog"); u_fogr = U("u_fogr");
    u_sb = U("u_sb"); u_bsrc = U("u_bsrc"); u_bdst = U("u_bdst"); u_bop = U("u_bop"); u_dst = U("u_dst"); u_sfixc = U("u_sfixc"); u_dfixc = U("u_dfixc");
#undef U
    glGenVertexArrays(1, &g_vao); glGenBuffers(1, &g_vbo);
    glBindVertexArray(g_vao); glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
    glEnableVertexAttribArray(0); glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(gl_vert), (const void *)0);
    glEnableVertexAttribArray(1); glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(gl_vert), (const void *)12);
    glEnableVertexAttribArray(2); glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(gl_vert), (const void *)24);
    glGenSamplers(8, g_samp);
    for (int i = 0; i < 8; i++) {
        glSamplerParameteri(g_samp[i], GL_TEXTURE_WRAP_S, (i & 1) ? GL_CLAMP_TO_EDGE : GL_REPEAT);
        glSamplerParameteri(g_samp[i], GL_TEXTURE_WRAP_T, (i & 2) ? GL_CLAMP_TO_EDGE : GL_REPEAT);
        glSamplerParameteri(g_samp[i], GL_TEXTURE_MIN_FILTER, (i & 4) ? GL_LINEAR : GL_NEAREST);
        glSamplerParameteri(g_samp[i], GL_TEXTURE_MAG_FILTER, (i & 4) ? GL_LINEAR : GL_NEAREST);
    }
    glGenTextures(1, &g_ptex); glGenFramebuffers(1, &g_pfbo);   /* 480x272 present target */
    glBindTexture(GL_TEXTURE_2D, g_ptex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 480, 272, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glBindFramebuffer(GL_FRAMEBUFFER, g_pfbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_ptex, 0);
    glGenTextures(1, &g_utex); glGenFramebuffers(1, &g_ufbo);   /* CPU-written pixels land here, then blit */
    glBindTexture(GL_TEXTURE_2D, g_utex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 512, 272, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glBindFramebuffer(GL_FRAMEBUFFER, g_ufbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_utex, 0);
    glGenTextures(1, &g_wtex); glGenFramebuffers(1, &g_wfbo);   /* window-size (480S x 272S) present target */
    glBindTexture(GL_TEXTURE_2D, g_wtex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, g_wpx, 272 * g_scale, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glBindFramebuffer(GL_FRAMEBUFFER, g_wfbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_wtex, 0);
    glGenBuffers(2, g_pbo);                                     /* async readback of the presented frame */
    for (int i = 0; i < 2; i++) { glBindBuffer(GL_PIXEL_PACK_BUFFER, g_pbo[i]); glBufferData(GL_PIXEL_PACK_BUFFER, (GLsizeiptr)g_wpx * 272 * 4 * g_scale, NULL, GL_STREAM_READ); }
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    glGenTextures(1, &g_dtex);                                  /* destination copy for shader blending */
    glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, g_dtex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, FW, FH, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glActiveTexture(GL_TEXTURE0);
    glProvokingVertex(GL_LAST_VERTEX_CONVENTION);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1); glPixelStorei(GL_PACK_ALIGNMENT, 1);
    g_bound_fbo = (GLuint)-1;
    return 0;
}

int psp_gl_attach(void *(*getproc)(const char *), int scale) {
    int missing = 0;
#define X(r, n, a) n = (PFN_##n)getproc(#n); if (!n) { fprintf(stderr, "gl: missing %s\n", #n); missing++; }
    GLFUNCS(X)
#undef X
    if (missing) return -1;
    g_scale = scale < 1 ? 1 : (scale > 8 ? 8 : scale);
    g_wpx = 480 * g_scale; g_fwpx = 512 * g_scale; g_wu = 480.0f;
#if HAVE_THREADS
    host_mutex_init(&g_qm); host_cond_init(&g_qspace);
#endif
    { const char *t = getenv("RS_GL_TEE"); g_tee = t != NULL; if (t && atof(t) > 0.0) g_tee_thr = atof(t); }
    fprintf(stderr, "gl: %s, internal scale %d%s\n", (const char *)glGetString(GL_VERSION), g_scale, g_tee ? ", tee to software" : "");
    g_attached = 1;
    return 0;
}

static GLenum bfactor(int code, int dst_side, int *amode) {
    switch (code) {
    case 0:  return dst_side ? GL_SRC_COLOR : GL_DST_COLOR;
    case 1:  return dst_side ? GL_ONE_MINUS_SRC_COLOR : GL_ONE_MINUS_DST_COLOR;
    case 2:  return GL_SRC_ALPHA;
    case 3:  return GL_ONE_MINUS_SRC_ALPHA;
    case 4:  return GL_DST_ALPHA;
    case 5:  return GL_ONE_MINUS_DST_ALPHA;
    case 6:  *amode = 1; return GL_SRC_ALPHA;               /* 2 * srcalpha: shader writes min(2a,1) */
    case 7:  *amode = 2; return GL_SRC_ALPHA;               /* 1 - 2 * srcalpha: shader writes max(1-2a,0) */
    case 8:  return GL_DST_ALPHA;                           /* 2 * dstalpha: approximated */
    case 9:  return GL_ONE_MINUS_DST_ALPHA;
    default: return GL_CONSTANT_COLOR;
    }
}

static void bind_fbo(GLuint f) { if (g_bound_fbo != f) { glBindFramebuffer(GL_FRAMEBUFFER, f); g_bound_fbo = f; } }

static void exec_draw(const gl_cmd *c, const gl_state *s) {
    if (!g_cur) return;
    bind_fbo(g_cur->fbo);
    glViewport(0, 0, FW, FH);
    glUniform2f(u_inv, (float)g_scale / (float)g_fwpx, 1.0f / 272.0f);

    /* texture */
    GLuint tex = 0; int ten = 0;
    if (s->ten) {
        if (s->fbo_tex) { gl_fbo *f = fbo_get(s->fbo_tex); if (f && f != g_cur) { tex = f->color; ten = 1; } }
        else if (s->tex < g_gltex_n && g_gltex[s->tex]) { tex = g_gltex[s->tex]; ten = 1; }
    }
    glActiveTexture(GL_TEXTURE0);
    if (ten) {
        glBindTexture(GL_TEXTURE_2D, tex);
        glBindSampler(0, g_samp[(s->clamp_u ? 1 : 0) | (s->clamp_v ? 2 : 0) | (s->linear ? 4 : 0)]);
    }
    glUniform1i(u_ten, ten); glUniform1i(u_func, s->func); glUniform1i(u_ta, s->talpha); glUniform1i(u_dbl, s->tdouble);
    glUniform1i(u_gour, s->gouraud); glUniform1i(u_clear, s->clear);
    glUniform4f(u_fog, (float)(s->fog_color & 255) / 255.0f, (float)((s->fog_color >> 8) & 255) / 255.0f, (float)((s->fog_color >> 16) & 255) / 255.0f, s->fog ? 1.0f : 0.0f);
    glUniform2f(u_fogr, s->fog_end, s->fog_slope);
    glUniform3f(u_env, (float)(s->env & 255) / 255.0f, (float)((s->env >> 8) & 255) / 255.0f, (float)((s->env >> 16) & 255) / 255.0f);

    /* scissor (FBO pixels, inclusive; the producer has applied the widescreen mapping and S) */
    int x0 = s->sc[0] < 0 ? 0 : s->sc[0], y0 = s->sc[1] < 0 ? 0 : s->sc[1];
    int x1 = s->sc[2] > FW - 1 ? FW - 1 : s->sc[2], y1 = s->sc[3] > FH - 1 ? FH - 1 : s->sc[3];
    if (x1 < x0 || y1 < y0) return;
    glEnable(GL_SCISSOR_TEST);
    glScissor(x0, y0, x1 - x0 + 1, y1 - y0 + 1);

    int amode = 0, sfix_on = 0, sb = 0;
    if (s->clear) {
        glDisable(GL_BLEND);
        glColorMask(s->clear_color, s->clear_color, s->clear_color, s->clear_alpha);
        glEnable(GL_DEPTH_TEST); glDepthFunc(0x0207 /* ALWAYS */); glDepthMask(s->clear_depth ? GL_TRUE : GL_FALSE);
        glUniform4i(u_atest, 0, 1, 0, 255);
    } else {
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        if (s->ztest) { glEnable(GL_DEPTH_TEST); { static const GLenum ZF[8] = { 0x200, 0x207, 0x202, 0x205, 0x201, 0x203, 0x204, 0x206 }; glDepthFunc(ZF[s->zfunc & 7]); } glDepthMask(s->zwrite ? GL_TRUE : GL_FALSE); }
        else glDisable(GL_DEPTH_TEST);
        if (s->blend && (s->bop == 5 || s->bsrc == 8 || s->bsrc == 9 || s->bdst == 8 || s->bdst == 9)) {
            /* what fixed-function blending cannot do: absolute difference, 2 * destination alpha. The shader
             * blends against a copy of the destination (taken inside the scissor box). */
            glDisable(GL_BLEND);
            glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, g_dtex);
            glCopyTexSubImage2D(GL_TEXTURE_2D, 0, x0, y0, x0, y0, x1 - x0 + 1, y1 - y0 + 1);
            glActiveTexture(GL_TEXTURE0);
            sb = 1;
            glUniform1i(u_bsrc, s->bsrc); glUniform1i(u_bdst, s->bdst); glUniform1i(u_bop, s->bop);
            glUniform3f(u_sfixc, (float)(s->sfix & 255) / 255.0f, (float)((s->sfix >> 8) & 255) / 255.0f, (float)((s->sfix >> 16) & 255) / 255.0f);
            glUniform3f(u_dfixc, (float)(s->dfix & 255) / 255.0f, (float)((s->dfix >> 8) & 255) / 255.0f, (float)((s->dfix >> 16) & 255) / 255.0f);
        } else if (s->blend) {
            static const GLenum EQ[5] = { GL_FUNC_ADD, GL_FUNC_SUBTRACT, GL_FUNC_REVERSE_SUBTRACT, GL_MIN, GL_MAX };
            GLenum sf = bfactor(s->bsrc, 0, &amode);
            const GLenum df = bfactor(s->bdst, 1, &amode);
            if (s->bsrc == 10) {           /* SFIX: folded into the colour, so SFIX and DFIX can differ */
                sf = GL_ONE; sfix_on = 1;
                glUniform4f(u_sfix, (float)(s->sfix & 255) / 255.0f, (float)((s->sfix >> 8) & 255) / 255.0f, (float)((s->sfix >> 16) & 255) / 255.0f, 1.0f);
            }
            glEnable(GL_BLEND);
            glBlendEquationSeparate(EQ[s->bop > 4 ? 0 : s->bop], GL_FUNC_ADD);
            glBlendFuncSeparate(sf, df, GL_ONE, GL_ZERO);       /* destination alpha: the source's, as the software path stores it */
            const uint32_t fx = s->dfix;
            glBlendColor((float)(fx & 255) / 255.0f, (float)((fx >> 8) & 255) / 255.0f, (float)((fx >> 16) & 255) / 255.0f, 1.0f);
        } else glDisable(GL_BLEND);
        glUniform4i(u_atest, s->atest, s->afunc, s->aref, s->amask);
    }
    glUniform1i(u_sb, sb);
    glUniform1i(u_amode, amode);
    if (!sfix_on) glUniform4f(u_sfix, 1, 1, 1, 0);
    glDrawArrays(GL_TRIANGLES, (GLint)c->a, (GLsizei)c->b);
}

static int present_read(uint32_t addr, uint32_t *out);
static void ppm_save_wh(const char *path, const uint32_t *px, int w, int h) {
    FILE *fp = fopen(path, "wb");
    if (!fp) return;
    fprintf(fp, "P6\n%d %d\n255\n", w, h);
    for (int i = 0; i < w * h; i++) { const uint32_t c = px[i]; const uint8_t rgb[3] = { (uint8_t)c, (uint8_t)(c >> 8), (uint8_t)(c >> 16) }; fwrite(rgb, 1, 3, fp); }
    fclose(fp);
}
static void ppm_save(const char *path, const uint32_t *px) { ppm_save_wh(path, px, 480, 272); }

/* RS_GL_TEE=<threshold>: every draw also goes to the software rasteriser; each presented frame is compared
 * (mean absolute RGB difference, 0..255) and frames above the threshold are saved as tee_NNNNN_{gl,sw}.ppm
 * in RS_TEE_DIR (default "."), at most RS_TEE_MAX (default 40). */
static void present_aux_run(present_aux *x, uint32_t addr) {
    static uint32_t px[480 * 272], prev[480 * 272];
    static int n, saved, have_prev, last_saved = -1000;
    if (present_read(addr, px) != 0) return;
    if (x->path[0] && (g_scale > 1 || g_wpx != 480)) {                 /* a shot is taken at the internal resolution */
        gl_fbo *f = fbo_get(addr);
        const int W = g_wpx, H = 272 * g_scale;
        uint32_t *big = f ? (uint32_t *)malloc((size_t)W * H * 4) : NULL;
        if (big) {
            glDisable(GL_SCISSOR_TEST);
            glBindFramebuffer(GL_READ_FRAMEBUFFER, f->fbo); glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_wfbo);
            glBlitFramebuffer(0, 0, W, H, 0, 0, W, H, GL_COLOR_BUFFER_BIT, GL_NEAREST);
            glBindFramebuffer(GL_FRAMEBUFFER, g_wfbo); g_bound_fbo = g_wfbo;
            glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, big);
            ppm_save_wh(x->path, big, W, H);
            free(big);
        }
    } else if (x->path[0]) ppm_save(x->path, px);
    if (!g_tee) return;
    /* x->sw is the software copy of the frame shown by the previous present: compare it with the GL
     * frame kept from then. */
    if (x->sw && have_prev) {
        uint64_t sum = 0;
        for (int i = 0; i < 480 * 272; i++) {
            const uint32_t a = prev[i], b = x->sw[i];
            for (int k = 0; k < 24; k += 8) { const int d = (int)((a >> k) & 255) - (int)((b >> k) & 255); sum += (uint64_t)(d < 0 ? -d : d); }
        }
        const double diff = (double)sum / (480.0 * 272.0 * 3.0);
        n++;
        fprintf(stderr, "tee %d %.2f\n", n, diff);
        const char *mx = getenv("RS_TEE_MAX");
        if (diff > g_tee_thr && saved < (mx ? atoi(mx) : 40) && n - last_saved >= 25) {
            last_saved = n;
            const char *dir = getenv("RS_TEE_DIR");
            char p[700];
            snprintf(p, sizeof p, "%s/tee_%05d_gl.ppm", dir ? dir : ".", n); ppm_save(p, prev);
            snprintf(p, sizeof p, "%s/tee_%05d_sw.ppm", dir ? dir : ".", n); ppm_save(p, x->sw);
            saved++;
        }
    }
    memcpy(prev, px, sizeof prev);
    have_prev = 1;
}

static void exec(gl_queue *q) {
    if (!q->ncmd) return;
    glBindVertexArray(g_vao); glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(q->nvert * sizeof(gl_vert)), q->vert, GL_STREAM_DRAW);
    glUseProgram(g_prog); glUniform1i(u_tex, 0); glUniform1i(u_dst, 1);
    for (size_t i = 0; i < q->ncmd; i++) {
        const gl_cmd *c = &q->cmd[i];
        switch (c->type) {
        case C_TARGET: g_cur = fbo_get(c->a); if (!g_cur) g_cur = fbo_make(c->a); break;
        case C_DRAW:   exec_draw(c, &c->st); break;
        case C_TEXUP: {
            if (c->a >= g_gltex_n) {
                size_t n = g_gltex_n ? g_gltex_n : 1024;
                while (n <= c->a) n *= 2;
                g_gltex = (GLuint *)realloc(g_gltex, n * sizeof(GLuint));
                memset(g_gltex + g_gltex_n, 0, (n - g_gltex_n) * sizeof(GLuint));
                g_gltex_n = n;
            }
            glGenTextures(1, &g_gltex[c->a]);
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, g_gltex[c->a]);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)c->b, (GLsizei)c->c, 0, GL_RGBA, GL_UNSIGNED_BYTE, c->p);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            free(c->p);
            break;
        }
        case C_TEXFREE:
            if (c->a < g_gltex_n && g_gltex[c->a]) { glDeleteTextures(1, &g_gltex[c->a]); g_gltex[c->a] = 0; }
            break;
        case C_PRESENT:
            g_shown = c->a;
            if (c->p) { present_aux_run((present_aux *)c->p, c->a); free(((present_aux *)c->p)->sw); free(c->p); }
            break;
        case C_UPLOAD: {
            gl_fbo *f = fbo_get(c->a); if (!f) f = fbo_make(c->a);
            if (f) {
                glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, g_utex);
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, (GLsizei)c->b, (GLsizei)c->c, GL_RGBA, GL_UNSIGNED_BYTE, c->p);
                glDisable(GL_SCISSOR_TEST);
                glBindFramebuffer(GL_READ_FRAMEBUFFER, g_ufbo);
                glBindFramebuffer(GL_DRAW_FRAMEBUFFER, f->fbo); g_bound_fbo = (GLuint)-1;
                const GLint ox = g_wpx > 480 * g_scale ? (g_wpx - (GLint)c->b * g_scale) / 2 : 0;   /* widescreen: movie frames stay 4:3-ish, centred */
                if (ox > 0) { glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE); glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT); }
                glBlitFramebuffer(0, 0, (GLint)c->b, (GLint)c->c, ox, 0, ox + (GLint)c->b * g_scale, (GLint)c->c * g_scale, GL_COLOR_BUFFER_BIT, g_scale > 1 ? GL_LINEAR : GL_NEAREST);   /* movies etc.: smooth when upscaled */
            }
            free(c->p);
            break;
        }
        }
    }
    q->ncmd = 0; q->nvert = 0; q->bytes = 0;
}

/* A frame the CPU wrote (VRAM): S-times nearest, centred in the widescreen frame with black sides. */
static int cpu_frame(uint32_t *out) {
    static uint32_t tmp[480 * 272];
    if (psp_display_read(tmp) != 0) return -1;
    const int W = g_wpx, H = 272 * g_scale, ox = (W - 480 * g_scale) / 2;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            const int sx = x - ox;
            out[y * W + x] = (sx < 0 || sx >= 480 * g_scale) ? 0xFF000000u : tmp[(y / g_scale) * 480 + sx / g_scale];
        }
    return 0;
}

int psp_gl_frame(uint32_t *out) {
    if (!g_attached || g_gl_failed) { if (!g_attached || (g_scale == 1 && g_wpx == 480)) return psp_display_read(out); return cpu_frame(out); }
    if (!g_gl_ready) {
        if (gl_setup() != 0) { g_gl_failed = 1; return -1; }
        g_gl_ready = 1;
    }
    QL();
    gl_queue t = g_in; g_in = g_out; g_out = t;       /* swap: the producer carries on into the empty one */
    g_in.ncmd = g_in.nvert = g_in.bytes = 0;
#if HAVE_THREADS
    host_cond_broadcast(&g_qspace);
#endif
    QU();
    if (getenv("RS_GL_PROF")) { static int n; size_t nd = 0, nt = 0; for (size_t i = 0; i < g_out.ncmd; i++) { nd += g_out.cmd[i].type == C_DRAW; nt += g_out.cmd[i].type == C_TEXUP; }
        if (++n % 60 == 0 && g_prod_us) fprintf(stderr, "glprof: drain %d cmds %zu draws %zu texups %zu verts %zu | per 60 drains: record %llu ms, execute %llu ms\n", n, g_out.ncmd, nd, nt, g_out.nvert, (unsigned long long)(g_prod_us / 1000), (unsigned long long)(g_cons_us / 1000)); g_prod_us = g_cons_us = 0; }
    const uint64_t te = NOWUS();
    exec(&g_out);
    g_cons_us += NOWUS() - te;

    if (!g_shown) return -1;
    const int W = g_wpx, H = 272 * g_scale;
    gl_fbo *f = fbo_get(g_shown);
    if (!f) return cpu_frame(out);                    /* shown memory the GPU never drew: the CPU wrote it */
    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, f->fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_wfbo);
    glBlitFramebuffer(0, 0, W, H, 0, 0, W, H, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, g_wfbo); g_bound_fbo = g_wfbo;
    /* Read back through two pixel-pack buffers: this frame's copy starts now and is collected next time, so the
     * CPU never waits for the GPU (the window shows the frame one UI tick late). */
    glBindBuffer(GL_PIXEL_PACK_BUFFER, g_pbo[g_pbo_i]);
    glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, (void *)0);
    g_pbo_i ^= 1;
    int ret = -1;
    if (g_pbo_full) {
        glBindBuffer(GL_PIXEL_PACK_BUFFER, g_pbo[g_pbo_i]);
        const uint32_t *m = (const uint32_t *)glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, (GLsizeiptr)W * H * 4, GL_MAP_READ_BIT);
        if (m) { for (int i = 0; i < W * H; i++) out[i] = m[i] | 0xFF000000u; glUnmapBuffer(GL_PIXEL_PACK_BUFFER); ret = 0; }
    }
    g_pbo_full = 1;
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    return ret;
}

int psp_gl_scale(void) { return g_scale; }
int psp_gl_width(void) { return g_wpx; }

/* RS_ASPECT / the "Formato" setting: "16:9", "21:9", ... ("" = original). Call after psp_gl_attach and
 * before the game runs: it also tells the game (psp_aspect_hi/lo, read by the imm_var hints) so its projection
 * and culling use the wider aspect. The original aspect leaves everything byte-identical. */
void psp_gl_set_aspect(const char *spec) {
    const float orig = 480.0f / 272.0f, a = ws_aspect_parse(spec);
    if (a <= orig + 1e-4f) { g_wpx = 480 * g_scale; g_wu = 480.0f; }
    else {
        g_wpx = (int)floorf(272.0f * (float)g_scale * a + 0.5f);
        g_wu = (float)g_wpx / (float)g_scale;
        ws_aspect_bits(a, &psp_aspect_hi, &psp_aspect_lo);
    }
    g_fwpx = g_wpx + 32 * g_scale;
    fprintf(stderr, "gl: aspect %.4f, frame %dx%d\n", a > orig + 1e-4f ? a : orig, g_wpx, 272 * g_scale);
}

static int present_read(uint32_t addr, uint32_t *out) {
    gl_fbo *f = fbo_get(addr);
    if (!f) return psp_display_read(out);             /* shown memory the GPU never drew: the CPU wrote it */
    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, f->fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_pfbo);
    glBlitFramebuffer(0, 0, g_wpx, 272 * g_scale, 0, 0, 480, 272, GL_COLOR_BUFFER_BIT, g_scale > 1 ? GL_LINEAR : GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, g_pfbo); g_bound_fbo = g_pfbo;
    glReadPixels(0, 0, 480, 272, GL_RGBA, GL_UNSIGNED_BYTE, out);
    for (int i = 0; i < 480 * 272; i++) out[i] |= 0xFF000000u;
    return 0;
}
