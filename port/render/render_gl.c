/*
 * Native OpenGL 3.3 renderer for the PC port.
 *
 * Game records are drawn directly: asset display lists were converted to
 * triangle batches at bank load (asset_mesh.c), deform meshes come from the
 * native MdlMesh arrays, and dynamic/screen geometry is submitted through
 * the port_gfx entry points.  There is no display-list interpretation at
 * frame time.  Textures are decoded from the game's native Texture records
 * (big-endian N64 texel/palette data) into GL textures on demand.
 *
 * The scene renders into a 320x240 framebuffer; the window presents it
 * scaled.  Screenshot capture reads the same framebuffer back.
 */
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif
#include <GL/gl.h>
#include <GL/glext.h>

/* Windows' opengl32 import library only carries GL 1.1 entry points, so the
 * 3.3 core functions are loaded through SDL_GL_GetProcAddress at context
 * creation (the same code path works with a system libGL elsewhere). */
static PFNGLGENVERTEXARRAYSPROC pglGenVertexArrays;
static PFNGLBINDVERTEXARRAYPROC pglBindVertexArray;
static PFNGLDELETEVERTEXARRAYSPROC pglDeleteVertexArrays;
static PFNGLGENBUFFERSPROC pglGenBuffers;
static PFNGLDELETEBUFFERSPROC pglDeleteBuffers;
static PFNGLBINDBUFFERPROC pglBindBuffer;
static PFNGLBUFFERDATAPROC pglBufferData;
static PFNGLCREATESHADERPROC pglCreateShader;
static PFNGLSHADERSOURCEPROC pglShaderSource;
static PFNGLCOMPILESHADERPROC pglCompileShader;
static PFNGLCREATEPROGRAMPROC pglCreateProgram;
static PFNGLATTACHSHADERPROC pglAttachShader;
static PFNGLLINKPROGRAMPROC pglLinkProgram;
static PFNGLGETPROGRAMIVPROC pglGetProgramiv;
static PFNGLGETPROGRAMINFOLOGPROC pglGetProgramInfoLog;
static PFNGLDELETESHADERPROC pglDeleteShader;
static PFNGLDELETEPROGRAMPROC pglDeleteProgram;
static PFNGLGETUNIFORMLOCATIONPROC pglGetUniformLocation;
static PFNGLUSEPROGRAMPROC pglUseProgram;
static PFNGLUNIFORMMATRIX4FVPROC pglUniformMatrix4fv;
static PFNGLUNIFORMMATRIX3FVPROC pglUniformMatrix3fv;
static PFNGLUNIFORM1IPROC pglUniform1i;
static PFNGLUNIFORM1FPROC pglUniform1f;
static PFNGLUNIFORM2FPROC pglUniform2f;
static PFNGLUNIFORM2FVPROC pglUniform2fv;
static PFNGLUNIFORM3FVPROC pglUniform3fv;
static PFNGLGENFRAMEBUFFERSPROC pglGenFramebuffers;
static PFNGLDELETEFRAMEBUFFERSPROC pglDeleteFramebuffers;
static PFNGLBINDFRAMEBUFFERPROC pglBindFramebuffer;
static PFNGLFRAMEBUFFERTEXTURE2DPROC pglFramebufferTexture2D;
static PFNGLGENRENDERBUFFERSPROC pglGenRenderbuffers;
static PFNGLDELETERENDERBUFFERSPROC pglDeleteRenderbuffers;
static PFNGLBINDRENDERBUFFERPROC pglBindRenderbuffer;
static PFNGLRENDERBUFFERSTORAGEPROC pglRenderbufferStorage;
static PFNGLFRAMEBUFFERRENDERBUFFERPROC pglFramebufferRenderbuffer;
static PFNGLCHECKFRAMEBUFFERSTATUSPROC pglCheckFramebufferStatus;
static PFNGLACTIVETEXTUREPROC pglActiveTexture;
static PFNGLGENERATEMIPMAPPROC pglGenerateMipmap;
static PFNGLENABLEVERTEXATTRIBARRAYPROC pglEnableVertexAttribArray;
static PFNGLVERTEXATTRIBPOINTERPROC pglVertexAttribPointer;
static PFNGLBLITFRAMEBUFFERPROC pglBlitFramebuffer;
static PFNGLRENDERBUFFERSTORAGEMULTISAMPLEPROC pglRenderbufferStorageMultisample;

#define glGenVertexArrays pglGenVertexArrays
#define glBindVertexArray pglBindVertexArray
#define glDeleteVertexArrays pglDeleteVertexArrays
#define glGenBuffers pglGenBuffers
#define glDeleteBuffers pglDeleteBuffers
#define glBindBuffer pglBindBuffer
#define glBufferData pglBufferData
#define glCreateShader pglCreateShader
#define glShaderSource pglShaderSource
#define glCompileShader pglCompileShader
#define glCreateProgram pglCreateProgram
#define glAttachShader pglAttachShader
#define glLinkProgram pglLinkProgram
#define glGetProgramiv pglGetProgramiv
#define glGetProgramInfoLog pglGetProgramInfoLog
#define glDeleteShader pglDeleteShader
#define glDeleteProgram pglDeleteProgram
#define glGetUniformLocation pglGetUniformLocation
#define glUseProgram pglUseProgram
#define glUniformMatrix4fv pglUniformMatrix4fv
#define glUniformMatrix3fv pglUniformMatrix3fv
#define glUniform1i pglUniform1i
#define glUniform1f pglUniform1f
#define glUniform2f pglUniform2f
#define glUniform2fv pglUniform2fv
#define glUniform3fv pglUniform3fv
#define glGenFramebuffers pglGenFramebuffers
#define glDeleteFramebuffers pglDeleteFramebuffers
#define glBindFramebuffer pglBindFramebuffer
#define glFramebufferTexture2D pglFramebufferTexture2D
#define glGenRenderbuffers pglGenRenderbuffers
#define glDeleteRenderbuffers pglDeleteRenderbuffers
#define glBindRenderbuffer pglBindRenderbuffer
#define glRenderbufferStorage pglRenderbufferStorage
#define glFramebufferRenderbuffer pglFramebufferRenderbuffer
#define glCheckFramebufferStatus pglCheckFramebufferStatus
#define glActiveTexture pglActiveTexture
#define glGenerateMipmap pglGenerateMipmap
#define glEnableVertexAttribArray pglEnableVertexAttribArray
#define glVertexAttribPointer pglVertexAttribPointer
#define glBlitFramebuffer pglBlitFramebuffer
#define glRenderbufferStorageMultisample pglRenderbufferStorageMultisample

#include "port_gfx_internal.h"
#include "interpolate.h"
#include "draw.h"
#include "texbank.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef G_IM_FMT_RGBA
#define G_IM_FMT_RGBA 0
#endif
#ifndef G_IM_FMT_YUV
#define G_IM_FMT_YUV 1
#endif
#ifndef G_IM_FMT_CI
#define G_IM_FMT_CI 2
#endif
#ifndef G_IM_FMT_IA
#define G_IM_FMT_IA 3
#endif
#ifndef G_IM_FMT_I
#define G_IM_FMT_I 4
#endif
#ifndef G_IM_SIZ_4b
#define G_IM_SIZ_4b 0
#endif
#ifndef G_IM_SIZ_8b
#define G_IM_SIZ_8b 1
#endif
#ifndef G_IM_SIZ_16b
#define G_IM_SIZ_16b 2
#endif
#ifndef G_IM_SIZ_32b
#define G_IM_SIZ_32b 3
#endif

#ifdef GLOVER_PORT_HAVE_SDL3
#include <SDL3/SDL.h>
#endif

#define FB_W 320
#define FB_H 240
#define MAX_LIGHTS 8
#define TEX_HASH_BYTES_MAX 512

/* gTexMirror is defined by the game (src/game/main.c). */
extern u8 gTexMirror;

/* ---- renderer state ----------------------------------------------------- */

typedef struct TexEntry {
    const u8 *pixels;
    const u8 *palette;
    u16 width, height;
    s16 fmt, siz;
    int wrapS, wrapT;
    uint32_t pal_hash;
    unsigned gl;
    struct TexEntry *next;
} TexEntry;

typedef struct AssetNodeEntry {
    MdlNode *node;
    PortGfxAsset *asset;
    struct AssetNodeEntry *next;
} AssetNodeEntry;

static int sReady;
static int sWindowVisible;
static int sQuit;
static int sFullscreen;
static int sFullscreenBorderless = 1;
static int sDisplayW;          /* exclusive fullscreen resolution; 0 desktop */
static int sDisplayH;
static int sMonitor;           /* 0 auto/primary, 1..N */
static int sVsync;
static int sMsaaMode;          /* enum PortMsaaMode */
static int sCameraFov;         /* degrees; 0 = game's gViewFov */
static int (*sEventSink)(const void *event, void *ctx);
static void *sEventSinkCtx;
/* Enhancement display settings; defaults preserve the pre-menu look. */
static int sTexFilterMode = 2; /* trilinear */
static int sUpscaleMode;       /* automatic */
static int sWidescreen;        /* unlocked aspect follows the window */
static int sRenderResMode;     /* 0 window size (default), 1..4 = 1x/2x/4x/8x */
/* Scene framebuffer size: 320x240 at 4:3; with widescreen the height
 * stays 240 and the width follows the window aspect. */
static int sFbW = FB_W;
static int sFbH = FB_H;
static char sError[256];

#ifdef GLOVER_PORT_HAVE_SDL3
static void apply_fullscreen_state(void);
static SDL_Window *sWindow;
static SDL_GLContext sGlContext;
#endif
/* WGL fallback (SDL's own GL library loading fails on some Windows setups):
 * a plain SDL window plus a direct Win32 OpenGL context. */
static int sWglMode;
#ifdef _WIN32
static HDC sWinDc;
static HGLRC sWinRc;
static HWND sWinHwnd;
typedef HGLRC (WINAPI *PFNWGLCREATECONTEXTATTRIBSARBPROC)(HDC, HGLRC, const int *);
#endif

static unsigned sProgram;
static unsigned sFbo, sFboColor, sFboDepth;
static unsigned sFboMs, sMsColor, sMsDepth;
static int sMsSamples; /* allocated multisample count (0 = off/unavailable) */
static int sMsW, sMsH;
static unsigned sBlitVao, sBlitVbo;
static unsigned sDynVao, sDynVbo;
static PortGfxVertex *sDynVerts;
static size_t sDynCap;

static float sProj[16];      /* GL column-major */
static float sView[16];
static float sProj2D[16];
static int sFogEnabled;
static float sFogColor[3];
/* Hardware fog coefficients (gSPFogPosition's fm/fo), normalised by 255:
 * fogFactor = clamp(ndcZ * sFogMul + sFogOff, 0, 1) per vertex. */
static float sFogMul, sFogOff;
static PortGfxLight sLights[MAX_LIGHTS];
static int sLightCount;
static float sAmbient[3];
static int sDepthTest = 1;
static int sBlendState;
static float sPrimAlpha = 1.0f;
static float sClearColor[3];
static float sNearZ = 6.0f, sFarZ = 2000.0f;

static PortGfxStats sStats;
static TexEntry *sTexCache;
static AssetNodeEntry *sAssetNodes;
static PortGfxSpecialResolveFn sSpecialResolve;
static void *sSpecialCtx;

/* Only the newest snapshot owns drawable GL names. The older snapshot
 * supplies numeric poses/vertices, never game pointers or GPU resources. */
typedef struct Draw {
    float proj[16], view[16], model[16], uvScale[2];
    PortGfxLight lights[MAX_LIGHTS];
    float ambient[3], fogColor[3], fogMul, fogOff, fogConst, alpha;
    int lightCount, fog, depth, blend, translucent, cull, lit, alphaMode;
    unsigned texture, vao;
    size_t offset, count;
    uintptr_t owner, part;
    size_t sequence, link, match;
} Draw;

typedef struct Snapshot {
    Draw *draws;
    PortGfxVertex *vertices;
    size_t count, capacity, used, available;
    size_t buckets[1024]; /* indices plus one, so realloc cannot break links */
    float view[16], proj[16];
    int hasView;
} Snapshot;

static Snapshot sFrames[2], *sCurrent, *sPrevious;
static uintptr_t sOwner, sPart;
static size_t sSequence;
static int sCapturing, sHaveFrame;

static const char *const kVertexShader =
    "#version 330 core\n"
    "layout(location = 0) in vec3 aPos;\n"
    "layout(location = 1) in vec3 aNormal;\n"
    "layout(location = 2) in vec4 aColor;\n"
    "layout(location = 3) in vec2 aUV;\n"
    "uniform mat4 uProj;\n"
    "uniform mat4 uView;\n"
    "uniform mat4 uModel;\n"
    "uniform mat3 uNormalMat;\n"
    "uniform vec2 uUVScale;\n"
    "uniform vec2 uFogMulOff;\n"
    "out vec3 vNormal;\n"
    "out vec4 vColor;\n"
    "out vec2 vUV;\n"
    "noperspective out float vFog;\n"
    "void main() {\n"
    "    vec4 viewPos = uView * uModel * vec4(aPos, 1.0);\n"
    "    vec4 clipPos = uProj * viewPos;\n"
    "    vNormal = uNormalMat * aNormal;\n"
    "    vColor = aColor;\n"
    "    vUV = aUV * uUVScale;\n"
    /* Shade alpha is screen-linear. A corner behind the eye must stay
     * unfogged: dividing by negative w would turn it into a far vertex
     * and tint the visible part of the triangle before clipping. */
    "    vFog = clipPos.w > 0.0\n"
    "        ? clamp((clipPos.z / clipPos.w) * uFogMulOff.x + uFogMulOff.y, 0.0, 1.0)\n"
    "        : 0.0;\n"
    "    gl_Position = clipPos;\n"
    "}\n";

static const char *const kFragmentShader =
    "#version 330 core\n"
    "in vec3 vNormal;\n"
    "in vec4 vColor;\n"
    "in vec2 vUV;\n"
    "noperspective in float vFog;\n"
    "uniform sampler2D uTex;\n"
    "uniform int uUseTex;\n"
    "uniform int uLit;\n"
    "uniform float uAlphaScale;\n"
    "uniform int uAlphaFromTex;\n"
    "uniform int uAlphaFromVertex;\n"
    "uniform int uCutout;\n"
    "uniform int uPass3;\n"
    "uniform vec3 uAmbient;\n"
    "uniform vec3 uLightColor[8];\n"
    "uniform vec3 uLightDir[8];\n"
    "uniform int uLightCount;\n"
    "uniform int uFogEnabled;\n"
    "uniform int uFogConstEnabled;\n"
    "uniform float uFogConst;\n"
    "uniform vec3 uFogColor;\n"
    "uniform int uPresentMode;\n"
    "out vec4 fragColor;\n"
    "void main() {\n"
    "    vec4 tex = uUseTex != 0 ? texture(uTex, vUV) : vec4(1.0);\n"
    "    vec3 rgb;\n"
    "    vec3 shade = vColor.rgb;\n"
    "    if (uLit != 0) {\n"
    "        vec3 n = normalize(vNormal);\n"
    "        shade = uAmbient;\n"
    "        for (int i = 0; i < 8; i++) {\n"
    "            if (i >= uLightCount) break;\n"
    "            float d = max(dot(n, uLightDir[i]), 0.0);\n"
    "            shade += uLightColor[i] * d;\n"
    "        }\n"
    "    }\n"
    "    if (uPass3 != 0) {\n"
    "        rgb = uFogEnabled != 0 ? clamp(tex.rgb + shade, 0.0, 1.0)\n"
    "                               : tex.rgb;\n"
    "    } else if (uLit != 0) {\n"
    "        rgb = tex.rgb * shade;\n"
    "    } else {\n"
    "        rgb = tex.rgb * vColor.rgb;\n"
    "    }\n"
    "    if (uCutout != 0 && tex.a < 0.5) discard;\n"
    "    float a = uAlphaScale;\n"
    "    if (uAlphaFromTex != 0) a *= tex.a;\n"
    "    if (uAlphaFromVertex != 0) a *= vColor.a;\n"
    "    if (uFogEnabled != 0) {\n"
    "        float f = uFogConstEnabled != 0 ? uFogConst : vFog;\n"
    /* Fog blends RGB. The subsequent framebuffer blend still uses the
     * combiner's alpha, including zero for transparent sprite texels. */
    "        rgb = mix(rgb, uFogColor, f);\n"
    "    }\n"
    "    if (uPresentMode == 3) {\n"
    /* Optional CRT presentation: subtle scanlines aligned to the 240 game
     * lines (vUV spans the scene vertically during the final blit). */
    "        float scan = 0.84 + 0.16 * cos(vUV.y * 6.2831853 * 240.0);\n"
    "        rgb *= scan;\n"
    "    }\n"
    "    fragColor = vec4(rgb, a);\n"
    "}\n";

static void set_error(const char *msg) {
    snprintf(sError, sizeof(sError), "%s", msg != NULL ? msg : "unknown error");
}

static void mat_identity(float m[16]) {
    int i;
    for (i = 0; i < 16; i++) m[i] = 0.0f;
    m[0] = m[5] = m[10] = m[15] = 1.0f;
}

/* Transpose a game row-vector matrix (stored [row][col], v' = v * M) into a
 * GL column-major matrix. */
static void mat_transpose_rows(const f32 row[4][4], float out[16]) {
    int r, c;
    /* out is GL column-major: element (r, c) lives at out[c*4 + r] and must
     * hold row[c][r] (the transpose of the row-vector storage). */
    for (r = 0; r < 4; r++)
        for (c = 0; c < 4; c++)
            out[c * 4 + r] = row[c][r];
}

/* Column-major A * B (math). */
static void mat_mul(const float a[16], const float b[16], float out[16]) {
    float r[16];
    int i, j, k;
    for (i = 0; i < 4; i++) {
        for (j = 0; j < 4; j++) {
            float s = 0.0f;
            for (k = 0; k < 4; k++) s += a[k * 4 + i] * b[j * 4 + k];
            r[j * 4 + i] = s;
        }
    }
    memcpy(out, r, sizeof(r));
}

/* The window aspect when widescreen is on, else the scene's 4:3. */
static float wide_aspect(void) {
#ifdef GLOVER_PORT_HAVE_SDL3
    if (sWidescreen && sWindow != NULL) {
        int w = 0, h = 0;
        SDL_GetWindowSizeInPixels(sWindow, &w, &h);
        if (w > 0 && h > 0) {
            return (float)w / (float)h;
        }
    }
#endif
    return (float)sFbW / (float)sFbH;
}

static void mat_ortho_2d(float out[16]) {
    int i;
    float virtual_w = (float)FB_H * (sWidescreen ? wide_aspect() : 4.0f / 3.0f);
    for (i = 0; i < 16; i++) out[i] = 0.0f;
    /* Game 2D pixels (0..320 x 0..240) stay centred at the same size in
     * a wider scene: the virtual width follows the effective aspect (not
     * the framebuffer pixel width, which the render-resolution setting
     * scales), so HUD and text keep their 4:3 safe area undistorted. */
    out[0] = 2.0f / virtual_w;
    out[5] = -2.0f / (float)FB_H;
    out[10] = 1.0f;
    out[12] = -(float)FB_W / virtual_w;
    out[13] = 1.0f;
    out[15] = 1.0f;
}

static int msaa_requested_samples(void) {
    int want;
    GLint max_samples = 0;
    if (sMsaaMode <= 0 || sFboMs == 0 ||
        pglRenderbufferStorageMultisample == NULL) {
        return 0;
    }
    want = sMsaaMode == 1 ? 2 : sMsaaMode == 2 ? 4 : 8;
    glGetIntegerv(GL_MAX_SAMPLES, &max_samples);
    if (max_samples < 2) {
        return 0;
    }
    if (want > (int)max_samples) {
        want = (int)max_samples;
    }
    return want;
}

static void ensure_msaa_fb(void) {
    int want = msaa_requested_samples();
    if (want == 0) {
        sMsSamples = 0;
        sMsW = sMsH = 0;
        return;
    }
    if (sMsSamples == want && sMsW == sFbW && sMsH == sFbH) {
        return;
    }
    glBindRenderbuffer(GL_RENDERBUFFER, sMsColor);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, want, GL_RGBA8,
                                     sFbW, sFbH);
    glBindRenderbuffer(GL_RENDERBUFFER, sMsDepth);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, want, GL_DEPTH_COMPONENT24,
                                     sFbW, sFbH);
    glBindFramebuffer(GL_FRAMEBUFFER, sFboMs);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                              GL_RENDERBUFFER, sMsColor);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                              GL_RENDERBUFFER, sMsDepth);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        sMsSamples = 0;
        sMsW = sMsH = 0;
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        return;
    }
    sMsSamples = want;
    sMsW = sFbW;
    sMsH = sFbH;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

static unsigned scene_fbo(void) {
    return sMsSamples > 1 ? sFboMs : sFbo;
}

static void resolve_msaa(void) {
    if (sMsSamples <= 1 || sFboMs == 0 || pglBlitFramebuffer == NULL) {
        return;
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, sFboMs);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, sFbo);
    glBlitFramebuffer(0, 0, sFbW, sFbH, 0, 0, sFbW, sFbH,
                      GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

/* Resize the scene framebuffer for the current aspect and render
 * resolution: window size by default (height = window height, width
 * from the effective aspect), or a 1x/2x/4x/8x multiple of 320x240. */
static void ensure_fb_size(void) {
    int want_w = FB_W, want_h = FB_H;
    float aspect = sWidescreen ? wide_aspect() : 4.0f / 3.0f;

    mat_ortho_2d(sProj2D);
    if (sRenderResMode == 0) {
#ifdef GLOVER_PORT_HAVE_SDL3
        int w = 0, h = 0;
        if (sWindow != NULL) {
            SDL_GetWindowSizeInPixels(sWindow, &w, &h);
        }
        if (w > 0 && h > 0) {
            want_h = h;
            want_w = (int)((float)h * aspect + 0.5f);
        } else {
            want_w = FB_W * 3;
            want_h = FB_H * 3;
        }
#else
        want_w = FB_W * 3;
        want_h = FB_H * 3;
#endif
    } else {
        int mult = sRenderResMode == 1 ? 1 : sRenderResMode == 2 ? 2 :
                   sRenderResMode == 3 ? 4 : 8;
        want_h = FB_H * mult;
        want_w = (int)((float)want_h * aspect + 0.5f);
    }
    if (want_w < 16) want_w = 16;
    if (want_h < 16) want_h = 16;
    if (want_w > 8192) want_w = 8192;
    if (want_h > 8192) want_h = 8192;
    if (want_w == sFbW && want_h == sFbH) {
        ensure_msaa_fb();
        return;
    }
    glBindTexture(GL_TEXTURE_2D, sFboColor);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, want_w, want_h, 0, GL_RGBA,
                 GL_UNSIGNED_BYTE, NULL);
    glBindRenderbuffer(GL_RENDERBUFFER, sFboDepth);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, want_w, want_h);
    glBindFramebuffer(GL_FRAMEBUFFER, sFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                           sFboColor, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                              GL_RENDERBUFFER, sFboDepth);
    sFbW = want_w;
    sFbH = want_h;
    mat_ortho_2d(sProj2D);
    ensure_msaa_fb();
}

static int uniform_loc(const char *name) {
    return glGetUniformLocation(sProgram, name);
}

static unsigned compile_shader(GLenum type, const char *src) {
    unsigned sh = glCreateShader(type);
    glShaderSource(sh, 1, &src, NULL);
    glCompileShader(sh);
    return sh;
}

static int init_gl_program(void) {
    unsigned vs = compile_shader(GL_VERTEX_SHADER, kVertexShader);
    unsigned fs = compile_shader(GL_FRAGMENT_SHADER, kFragmentShader);
    char log[1024];
    GLint ok = 0;
    sProgram = glCreateProgram();
    glAttachShader(sProgram, vs);
    glAttachShader(sProgram, fs);
    glLinkProgram(sProgram);
    glGetProgramiv(sProgram, GL_LINK_STATUS, &ok);
    if (!ok) {
        glGetProgramInfoLog(sProgram, sizeof(log), NULL, log);
        set_error(log[0] != '\0' ? log : "shader link failed");
        glDeleteShader(vs);
        glDeleteShader(fs);
        glDeleteProgram(sProgram);
        sProgram = 0;
        return 0;
    }
    glDeleteShader(vs);
    glDeleteShader(fs);
    return 1;
}

static int resolve_gl_functions(void) {
    static const struct { const char *name; void **fn; } table[] = {
        { "glGenVertexArrays", (void **)&pglGenVertexArrays },
        { "glBindVertexArray", (void **)&pglBindVertexArray },
        { "glDeleteVertexArrays", (void **)&pglDeleteVertexArrays },
        { "glGenBuffers", (void **)&pglGenBuffers },
        { "glDeleteBuffers", (void **)&pglDeleteBuffers },
        { "glBindBuffer", (void **)&pglBindBuffer },
        { "glBufferData", (void **)&pglBufferData },
        { "glCreateShader", (void **)&pglCreateShader },
        { "glShaderSource", (void **)&pglShaderSource },
        { "glCompileShader", (void **)&pglCompileShader },
        { "glCreateProgram", (void **)&pglCreateProgram },
        { "glAttachShader", (void **)&pglAttachShader },
        { "glLinkProgram", (void **)&pglLinkProgram },
        { "glGetProgramiv", (void **)&pglGetProgramiv },
        { "glGetProgramInfoLog", (void **)&pglGetProgramInfoLog },
        { "glDeleteShader", (void **)&pglDeleteShader },
        { "glDeleteProgram", (void **)&pglDeleteProgram },
        { "glGetUniformLocation", (void **)&pglGetUniformLocation },
        { "glUseProgram", (void **)&pglUseProgram },
        { "glUniformMatrix4fv", (void **)&pglUniformMatrix4fv },
        { "glUniformMatrix3fv", (void **)&pglUniformMatrix3fv },
        { "glUniform1i", (void **)&pglUniform1i },
        { "glUniform1f", (void **)&pglUniform1f },
        { "glUniform2f", (void **)&pglUniform2f },
        { "glUniform2fv", (void **)&pglUniform2fv },
        { "glUniform3fv", (void **)&pglUniform3fv },
        { "glGenFramebuffers", (void **)&pglGenFramebuffers },
        { "glDeleteFramebuffers", (void **)&pglDeleteFramebuffers },
        { "glBindFramebuffer", (void **)&pglBindFramebuffer },
        { "glFramebufferTexture2D", (void **)&pglFramebufferTexture2D },
        { "glGenRenderbuffers", (void **)&pglGenRenderbuffers },
        { "glDeleteRenderbuffers", (void **)&pglDeleteRenderbuffers },
        { "glBindRenderbuffer", (void **)&pglBindRenderbuffer },
        { "glRenderbufferStorage", (void **)&pglRenderbufferStorage },
        { "glFramebufferRenderbuffer", (void **)&pglFramebufferRenderbuffer },
        { "glCheckFramebufferStatus", (void **)&pglCheckFramebufferStatus },
        { "glActiveTexture", (void **)&pglActiveTexture },
        { "glGenerateMipmap", (void **)&pglGenerateMipmap },
        { "glEnableVertexAttribArray", (void **)&pglEnableVertexAttribArray },
        { "glVertexAttribPointer", (void **)&pglVertexAttribPointer },
        { "glBlitFramebuffer", (void **)&pglBlitFramebuffer },
        { "glRenderbufferStorageMultisample", (void **)&pglRenderbufferStorageMultisample },
    };
    size_t i;
    for (i = 0; i < sizeof(table) / sizeof(table[0]); i++) {
#if defined(GLOVER_PORT_HAVE_SDL3) && defined(_WIN32)
        if (sWglMode) {
            *table[i].fn = (void *)wglGetProcAddress(table[i].name);
        } else {
            *table[i].fn = (void *)SDL_GL_GetProcAddress(table[i].name);
        }
#elif defined(GLOVER_PORT_HAVE_SDL3)
        *table[i].fn = (void *)SDL_GL_GetProcAddress(table[i].name);
        if (*table[i].fn == NULL) {
            char buf[160];
            snprintf(buf, sizeof(buf), "missing GL entry point %s", table[i].name);
            set_error(buf);
            return 0;
        }
#else
        (void)table;
        set_error("no GL loader available");
        return 0;
#endif
    }
    return 1;
}

static int init_gl_objects(void) {
    GLint major = 0, minor = 0;
    if (!resolve_gl_functions()) return 0;
    glGetIntegerv(GL_MAJOR_VERSION, &major);
    glGetIntegerv(GL_MINOR_VERSION, &minor);
    if (major < 3 || (major == 3 && minor < 3)) {
        char buf[128];
        snprintf(buf, sizeof(buf), "OpenGL 3.3 required, context is %d.%d", major, minor);
        set_error(buf);
        return 0;
    }
    if (!init_gl_program()) return 0;

    glGenFramebuffers(1, &sFbo);
    glGenTextures(1, &sFboColor);
    glBindTexture(GL_TEXTURE_2D, sFboColor);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, FB_W, FB_H, 0, GL_RGBA,
                 GL_UNSIGNED_BYTE, NULL);
    glGenRenderbuffers(1, &sFboDepth);
    glBindRenderbuffer(GL_RENDERBUFFER, sFboDepth);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, FB_W, FB_H);
    glBindFramebuffer(GL_FRAMEBUFFER, sFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                           sFboColor, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                              GL_RENDERBUFFER, sFboDepth);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        set_error("failed to create the 320x240 framebuffer");
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        return 0;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    glGenFramebuffers(1, &sFboMs);
    glGenRenderbuffers(1, &sMsColor);
    glGenRenderbuffers(1, &sMsDepth);
    sMsSamples = 0;
    sMsW = sMsH = 0;

    glGenVertexArrays(1, &sDynVao);
    glGenBuffers(1, &sDynVbo);
    /* Blit quad uses the dynamic VAO/VBO with its own uploaded data. */
    sBlitVao = sDynVao;
    sBlitVbo = sDynVbo;

    mat_identity(sProj);
    mat_identity(sView);
    mat_ortho_2d(sProj2D);
    glDisable(GL_DITHER);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    sReady = 1;
    return 1;
}

static void delete_gl_objects(void) {
    AssetNodeEntry *e = sAssetNodes;
    TexEntry *t = sTexCache;
    while (e != NULL) {
        AssetNodeEntry *next = e->next;
        size_t i;
        if (e->asset != NULL) {
            for (i = 0; i < e->asset->batch_count; i++) {
                if (e->asset->batches[i].vao != 0) glDeleteVertexArrays(1, &e->asset->batches[i].vao);
                if (e->asset->batches[i].vbo != 0) glDeleteBuffers(1, &e->asset->batches[i].vbo);
            }
        }
        free(e);
        e = next;
    }
    sAssetNodes = NULL;
    while (t != NULL) {
        TexEntry *next = t->next;
        if (t->gl != 0) glDeleteTextures(1, &t->gl);
        free(t);
        t = next;
    }
    sTexCache = NULL;
    if (sDynVao != 0) glDeleteVertexArrays(1, &sDynVao);
    if (sDynVbo != 0) glDeleteBuffers(1, &sDynVbo);
    if (sFbo != 0) glDeleteFramebuffers(1, &sFbo);
    if (sFboColor != 0) glDeleteTextures(1, &sFboColor);
    if (sFboDepth != 0) glDeleteRenderbuffers(1, &sFboDepth);
    if (sFboMs != 0) glDeleteFramebuffers(1, &sFboMs);
    if (sMsColor != 0) glDeleteRenderbuffers(1, &sMsColor);
    if (sMsDepth != 0) glDeleteRenderbuffers(1, &sMsDepth);
    if (sProgram != 0) glDeleteProgram(sProgram);
    sDynVao = sDynVbo = sFbo = sFboColor = sFboDepth = sProgram = 0;
    sFboMs = sMsColor = sMsDepth = 0;
    sMsSamples = 0;
    sMsW = sMsH = 0;
    sBlitVao = sBlitVbo = 0;
    free(sDynVerts);
    sDynVerts = NULL;
    sDynCap = 0;
}

/* ---- texture decode/upload ---------------------------------------------- */

static uint32_t palette_hash(const Texture *tex) {
    uint32_t h = 2166136261u;
    size_t n = 0, i;
    if (tex->palette == NULL) return h;
    if (tex->siz == G_IM_SIZ_4b) n = 16u * 2u;
    else if (tex->siz == G_IM_SIZ_8b) n = 256u * 2u;
    else return h;
    for (i = 0; i < n; i++) {
        h ^= tex->palette[i];
        h *= 16777619u;
    }
    return h;
}

static void decode_rgba5551(uint16_t v, unsigned char out[4]) {
    unsigned r = (v >> 11) & 31u;
    unsigned g = (v >> 6) & 31u;
    unsigned b = (v >> 1) & 31u;
    unsigned a = v & 1u;
    out[0] = (unsigned char)((r << 3) | (r >> 2));
    out[1] = (unsigned char)((g << 3) | (g >> 2));
    out[2] = (unsigned char)((b << 3) | (b >> 2));
    out[3] = a != 0 ? 255 : 0;
}

/* Texture-filter enhancement: 0 nearest, 1 bilinear, 2 trilinear
 * (mipmapped linear, the pre-menu behaviour). */
static void apply_tex_filter(unsigned glname) {
    int mag_filter, min_filter;

    switch (sTexFilterMode) {
    case 0:
        mag_filter = GL_NEAREST;
        min_filter = GL_NEAREST;
        break;
    case 1:
        mag_filter = GL_LINEAR;
        min_filter = GL_LINEAR;
        break;
    default:
        mag_filter = GL_LINEAR;
        min_filter = GL_LINEAR_MIPMAP_LINEAR;
        break;
    }
    glBindTexture(GL_TEXTURE_2D, glname);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, mag_filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, min_filter);
}

static unsigned upload_texture(Texture *tex, int wrapS, int wrapT) {
    TexEntry *e;
    unsigned char *rgba;
    size_t count, i;
    uint32_t hash;
    unsigned glname = 0;

    if (tex == NULL || tex->pixels == NULL || tex->width == 0 || tex->height == 0) {
        return 0;
    }
    if (wrapS == PORT_GFX_WRAP_DEFAULT)
        wrapS = tex->masks != 0 ? PORT_GFX_WRAP_REPEAT : PORT_GFX_WRAP_CLAMP;
    if (wrapT == PORT_GFX_WRAP_DEFAULT)
        wrapT = tex->maskt != 0 ? PORT_GFX_WRAP_REPEAT : PORT_GFX_WRAP_CLAMP;
    hash = palette_hash(tex);
    for (e = sTexCache; e != NULL; e = e->next) {
        if (e->pixels == tex->pixels && e->palette == tex->palette &&
            e->width == tex->width && e->height == tex->height &&
            e->fmt == tex->fmt && e->siz == tex->siz &&
            e->wrapS == wrapS && e->wrapT == wrapT && e->pal_hash == hash) {
            return e->gl;
        }
    }
    count = (size_t)tex->width * (size_t)tex->height;
    rgba = (unsigned char *)malloc(count * 4u);
    if (rgba == NULL) return 0;

    if (tex->siz == G_IM_SIZ_16b && tex->fmt == G_IM_FMT_IA) {
        for (i = 0; i < count; i++) {
            unsigned char inten = tex->pixels[i * 2u];
            unsigned char alpha = tex->pixels[i * 2u + 1u];
            rgba[i * 4u + 0u] = inten;
            rgba[i * 4u + 1u] = inten;
            rgba[i * 4u + 2u] = inten;
            rgba[i * 4u + 3u] = alpha;
        }
    } else if (tex->siz == G_IM_SIZ_16b) {
        for (i = 0; i < count; i++) {
            uint16_t v = (uint16_t)(((unsigned)tex->pixels[i * 2u] << 8) |
                                    tex->pixels[i * 2u + 1u]);
            decode_rgba5551(v, rgba + i * 4u);
        }
    } else if (tex->siz == G_IM_SIZ_32b) {
        for (i = 0; i < count; i++) {
            rgba[i * 4u + 0u] = tex->pixels[i * 4u + 0u];
            rgba[i * 4u + 1u] = tex->pixels[i * 4u + 1u];
            rgba[i * 4u + 2u] = tex->pixels[i * 4u + 2u];
            rgba[i * 4u + 3u] = tex->pixels[i * 4u + 3u];
        }
    } else if (tex->siz == G_IM_SIZ_8b) {
        const u8 *pal = tex->palette != NULL ? tex->palette : tex->pixels;
        for (i = 0; i < count; i++) {
            uint16_t v = (uint16_t)(((unsigned)pal[tex->pixels[i] * 2u] << 8) |
                                    pal[tex->pixels[i] * 2u + 1u]);
            decode_rgba5551(v, rgba + i * 4u);
        }
    } else if (tex->siz == G_IM_SIZ_4b) {
        const u8 *pal = tex->palette != NULL ? tex->palette : tex->pixels;
        for (i = 0; i < count; i++) {
            unsigned idx = (i & 1u) != 0 ? (tex->pixels[i / 2u] & 0x0Fu)
                                         : (tex->pixels[i / 2u] >> 4);
            uint16_t v = (uint16_t)(((unsigned)pal[idx * 2u] << 8) |
                                    pal[idx * 2u + 1u]);
            decode_rgba5551(v, rgba + i * 4u);
        }
    } else {
        memset(rgba, 0xFF, count * 4u);
    }

    glGenTextures(1, &glname);
    glBindTexture(GL_TEXTURE_2D, glname);
    apply_tex_filter(glname);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S,
                    wrapS == PORT_GFX_WRAP_MIRROR ? GL_MIRRORED_REPEAT :
                    wrapS == PORT_GFX_WRAP_CLAMP ? GL_CLAMP_TO_EDGE : GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T,
                    wrapT == PORT_GFX_WRAP_MIRROR ? GL_MIRRORED_REPEAT :
                    wrapT == PORT_GFX_WRAP_CLAMP ? GL_CLAMP_TO_EDGE : GL_REPEAT);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, tex->width, tex->height, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glGenerateMipmap(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, 0);
    free(rgba);

    e = (TexEntry *)calloc(1, sizeof(*e));
    if (e != NULL) {
        e->pixels = tex->pixels;
        e->palette = tex->palette;
        e->width = tex->width;
        e->height = tex->height;
        e->fmt = tex->fmt;
        e->siz = tex->siz;
        e->wrapS = wrapS;
        e->wrapT = wrapT;
        e->pal_hash = hash;
        e->gl = glname;
        e->next = sTexCache;
        sTexCache = e;
    }
    sStats.textures_uploaded++;
    return glname;
}

/* ---- draw plumbing ------------------------------------------------------ */

/* Cull modes use the G_CULL_* numbering (0 none, 1 front, 2 back, 3 both).
 * The game's matrices are row-vector with a y-down screen convention, so
 * its front faces wind counter-clockwise in GL window space. */
static void apply_cull(int cullMode) {
    if (cullMode == 0) {
        glDisable(GL_CULL_FACE);
        return;
    }
    glEnable(GL_CULL_FACE);
    glFrontFace(GL_CCW);
    glCullFace(cullMode == 1 ? GL_FRONT :
               cullMode == 2 ? GL_BACK : GL_FRONT_AND_BACK);
}

static void apply_state(const Draw *d) {
    if (d->depth) {
        glEnable(GL_DEPTH_TEST);
        glDepthMask(d->translucent ? GL_FALSE : GL_TRUE);
    } else {
        glDisable(GL_DEPTH_TEST);
        glDepthMask(GL_FALSE);
    }
    if (d->translucent || d->blend) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    } else {
        glDisable(GL_BLEND);
    }
}

static void set_common_uniforms(const Draw *draw) {
    float viewModel[16];
    float normalMat[9];
    int alphaMode = draw->alphaMode;
    float fogConst = draw->fogConst;
    int i;

    mat_mul(draw->view, draw->model, viewModel);
    normalMat[0] = viewModel[0]; normalMat[1] = viewModel[1]; normalMat[2] = viewModel[2];
    normalMat[3] = viewModel[4]; normalMat[4] = viewModel[5]; normalMat[5] = viewModel[6];
    normalMat[6] = viewModel[8]; normalMat[7] = viewModel[9]; normalMat[8] = viewModel[10];

    glUseProgram(sProgram);
    glUniformMatrix4fv(uniform_loc("uProj"), 1, GL_FALSE, draw->proj);
    glUniformMatrix4fv(uniform_loc("uView"), 1, GL_FALSE, draw->view);
    glUniformMatrix4fv(uniform_loc("uModel"), 1, GL_FALSE, draw->model);
    glUniformMatrix3fv(uniform_loc("uNormalMat"), 1, GL_FALSE, normalMat);
    glUniform1i(uniform_loc("uLit"), draw->lit);
    glUniform1f(uniform_loc("uAlphaScale"), draw->alpha);
    glUniform1i(uniform_loc("uAlphaFromTex"),
                (alphaMode & PORT_GFX_ALPHA_TEX) != 0 ? 1 : 0);
    glUniform1i(uniform_loc("uAlphaFromVertex"),
                (alphaMode & PORT_GFX_ALPHA_VTX) != 0 ? 1 : 0);
    glUniform1i(uniform_loc("uCutout"),
                (alphaMode & PORT_GFX_ALPHA_CUTOUT) != 0 ? 1 : 0);
    glUniform1i(uniform_loc("uPass3"),
                (alphaMode & PORT_GFX_PASS3_COLOR) != 0 ? 1 : 0);
    glUniform3fv(uniform_loc("uAmbient"), 1, draw->ambient);
    glUniform1i(uniform_loc("uLightCount"), draw->lightCount);
    for (i = 0; i < draw->lightCount; i++) {
        char name[24];
        float col[3], dir[3];
        float len;
        col[0] = draw->lights[i].r / 255.0f;
        col[1] = draw->lights[i].g / 255.0f;
        col[2] = draw->lights[i].b / 255.0f;
        dir[0] = (float)draw->lights[i].dx;
        dir[1] = (float)draw->lights[i].dy;
        dir[2] = (float)draw->lights[i].dz;
        len = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
        if (len > 0.0f) { dir[0] /= len; dir[1] /= len; dir[2] /= len; }
        else { dir[0] = 0.0f; dir[1] = 0.0f; dir[2] = 1.0f; }
        snprintf(name, sizeof(name), "uLightColor[%d]", i);
        glUniform3fv(uniform_loc(name), 1, col);
        snprintf(name, sizeof(name), "uLightDir[%d]", i);
        glUniform3fv(uniform_loc(name), 1, dir);
    }
    glUniform1i(uniform_loc("uPresentMode"), 0);
    glUniform1i(uniform_loc("uFogEnabled"), draw->fog);
    glUniform1i(uniform_loc("uFogConstEnabled"), fogConst >= 0.0f ? 1 : 0);
    glUniform1f(uniform_loc("uFogConst"), fogConst > 1.0f ? 1.0f :
                fogConst < 0.0f ? 0.0f : fogConst);
    glUniform3fv(uniform_loc("uFogColor"), 1, draw->fogColor);
    glUniform2f(uniform_loc("uFogMulOff"), draw->fogMul, draw->fogOff);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, draw->texture);
    glUniform1i(uniform_loc("uTex"), 0);
    glUniform1i(uniform_loc("uUseTex"), draw->texture != 0);
    glUniform2fv(uniform_loc("uUVScale"), 1, draw->uvScale);
}

static int ensure_dyn_capacity(size_t verts) {
    if (verts <= sDynCap) return 1;
    {
        size_t cap = sDynCap != 0 ? sDynCap : 1024;
        PortGfxVertex *grown;
        while (cap < verts) cap *= 2u;
        grown = (PortGfxVertex *)realloc(sDynVerts, cap * sizeof(PortGfxVertex));
        if (grown == NULL) return 0;
        sDynVerts = grown;
        sDynCap = cap;
    }
    return 1;
}

static void bind_dynamic(const PortGfxVertex *verts, size_t count) {
    glBindVertexArray(sDynVao);
    glBindBuffer(GL_ARRAY_BUFFER, sDynVbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(PortGfxVertex),
                          (const void *)offsetof(PortGfxVertex, x));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(PortGfxVertex),
                          (const void *)offsetof(PortGfxVertex, nx));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(PortGfxVertex),
                          (const void *)offsetof(PortGfxVertex, r));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, sizeof(PortGfxVertex),
                          (const void *)offsetof(PortGfxVertex, u));
    glBufferData(GL_ARRAY_BUFFER, count * sizeof(PortGfxVertex), verts,
                 GL_DYNAMIC_DRAW);
}

static void render_draw(const Draw *d, const PortGfxVertex *verts) {
    if (verts) bind_dynamic(verts, d->count);
    else glBindVertexArray(d->vao);
    apply_state(d);
    apply_cull(d->cull);
    set_common_uniforms(d);
    glDrawArrays(GL_TRIANGLES, 0, (GLsizei)d->count);
    glBindVertexArray(0);
    sStats.draws++;
    sStats.triangles += (unsigned long)(d->count / 3u);
}

void portGfxMotionKey(const void *owner, const void *part) {
    sOwner = (uintptr_t)owner;
    sPart = (uintptr_t)part;
    sSequence = 0;
}

static void save_draw(Draw *d, const PortGfxVertex *verts) {
    Snapshot *cur = sCurrent;
    if (cur->count == cur->capacity) {
        size_t cap = cur->capacity ? cur->capacity * 2 : 512;
        Draw *grown = realloc(cur->draws, cap * sizeof(*grown));
        if (!grown) goto failed;
        cur->draws = grown;
        cur->capacity = cap;
    }
    if (verts) {
        if (cur->used + d->count > cur->available) {
            size_t cap = (cur->used + d->count) * 2;
            PortGfxVertex *grown = realloc(cur->vertices, cap * sizeof(*grown));
            if (!grown) goto failed;
            cur->vertices = grown;
            cur->available = cap;
        }
        d->offset = cur->used;
        memcpy(cur->vertices + cur->used, verts, d->count * sizeof(*verts));
        cur->used += d->count;
    }
    /* Sort order and visibility change every tick. Only match a stable
     * owner, part and batch within that part, never a global draw index. */
    if (sOwner) {
        d->owner = sOwner;
        d->part = sPart;
        d->sequence = sSequence++;
        size_t bucket = ((sOwner >> 3) ^ (sPart >> 4) ^ d->sequence) & 1023;
        for (size_t n = sPrevious->buckets[bucket]; n; ) {
            const Draw *old = &sPrevious->draws[n-1];
            if (old->owner == d->owner && old->part == d->part &&
                old->sequence == d->sequence && old->vao == d->vao &&
                old->count == d->count && old->alphaMode == d->alphaMode) {
                d->match = n;
                break;
            }
            n = old->link;
        }
        d->link = cur->buckets[bucket];
        cur->buckets[bucket] = cur->count + 1;
    }
    cur->draws[cur->count++] = *d;
    return;
failed:
    set_error("out of memory recording interpolated frame");
    sQuit = 1;
}

static void submit_draw(unsigned vao, const PortGfxVertex *verts, size_t count,
                        const float modelCol[16], int lit, Texture *tex,
                        int wrapS, int wrapT, float alphaScale,
                        int alphaMode, int translucent, int depthOverride,
                        int uvTexelScale, int cullMode, int fogAllowed,
                        float fogConst) {
    Draw d = {0};
    if (!sReady || !count) return;
    memcpy(d.model, modelCol, sizeof(d.model));
    memcpy(d.proj, sProj, sizeof(d.proj));
    memcpy(d.view, sView, sizeof(d.view));
    memcpy(d.lights, sLights, sizeof(d.lights));
    memcpy(d.ambient, sAmbient, sizeof(d.ambient));
    memcpy(d.fogColor, sFogColor, sizeof(d.fogColor));
    d.lightCount = sLightCount;
    d.fogMul = sFogMul;
    d.fogOff = sFogOff;
    d.fogConst = fogConst;
    d.fog = fogConst >= 0 || (fogAllowed && sFogEnabled);
    d.alpha = alphaScale;
    d.alphaMode = alphaMode;
    d.depth = depthOverride < 0 ? sDepthTest : depthOverride;
    d.blend = sBlendState;
    d.translucent = translucent;
    d.cull = cullMode;
    d.lit = lit;
    d.vao = vao;
    d.count = count;
    d.texture = upload_texture(tex, wrapS, wrapT);
    d.uvScale[0] = d.uvScale[1] = 1;
    if (uvTexelScale && tex && tex->width && tex->height) {
        d.uvScale[0] = 1.0f / tex->width;
        d.uvScale[1] = 1.0f / tex->height;
    }
    if (sCapturing) save_draw(&d, verts);
    else render_draw(&d, verts);
}

/* ---- host lifecycle ----------------------------------------------------- */

#ifdef _WIN32
/* Create a 3.3 core WGL context on an existing SDL window (used when SDL's
 * own OpenGL library loading fails).  Returns 1 on success. */
static int init_wgl_context(void) {
    PIXELFORMATDESCRIPTOR pfd;
    int pf;
    HGLRC tempRc;
    PFNWGLCREATECONTEXTATTRIBSARBPROC createAttribs;
    static const int attribs[] = {
        0x2091, 3, /* WGL_CONTEXT_MAJOR_VERSION_ARB */
        0x2092, 3, /* WGL_CONTEXT_MINOR_VERSION_ARB */
        0x9126, 0x0001, /* WGL_CONTEXT_PROFILE_MASK_ARB: core */
        0
    };

    sWinHwnd = (HWND)SDL_GetPointerProperty(
        SDL_GetWindowProperties(sWindow), SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
    if (sWinHwnd == NULL) {
        set_error("no HWND for the SDL window");
        return 0;
    }
    sWinDc = GetDC(sWinHwnd);
    if (sWinDc == NULL) {
        set_error("GetDC failed");
        return 0;
    }
    memset(&pfd, 0, sizeof(pfd));
    pfd.nSize = (WORD)sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cDepthBits = 24;
    pfd.iLayerType = PFD_MAIN_PLANE;
    pf = ChoosePixelFormat(sWinDc, &pfd);
    if (pf == 0 || !SetPixelFormat(sWinDc, pf, &pfd)) {
        set_error("SetPixelFormat failed");
        ReleaseDC(sWinHwnd, sWinDc);
        sWinDc = NULL;
        return 0;
    }
    tempRc = wglCreateContext(sWinDc);
    if (tempRc == NULL || !wglMakeCurrent(sWinDc, tempRc)) {
        set_error("temporary WGL context failed");
        if (tempRc != NULL) wglDeleteContext(tempRc);
        ReleaseDC(sWinHwnd, sWinDc);
        sWinDc = NULL;
        return 0;
    }
    createAttribs = (PFNWGLCREATECONTEXTATTRIBSARBPROC)wglGetProcAddress(
        "wglCreateContextAttribsARB");
    if (createAttribs != NULL) {
        sWinRc = createAttribs(sWinDc, NULL, attribs);
    }
    wglMakeCurrent(NULL, NULL);
    wglDeleteContext(tempRc);
    if (sWinRc == NULL) {
        /* Fall back to a default (compatibility) context. */
        sWinRc = wglCreateContext(sWinDc);
        if (sWinRc == NULL) {
            set_error("wglCreateContext failed");
            ReleaseDC(sWinHwnd, sWinDc);
            sWinDc = NULL;
            return 0;
        }
    }
    if (!wglMakeCurrent(sWinDc, sWinRc)) {
        set_error("wglMakeCurrent failed");
        wglDeleteContext(sWinRc);
        sWinRc = NULL;
        ReleaseDC(sWinHwnd, sWinDc);
        sWinDc = NULL;
        return 0;
    }
    sWglMode = 1;
    /* Match SDL_GL_SetSwapInterval(0). A blocking swap here would also
     * stall the independent VI/audio clock on the WGL fallback. */
    typedef BOOL (WINAPI *SwapIntervalFn)(int);
    SwapIntervalFn swapInterval = (SwapIntervalFn)wglGetProcAddress("wglSwapIntervalEXT");
    if (swapInterval) swapInterval(0);
    return 1;
}

static void destroy_wgl_context(void) {
    if (sWinRc != NULL) {
        wglMakeCurrent(NULL, NULL);
        wglDeleteContext(sWinRc);
        sWinRc = NULL;
    }
    if (sWinDc != NULL && sWinHwnd != NULL) {
        ReleaseDC(sWinHwnd, sWinDc);
        sWinDc = NULL;
    }
    sWglMode = 0;
}
#endif /* _WIN32 */

int portGfxInit(int mode) {
    if (sReady) return 1;
    sError[0] = '\0';
    sQuit = 0;
    if (mode <= 0) {
        return 1; /* no window, no context: rendering stays off */
    }
#ifndef GLOVER_PORT_HAVE_SDL3
    set_error("OpenGL renderer built without SDL3");
    return 0;
#else
    {
        SDL_WindowFlags flags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE;
        if (mode == 1) flags |= SDL_WINDOW_HIDDEN;
        if (!SDL_InitSubSystem(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
            snprintf(sError, sizeof(sError), "SDL_InitSubSystem(VIDEO) failed: %s",
                     SDL_GetError());
            return 0;
        }
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
        SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
        SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
        sWindow = SDL_CreateWindow("Glover (PC port)", FB_W * 3, FB_H * 3, flags);
        if (sWindow != NULL) {
            sGlContext = SDL_GL_CreateContext(sWindow);
            if (sGlContext == NULL) {
                SDL_DestroyWindow(sWindow);
                sWindow = NULL;
            }
        }
        if (sWindow == NULL) {
#ifdef _WIN32
            /* SDL's OpenGL loading is unavailable; fall back to a plain
             * window with a direct WGL context. */
            SDL_ClearError();
            flags = SDL_WINDOW_RESIZABLE;
            if (mode == 1) flags |= SDL_WINDOW_HIDDEN;
            sWindow = SDL_CreateWindow("Glover (PC port)", FB_W * 3, FB_H * 3, flags);
            if (sWindow == NULL) {
                snprintf(sError, sizeof(sError), "SDL_CreateWindow failed: %s",
                         SDL_GetError());
                SDL_QuitSubSystem(SDL_INIT_VIDEO | SDL_INIT_EVENTS);
                return 0;
            }
            if (!init_wgl_context()) {
                SDL_DestroyWindow(sWindow);
                sWindow = NULL;
                SDL_QuitSubSystem(SDL_INIT_VIDEO | SDL_INIT_EVENTS);
                return 0;
            }
#else
            snprintf(sError, sizeof(sError), "SDL_CreateWindow failed: %s", SDL_GetError());
            SDL_QuitSubSystem(SDL_INIT_VIDEO | SDL_INIT_EVENTS);
            return 0;
#endif
        }
        if (!sWglMode) {
            SDL_GL_SetSwapInterval(sVsync ? 1 : 0);
        }
        sWindowVisible = mode == 2;
        if (sFullscreen && sWindow != NULL) {
            SDL_SetWindowFullscreen(sWindow, true);
        }
        if (!init_gl_objects()) {
            delete_gl_objects();
#ifdef _WIN32
            destroy_wgl_context();
#endif
            if (sGlContext != NULL) {
                SDL_GL_DestroyContext(sGlContext);
                sGlContext = NULL;
            }
            SDL_DestroyWindow(sWindow);
            sWindow = NULL;
            SDL_QuitSubSystem(SDL_INIT_VIDEO | SDL_INIT_EVENTS);
            return 0;
        }
        return 1;
    }
#endif
}

void portGfxShutdown(void) {
    for (int i = 0; i < 2; i++) {
        free(sFrames[i].draws);
        free(sFrames[i].vertices);
    }
    memset(sFrames, 0, sizeof(sFrames));
    sCurrent = sPrevious = NULL;
    sHaveFrame = sCapturing = 0;
    if (sReady) {
        delete_gl_objects();
        sReady = 0;
    }
#ifdef GLOVER_PORT_HAVE_SDL3
#ifdef _WIN32
    destroy_wgl_context();
#endif
    if (sGlContext != NULL) {
        SDL_GL_DestroyContext(sGlContext);
        sGlContext = NULL;
    }
    if (sWindow != NULL) {
        SDL_DestroyWindow(sWindow);
        sWindow = NULL;
    }
    SDL_QuitSubSystem(SDL_INIT_VIDEO | SDL_INIT_EVENTS);
#endif
    sWindowVisible = 0;
}

int portGfxReady(void) { return sReady; }
int portGfxIsWindowed(void) { return sWindowVisible; }
int portGfxShouldQuit(void) { return sQuit; }
void portGfxRequestQuit(void) { sQuit = 1; }
const char *portGfxLastError(void) { return sError[0] != '\0' ? sError : "no error"; }

int portGfxPumpEvents(void) {
#ifdef GLOVER_PORT_HAVE_SDL3
    SDL_Event ev;
    if (sWindow == NULL) return sQuit;
    while (SDL_PollEvent(&ev)) {
        if (sEventSink != NULL && sEventSink(&ev, sEventSinkCtx) != 0) {
            continue;
        }
        if (ev.type == SDL_EVENT_QUIT ||
            ev.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
            sQuit = 1;
        } else if (ev.type == SDL_EVENT_KEY_DOWN) {
            if (ev.key.scancode == SDL_SCANCODE_ESCAPE) {
                sQuit = 1;
            } else if (ev.key.scancode == SDL_SCANCODE_F11) {
                sFullscreen = !sFullscreen;
                apply_fullscreen_state();
            }
        }
    }
#endif
    return sQuit;
}

void portGfxSetEventSink(int (*sink)(const void *event, void *ctx), void *ctx) {
    sEventSink = sink;
    sEventSinkCtx = ctx;
}

uint64_t portGfxTicksNS(void) {
#ifdef GLOVER_PORT_HAVE_SDL3
    return (uint64_t)SDL_GetTicksNS();
#else
    return 0;
#endif
}

void portGfxDelayNS(uint64_t ns) {
#ifdef GLOVER_PORT_HAVE_SDL3
    SDL_DelayPrecise(ns);
#else
    (void)ns;
#endif
}

/* ---- frame / view state ------------------------------------------------- */

double portGfxRefreshHz(void) {
    SDL_DisplayID id = SDL_GetDisplayForWindow(sWindow);
    const SDL_DisplayMode *mode = id ? SDL_GetCurrentDisplayMode(id) : NULL;
    if (mode && mode->refresh_rate > 0 && mode->refresh_rate <= 1000)
        return mode->refresh_rate;
    return 60.0;
}

void portGfxInterpolationDisable(void) {
    /* Back to the normal tick-bound render path: no capture buffer, so
     * portGfxBeginFrame draws straight into the scene target and
     * portGfxEndFrame presents it.  Safe to call every tick while off. */
    sCurrent = NULL;
    sPrevious = NULL;
    sHaveFrame = 0;
    sCapturing = 0;
}

void portGfxInterpolationTick(int mode, int level, int reset) {
    static int prevMode, prevLevel;
    sPrevious = sCurrent == &sFrames[0] ? &sFrames[0] : &sFrames[1];
    sCurrent = sPrevious == &sFrames[0] ? &sFrames[1] : &sFrames[0];
    if (reset || !sHaveFrame || mode != prevMode || level != prevLevel) {
        memset(sPrevious->buckets, 0, sizeof(sPrevious->buckets));
        sPrevious->hasView = 0;
    }
    prevMode = mode;
    prevLevel = level;
    sCurrent->used = sCurrent->count = sCurrent->hasView = 0;
    memset(sCurrent->buckets, 0, sizeof(sCurrent->buckets));
    sHaveFrame = sCapturing = 0;
    portGfxMotionKey(NULL, NULL);
}

static void begin_target(void) {
    /* Blit VAO attribs point at sDynVbo; reset the binding contract by
     * rebinding the dynamic VAO each draw (bind_dynamic does). */
    ensure_fb_size();
    glBindFramebuffer(GL_FRAMEBUFFER, scene_fbo());
    glViewport(0, 0, sFbW, sFbH);
    glClearColor(sClearColor[0], sClearColor[1], sClearColor[2], 1.0f);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    /* The last draw of the previous frame was a 2D/translucent pass that
     * left depth writes disabled; clear only reaches the depth buffer when
     * the depth mask is on. */
    glDepthMask(GL_TRUE);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

void portGfxBeginFrame(void) {
    if (!sReady) return;
    sCapturing = sCurrent != NULL;
    if (!sCapturing) begin_target();
    mat_identity(sView);
}

void portGfxClear(u8 r, u8 g, u8 b) {
    sClearColor[0] = r / 255.0f;
    sClearColor[1] = g / 255.0f;
    sClearColor[2] = b / 255.0f;
    if (!sReady || sCapturing) return;
    ensure_fb_size();
    glBindFramebuffer(GL_FRAMEBUFFER, scene_fbo());
    glViewport(0, 0, sFbW, sFbH);
    glClearColor(sClearColor[0], sClearColor[1], sClearColor[2], 1.0f);
    glDepthMask(GL_TRUE);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

void portGfxEndFrame(void) {
    if (!sReady) return;
    if (sCapturing) {
        sCapturing = 0;
        sHaveFrame = 1;
        return;
    }
    sStats.frames++;
    resolve_msaa();
#ifdef GLOVER_PORT_HAVE_SDL3
    if (sWindowVisible && sWindow != NULL) {
        static const PortGfxVertex quad[6] = {
            { -1.0f, -1.0f, 0.0f, 0,0,1, 1,1,1,1, 0.0f, 0.0f },
            {  3.0f, -1.0f, 0.0f, 0,0,1, 1,1,1,1, 2.0f, 0.0f },
            { -1.0f,  3.0f, 0.0f, 0,0,1, 1,1,1,1, 0.0f, 2.0f },
            {  3.0f, -1.0f, 0.0f, 0,0,1, 1,1,1,1, 2.0f, 0.0f },
            { -1.0f,  3.0f, 0.0f, 0,0,1, 1,1,1,1, 0.0f, 2.0f },
            {  3.0f,  3.0f, 0.0f, 0,0,1, 1,1,1,1, 2.0f, 2.0f },
        };
        float ident[16];
        int w = 0, h = 0;
#ifdef _WIN32
        if (sWglMode) {
            wglMakeCurrent(sWinDc, sWinRc);
        } else
#endif
        {
            SDL_GL_MakeCurrent(sWindow, sGlContext);
        }
        SDL_GetWindowSizeInPixels(sWindow, &w, &h);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, w, h);
        /* Letterbox/pillarbox to the 4:3 scene at any window size. */
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_BLEND);
        glDisable(GL_CULL_FACE);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glDepthMask(GL_FALSE);
        glClear(GL_COLOR_BUFFER_BIT);
        {
            int vw, vh, vx, vy;
            if (sWidescreen) {
                /* Unlocked aspect: the scene fills the window. */
                vw = w;
                vh = h;
            } else if (w * 3 >= h * 4) {
                vh = h;
                vw = h * 4 / 3;
            } else {
                vw = w;
                vh = w * 3 / 4;
            }
            if (vw < 1) vw = 1;
            if (vh < 1) vh = 1;
            vx = (w - vw) / 2;
            vy = (h - vh) / 2;
            glViewport(vx, vy, vw, vh);
            /* Integer multiples of the 320x240 scene stay crisp with
             * nearest filtering; arbitrary sizes use bilinear.  The
             * upscale enhancement can force either (auto keeps this). */
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, sFboColor);
            if (sUpscaleMode == 1 ||
                (sUpscaleMode == 0 && vw % sFbW == 0 && vh % sFbH == 0)) {
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            } else {
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            }
        }
        mat_identity(ident);
        /* Draw the offscreen texture with identity matrices (the camera
         * matrices in sProj/sView are left untouched for the next frame). */
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_BLEND);
        glUseProgram(sProgram);
        glUniformMatrix4fv(uniform_loc("uProj"), 1, GL_FALSE, ident);
        glUniformMatrix4fv(uniform_loc("uView"), 1, GL_FALSE, ident);
        glUniformMatrix4fv(uniform_loc("uModel"), 1, GL_FALSE, ident);
        {
            float nm[9] = { 1,0,0, 0,1,0, 0,0,1 };
            glUniformMatrix3fv(uniform_loc("uNormalMat"), 1, GL_FALSE, nm);
        }
        glUniform1i(uniform_loc("uLit"), 0);
        glUniform1f(uniform_loc("uAlphaScale"), 1.0f);
        glUniform1i(uniform_loc("uAlphaFromTex"), 0);
        glUniform1i(uniform_loc("uAlphaFromVertex"), 0);
        glUniform1i(uniform_loc("uCutout"), 0);
        glUniform1i(uniform_loc("uPass3"), 0);
        glUniform1i(uniform_loc("uFogEnabled"), 0);
        glUniform1i(uniform_loc("uFogConstEnabled"), 0);
        glUniform2f(uniform_loc("uFogMulOff"), 0.0f, 0.0f);
        glUniform1i(uniform_loc("uPresentMode"), sUpscaleMode == 3 ? 3 : 0);
        glUniform2f(uniform_loc("uUVScale"), 1.0f, 1.0f);
        glDisable(GL_CULL_FACE);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, sFboColor);
        glUniform1i(uniform_loc("uTex"), 0);
        glUniform1i(uniform_loc("uUseTex"), 1);
        if (ensure_dyn_capacity(6)) {
            memcpy(sDynVerts, quad, sizeof(quad));
            glBindVertexArray(sDynVao);
            glBindBuffer(GL_ARRAY_BUFFER, sDynVbo);
            glEnableVertexAttribArray(0);
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(PortGfxVertex),
                                  (const void *)offsetof(PortGfxVertex, x));
            glEnableVertexAttribArray(1);
            glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(PortGfxVertex),
                                  (const void *)offsetof(PortGfxVertex, nx));
            glEnableVertexAttribArray(2);
            glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(PortGfxVertex),
                                  (const void *)offsetof(PortGfxVertex, r));
            glEnableVertexAttribArray(3);
            glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, sizeof(PortGfxVertex),
                                  (const void *)offsetof(PortGfxVertex, u));
            glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STREAM_DRAW);
            glDrawArrays(GL_TRIANGLES, 0, 6);
            glBindVertexArray(0);
        }
#ifdef _WIN32
        if (sWglMode) {
            SwapBuffers(sWinDc);
        } else
#endif
        {
            SDL_GL_SwapWindow(sWindow);
        }
    }
#endif
}

static const PortGfxVertex *blend_vertices(const PortGfxVertex *prev,
                                            const PortGfxVertex *cur,
                                            size_t count, float t) {
    if (!ensure_dyn_capacity(count)) return cur;
    for (size_t i = 0; i < count; i++) {
        const PortGfxVertex *a = &prev[i], *b = &cur[i];
        PortGfxVertex *v = &sDynVerts[i];
        float dx = b->x-a->x, dy = b->y-a->y, dz = b->z-a->z;
        /* A recycled particle, wrapped backdrop or rebuilt trail snaps
         * as one piece; do not stretch a single triangle across the view. */
        if (dx*dx + dy*dy + dz*dz > 128*128) return cur;
        *v = *b;
        v->x = a->x + t*dx;
        v->y = a->y + t*dy;
        v->z = a->z + t*dz;
        v->nx = a->nx + t*(b->nx-a->nx);
        v->ny = a->ny + t*(b->ny-a->ny);
        v->nz = a->nz + t*(b->nz-a->nz);
        v->a = a->a + t*(b->a-a->a);
    }
    return sDynVerts;
}

void portGfxPresentInterpolated(float t) {
    if (!sReady || !sHaveFrame) return;
    const Snapshot *cur = sCurrent, *prev = sPrevious;
    float view[16];
    int smooth = t < 1 && cur->hasView && prev->hasView &&
                 portInterpolatePose(view, prev->view, cur->view, t, 1);
    begin_target();
    for (size_t i = 0; i < cur->count; i++) {
        Draw d = cur->draws[i];
        const PortGfxVertex *verts = d.vao ? NULL : cur->vertices + d.offset;
        /* Apply the same eye even to newly visible geometry. The origin
         * pass and screen-space draws have their own matrices. */
        if (smooth && !memcmp(d.view, cur->view, sizeof(d.view)) &&
            !memcmp(d.proj, cur->proj, sizeof(d.proj))) {
            memcpy(d.view, view, sizeof(view));
            for (int j = 0; j < 16; j++)
                d.proj[j] = prev->proj[j] + t*(cur->proj[j]-prev->proj[j]);
        }
        if (smooth && d.match) {
            const Draw *old = &prev->draws[d.match-1];
            if (portInterpolatePose(d.model, old->model, cur->draws[i].model, t, 0)) {
                d.alpha = old->alpha + t*(d.alpha-old->alpha);
                if (verts) verts = blend_vertices(prev->vertices + old->offset, verts, d.count, t);
                if (old->fogConst >= 0 && d.fogConst >= 0)
                    d.fogConst = old->fogConst + t*(d.fogConst-old->fogConst);
            }
        }
        render_draw(&d, verts);
    }
    portGfxEndFrame();
}

void portGfxSetProjectionRows(const f32 perspectiveRow[4][4],
                              const f32 lookAtRow[4][4]) {
    f32 persp[4][4];
    if (perspectiveRow == NULL || lookAtRow == NULL) return;
    memcpy(persp, perspectiveRow, sizeof(persp));
    if (sCameraFov > 0 && persp[1][1] > 0.0001f) {
        /* The game builds guPerspective at gViewFov (45 degrees); derive
         * that angle from the matrix's cotangent and rescale both axes so
         * the requested vertical FOV is applied without touching the
         * simulation or aspect handling. */
        float orig_half = atanf(1.0f / persp[1][1]);
        float new_half = (float)sCameraFov * 3.1415926f / 180.0f * 0.5f;
        float tan_new = tanf(new_half);
        if (tan_new > 0.0001f) {
            float scale = tanf(orig_half) / tan_new;
            persp[0][0] *= scale;
            persp[1][1] *= scale;
        }
    }
    if (sWidescreen) {
        /* The game builds its perspective at 4:3 (mf[0][0] = cot/aspect);
         * rescale x by 4:3/aspect so the vertical FOV is unchanged and
         * the horizontal view widens with the window instead of
         * stretching. */
        float aspect = wide_aspect();
        if (aspect > 0.0f) {
            persp[0][0] *= (4.0f / 3.0f) / aspect;
        }
    }
    mat_transpose_rows((const f32 (*)[4])persp, sProj);
    mat_transpose_rows(lookAtRow, sView);
    /* gfxSetupView precedes the foreground's gfxSetupViewOrigin. */
    if (sCapturing && !sCurrent->hasView) {
        memcpy(sCurrent->proj, sProj, sizeof(sProj));
        memcpy(sCurrent->view, sView, sizeof(sView));
        sCurrent->hasView = 1;
    }
}

void portGfxSetOriginProjection(f32 fov, f32 aspect, f32 nearZ, f32 farZ) {
    f32 persp[4][4] = { {0} };
    f32 look[4][4] = { {0} };
    f32 cot;
    f32 half = fov * 3.1415926f / 180.0f * 0.5f;
    if (nearZ <= 0.0f) nearZ = 1.0f;
    if (farZ <= nearZ) farZ = nearZ + 1.0f;
    cot = cosf(half) / sinf(half);
    persp[0][0] = cot / aspect;
    persp[1][1] = cot;
    persp[2][2] = (nearZ + farZ) / (nearZ - farZ);
    persp[2][3] = -1.0f;
    persp[3][2] = 2.0f * nearZ * farZ / (nearZ - farZ);
    look[0][0] = -1.0f;
    look[1][1] = 1.0f;
    look[2][2] = -1.0f;
    look[3][3] = 1.0f;
    sNearZ = nearZ;
    sFarZ = farZ;
    portGfxSetProjectionRows((const f32 (*)[4])persp, (const f32 (*)[4])look);
}

void portGfxBegin2D(void) {
    /* 2D entry points set up their own matrices (and restore them), so this
     * only documents the transition for callers that batch manually. */
}

void portGfxSetFog(int enabled, u8 r, u8 g, u8 b, f32 min, f32 max) {
    int mn = (int)min;
    int mx = (int)max;
    /* Env-gated diagnostics (GLOVER_FOG_DEBUG=1): log every change of the
     * current fog state with the completed-frame count, so mid-frame or
     * frame-to-frame fog toggling is visible in field reports. */
    {
        static int sDebug = -1;
        static int sLastEnabled = -1;
        static unsigned sLastRgb;
        static int sLastMn, sLastMx;
        unsigned rgb = ((unsigned)r << 16) | ((unsigned)g << 8) | (unsigned)b;
        if (sDebug < 0) {
            const char *env = getenv("GLOVER_FOG_DEBUG");
            sDebug = (env != NULL && env[0] != '\0' && env[0] != '0') ? 1 : 0;
        }
        if (sDebug && (enabled != sLastEnabled || rgb != sLastRgb ||
                       mn != sLastMn || mx != sLastMx)) {
            fprintf(stderr,
                    "[fog] frames=%lu enabled=%d rgb=(%u,%u,%u) min=%d max=%d\n",
                    (unsigned long)sStats.frames, enabled != 0,
                    (unsigned)r, (unsigned)g, (unsigned)b, mn, mx);
            sLastEnabled = enabled;
            sLastRgb = rgb;
            sLastMn = mn;
            sLastMx = mx;
        }
    }
    sFogEnabled = enabled != 0 && mx > mn;
    sFogColor[0] = r / 255.0f;
    sFogColor[1] = g / 255.0f;
    sFogColor[2] = b / 255.0f;
    if (mx > mn) {
        /* gSPFogPosition's integer coefficients: fm = 128000/(max-min),
         * fo = (500-min)*256/(max-min), fog = clamp(ndcZ*fm + fo, 0, 255). */
        int range = mx - mn;
        int fm = 128000 / range;
        int fo = ((500 - mn) * 256) / range;
        sFogMul = fm / 255.0f;
        sFogOff = fo / 255.0f;
    } else {
        sFogMul = 0.0f;
        sFogOff = 0.0f;
    }
}

void portGfxSetLights(const PortGfxLight *lights, int count,
                      u8 ambientR, u8 ambientG, u8 ambientB) {
    int i;
    int n = count;
    if (n < 0) n = 0;
    if (n > MAX_LIGHTS) n = MAX_LIGHTS;
    if (lights != NULL) memcpy(sLights, lights, (size_t)n * sizeof(PortGfxLight));
    sLightCount = n;
    sAmbient[0] = ambientR / 255.0f;
    sAmbient[1] = ambientG / 255.0f;
    sAmbient[2] = ambientB / 255.0f;
    (void)i;
}

void portGfxSetRenderState(int depthTest, int blend, float primAlpha) {
    sDepthTest = depthTest != 0;
    sBlendState = blend != 0;
    sPrimAlpha = primAlpha;
}

/* ---- retained asset meshes ---------------------------------------------- */

void portGfxSetSpecialResolver(PortGfxSpecialResolveFn fn, void *ctx) {
    sSpecialResolve = fn;
    sSpecialCtx = ctx;
}

void portGfxRegisterAssetNode(MdlNode *node, PortGfxAsset *asset) {
    AssetNodeEntry *e;
    if (node == NULL) {
        portGfxAssetFree(asset);
        return;
    }
    for (e = sAssetNodes; e != NULL; e = e->next) {
        if (e->node == node) {
            PortGfxAsset *old = e->asset;
            e->asset = asset;
            if (old != NULL && sReady) {
                sHaveFrame = 0;
                size_t i;
                for (i = 0; i < old->batch_count; i++) {
                    if (old->batches[i].vao != 0) glDeleteVertexArrays(1, &old->batches[i].vao);
                    if (old->batches[i].vbo != 0) glDeleteBuffers(1, &old->batches[i].vbo);
                }
            }
            portGfxAssetFree(old);
            return;
        }
    }
    e = (AssetNodeEntry *)calloc(1, sizeof(*e));
    if (e == NULL) {
        portGfxAssetFree(asset);
        return;
    }
    e->node = node;
    e->asset = asset;
    e->next = sAssetNodes;
    sAssetNodes = e;
}

void portGfxForgetAssetNode(MdlNode *node) {
    AssetNodeEntry **pp = &sAssetNodes;
    while ((*pp) != NULL) {
        if ((*pp)->node == node) {
            AssetNodeEntry *dead = *pp;
            *pp = dead->next;
            if (dead->asset != NULL && sReady) {
                sHaveFrame = 0;
                size_t i;
                for (i = 0; i < dead->asset->batch_count; i++) {
                    if (dead->asset->batches[i].vao != 0) glDeleteVertexArrays(1, &dead->asset->batches[i].vao);
                    if (dead->asset->batches[i].vbo != 0) glDeleteBuffers(1, &dead->asset->batches[i].vbo);
                }
            }
            portGfxAssetFree(dead->asset);
            free(dead);
            return;
        }
        pp = &(*pp)->next;
    }
}

static PortGfxAsset *find_asset(MdlNode *node) {
    AssetNodeEntry *e;
    for (e = sAssetNodes; e != NULL; e = e->next) {
        if (e->node == node) return e->asset;
    }
    return NULL;
}

static void upload_batch(PortGfxBatch *batch) {
    if (batch->uploaded || batch->vertex_count == 0) return;
    glGenVertexArrays(1, &batch->vao);
    glGenBuffers(1, &batch->vbo);
    glBindVertexArray(batch->vao);
    glBindBuffer(GL_ARRAY_BUFFER, batch->vbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(PortGfxVertex),
                          (const void *)offsetof(PortGfxVertex, x));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(PortGfxVertex),
                          (const void *)offsetof(PortGfxVertex, nx));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(PortGfxVertex),
                          (const void *)offsetof(PortGfxVertex, r));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, sizeof(PortGfxVertex),
                          (const void *)offsetof(PortGfxVertex, u));
    glBufferData(GL_ARRAY_BUFFER,
                 batch->vertex_count * sizeof(PortGfxVertex),
                 batch->verts, GL_STATIC_DRAW);
    glBindVertexArray(0);
    batch->uploaded = 1;
}

void portGfxDrawAssetNode(MdlNode *node, const f32 modelRow[4][4],
                          f32 alphaScale, int translucent, int alphaMode) {
    PortGfxAsset *asset;
    float modelCol[16];
    size_t i;
    if (!sReady || node == NULL || modelRow == NULL) return;
    asset = find_asset(node);
    if (asset == NULL) return;
    mat_transpose_rows(modelRow, modelCol);
    for (i = 0; i < asset->batch_count; i++) {
        PortGfxBatch *batch = &asset->batches[i];
        Texture *tex = batch->texture;
        if ((batch->tex_word != NULL || batch->pal_word != NULL) &&
            sSpecialResolve != NULL) {
            Texture *resolved = sSpecialResolve(sSpecialCtx, batch->tex_word,
                                                batch->pal_word);
            if (resolved != NULL) tex = resolved;
        }
        if (batch->vertex_count == 0) continue;
        upload_batch(batch);
        submit_draw(batch->vao, NULL, batch->vertex_count, modelCol, batch->lit,
                    tex, batch->wrapS, batch->wrapT, alphaScale, alphaMode,
                    translucent, -1, 1, batch->cull, 1, -1.0f);
    }
}

void portGfxDrawMeshNode(MdlNode *node, const f32 modelRow[4][4],
                         int useColours2, f32 alphaScale, int translucent,
                         int alphaMode) {
    MdlMesh *mesh;
    float modelCol[16];
    int lit;
    Texture *currentTex = NULL;
    PortGfxVertex *verts = NULL;
    size_t vertCount = 0, vertCap = 0;
    s32 tri;

    if (!sReady || node == NULL || node->mesh == NULL || modelRow == NULL) return;
    mesh = node->mesh;
    if (mesh->count <= 0 || mesh->verts == NULL || mesh->tris == NULL) return;
    lit = (node->flags.h.h32 & MDL_FLAG_UNLIT) == 0;
    mat_transpose_rows(modelRow, modelCol);

    vertCap = (size_t)mesh->count * 3u;
    verts = (PortGfxVertex *)malloc(vertCap * sizeof(PortGfxVertex));
    if (verts == NULL) return;

    for (tri = 0; tri < mesh->count; tri++) {
        Texture *tex = NULL;
        int corner;
        if (mesh->textures != NULL) tex = mesh->textures[tri];
        if (tex != currentTex) {
            if (vertCount != 0) {
                int wrap = gTexMirror != 0 ? PORT_GFX_WRAP_MIRROR
                                           : PORT_GFX_WRAP_DEFAULT;
                submit_draw(0, verts, vertCount, modelCol, lit, currentTex,
                               wrap, wrap, alphaScale, alphaMode, translucent,
                               -1, 1, 2, 1, -1.0f);
                vertCount = 0;
            }
            currentTex = tex;
        }
        /* meshDraw emits full batches of ten triangles reversed
         * (TRI1(2,0,1) slots) and the remainder natural: mesh triangle
         * data is wound opposite to display-list triangles, and the
         * culling in apply_cull sees the emitted order, as the RSP did. */
        {
            static const int orderRev[3] = { 2, 0, 1 };
            static const int orderNat[3] = { 0, 1, 2 };
            const int *order = tri < (mesh->count / 10) * 10 ? orderRev
                                                             : orderNat;
            for (corner = 0; corner < 3; corner++) {
                int slot = order[corner];
                s16 vi = mesh->tris[tri].v[slot];
            const Vec3f *p = &mesh->verts[vi];
            PortGfxVertex *out = &verts[vertCount++];
            out->x = p->x;
            out->y = p->y;
            out->z = p->z;
            if (lit) {
                if (useColours2) {
                    const RGBA *c = mesh->colours2 != NULL ? &mesh->colours2[vi] : NULL;
                    if (c != NULL) {
                        out->nx = (float)(s8)c->r / 127.0f;
                        out->ny = (float)(s8)c->g / 127.0f;
                        out->nz = (float)(s8)c->b / 127.0f;
                        out->a = c->a / 255.0f;
                    } else {
                        out->nx = 0.0f; out->ny = 0.0f; out->nz = 1.0f;
                        out->a = 1.0f;
                    }
                } else {
                    /* The ROM's meshDraw reads one colour/normal per face. */
                    const RGBA *c = NULL;
                    if (mesh->colours != NULL) {
                        s32 ci = tri < mesh->numVerts ? tri : mesh->numVerts - 1;
                        if (ci >= 0) c = &mesh->colours[ci];
                    }
                    if (c != NULL) {
                        out->nx = (float)(s8)c->r / 127.0f;
                        out->ny = (float)(s8)c->g / 127.0f;
                        out->nz = (float)(s8)c->b / 127.0f;
                        out->a = c->a / 255.0f;
                    } else {
                        out->nx = 0.0f; out->ny = 0.0f; out->nz = 1.0f;
                        out->a = 1.0f;
                    }
                }
                out->r = 1.0f; out->g = 1.0f; out->b = 1.0f;
            } else {
                const RGBA *c = NULL;
                out->nx = 0.0f; out->ny = 0.0f; out->nz = 1.0f;
                if (useColours2) {
                    if (mesh->colours2 != NULL) c = &mesh->colours2[vi];
                } else {
                    if (mesh->colours != NULL) {
                        s32 ci = tri < mesh->numVerts ? tri : mesh->numVerts - 1;
                        if (ci >= 0) c = &mesh->colours[ci];
                    }
                }
                if (c != NULL) {
                    out->r = c->r / 255.0f;
                    out->g = c->g / 255.0f;
                    out->b = c->b / 255.0f;
                    out->a = c->a / 255.0f;
                } else {
                    out->r = out->g = out->b = out->a = 1.0f;
                }
            }
            if (mesh->uvs != NULL) {
                const Uv *uv = &mesh->uvs[tri * 3 + slot];
                out->u = (float)(s16)uv->u / 32.0f;
                out->v = (float)(s16)uv->v / 32.0f;
            } else {
                out->u = 0.0f;
                out->v = 0.0f;
            }
            }
        }
    }
    if (vertCount != 0) {
        int wrap = gTexMirror != 0 ? PORT_GFX_WRAP_MIRROR
                                   : PORT_GFX_WRAP_DEFAULT;
        submit_draw(0, verts, vertCount, modelCol, lit, currentTex,
                       wrap, wrap, alphaScale, alphaMode, translucent, -1, 1,
                       2, 1, -1.0f);
    }
    free(verts);
    (void)vertCap;
}

void portGfxDecodeMtx(const Mtx *m, f32 outRow[4][4]) {
    const u32 *ai, *af;
    int i, j;
    if (m == NULL || outRow == NULL) return;
    ai = (const u32 *)&m->m[0][0];
    af = (const u32 *)&m->m[2][0];
    for (i = 0; i < 4; i++) {
        for (j = 0; j < 2; j++) {
            u32 e1 = (*ai & 0xFFFF0000u) | ((*af >> 16) & 0xFFFFu);
            u32 e2 = (((*ai) << 16) & 0xFFFF0000u) | (*af & 0xFFFFu);
            ai++;
            af++;
            outRow[i][j * 2] = (f32)(s32)e1 / 65536.0f;
            outRow[i][j * 2 + 1] = (f32)(s32)e2 / 65536.0f;
        }
    }
}

/* ---- 2D drawing ---------------------------------------------------------- */

static void draw_rect_2d(Texture *tex, f32 x, f32 y, f32 w, f32 h,
                         f32 u0, f32 v0, f32 u1, f32 v1,
                         u8 r, u8 g, u8 b, u8 a, float depthNdc,
                         int blend, int useDepth, float fogConst) {
    float savedProj[16], savedView[16];
    float ident[16];
    PortGfxVertex quad[6];
    float cr = r / 255.0f, cg = g / 255.0f, cb = b / 255.0f, ca = a / 255.0f;
    const PortGfxVertex base[6] = { /* copied below; z/uv/colour overwritten */
        { x,     y,     0, 0,0,1, 0,0,0,0, 0,0 },
        { x + w, y,     0, 0,0,1, 0,0,0,0, 0,0 },
        { x,     y + h, 0, 0,0,1, 0,0,0,0, 0,0 },
        { x + w, y,     0, 0,0,1, 0,0,0,0, 0,0 },
        { x,     y + h, 0, 0,0,1, 0,0,0,0, 0,0 },
        { x + w, y + h, 0, 0,0,1, 0,0,0,0, 0,0 },
    };
    if (!sReady) return;
    memcpy(savedProj, sProj, sizeof(savedProj));
    memcpy(savedView, sView, sizeof(savedView));
    memcpy(sProj, sProj2D, sizeof(sProj2D));
    mat_identity(ident);
    memcpy(sView, ident, sizeof(ident));

    memcpy(quad, base, sizeof(quad));
    quad[0].z = quad[1].z = quad[2].z = quad[3].z = quad[4].z = quad[5].z = depthNdc;
    quad[0].r = quad[1].r = quad[2].r = quad[3].r = quad[4].r = quad[5].r = cr;
    quad[0].g = quad[1].g = quad[2].g = quad[3].g = quad[4].g = quad[5].g = cg;
    quad[0].b = quad[1].b = quad[2].b = quad[3].b = quad[4].b = quad[5].b = cb;
    quad[0].a = quad[1].a = quad[2].a = quad[3].a = quad[4].a = quad[5].a = ca;
    quad[0].u = u0; quad[0].v = v0;
    quad[1].u = u1; quad[1].v = v0;
    quad[2].u = u0; quad[2].v = v1;
    quad[3].u = u1; quad[3].v = v0;
    quad[4].u = u0; quad[4].v = v1;
    quad[5].u = u1; quad[5].v = v1;

    /* Immediate draws expect a current framebuffer binding. */
    ensure_fb_size();
    glBindFramebuffer(GL_FRAMEBUFFER, scene_fbo());
    glViewport(0, 0, sFbW, sFbH);
    /* 2D/Sprite2D tiles clamp in both axes and are never face-culled;
     * fog applies only as an explicit constant factor (world sprites). */
    submit_draw(0, quad, 6, ident, 0, tex, PORT_GFX_WRAP_CLAMP,
                   PORT_GFX_WRAP_CLAMP, 1.0f,
                   PORT_GFX_ALPHA_TEX | PORT_GFX_ALPHA_VTX, blend != 0,
                   useDepth ? 1 : 0, 0, 0, 0, fogConst);
    memcpy(sProj, savedProj, sizeof(sProj));
    memcpy(sView, savedView, sizeof(sView));
    sStats.quads++;
    (void)blend;
}

void portGfxDrawTextureRect(Texture *tex, f32 x, f32 y, f32 w, f32 h,
                            f32 u0, f32 v0, f32 u1, f32 v1,
                            u8 r, u8 g, u8 b, u8 a, int blend) {
    draw_rect_2d(tex, x, y, w, h, u0, v0, u1, v1, r, g, b, a, 0.999f, blend, 0,
                 -1.0f);
}

void portGfxDrawTextureRectDepthFog(Texture *tex, f32 x, f32 y, f32 w, f32 h,
                                    f32 u0, f32 v0, f32 u1, f32 v1,
                                    u8 r, u8 g, u8 b, u8 a, f32 depthNdc,
                                    int blend, f32 fogFactor) {
    float d = depthNdc;
    if (d < -1.0f) d = -1.0f;
    if (d > 1.0f) d = 1.0f;
    draw_rect_2d(tex, x, y, w, h, u0, v0, u1, v1, r, g, b, a, d, blend, 1,
                 fogFactor);
}

void portGfxDrawTextureRectDepth(Texture *tex, f32 x, f32 y, f32 w, f32 h,
                                 f32 u0, f32 v0, f32 u1, f32 v1,
                                 u8 r, u8 g, u8 b, u8 a, f32 depthNdc,
                                 int blend) {
    portGfxDrawTextureRectDepthFog(tex, x, y, w, h, u0, v0, u1, v1,
                                   r, g, b, a, depthNdc, blend, -1.0f);
}

void portGfxFillRect(f32 x, f32 y, f32 w, f32 h,
                     u8 r, u8 g, u8 b, u8 a, int blend) {
    draw_rect_2d(NULL, x, y, w, h, 0.0f, 0.0f, 0.0f, 0.0f,
                 r, g, b, a, 0.999f, blend, 0, -1.0f);
    sStats.fill_rects++;
}

/* ---- dynamic world geometry --------------------------------------------- */

static void fill_dyn_vertex(PortGfxVertex *out, const PortGfxDynVertex *in) {
    out->x = in->x;
    out->y = in->y;
    out->z = in->z;
    out->nx = 0.0f;
    out->ny = 0.0f;
    out->nz = 1.0f;
    out->r = in->r / 255.0f;
    out->g = in->g / 255.0f;
    out->b = in->b / 255.0f;
    out->a = in->a / 255.0f;
    out->u = in->u;
    out->v = in->v;
}

void portGfxDrawWorldTriangles(const PortGfxDynVertex *verts, int vertexCount,
                               Texture *tex, f32 alphaScale, int blend,
                               int fog, int cullMode) {
    float ident[16];
    PortGfxVertex *buf;
    int i;
    int wrap = gTexMirror != 0 ? PORT_GFX_WRAP_MIRROR : PORT_GFX_WRAP_DEFAULT;
    if (!sReady || verts == NULL || vertexCount <= 0) return;
    buf = (PortGfxVertex *)malloc((size_t)vertexCount * sizeof(PortGfxVertex));
    if (buf == NULL) return;
    for (i = 0; i < vertexCount; i++) fill_dyn_vertex(&buf[i], &verts[i]);
    mat_identity(ident);
    submit_draw(0, buf, (size_t)vertexCount, ident, 0, tex, wrap, wrap,
                   alphaScale, PORT_GFX_ALPHA_TEX | PORT_GFX_ALPHA_VTX,
                   blend != 0, -1, tex != NULL, cullMode,
                   fog != 0, -1.0f);
    free(buf);
}

void portGfxDrawWorldQuad(const PortGfxDynVertex quad[4], Texture *tex,
                          f32 alphaScale, int blend, int fog, int cullMode) {
    static const int order[6] = { 0, 1, 2, 0, 2, 3 };
    PortGfxDynVertex tris[6];
    int i;
    if (quad == NULL) return;
    for (i = 0; i < 6; i++) tris[i] = quad[order[i]];
    portGfxDrawWorldTriangles(tris, 6, tex, alphaScale, blend, fog, cullMode);
}

void portGfxSetTextureFilter(int mode) {
    TexEntry *e;

    sTexFilterMode = mode >= 0 && mode <= 2 ? mode : 2;
    if (!sReady) {
        return;
    }
    for (e = sTexCache; e != NULL; e = e->next) {
        if (e->gl != 0) {
            apply_tex_filter(e->gl);
        }
    }
    glBindTexture(GL_TEXTURE_2D, 0);
}

int portGfxTextureFilter(void) { return sTexFilterMode; }

void portGfxSetUpscaleFilter(int mode) {
    sUpscaleMode = mode >= 0 && mode <= 3 ? mode : 0;
}

int portGfxUpscaleFilter(void) { return sUpscaleMode; }

#ifdef GLOVER_PORT_HAVE_SDL3
/* Apply fullscreen state on the selected display (sMonitor 0 = primary),
 * borderless desktop (SDL fullscreen mode NULL) or an exclusive mode
 * matching the desktop resolution. */
static void apply_fullscreen_state(void) {
    SDL_DisplayID *ids = NULL;
    int count = 0;
    SDL_DisplayID target = 0;

    if (sWindow == NULL) {
        return;
    }
    ids = SDL_GetDisplays(&count);
    if (ids != NULL && count > 0) {
        if (sMonitor >= 1 && sMonitor <= count) {
            target = ids[sMonitor - 1];
        } else {
            target = SDL_GetPrimaryDisplay();
            if (target == 0) target = ids[0];
        }
    }
    if (sFullscreen) {
        if (target != 0) {
            SDL_Rect bounds;
            if (SDL_GetDisplayBounds(target, &bounds)) {
                SDL_SetWindowPosition(sWindow, bounds.x + bounds.w / 2,
                                      bounds.y + bounds.h / 2);
            }
        }
        if (sFullscreenBorderless) {
            SDL_SetWindowFullscreenMode(sWindow, NULL);
        } else if (target != 0) {
            const SDL_DisplayMode *desktop =
                SDL_GetDesktopDisplayMode(target);
            int want_w = sDisplayW > 0 ? sDisplayW : (desktop ? desktop->w : 0);
            int want_h = sDisplayH > 0 ? sDisplayH : (desktop ? desktop->h : 0);
            float refresh = desktop ? desktop->refresh_rate : 0.0f;
            SDL_DisplayMode closest;
            if (want_w > 0 && want_h > 0 &&
                SDL_GetClosestFullscreenDisplayMode(
                    target, want_w, want_h, refresh, false, &closest)) {
                SDL_SetWindowFullscreenMode(sWindow, &closest);
            } else {
                SDL_SetWindowFullscreenMode(sWindow, NULL);
            }
        }
        SDL_SetWindowFullscreen(sWindow, true);
    } else {
        SDL_SetWindowFullscreen(sWindow, false);
    }
    if (ids != NULL) {
        SDL_free(ids);
    }
}
#endif

static void apply_vsync_state(void) {
#ifdef GLOVER_PORT_HAVE_SDL3
    if (sWindow == NULL) {
        return;
    }
#ifdef _WIN32
    if (sWglMode) {
        typedef BOOL (WINAPI *SwapIntervalFn)(int);
        SwapIntervalFn fn = (SwapIntervalFn)wglGetProcAddress("wglSwapIntervalEXT");
        if (fn != NULL) fn(sVsync ? 1 : 0);
        return;
    }
#endif
    SDL_GL_SetSwapInterval(sVsync ? 1 : 0);
#endif
}

void portGfxSetFullscreen(int enabled) {
    sFullscreen = enabled != 0;
#ifdef GLOVER_PORT_HAVE_SDL3
    if (sWindow != NULL) {
        apply_fullscreen_state();
    }
#endif
}

int portGfxFullscreen(void) { return sFullscreen; }

void portGfxSetWindowSize(int width, int height) {
    if (width < 16 || height < 16 || width > 8192 || height > 8192) {
        return;
    }
#ifdef GLOVER_PORT_HAVE_SDL3
    if (sWindow != NULL && !sFullscreen) {
        SDL_SetWindowSize(sWindow, width, height);
    }
#else
    (void)width;
    (void)height;
#endif
}

void portGfxSetFullscreenBorderless(int borderless) {
    sFullscreenBorderless = borderless != 0;
#ifdef GLOVER_PORT_HAVE_SDL3
    if (sFullscreen && sWindow != NULL) {
        apply_fullscreen_state();
    }
#endif
}

int portGfxFullscreenBorderless(void) { return sFullscreenBorderless; }

void portGfxSetDisplayResolution(int width, int height) {
    if (width < 320 || height < 240 || width > 8192 || height > 8192) {
        width = 0;
        height = 0;
    }
    sDisplayW = width;
    sDisplayH = height;
#ifdef GLOVER_PORT_HAVE_SDL3
    if (sFullscreen && !sFullscreenBorderless && sWindow != NULL) {
        apply_fullscreen_state();
    }
#endif
}

int portGfxDisplayResolution(int *width, int *height) {
    if (width != NULL) *width = sDisplayW;
    if (height != NULL) *height = sDisplayH;
    return sDisplayW > 0 && sDisplayH > 0;
}

#ifdef GLOVER_PORT_HAVE_SDL3
/* Selected display for fullscreen/mode queries (primary when auto). */
static SDL_DisplayID display_target_id(void) {
    SDL_DisplayID *ids;
    int count = 0;
    SDL_DisplayID target = 0;

    ids = SDL_GetDisplays(&count);
    if (ids != NULL && count > 0) {
        if (sMonitor >= 1 && sMonitor <= count) {
            target = ids[sMonitor - 1];
        } else {
            target = SDL_GetPrimaryDisplay();
            if (target == 0) target = ids[0];
        }
    }
    if (ids != NULL) SDL_free(ids);
    return target;
}
#endif

int portGfxDisplayModeCount(void) {
#ifdef GLOVER_PORT_HAVE_SDL3
    SDL_DisplayID target = display_target_id();
    SDL_DisplayMode **modes;
    int count = 0;
    int i;
    int unique = 1; /* index 0 = desktop */
    int pairs[64][2];
    int pair_count = 0;

    if (target == 0) return 1;
    modes = SDL_GetFullscreenDisplayModes(target, &count);
    if (modes == NULL) return 1;
    for (i = 0; i < count; i++) {
        int j;
        int w = modes[i]->w;
        int h = modes[i]->h;
        int seen = 0;
        for (j = 0; j < pair_count; j++) {
            if (pairs[j][0] == w && pairs[j][1] == h) {
                seen = 1;
                break;
            }
        }
        if (!seen && pair_count < 64) {
            pairs[pair_count][0] = w;
            pairs[pair_count][1] = h;
            pair_count++;
        }
    }
    /* Sort largest area first so the list reads like a resolution picker. */
    for (i = 0; i < pair_count; i++) {
        int j;
        for (j = i + 1; j < pair_count; j++) {
            long a = (long)pairs[i][0] * pairs[i][1];
            long b = (long)pairs[j][0] * pairs[j][1];
            if (b > a || (b == a && pairs[j][0] > pairs[i][0])) {
                int tw = pairs[i][0], th = pairs[i][1];
                pairs[i][0] = pairs[j][0];
                pairs[i][1] = pairs[j][1];
                pairs[j][0] = tw;
                pairs[j][1] = th;
            }
        }
    }
    unique = 1 + pair_count;
    SDL_free(modes);
    return unique;
#else
    return 1;
#endif
}

int portGfxDisplayModeInfo(int index, int *width, int *height) {
    if (width != NULL) *width = 0;
    if (height != NULL) *height = 0;
    if (index == 0) {
        return 1;
    }
#ifdef GLOVER_PORT_HAVE_SDL3
    {
        SDL_DisplayID target = display_target_id();
        SDL_DisplayMode **modes;
        int count = 0;
        int i;
        int pairs[64][2];
        int pair_count = 0;

        if (target == 0 || index < 0) return 0;
        modes = SDL_GetFullscreenDisplayModes(target, &count);
        if (modes == NULL) return 0;
        for (i = 0; i < count; i++) {
            int j;
            int w = modes[i]->w;
            int h = modes[i]->h;
            int seen = 0;
            for (j = 0; j < pair_count; j++) {
                if (pairs[j][0] == w && pairs[j][1] == h) {
                    seen = 1;
                    break;
                }
            }
            if (!seen && pair_count < 64) {
                pairs[pair_count][0] = w;
                pairs[pair_count][1] = h;
                pair_count++;
            }
        }
        for (i = 0; i < pair_count; i++) {
            int j;
            for (j = i + 1; j < pair_count; j++) {
                long a = (long)pairs[i][0] * pairs[i][1];
                long b = (long)pairs[j][0] * pairs[j][1];
                if (b > a || (b == a && pairs[j][0] > pairs[i][0])) {
                    int tw = pairs[i][0], th = pairs[i][1];
                    pairs[i][0] = pairs[j][0];
                    pairs[i][1] = pairs[j][1];
                    pairs[j][0] = tw;
                    pairs[j][1] = th;
                }
            }
        }
        SDL_free(modes);
        if (index < 1 || index > pair_count) return 0;
        if (width != NULL) *width = pairs[index - 1][0];
        if (height != NULL) *height = pairs[index - 1][1];
        return 1;
    }
#else
    return 0;
#endif
}

void portGfxSetMonitor(int monitor) {
    if (monitor < 0 || monitor > 16) monitor = 0;
    sMonitor = monitor;
#ifdef GLOVER_PORT_HAVE_SDL3
    if (sWindow != NULL) {
        if (sFullscreen) {
            apply_fullscreen_state();
        } else if (sMonitor >= 1) {
            int count = 0;
            SDL_DisplayID *ids = SDL_GetDisplays(&count);
            if (ids != NULL && sMonitor <= count) {
                SDL_Rect bounds;
                if (SDL_GetDisplayBounds(ids[sMonitor - 1], &bounds)) {
                    SDL_SetWindowPosition(sWindow, bounds.x + bounds.w / 2,
                                          bounds.y + bounds.h / 2);
                }
            }
            if (ids != NULL) SDL_free(ids);
        }
    }
#endif
}

int portGfxMonitor(void) { return sMonitor; }

int portGfxMonitorCount(void) {
#ifdef GLOVER_PORT_HAVE_SDL3
    int count = 0;
    SDL_DisplayID *ids = SDL_GetDisplays(&count);
    if (ids != NULL) SDL_free(ids);
    return count > 0 ? count : 1;
#else
    return 1;
#endif
}

void portGfxSetVsync(int enabled) {
    sVsync = enabled != 0;
    apply_vsync_state();
}

int portGfxVsync(void) { return sVsync; }

void portGfxSetMsaa(int mode) {
    sMsaaMode = mode >= 0 && mode <= 3 ? mode : 0;
    if (sReady) {
        ensure_msaa_fb();
    }
}

int portGfxMsaa(void) { return sMsaaMode; }

void portGfxSetCameraFov(int degrees) {
    if (degrees == 0) {
        sCameraFov = 0;
    } else if (degrees >= 40 && degrees <= 110) {
        sCameraFov = degrees;
    } else {
        sCameraFov = 0;
    }
}

int portGfxCameraFov(void) { return sCameraFov; }

void portGfxSetWidescreen(int enabled) {
    int was = sWidescreen;
    sWidescreen = enabled != 0;
#ifdef GLOVER_PORT_HAVE_SDL3
    if (sWidescreen && !was && sWindow != NULL && !sFullscreen) {
        /* Enabling widescreen grows the window to 16:9 at its current
         * height; from then on the aspect follows the window freely. */
        int w = 0, h = 0;
        SDL_GetWindowSizeInPixels(sWindow, &w, &h);
        if (h > 0) {
            SDL_SetWindowSize(sWindow, h * 16 / 9, h);
        }
    }
#endif
}

int portGfxWidescreen(void) { return sWidescreen; }

float portGfxEdgeOffset(void) {
    /* Use the actual 2D projection, independent of render resolution. */
    return sWidescreen && sProj2D[0] > 0 ? 1.0f/sProj2D[0] - FB_W*0.5f : 0;
}

void portGfxSetRenderResolution(int mode) {
    /* 0 = window size (default), 1 = 1x classic, 2 = 2x, 3 = 4x, 4 = 8x.
     * The framebuffer resizes lazily in ensure_fb_size next frame. */
    sRenderResMode = mode >= 0 && mode <= 4 ? mode : 0;
}

int portGfxRenderResolution(void) { return sRenderResMode; }

void portGfxInvalidateTextures(void) {
    sHaveFrame = 0;
    TexEntry *e = sTexCache;
    if (!sReady) return;
    while (e != NULL) {
        TexEntry *next = e->next;
        if (e->gl != 0) glDeleteTextures(1, &e->gl);
        free(e);
        e = next;
    }
    sTexCache = NULL;
}

int portGfxSaveScreenshot(const char *path) {
    unsigned char *pixels;
    FILE *fp;
    size_t total;
    int x, y;
    int isPpm;

    if (!sReady || path == NULL) {
        set_error("renderer is not ready for a screenshot");
        return 0;
    }
    ensure_fb_size();
    total = (size_t)sFbW * (size_t)sFbH * 4u;
    pixels = (unsigned char *)malloc(total);
    if (pixels == NULL) {
        set_error("out of memory reading the framebuffer");
        return 0;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, sFbo);
    glReadPixels(0, 0, sFbW, sFbH, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    isPpm = 0;
    {
        size_t len = strlen(path);
        if (len >= 4 && (strcmp(path + len - 4, ".ppm") == 0 ||
                         strcmp(path + len - 4, ".PPM") == 0)) {
            isPpm = 1;
        }
    }
    fp = fopen(path, "wb");
    if (fp == NULL) {
        snprintf(sError, sizeof(sError), "cannot open screenshot '%s'", path);
        free(pixels);
        return 0;
    }
    if (isPpm) {
        fprintf(fp, "P6\n%d %d\n255\n", sFbW, sFbH);
        for (y = sFbH - 1; y >= 0; y--) {
            for (x = 0; x < sFbW; x++) {
                const unsigned char *px = pixels + ((size_t)y * (size_t)sFbW + x) * 4u;
                unsigned char rgb[3] = { px[0], px[1], px[2] };
                fwrite(rgb, 1, 3, fp);
            }
        }
    } else {
        int rowBytes = sFbW * 3;
        int padded = ((rowBytes + 3) & ~3);
        unsigned char header[54];
        unsigned int fileSize = 54u + (unsigned int)padded * (unsigned int)sFbH;
        memset(header, 0, sizeof(header));
        header[0] = 'B';
        header[1] = 'M';
        memcpy(header + 2, &fileSize, 4);
        {
            unsigned int off = 54u;
            memcpy(header + 10, &off, 4);
        }
        {
            unsigned int dib = 40u;
            int w = sFbW, h = sFbH;
            unsigned short planes = 1, bpp = 24;
            memcpy(header + 14, &dib, 4);
            memcpy(header + 18, &w, 4);
            memcpy(header + 22, &h, 4);
            memcpy(header + 26, &planes, 2);
            memcpy(header + 28, &bpp, 2);
        }
        fwrite(header, 1, sizeof(header), fp);
        for (y = 0; y < sFbH; y++) {
            /* GL rows are bottom-up already, matching BMP positive height. */
            static const unsigned char pad[3] = { 0, 0, 0 };
            for (x = 0; x < sFbW; x++) {
                const unsigned char *px = pixels + ((size_t)y * (size_t)sFbW + x) * 4u;
                unsigned char bgr[3] = { px[2], px[1], px[0] };
                fwrite(bgr, 1, 3, fp);
            }
            if (padded > rowBytes) fwrite(pad, 1, (size_t)(padded - rowBytes), fp);
        }
    }
    fclose(fp);
    free(pixels);
    return 1;
}

void portGfxGetStats(PortGfxStats *out) {
    if (out != NULL) *out = sStats;
}
