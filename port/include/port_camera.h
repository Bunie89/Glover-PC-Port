#ifndef PORT_CAMERA_H
#define PORT_CAMERA_H

#include "common.h"
#include "types.h"
#include "maths.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Port-only analog right-stick camera rig.
 *
 * The legacy camera (src/game/camera.c) positions gCamEye every game tick:
 * camUpdate keeps a distance/height spring around gCamera.lookAt, camSwing
 * orbits it with the C buttons, and scripted states (fixed shots, glides,
 * bearing turns, cutscenes) own it outright.  This rig does not replace
 * that code.  It keeps two persistent offsets -- a yaw about the look-at
 * point and a vertical pitch offset -- integrates them from the analog
 * right stick, and applies them to gCamEye.pos after the level update and
 * before the graphics frame, so the rendered view and the camera-relative
 * movement direction (gCamEye.rot.y, recomputed by camFaceLookAt from the
 * offset eye) always agree.  portCameraFreeLookBegin() removes the applied
 * offset again before the next level update, so the legacy simulation,
 * collision springs, fixed-shot saves and scripted cameras only ever see
 * the un-offset eye.
 *
 * The rig is strictly subordinate to the game's own camera rules: while a
 * cutscene, fixed shot, glide, bearing turn, look-around view, cameo,
 * demo playback, world freeze, input lock, rest-platform sequence
 * or level exit owns the camera, portCameraFreeLookAllowed() is false, no
 * offset is applied, and any existing offset is dropped. A pause-menu
 * freeze blocks input but retains the current view through resume. */

/* Reset all rig state (call at boot, after camInit). */
void portCameraFreeLookReset(void);

/* Remove the offset Begin applied last tick, before the level update
 * runs, and drop the offsets entirely on a mode/level change. */
void portCameraFreeLookBegin(void);

/* One rig tick: gate on the game's camera state, integrate the latched
 * right stick over dt_seconds, and apply the resulting offset.  Call
 * after the level update, before the graphics frame. */
void portCameraFreeLookEnd(f32 dt_seconds);

/* Whether the rig may move the camera right now (see the header note). */
int portCameraFreeLookAllowed(void);

/* Current persistent offsets (radians about Y / world units of height),
 * exposed for tests and debugging. */
f32 portCameraFreeLookYaw(void);
f32 portCameraFreeLookPitch(void);

/* Scale factor for the legacy camera's automatic turn behind the player
 * (camUpdate's run/idle turn in shared camera.c): 1.0 untouched, 0.35
 * reduced, 0.0 off.  Always 1.0 while the right-stick camera is disabled,
 * matching the Enhancements menu where the setting is greyed out then. */
f32 portCameraAutoTurnFactor(void);

/* Shape one raw axis (-80..80) into -1..1: dead zone, rescale, then a
 * mild quadratic blend so small deflections stay fine. */
f32 portCameraShapeAxis(s32 raw);

/* Rotate *eye about *pivot by yaw (the game's vec3RotateY convention)
 * and shift its height by pitch_y.  Pure math, no game state. */
void portCameraOrbitEye(Vec3f *eye, const Vec3f *pivot, f32 yaw, f32 pitch_y);

#ifdef __cplusplus
}
#endif

#endif /* PORT_CAMERA_H */
