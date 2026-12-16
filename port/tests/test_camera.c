/*
 * Right-stick camera rig unit test (ROM-free).
 *
 * The game globals the rig reads are stubbed here with plain records;
 * the rig math (port_camera.c) is linked directly.  Covers the axis
 * shaping, the orbit rotation, the scripted-camera gate matrix (the rig
 * must never move the camera in cutscenes, fixed shots, glides, bearing
 * turns, look view, demos, locks or transitions), offset undo across
 * ticks, and dropping offsets on a level change.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "camera.h"
#include "cameo.h"
#include "game.h"
#include "input.h"
#include "main.h"
#include "platform.h"
#include "player.h"
#include "port_camera.h"

/* ---- stubbed game state ------------------------------------------------- */

Actor gCamEye;
Actor gPlayerActor;
Camera gCamera;
GameState gGameState[1];
Player gPlayer;
Vec3f gCameoCamPos;
s32 gControlMode;
s32 gDemoMode;
u8 gWorldFrozen;
u8 gPaused;
u8 gPadPort;
Pad gPads[5];

static int sEnabled = 1;
static int sInvertY;
static int sInvertX;
static float sSensitivityFactor = 1.0f;
static float sAutoTurnFactor = 1.0f;
static s8 sRightX;
static s8 sRightY;
static Vec3f sFollowPoint;
static Plat sDummyPlat;
static struct PlatRest sDummyRest;

int portInputRightStickCameraEnabled(void) {
    return sEnabled;
}

int portInputRightStickCameraInvertY(void) {
    return sInvertY;
}

int portInputRightStickCameraInvertX(void) {
    return sInvertX;
}

float portSettingsCameraSensitivityFactor(void) {
    return sSensitivityFactor;
}

float portSettingsCameraAutoTurnFactor(void) {
    return sAutoTurnFactor;
}

int portInputReadRightStick(int pad, s8 *out_x, s8 *out_y) {
    if (pad != 0 || out_x == NULL || out_y == NULL) {
        return -1;
    }
    *out_x = sRightX;
    *out_y = sRightY;
    return 0;
}

/* ---- helpers ------------------------------------------------------------ */

static int fail(const char *msg) {
    fprintf(stderr, "camera test: FAIL: %s\n", msg);
    return 1;
}

static int near_f(float a, float b) {
    float d = a - b;
    if (d < 0.0f) {
        d = -d;
    }
    return d < 0.01f;
}

static void reset_state(void) {
    memset(&gCamEye, 0, sizeof(gCamEye));
    memset(&gCamera, 0, sizeof(gCamera));
    memset(&gGameState, 0, sizeof(gGameState));
    memset(&gPlayer, 0, sizeof(gPlayer));
    memset(&sFollowPoint, 0, sizeof(sFollowPoint));
    gControlMode = CONTROL_MODE_NORMAL;
    gDemoMode = 0;
    gWorldFrozen = 0;
    gPaused = 0;
    gPadPort = 0;
    sEnabled = 1;
    sInvertY = 0;
    sInvertX = 0;
    sSensitivityFactor = 1.0f;
    sAutoTurnFactor = 1.0f;
    sRightX = 0;
    sRightY = 0;

    gGameState[0].mode = GAME_MODE_LEVEL;
    gGameState[0].level = LEVEL_HUB_1;
    gCamera.tracking = 1;
    gCamera.follow = &sFollowPoint;
    gCamera.lookAt.pos.x = 0.0f;
    gCamera.lookAt.pos.y = 0.0f;
    gCamera.lookAt.pos.z = 0.0f;
    gCamEye.pos.x = 0.0f;
    gCamEye.pos.y = 30.0f;
    gCamEye.pos.z = 100.0f;
    portCameraFreeLookReset();
    portCameraFreeLookBegin();
}

/* ---- tests -------------------------------------------------------------- */

static int test_shape(void) {
    if (!near_f(portCameraShapeAxis(0), 0.0f)) return fail("shape 0");
    if (!near_f(portCameraShapeAxis(10), 0.0f)) return fail("shape dead zone edge");
    if (!near_f(portCameraShapeAxis(-10), 0.0f)) return fail("shape dead zone edge -");
    if (!near_f(portCameraShapeAxis(80), 1.0f)) return fail("shape full right");
    if (!near_f(portCameraShapeAxis(-80), -1.0f)) return fail("shape full left");
    if (!near_f(portCameraShapeAxis(200), 1.0f)) return fail("shape clamps high");
    if (!near_f(portCameraShapeAxis(-200), -1.0f)) return fail("shape clamps low");
    /* (45-10)/70 = 0.5 -> 0.5*0.5 + 0.5*0.25 = 0.375 */
    if (!near_f(portCameraShapeAxis(45), 0.375f)) return fail("shape mid");
    if (!near_f(portCameraShapeAxis(-45), -0.375f)) return fail("shape mid -");
    return 0;
}

static int test_orbit(void) {
    Vec3f pivot;
    Vec3f eye;

    memset(&pivot, 0, sizeof(pivot));
    eye.x = 0.0f;
    eye.y = 10.0f;
    eye.z = 100.0f;
    portCameraOrbitEye(&eye, &pivot, 0.0f, 0.0f);
    if (!near_f(eye.x, 0.0f) || !near_f(eye.y, 10.0f) || !near_f(eye.z, 100.0f)) {
        return fail("orbit identity");
    }
    /* Game vec3RotateY convention: +90 degrees swings (0,0,100) to +X. */
    portCameraOrbitEye(&eye, &pivot, 1.570796327f, 5.0f);
    if (!near_f(eye.x, 100.0f) || !near_f(eye.y, 15.0f) || !near_f(eye.z, 0.0f)) {
        return fail("orbit quarter turn");
    }
    /* Round trip restores the eye. */
    portCameraOrbitEye(&eye, &pivot, -1.570796327f, -5.0f);
    if (!near_f(eye.x, 0.0f) || !near_f(eye.y, 10.0f) || !near_f(eye.z, 100.0f)) {
        return fail("orbit round trip");
    }
    return 0;
}

static int test_gate_matrix(void) {
    reset_state();
    if (!portCameraFreeLookAllowed()) return fail("baseline allowed");

    sEnabled = 0;
    if (portCameraFreeLookAllowed()) return fail("disabled denied");
    sEnabled = 1;

    gGameState[0].mode = GAME_MODE_CUTSCENE;
    if (portCameraFreeLookAllowed()) return fail("cutscene mode denied");
    gGameState[0].mode = GAME_MODE_MENU;
    if (portCameraFreeLookAllowed()) return fail("menu mode denied");
    gGameState[0].mode = GAME_MODE_END_OF_LEVEL;
    if (portCameraFreeLookAllowed()) return fail("end-of-level denied");
    gGameState[0].mode = GAME_MODE_LEVEL;

    gGameState[0].level = LEVEL_INTRO;
    if (portCameraFreeLookAllowed()) return fail("intro level denied");
    gGameState[0].level = LEVEL_OUTRO;
    if (portCameraFreeLookAllowed()) return fail("outro level denied");
    gGameState[0].level = LEVEL_FLYTHRU;
    if (portCameraFreeLookAllowed()) return fail("flythru rail denied");
    gGameState[0].level = LEVEL_HUB_1;

    gGameState[0].exitFlags = EXIT_FLAG_PENDING;
    if (portCameraFreeLookAllowed()) return fail("exit pending denied");
    gGameState[0].exitFlags = 0;

    /* A cameo merely being active does not deny: its camera steps are
     * caught by tracking != 1 and follow == &gCameoCamPos. */
    gGameState[0].cameoActive = 1;
    if (!portCameraFreeLookAllowed()) return fail("ambient cameo allowed");
    gGameState[0].cameoActive = 0;

    gCamera.follow = &gCameoCamPos;
    if (portCameraFreeLookAllowed()) return fail("cameo camera target denied");
    gCamera.follow = &sFollowPoint;

    gDemoMode = 2;
    if (portCameraFreeLookAllowed()) return fail("demo playback denied");
    gDemoMode = 0;

    gWorldFrozen = 1;
    if (portCameraFreeLookAllowed()) return fail("world frozen denied");
    gWorldFrozen = 0;

    gPaused = 1;
    if (portCameraFreeLookAllowed()) return fail("paused denied");
    gPaused = 0;

    gControlMode = CONTROL_MODE_LOOK;
    if (portCameraFreeLookAllowed()) return fail("look view denied");
    gControlMode = CONTROL_MODE_NORMAL;

    gPlayer.inputLock = 1;
    if (portCameraFreeLookAllowed()) return fail("input lock denied");
    gPlayer.inputLock = 0;

    /* restPlat stays set all level after load; only a running sequence
     * (countdown != 0, player.c's idiom) owns the camera. */
    memset(&sDummyPlat, 0, sizeof(sDummyPlat));
    memset(&sDummyRest, 0, sizeof(sDummyRest));
    sDummyPlat.rest = &sDummyRest;
    gPlayer.restPlat = &sDummyPlat;
    if (!portCameraFreeLookAllowed()) {
        return fail("idle rest platform allowed");
    }
    sDummyRest.countdown = 0x41;
    if (portCameraFreeLookAllowed()) return fail("rest sequence denied");
    sDummyRest.countdown = 0;
    gPlayer.restPlat = NULL;

    gCamera.tracking = 0;
    if (portCameraFreeLookAllowed()) return fail("not tracking denied");
    gCamera.tracking = 1;

    gCamera.shotTimer = 3;
    if (portCameraFreeLookAllowed()) return fail("fixed shot denied");
    gCamera.shotTimer = 0;

    gCamera.mode = 1;
    if (portCameraFreeLookAllowed()) return fail("glide mode denied");
    gCamera.mode = 0;

    gCamera.bearingTurn = 1;
    if (portCameraFreeLookAllowed()) return fail("bearing turn denied");
    gCamera.bearingTurn = 0;

    gCamera.follow = NULL;
    if (portCameraFreeLookAllowed()) return fail("no follow denied");
    gCamera.follow = &sFollowPoint;

    if (!portCameraFreeLookAllowed()) return fail("baseline allowed again");
    return 0;
}

static int test_integration(void) {
    reset_state();

    /* Stick right: look right, eye orbits to screen-left (-X). */
    sRightX = 80;
    portCameraFreeLookEnd(0.05f);
    if (!near_f(portCameraFreeLookYaw(), 6.283185308f - 0.12f)) {
        return fail("yaw integrates right");
    }
    if (!(gCamEye.pos.x < -11.0f && gCamEye.pos.x > -13.0f)) {
        return fail("eye orbits left on stick right");
    }
    if (!near_f(gCamEye.pos.y, 30.0f)) return fail("yaw leaves height");

    /* Begin takes the offset back off for the next legacy tick. */
    portCameraFreeLookBegin();
    if (!near_f(gCamEye.pos.x, 0.0f) || !near_f(gCamEye.pos.y, 30.0f) ||
        !near_f(gCamEye.pos.z, 100.0f)) {
        return fail("begin undoes offset");
    }

    /* Stick up: look up, eye sinks. */
    reset_state();
    sRightY = 80;
    portCameraFreeLookEnd(0.05f);
    if (!near_f(portCameraFreeLookPitch(), -6.0f)) return fail("pitch integrates up");
    if (!near_f(gCamEye.pos.y, 24.0f)) return fail("eye sinks on stick up");

    /* Inverted Y flips it. */
    reset_state();
    sInvertY = 1;
    sRightY = 80;
    portCameraFreeLookEnd(0.05f);
    if (!near_f(gCamEye.pos.y, 36.0f)) return fail("eye rises on inverted up");

    /* Inverted X flips the orbit direction (positive yaw instead of the
     * wrapped 2*pi - 0.12 from a right push). */
    reset_state();
    sInvertX = 1;
    sRightX = 80;
    portCameraFreeLookEnd(0.05f);
    if (!near_f(portCameraFreeLookYaw(), 0.12f)) {
        return fail("inverted X did not flip yaw");
    }

    /* A scripted camera state blocks integration and drops offsets. */
    reset_state();
    sRightX = 80;
    portCameraFreeLookEnd(0.05f);
    portCameraFreeLookBegin();
    gCamera.shotTimer = 5;
    portCameraFreeLookEnd(0.05f);
    if (!near_f(portCameraFreeLookYaw(), 0.0f)) return fail("fixed shot drops yaw");
    if (!near_f(gCamEye.pos.x, 0.0f) || !near_f(gCamEye.pos.z, 100.0f)) {
        return fail("fixed shot leaves eye alone");
    }

    /* Pitch clamps at the rig limit. */
    reset_state();
    sRightY = -80;
    {
        int i;
        for (i = 0; i < 60; i++) {
            portCameraFreeLookBegin();
            portCameraFreeLookEnd(0.05f);
        }
    }
    if (portCameraFreeLookPitch() > 100.0f) return fail("pitch clamps");

    /* A level change drops the offsets instead of rotating the new eye. */
    reset_state();
    sRightX = 80;
    portCameraFreeLookEnd(0.05f);
    gGameState[0].level = LEVEL_ATLANTIS_1;
    portCameraFreeLookBegin();
    if (!near_f(portCameraFreeLookYaw(), 0.0f)) return fail("level change drops yaw");

    return 0;
}

static int test_pause(void) {
    static struct ActStats stats;
    gPlayerActor.stats = &stats;
    stats.state = PLAYER_STATE_SKID;
    for (int follow = 0; follow <= 1; follow++) {
        reset_state();
        sAutoTurnFactor = (float)follow;
        sRightX = sRightY = 80;
        portCameraFreeLookEnd(0.05f);
        Vec3f eye = gCamEye.pos;
        for (int tick = 0; tick < 6; tick++) {
            portCameraFreeLookBegin();
            gPaused = gWorldFrozen = tick < 4;
            gPlayer.inputLock = !follow && tick < 5 ? 8 : 0;
            sRightX = sRightY = gPaused ? -80 : 0;
            if (!follow && tick == 0) {
                /* The simulation can still move on the Start tick. */
                gCamEye.pos.x = 60;
                gCamEye.pos.z = 80;
            }
            portCameraFreeLookEnd(0.05f);
            if (!near_f(gCamEye.pos.x, eye.x) || !near_f(gCamEye.pos.y, eye.y) ||
                !near_f(gCamEye.pos.z, eye.z)) return fail("pause/resume moved eye");
        }
        portCameraFreeLookBegin();
        gPaused = gWorldFrozen = 1;
        gCamera.shotTimer = 5;
        portCameraFreeLookEnd(0.05f);
        if (portCameraFreeLookYaw() || portCameraFreeLookPitch())
            return fail("pause overrode scripted shot");
    }
    gPlayerActor.stats = NULL;
    return 0;
}

static int test_enhancements(void) {
    /* Sensitivity scales the integrated yaw (1.5x at full deflection). */
    reset_state();
    sSensitivityFactor = 1.5f;
    sRightX = 80;
    portCameraFreeLookEnd(0.05f);
    if (!near_f(portCameraFreeLookYaw(), 6.283185308f - 0.18f)) {
        return fail("sensitivity scales yaw");
    }
    reset_state();
    sSensitivityFactor = 0.6f;
    sRightX = 80;
    portCameraFreeLookEnd(0.05f);
    if (!near_f(portCameraFreeLookYaw(), 6.283185308f - 0.072f)) {
        return fail("low sensitivity scales yaw");
    }
    /* The auto-turn factor the shared camUpdate seam reads is the
     * settings stub's, unchanged by the rig's own enabled state here
     * (the gate on right-stick-enabled lives in port_settings.c). */
    reset_state();
    sAutoTurnFactor = 0.0f;
    if (!near_f(portCameraAutoTurnFactor(), 0.0f)) {
        return fail("auto-turn off factor");
    }
    portCameraFreeLookEnd(0.05f);
    portCameraFreeLookBegin();
    gCamera.lookAt.pos.x = 60;
    gCamEye.pos.z = 80;
    portCameraFreeLookEnd(0.05f);
    if (!near_f(gCamEye.pos.x, 60) || !near_f(gCamEye.pos.z, 100))
        return fail("auto-turn off drifted during sideways movement");
    portCameraFreeLookBegin();
    if (!near_f(gCamEye.pos.x, 0) || !near_f(gCamEye.pos.z, 80))
        return fail("bearing lock changed simulation eye");
    sRightX = 80;
    portCameraFreeLookEnd(0.05f);
    if (!near_f(gCamEye.pos.x, 60-100*sinf(0.12f)))
        return fail("auto-turn off blocked manual orbit");
    portCameraFreeLookBegin();
    sRightX = 0;
    gCamera.shotTimer = 1;
    portCameraFreeLookEnd(0.05f);
    portCameraFreeLookBegin();
    gCamera.shotTimer = 0;
    portCameraFreeLookEnd(0.05f);
    if (!near_f(gCamEye.pos.x, 0) || !near_f(gCamEye.pos.z, 80))
        return fail("stale bearing restored after fixed shot");
    sAutoTurnFactor = 0.35f;
    if (!near_f(portCameraAutoTurnFactor(), 0.35f)) {
        return fail("auto-turn reduced factor");
    }
    return 0;
}

int main(void) {
    if (test_pause() != 0) return 1;
    if (test_enhancements() != 0) return 1;
    if (test_shape() != 0) return 1;
    if (test_orbit() != 0) return 1;
    if (test_gate_matrix() != 0) return 1;
    if (test_integration() != 0) return 1;
    printf("camera test: ok\n");
    return 0;
}
