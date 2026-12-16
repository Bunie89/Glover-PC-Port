/*
 * Port-only analog right-stick camera rig (see port_camera.h).
 *
 * Offsets are applied on top of the legacy eye position after the level
 * update and removed again before the next one, so camUpdate/camSwing and
 * every scripted camera keep running on the eye they expect.  Nothing in
 * the shared game sources changes; the host loop in main_port.c brackets
 * each level update with Begin/End.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "camera.h"
#include "cameo.h"
#include "game.h"
#include "input.h"
#include "main.h"
#include "platform.h"
#include "player.h"
#include "port_camera.h"
#include "port_input.h"
#include "port_settings.h"

/* Full-deflection rates: yaw 2.4 rad/s, pitch 120 world units/s of eye
 * height, pitch clamped to +/-100 units about the legacy height. */
#define PORT_CAM_YAW_RATE    2.4f
#define PORT_CAM_PITCH_RATE  120.0f
#define PORT_CAM_PITCH_MAX   100.0f
#define PORT_CAM_DEAD_ZONE   10   /* raw units, of 80 */
#define PORT_CAM_TWO_PI      6.283185308f

static f32 sYawOffset;
static f32 sPitchOffset;
static int sApplied;
static Vec3f sLegacyEye;
static int sHoldingYaw;
static f32 sHeldYaw;
static s32 sLastLevel = -1;
static s32 sLastMode = -1;

f32 portCameraShapeAxis(s32 raw) {
    f32 shaped;

    if (raw > 80) {
        raw = 80;
    } else if (raw < -80) {
        raw = -80;
    }
    if (raw > -PORT_CAM_DEAD_ZONE && raw < PORT_CAM_DEAD_ZONE) {
        return 0.0f;
    }
    shaped = (f32)(raw > 0 ? raw - PORT_CAM_DEAD_ZONE : raw + PORT_CAM_DEAD_ZONE) /
             (f32)(80 - PORT_CAM_DEAD_ZONE);
    /* Mild quadratic blend: half linear, half shaped-squared (the
     * squared term keeps the sign, so full deflection stays 1). */
    return shaped * 0.5f +
           shaped * (shaped > 0.0f ? shaped : -shaped) * 0.5f;
}

void portCameraOrbitEye(Vec3f *eye, const Vec3f *pivot, f32 yaw, f32 pitch_y) {
    Vec3f off;
    /* The game's vec3RotateY (maths.c): rotate by -angle. */
    f32 c = cosf(-yaw);
    f32 s = sinf(-yaw);

    off.x = eye->x - pivot->x;
    off.z = eye->z - pivot->z;
    eye->x = pivot->x + c * off.x - s * off.z;
    eye->z = pivot->z + c * off.z + s * off.x;
    eye->y += pitch_y;
}

static f32 cam_wrap_once(f32 a) {
    /* angleWrap's single-step wrap (maths.c), inlined with the game's
     * double literal so long sessions stay in [0, 2pi). */
    a = (a > (f32)PORT_CAM_TWO_PI) ? a - (f32)PORT_CAM_TWO_PI : a;
    return (a < 0.0f) ? a + (f32)PORT_CAM_TWO_PI : a;
}

static int free_play_camera(void) {
    if (!portInputRightStickCameraEnabled()) {
        return 0;
    }
    /* Free play only: menus, cutscenes (mode 5 and the intro/outro
     * levels), end-of-level/world screens and transitions keep the
     * game's own cameras. */
    if (gGameState[0].mode != GAME_MODE_LEVEL) {
        return 0;
    }
    if (gGameState[0].level < 0 || gGameState[0].level >= LEVEL_INTRO) {
        return 0;
    }
    /* The fly-through levels run on a rail camera. */
    if (gGameState[0].level == LEVEL_FLYTHRU ||
        gGameState[0].level == LEVEL_FLYTHRU2) {
        return 0;
    }
    if ((gGameState[0].exitFlags & EXIT_FLAG_PENDING) != 0) {
        return 0;
    }
    if (gDemoMode != 0) {
        return 0;
    }
    if (gControlMode == CONTROL_MODE_LOOK) {
        return 0;
    }
    /* The rest-platform sequence (whose countdown runs
     * the scripted spawn/checkpoint camera).  restPlat itself stays set
     * for the whole level once loaded -- player.c's own idiom for "the
     * sequence is running" is rest->countdown != 0.  A cameoActive flag
     * alone does not deny: cameo camera work is caught by tracking != 1
     * (TARGET_SELF steps) and follow == &gCameoCamPos (TARGET_CAMERA
     * steps) below. */
    if (gPlayer.restPlat != NULL && gPlayer.restPlat->rest != NULL &&
        gPlayer.restPlat->rest->countdown != 0) {
        return 0;
    }
    /* Scripted camera states inside a level: a fixed shot is counting
     * down, the eye is gliding (mode 1), a bearing turn is running, or
     * camUpdate is not tracking at all (look view, rest sequence). */
    if (gCamera.tracking != 1 || gCamera.shotTimer != 0 ||
        gCamera.mode != 0 || gCamera.bearingTurn != 0) {
        return 0;
    }
    if (gCamera.follow == NULL || gCamera.follow == &gCameoCamPos) {
        return 0;
    }
    return 1;
}

int portCameraFreeLookAllowed(void) {
    return !gPaused && !gWorldFrozen && !gPlayer.inputLock && free_play_camera();
}

void portCameraFreeLookReset(void) {
    sYawOffset = 0.0f;
    sPitchOffset = 0.0f;
    sApplied = 0;
    sHoldingYaw = 0;
    sLastLevel = -1;
    sLastMode = -1;
}

void portCameraFreeLookBegin(void) {
    /* A level or mode change teleports the eye (stNewLevel/camReset);
     * rotating an offset back around the new pivot would be meaningless,
     * so the offsets simply restart from the legacy framing. */
    if ((s32)gGameState[0].level != sLastLevel ||
        (s32)gGameState[0].mode != sLastMode) {
        sYawOffset = 0.0f;
        sPitchOffset = 0.0f;
        sApplied = 0;
        sHoldingYaw = 0;
        sLastLevel = (s32)gGameState[0].level;
        sLastMode = (s32)gGameState[0].mode;
        return;
    }
    if (sApplied) {
        gCamEye.pos = sLegacyEye;
        sApplied = 0;
    }
}

/* Env-gated diagnostics (GLOVER_CAMERA_DEBUG=1): one line per 30 ticks
 * naming the gate state and the latched stick, for field playtests. */
static void camrig_debug_log(s8 rx, s8 ry, int allowed) {
    static int sDebug = -1;
    static unsigned sTick;

    if (sDebug < 0) {
        const char *env = getenv("GLOVER_CAMERA_DEBUG");
        sDebug = (env != NULL && env[0] != '\0' && env[0] != '0') ? 1 : 0;
    }
    if (!sDebug) {
        return;
    }
    if ((sTick++ % 30u) != 0u) {
        return;
    }
    fprintf(stderr,
            "[camrig] enabled=%d allowed=%d mode=%d level=%d track=%d "
            "shot=%d cammode=%d bearingTurn=%d ctrl=%d inputLock=%d "
            "cameo=%d demo=%d paused=%d frozen=%d exitPend=%d "
            "restCd=%d rx=%d ry=%d yaw=%.3f pitch=%.2f "
            "eye=(%.1f,%.1f,%.1f) lookAt=(%.1f,%.1f,%.1f)\n",
            portInputRightStickCameraEnabled(), allowed,
            (int)gGameState[0].mode, (int)gGameState[0].level,
            (int)gCamera.tracking, (int)gCamera.shotTimer,
            (int)gCamera.mode, (int)gCamera.bearingTurn,
            (int)gControlMode, (int)gPlayer.inputLock,
            (int)gGameState[0].cameoActive, (int)gDemoMode,
            (int)gPaused, (int)gWorldFrozen,
            (int)(gGameState[0].exitFlags & EXIT_FLAG_PENDING),
            (gPlayer.restPlat != NULL && gPlayer.restPlat->rest != NULL)
                ? (int)gPlayer.restPlat->rest->countdown
                : -1,
            (int)rx, (int)ry,
            (double)sYawOffset, (double)sPitchOffset,
            (double)gCamEye.pos.x, (double)gCamEye.pos.y,
            (double)gCamEye.pos.z, (double)gCamera.lookAt.pos.x,
            (double)gCamera.lookAt.pos.y, (double)gCamera.lookAt.pos.z);
}

void portCameraFreeLookEnd(f32 dt_seconds) {
    s8 rx = 0;
    s8 ry = 0;
    f32 shaped_x;
    f32 shaped_y;
    int allowed;

    (void)portInputReadRightStick((int)gPadPort, &rx, &ry);
    allowed = portCameraFreeLookAllowed();
    /* Releasing movement on Start can trigger a skid lock which outlasts
     * the pause. Neither owns the camera; keep the orbit but ignore input. */
    int hold = gPaused || (!gWorldFrozen && gPlayer.inputLock &&
                           gPlayerActor.stats && gPlayerActor.stats->state == PLAYER_STATE_SKID);
    if (!allowed && (!hold || !free_play_camera())) {
        sYawOffset = 0.0f;
        sPitchOffset = 0.0f;
        sApplied = 0;
        sHoldingYaw = 0;
        camrig_debug_log(rx, ry, allowed);
        return;
    }
    if (dt_seconds <= 0.0f || dt_seconds > 0.25f) {
        dt_seconds = 0.016666668f;
    }
    shaped_x = allowed ? portCameraShapeAxis((s32)rx) : 0.0f;
    shaped_y = allowed ? portCameraShapeAxis((s32)ry) : 0.0f;
    /* Enhancements sensitivity (LOW/NORMAL/HIGH = 0.6/1.0/1.5). */
    shaped_x *= portSettingsCameraSensitivityFactor();
    shaped_y *= portSettingsCameraSensitivityFactor();
    if (portInputRightStickCameraInvertX()) {
        shaped_x = -shaped_x;
    }
    if (portInputRightStickCameraInvertY()) {
        shaped_y = -shaped_y;
    }
    /* Push right to look right: the eye orbits opposite the view turn
     * about the look-at point (vec3RotateY's convention makes a negative
     * yaw swing the eye toward screen-left, turning the view right).
     * Push up to look up: the eye sinks, raising the view pitch, unless
     * inverted. */
    /* Even without run-turn acceleration the moving target swings the
     * legacy sight line. Hold the world bearing, not a fixed offset from
     * that line. Let manual C turns and scripted bearings set a new one. */
    f32 turn = shaped_x * PORT_CAM_YAW_RATE * dt_seconds;
    f32 dx = gCamEye.pos.x - gCamera.lookAt.pos.x;
    f32 dz = gCamEye.pos.z - gCamera.lookAt.pos.z;
    int manualTurn = allowed && (gPads[gPadPort].down[PAD_CLEFT] ||
                                 gPads[gPadPort].down[PAD_CRIGHT]);
    if (portCameraAutoTurnFactor() == 0.0f && !gCamera.turnTimer &&
        !gCamera.bearingHold && !manualTurn && dx*dx + dz*dz > 0.0001f) {
        f32 base = atan2f(dx, dz);
        if (!sHoldingYaw) sHeldYaw = cam_wrap_once(base + sYawOffset);
        sHoldingYaw = 1;
        sHeldYaw = cam_wrap_once(sHeldYaw - turn);
        sYawOffset = cam_wrap_once(sHeldYaw - base);
    } else {
        sHoldingYaw = 0;
        sYawOffset = cam_wrap_once(sYawOffset - turn);
    }
    sPitchOffset -= shaped_y * PORT_CAM_PITCH_RATE * dt_seconds;
    if (sPitchOffset > PORT_CAM_PITCH_MAX) {
        sPitchOffset = PORT_CAM_PITCH_MAX;
    } else if (sPitchOffset < -PORT_CAM_PITCH_MAX) {
        sPitchOffset = -PORT_CAM_PITCH_MAX;
    }
    if (sYawOffset != 0.0f || sPitchOffset != 0.0f) {
        sLegacyEye = gCamEye.pos;
        portCameraOrbitEye(&gCamEye.pos, &gCamera.lookAt.pos,
                           sYawOffset, sPitchOffset);
        sApplied = 1;
    } else {
        sApplied = 0;
    }
    camrig_debug_log(rx, ry, allowed);
}

f32 portCameraAutoTurnFactor(void) {
    return portSettingsCameraAutoTurnFactor();
}

f32 portCameraFreeLookYaw(void) {
    return sYawOffset;
}

f32 portCameraFreeLookPitch(void) {
    return sPitchOffset;
}
