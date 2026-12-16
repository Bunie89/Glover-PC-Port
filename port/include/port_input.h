#ifndef PORT_INPUT_H
#define PORT_INPUT_H

#include "common.h"
#include "PR/os_cont.h"
#include "port_input_config.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The game's controller read happens once per game frame, at 30 Hz nominal
 * (two 60 Hz VIs per game frame).  The headless host loop advances one game
 * frame at a time; future scheduler work can call the per-VI entry points. */
#define PORT_INPUT_VI_PER_FRAME 2u

/* Script file formats.  AUTO selects the format from a leading
 *   # glover-input: frames
 * header, or from a ".frames" filename suffix, and otherwise treats the file
 * as the existing demotest VI-duration stream. */
typedef enum PortInputFormat {
    PORT_INPUT_FORMAT_AUTO = 0,
    PORT_INPUT_FORMAT_VIS,
    PORT_INPUT_FORMAT_FRAMES
} PortInputFormat;

/* Load a scripted controller source.  The existing tools/demotest/inputs
 * format is:
 *
 *   <VIs> <buttons> [<stick x> <stick y>]
 *
 * with each line's state held for that many 60 Hz VIs; stick axes are in
 * [-80, 80] (right/up positive).  A frame-indexed stream uses:
 *
 *   <game-frame> <buttons> [<stick x> <stick y>]
 *
 * where each line's state holds from that game frame until the next line; the
 * last line holds to the end of the run.  Buttons are names joined with '+'
 * (A B Z START L R DUP DDOWN DLEFT DRIGHT CUP CDOWN CLEFT CRIGHT), '-' for
 * none, or a 0xNNNN OSContPad.button mask.  A frame stream may start after
 * frame 0; earlier frames are neutral. */
int  portInputLoadScriptEx(const char *path, PortInputFormat format);
int  portInputLoadScript(const char *path);
void portInputShutdown(void);
int  portInputScriptLoaded(void);
const char *portInputLastError(void);

/* Parse a button-name expression into an N64 OSContPad.button mask. */
int  portInputParseButtons(const char *spec, u16 *out);

/* Query the loaded script as if its input were read on game frame `frame`
 * (port 0; the other three ports are neutral). */
int  portInputScriptStateAtFrame(u32 frame, OSContPad out[4]);

/* Runtime latch used by the OS controller shims.  The host loop advances the
 * VI clock and/or game-frame boundary; portInputRead returns the immutable
 * four-port snapshot latched for the controller phase. */
void portInputReset(void);
void portInputBeginGameFrame(void);
void portInputStepVi(void);
void portInputAdvanceFrame(void);
int  portInputRead(OSContPad out[4]);

/* Host (SDL3 keyboard/gamepad) source.  The callback is invoked once per VI
 * latch and fills all four pads plus each pad's analog right stick
 * (right_x/right_y in the N64 [-80, 80] range, up positive); a loaded
 * script, when present, overrides port 0 (including its right stick, which
 * reads neutral under a script).  input_sdl.c registers it; headless builds
 * use the stub. */
typedef void (*PortInputHostPollFn)(OSContPad out[4], s8 right_x[4],
                                   s8 right_y[4], void *userdata);
void portInputSetHostSource(PortInputHostPollFn poll, void *userdata);

/* The latched analog right stick for one port (0 when the snapshot latch
 * has not run or the pad has no right stick, e.g. the keyboard). */
int portInputReadRightStick(int pad, s8 *out_x, s8 *out_y);

/* Right-stick camera setting, resolved from config.ini (`--right-stick-
 * camera`/`--no-right-stick-camera` override it).  When enabled, the SDL3
 * backend reserves the gamepad right stick for the analog camera offset
 * instead of emitting digital C-button presses from its directions, and
 * the port camera rig (port_camera.c) consumes the axes.  The invert flag
 * flips the vertical (pitch) direction only. */
void portInputSetRightStickCameraConfig(int enabled, int invert_y,
                                        int invert_x);
void portInputSetRightStickCameraOverride(int override); /* -1 auto, 0, 1 */
int  portInputRightStickCameraOverride(void);
int  portInputRightStickCameraEnabled(void);
int  portInputRightStickCameraInvertY(void);
int  portInputRightStickCameraInvertX(void);

/* Live-update the SDL3 backend's effective right-stick camera state
 * (Enhancements menu).  No-op in the stub backend. */
void portInputHostSetRightStickCamera(int enabled);

/* Apply a changed PortInputConfig (rebound keys/buttons, input shaping) to
 * the live SDL backend without re-reading config.ini. */
void portInputHostRefreshConfig(const PortInputConfig *config);

/* Interactive binding capture for the Controls menu.  The SDL backend
 * watches its event stream (via the renderer's event sink) for the next
 * key/button; Escape cancels, Delete/Backspace clears to NONE.  A capture
 * started without an active SDL backend fails (returns 0). */
#define PORT_INPUT_CAPTURE_KEY 1
#define PORT_INPUT_CAPTURE_PAD 2
int  portInputHostBeginCapture(int kind, int action);
void portInputHostCancelCapture(void);
int  portInputHostCaptureActive(void);
/* Returns 1 once with the captured binding (name may be "" if cancelled). */
int  portInputHostTakeCapture(char *name, size_t cap, int *kind, int *action);

/* Host backend lifecycle (SDL3 when built with it; error-returning stub
 * otherwise).  `config_path` == NULL selects the user config.ini/defaults. */
int  portInputHostInit(const char *config_path);
void portInputHostShutdown(void);
const char *portInputHostError(void);

#ifdef __cplusplus
}
#endif

#endif /* PORT_INPUT_H */
