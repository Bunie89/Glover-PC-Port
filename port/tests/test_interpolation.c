/* ROM-free offscreen integration: a camera pan, two independently moving
 * sprites submitted in opposite orders, and a scene change. */
#include "port_gfx.h"
#include <stdio.h>
#include <stdlib.h>

static const char path[] = "interpolation-test.ppm";
static int owners[2];

static void snapshot(int level, int step) {
    float identity[4][4] = {{1}, {0,1}, {0,0,1}, {0,0,0,1}};
    float view[4][4] = {{1}, {0,1}, {0,0,1}, {step*0.5f,0,0,1}};
    PortGfxDynVertex quad[4] = {
        {-0.05f,-0.1f,0,0,0,0,0,255,255}, {0.05f,-0.1f,0,0,0,0,0,255,255},
        {0.05f,0.1f,0,0,0,0,0,255,255}, {-0.05f,0.1f,0,0,0,0,0,255,255}
    };
    portGfxInterpolationTick(4, level, 0);
    portGfxBeginFrame();
    portGfxClear(0, 0, 0);
    portGfxSetProjectionRows(identity, view);
    portGfxDrawWorldQuad(quad, NULL, 1, 0, 0, 0);
    for (int i = 0; i < 2; i++) {
        int j = i ^ step;
        portGfxMotionKey(&owners[j], NULL);
        portGfxFillRect(j ? 280-step*80 : 20+step*80, 30, 8, 8,
                        j ? 0 : 255, j ? 255 : 0, 0, 255, 0);
    }
    portGfxMotionKey(NULL, NULL);
    portGfxEndFrame();
}

static int check(float t, int move) {
    static unsigned char rgb[240][320][3];
    char line[64];
    portGfxPresentInterpolated(t);
    if (!portGfxSaveScreenshot(path)) return 0;
    FILE *file = fopen(path, "rb");
    if (!file) return 0;
    int ok = fgets(line, sizeof(line), file) && fgets(line, sizeof(line), file) &&
             fgets(line, sizeof(line), file) && fread(rgb, sizeof(rgb), 1, file) == 1;
    fclose(file);
    remove(path);
    return ok && rgb[120][160+move][2] == 255 &&
           rgb[34][24+move][0] == 255 && rgb[34][284-move][1] == 255;
}

int main(void) {
    if (!portGfxInit(1)) {
        fprintf(stderr, "No offscreen GL: %s\n", portGfxLastError());
        return 77;
    }
    /* The pixel probes below are written for the classic 320x240 scene;
     * the default render resolution would match the 960x720 window. */
    portGfxSetRenderResolution(1);
    snapshot(0, 0);
    snapshot(0, 1);
    int ok = check(0.2f, 16) && check(0.5f, 40) && check(1, 80);
    snapshot(1, 0);
    ok = ok && check(0.5f, 0);
    portGfxShutdown();
    if (!ok) fprintf(stderr, "Unexpected camera or sprite position\n");
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
