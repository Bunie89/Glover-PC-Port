#ifndef PORT_GFX_H
#define PORT_GFX_H

#include "common.h"
#include "types.h"
#include "PR/gbi.h"
#include "port_objbank.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Native OpenGL 3.3 renderer for the PC port.
 *
 * The port does not emulate the N64 RSP/RDP: there is no display-list
 * interpreter, TMEM, combiner or software rasterizer here.  Asset display
 * lists are converted once, at bank load, into native GPU mesh batches
 * (portGfxAssetBuild), and the game's render seams call the native draw
 * entry points below directly.  Textures are decoded from the game's native
 * Texture records into ordinary OpenGL textures on demand.
 *
 * Game-side 4x4 matrices are the row-vector matrices used by the game maths
 * (v' = v * M); the renderer transposes them for OpenGL's column-vector
 * convention internally.
 */

typedef struct PortGfxLight {
    u8 r, g, b;
    s8 dx, dy, dz;
} PortGfxLight;

typedef struct PortGfxStats {
    unsigned long frames;
    unsigned long draws;
    unsigned long triangles;
    unsigned long textures_uploaded;
    unsigned long quads;
    unsigned long fill_rects;
} PortGfxStats;

/* ---- host lifecycle ---------------------------------------------------- */
/* mode: 0 = no window (no rendering), 1 = hidden window (offscreen
 * rendering for screenshots), 2 = visible window. */
int  portGfxInit(int mode);
void portGfxShutdown(void);
int  portGfxReady(void);
int  portGfxIsWindowed(void);
int  portGfxPumpEvents(void);
int  portGfxShouldQuit(void);
void portGfxRequestQuit(void);
/* Optional event observer for host input (binding capture): return non-zero
 * to consume an SDL event before the renderer's Esc/F11 handling.  The
 * event pointer is `const SDL_Event *` (opaque here). */
void portGfxSetEventSink(int (*sink)(const void *event, void *ctx), void *ctx);
uint64_t portGfxTicksNS(void);
void portGfxDelayNS(uint64_t ns);
const char *portGfxLastError(void);

/* ---- frame / view state ------------------------------------------------ */
void portGfxBeginFrame(void);
void portGfxClear(u8 r, u8 g, u8 b);
void portGfxEndFrame(void);
/* Opt-in presentation: collect one snapshot per game tick, then render it
 * independently of the simulation. Keys are identities, never dereferenced. */
void portGfxInterpolationTick(int mode, int level, int reset);
/* Leave snapshot mode and draw straight to the window again (toggling
 * interpolation off at runtime).  Call on ticks that do not interpolate. */
void portGfxInterpolationDisable(void);
void portGfxMotionKey(const void *owner, const void *part);
void portGfxPresentInterpolated(float fraction);
double portGfxRefreshHz(void);

/* Set the camera projection from the game's row-vector perspective and
 * look-at matrices (exactly the two matrices gfxSetupView builds). */
void portGfxSetProjectionRows(const f32 perspectiveRow[4][4],
                              const f32 lookAtRow[4][4]);
void portGfxSetOriginProjection(f32 fov, f32 aspect, f32 nearZ, f32 farZ);
void portGfxBegin2D(void);

/* `min`/`max` are the raw gSPFogPosition arguments (0..1000 across the
 * near..far planes), not world distances: the hardware derives its fog
 * factor from each vertex's normalised-device z. Interpolate the factor
 * in screen space; vertices behind the eye contribute zero fog. */
void portGfxSetFog(int enabled, u8 r, u8 g, u8 b, f32 min, f32 max);
void portGfxSetLights(const PortGfxLight *lights, int count,
                      u8 ambientR, u8 ambientG, u8 ambientB);

/* Render-state defaults set by the game's gfxSetRenderMode seam: depth
 * testing follows the 3D/2D pass, blending follows the translucent pass,
 * and primAlpha is the primitive alpha (gDrawAlpha / 255) the translucent
 * combiner multiplies by.  Per-draw translucent calls override blending. */
void portGfxSetRenderState(int depthTest, int blend, float primAlpha);

/* ---- retained asset meshes -------------------------------------------- */
typedef struct PortGfxAsset PortGfxAsset;
typedef Texture *(*PortGfxTextureLookupFn)(void *ctx, const void *ptr);

/* Convert one object node's native gp_gfx display list into native batches.
 * `special` is the owning bank's dynamic texture word table (may be NULL). */
PortGfxAsset *portGfxAssetBuild(const gp_node *node,
                                const gp_obj_special_words *special,
                                PortGfxTextureLookupFn lookup, void *ctx);
void portGfxAssetFree(PortGfxAsset *asset);

/* Associate a built asset with its native game MdlNode (the bridge calls
 * these at bank load/reap; portGfxDrawAssetNode looks the asset up by node).
 * Forgetting a node frees the asset. */
void portGfxRegisterAssetNode(MdlNode *node, PortGfxAsset *asset);
void portGfxForgetAssetNode(MdlNode *node);

/* Resolve dynamic (ball/glove) texture words at draw time.  The asset batch
 * stores the word addresses; the game finds the current Texture record whose
 * pixels/palette pointers match the live word values. */
typedef Texture *(*PortGfxSpecialResolveFn)(void *ctx, const uintptr_t *texWord,
                                            const uintptr_t *palWord);
void portGfxSetSpecialResolver(PortGfxSpecialResolveFn fn, void *ctx);

/* Fragment alpha composition for the 3D model draws.  The game's RDP
 * combiners pick the blend factor per pass: the opaque pass ignores alpha
 * (except for the TEX_EDGE coverage test), the translucent pass uses the
 * primitive alpha gDrawAlpha, and the third pass uses texel alpha times the
 * node alpha.  PORT_GFX_ALPHA_CUTOUT reproduces the TEX_EDGE coverage test
 * (discard texels whose alpha is below 0.5). */
#define PORT_GFX_ALPHA_TEX    0x1 /* multiply by texel alpha */
#define PORT_GFX_ALPHA_VTX    0x2 /* multiply by vertex alpha */
#define PORT_GFX_ALPHA_CUTOUT 0x4 /* discard texels with alpha < 0.5 */
/* Third-pass colour combiner: with fog on, drawSetTranslucent's combiner is
 * TEXEL0 + SHADE and G_RM_FOG_SHADE_A blends the fog afterwards; without fog
 * it is TEXEL0 * PRIM (white). */
#define PORT_GFX_PASS3_COLOR  0x8

/* Draw a model node.  `modelRow` is the cumulative local-to-world row matrix
 * (gMtxStack.cur.m); `alphaScale` is 0..1 (1 for opaque); `translucent`
 * selects alpha blending and disables depth writes; `alphaMode` is a mask of
 * PORT_GFX_ALPHA_* describing how the final alpha is built. */
void portGfxDrawAssetNode(MdlNode *node, const f32 modelRow[4][4],
                          f32 alphaScale, int translucent, int alphaMode);
void portGfxDrawMeshNode(MdlNode *node, const f32 modelRow[4][4],
                         int useColours2, f32 alphaScale, int translucent,
                         int alphaMode);
void portGfxDecodeMtx(const Mtx *m, f32 outRow[4][4]);

/* ---- 2D screen-space drawing (320x240 top-left coordinates) ------------ */
void portGfxDrawTextureRect(Texture *tex, f32 x, f32 y, f32 w, f32 h,
                            f32 u0, f32 v0, f32 u1, f32 v1,
                            u8 r, u8 g, u8 b, u8 a, int blend);
void portGfxDrawTextureRectDepth(Texture *tex, f32 x, f32 y, f32 w, f32 h,
                                 f32 u0, f32 v0, f32 u1, f32 v1,
                                 u8 r, u8 g, u8 b, u8 a, f32 depthNdc,
                                 int blend);
/* As above, with a constant fog factor for the whole rectangle (the
 * per-sprite fog factor sprDraw computes for world sprites, which the
 * hardware applies through G_RM_FOG_PRIM_A).  A negative factor disables
 * fog; 0..1 mixes toward the current fog colour by that amount. */
void portGfxDrawTextureRectDepthFog(Texture *tex, f32 x, f32 y, f32 w, f32 h,
                                    f32 u0, f32 v0, f32 u1, f32 v1,
                                    u8 r, u8 g, u8 b, u8 a, f32 depthNdc,
                                    int blend, f32 fogFactor);
void portGfxFillRect(f32 x, f32 y, f32 w, f32 h,
                     u8 r, u8 g, u8 b, u8 a, int blend);

/* 3D dynamic geometry (shadows, footprints, ribbons, blur, particles) is
 * submitted as world-space triangles with an optional Texture.  Dynamic
 * u/v are in texels (the game's 10.5 fixed-point texture coordinates
 * divided by 32); the renderer normalises them by the texture size. */
typedef struct PortGfxDynVertex {
    f32 x, y, z;
    f32 u, v;
    u8 r, g, b, a;
} PortGfxDynVertex;
/* `fog` applies the current fog state (shadows/footprints/ribbons set
 * G_RM_FOG_SHADE_A; blur trails clear G_FOG).  `cullMode` is the G_CULL_*
 * mode shifted right 12 (0 none, 1 front, 2 back, 3 both). */
void portGfxDrawWorldTriangles(const PortGfxDynVertex *verts, int vertexCount,
                               Texture *tex, f32 alphaScale, int blend,
                               int fog, int cullMode);
void portGfxDrawWorldQuad(const PortGfxDynVertex quad[4], Texture *tex,
                          f32 alphaScale, int blend, int fog, int cullMode);

/* Enhancement settings (values match port_input_config.h's enums).
 * Texture filtering applies to cached uploads and future ones; the
 * defaults (trilinear textures, automatic upscale filtering) preserve
 * the pre-menu presentation. */
void portGfxSetTextureFilter(int mode); /* 0 nearest, 1 bilinear, 2 trilinear */
int  portGfxTextureFilter(void);
void portGfxSetUpscaleFilter(int mode); /* 0 auto, 1 crisp, 2 smooth */
int  portGfxUpscaleFilter(void);
void portGfxSetFullscreen(int enabled);
int  portGfxFullscreen(void);
/* Windowed client size (also usable before a widescreen screenshot run). */
void portGfxSetWindowSize(int width, int height);
void portGfxSetFullscreenBorderless(int borderless);
int  portGfxFullscreenBorderless(void);
/* Exclusive fullscreen display resolution; 0x0 selects the desktop mode. */
void portGfxSetDisplayResolution(int width, int height);
int  portGfxDisplayResolution(int *width, int *height);
/* Fullscreen mode list for the selected monitor: index 0 is DESKTOP
 * (0x0), 1..N are unique width/height pairs sorted largest first. */
int  portGfxDisplayModeCount(void);
int  portGfxDisplayModeInfo(int index, int *width, int *height);
void portGfxSetMonitor(int monitor); /* 0 = auto/primary, 1..N display index */
int  portGfxMonitor(void);
int  portGfxMonitorCount(void);
void portGfxSetVsync(int enabled);
int  portGfxVsync(void);
void portGfxSetMsaa(int mode); /* enum PortMsaaMode (0 off, 1..3 = 2x/4x/8x) */
int  portGfxMsaa(void);
/* Vertical field of view override in degrees; 0 keeps the game's gViewFov. */
void portGfxSetCameraFov(int degrees);
int  portGfxCameraFov(void);
/* True widescreen: unlocked aspect.  The 3D view widens with the window
 * (vertical FOV unchanged, no stretch and no letterbox), the scene
 * framebuffer height stays 240 with width from the window aspect, and
 * 2D/HUD keeps its centred 320-wide safe area.  Off (default) is the
 * original fixed 4:3 presentation. */
void portGfxSetWidescreen(int enabled);
int  portGfxWidescreen(void);
/* Signed distance from a classic 4:3 edge to the scene edge, in HUD units. */
float portGfxEdgeOffset(void);
/* Internal render resolution: 0 = match window size (default),
 * 1 = 1x classic (320x240), 2 = 2x, 3 = 4x, 4 = 8x of the original.
 * With widescreen on the width follows the window aspect at the
 * selected height; screenshots come out at the render resolution. */
void portGfxSetRenderResolution(int mode);
int  portGfxRenderResolution(void);

void portGfxInvalidateTextures(void);
int  portGfxSaveScreenshot(const char *path);
void portGfxGetStats(PortGfxStats *out);

#ifdef __cplusplus
}
#endif

#endif /* PORT_GFX_H */
