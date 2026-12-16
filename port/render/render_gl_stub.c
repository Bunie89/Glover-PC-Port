/*
 * No-op renderer used when SDL3/OpenGL are unavailable at build time.
 * The game still runs headlessly; windowed/screenshot runs fail cleanly
 * through the same port_gfx entry points the OpenGL backend provides.
 */
#include "port_gfx_internal.h"

#include <stdlib.h>
#include <string.h>

typedef struct AssetNodeEntry {
    MdlNode *node;
    PortGfxAsset *asset;
    struct AssetNodeEntry *next;
} AssetNodeEntry;

static AssetNodeEntry *sAssetNodes;
static char sError[128] = "OpenGL renderer not built (SDL3/OpenGL unavailable)";

int portGfxInit(int mode) {
    if (mode <= 0) return 1;
    return 0;
}

void portGfxShutdown(void) {
    AssetNodeEntry *e = sAssetNodes;
    while (e != NULL) {
        AssetNodeEntry *next = e->next;
        portGfxAssetFree(e->asset);
        free(e);
        e = next;
    }
    sAssetNodes = NULL;
}

int portGfxReady(void) { return 0; }
void portGfxInterpolationTick(int mode, int level, int reset) {}
void portGfxInterpolationDisable(void) {}
void portGfxMotionKey(const void *owner, const void *part) {}
void portGfxPresentInterpolated(float fraction) {}
double portGfxRefreshHz(void) { return 60.0; }
int portGfxIsWindowed(void) { return 0; }
int portGfxPumpEvents(void) { return 0; }
int portGfxShouldQuit(void) { return 0; }
void portGfxRequestQuit(void) {}
const char *portGfxLastError(void) { return sError; }

void portGfxBeginFrame(void) {}
void portGfxClear(u8 r, u8 g, u8 b) { (void)r; (void)g; (void)b; }
void portGfxEndFrame(void) {}

void portGfxSetProjectionRows(const f32 perspectiveRow[4][4],
                              const f32 lookAtRow[4][4]) {
    (void)perspectiveRow;
    (void)lookAtRow;
}

void portGfxSetOriginProjection(f32 fov, f32 aspect, f32 nearZ, f32 farZ) {
    (void)fov; (void)aspect; (void)nearZ; (void)farZ;
}

void portGfxBegin2D(void) {}

void portGfxSetFog(int enabled, u8 r, u8 g, u8 b, f32 minDist, f32 maxDist) {
    (void)enabled; (void)r; (void)g; (void)b; (void)minDist; (void)maxDist;
}

void portGfxSetLights(const PortGfxLight *lights, int count,
                      u8 ambientR, u8 ambientG, u8 ambientB) {
    (void)lights; (void)count;
    (void)ambientR; (void)ambientG; (void)ambientB;
}

void portGfxSetRenderState(int depthTest, int blend, float primAlpha) {
    (void)depthTest; (void)blend; (void)primAlpha;
}

void portGfxSetSpecialResolver(PortGfxSpecialResolveFn fn, void *ctx) {
    (void)fn; (void)ctx;
}

void portGfxRegisterAssetNode(MdlNode *node, PortGfxAsset *asset) {
    AssetNodeEntry *e;
    if (node == NULL) {
        portGfxAssetFree(asset);
        return;
    }
    for (e = sAssetNodes; e != NULL; e = e->next) {
        if (e->node == node) {
            portGfxAssetFree(e->asset);
            e->asset = asset;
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
            portGfxAssetFree(dead->asset);
            free(dead);
            return;
        }
        pp = &(*pp)->next;
    }
}

void portGfxDrawAssetNode(MdlNode *node, const f32 modelRow[4][4],
                          f32 alphaScale, int translucent, int alphaMode) {
    (void)node; (void)modelRow; (void)alphaScale; (void)translucent;
    (void)alphaMode;
}

void portGfxDrawMeshNode(MdlNode *node, const f32 modelRow[4][4],
                         int useColours2, f32 alphaScale, int translucent,
                         int alphaMode) {
    (void)node; (void)modelRow; (void)useColours2;
    (void)alphaScale; (void)translucent; (void)alphaMode;
}

void portGfxDecodeMtx(const Mtx *m, f32 outRow[4][4]) {
    int i, j;
    const u32 *ai, *af;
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

void portGfxDrawTextureRect(Texture *tex, f32 x, f32 y, f32 w, f32 h,
                            f32 u0, f32 v0, f32 u1, f32 v1,
                            u8 r, u8 g, u8 b, u8 a, int blend) {
    (void)tex; (void)x; (void)y; (void)w; (void)h;
    (void)u0; (void)v0; (void)u1; (void)v1;
    (void)r; (void)g; (void)b; (void)a; (void)blend;
}

void portGfxDrawTextureRectDepth(Texture *tex, f32 x, f32 y, f32 w, f32 h,
                                 f32 u0, f32 v0, f32 u1, f32 v1,
                                 u8 r, u8 g, u8 b, u8 a, f32 depthNdc,
                                 int blend) {
    (void)tex; (void)x; (void)y; (void)w; (void)h;
    (void)u0; (void)v0; (void)u1; (void)v1;
    (void)r; (void)g; (void)b; (void)a; (void)depthNdc; (void)blend;
}

void portGfxFillRect(f32 x, f32 y, f32 w, f32 h,
                     u8 r, u8 g, u8 b, u8 a, int blend) {
    (void)x; (void)y; (void)w; (void)h;
    (void)r; (void)g; (void)b; (void)a; (void)blend;
}

void portGfxDrawTextureRectDepthFog(Texture *tex, f32 x, f32 y, f32 w, f32 h,
                                    f32 u0, f32 v0, f32 u1, f32 v1,
                                    u8 r, u8 g, u8 b, u8 a, f32 depthNdc,
                                    int blend, f32 fogFactor) {
    (void)tex; (void)x; (void)y; (void)w; (void)h;
    (void)u0; (void)v0; (void)u1; (void)v1;
    (void)r; (void)g; (void)b; (void)a; (void)depthNdc; (void)blend;
    (void)fogFactor;
}

void portGfxDrawWorldTriangles(const PortGfxDynVertex *verts, int vertexCount,
                               Texture *tex, f32 alphaScale, int blend,
                               int fog, int cullMode) {
    (void)verts; (void)vertexCount; (void)tex; (void)alphaScale; (void)blend;
    (void)fog; (void)cullMode;
}

void portGfxDrawWorldQuad(const PortGfxDynVertex quad[4], Texture *tex,
                          f32 alphaScale, int blend, int fog, int cullMode) {
    (void)quad; (void)tex; (void)alphaScale; (void)blend; (void)fog;
    (void)cullMode;
}

static int sTexFilterMode = 2;
static int sUpscaleMode;
static int sFullscreen;

void portGfxSetTextureFilter(int mode) {
    sTexFilterMode = mode >= 0 && mode <= 2 ? mode : 2;
}
int portGfxTextureFilter(void) { return sTexFilterMode; }
void portGfxSetUpscaleFilter(int mode) {
    sUpscaleMode = mode >= 0 && mode <= 2 ? mode : 0;
}
int portGfxUpscaleFilter(void) { return sUpscaleMode; }
void portGfxSetFullscreen(int enabled) { sFullscreen = enabled != 0; }
int portGfxFullscreen(void) { return sFullscreen; }
void portGfxSetWindowSize(int width, int height) {
    (void)width;
    (void)height;
}
static int sFullscreenBorderless = 1;
static int sMonitor;
static int sVsync;
static int sMsaa;
static int sCameraFov;
void portGfxSetFullscreenBorderless(int borderless) {
    sFullscreenBorderless = borderless != 0;
}
int portGfxFullscreenBorderless(void) { return sFullscreenBorderless; }
static int sDisplayW, sDisplayH;
void portGfxSetDisplayResolution(int width, int height) {
    sDisplayW = width;
    sDisplayH = height;
}
int portGfxDisplayResolution(int *width, int *height) {
    if (width != NULL) *width = sDisplayW;
    if (height != NULL) *height = sDisplayH;
    return sDisplayW > 0 && sDisplayH > 0;
}
int portGfxDisplayModeCount(void) { return 1; }
int portGfxDisplayModeInfo(int index, int *width, int *height) {
    (void)index;
    if (width != NULL) *width = 0;
    if (height != NULL) *height = 0;
    return index == 0;
}
void portGfxSetMonitor(int monitor) { sMonitor = monitor; }
int portGfxMonitor(void) { return sMonitor; }
int portGfxMonitorCount(void) { return 1; }
void portGfxSetVsync(int enabled) { sVsync = enabled != 0; }
int portGfxVsync(void) { return sVsync; }
void portGfxSetMsaa(int mode) { sMsaa = mode; }
int portGfxMsaa(void) { return sMsaa; }
void portGfxSetCameraFov(int degrees) { sCameraFov = degrees; }
int portGfxCameraFov(void) { return sCameraFov; }
void portGfxSetEventSink(int (*sink)(const void *event, void *ctx), void *ctx) {
    (void)sink;
    (void)ctx;
}
static int sWidescreen;
void portGfxSetWidescreen(int enabled) { sWidescreen = enabled != 0; }
int portGfxWidescreen(void) { return sWidescreen; }
float portGfxEdgeOffset(void) { return 0.0f; }
static int sRenderResMode;
void portGfxSetRenderResolution(int mode) {
    sRenderResMode = mode >= 0 && mode <= 4 ? mode : 0;
}
int portGfxRenderResolution(void) { return sRenderResMode; }

void portGfxInvalidateTextures(void) {}

int portGfxSaveScreenshot(const char *path) {
    (void)path;
    return 0;
}

void portGfxGetStats(PortGfxStats *out) {
    if (out != NULL) memset(out, 0, sizeof(*out));
}

uint64_t portGfxTicksNS(void) { return 0; }
void portGfxDelayNS(uint64_t ns) { (void)ns; }
