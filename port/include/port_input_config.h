#ifndef PORT_INPUT_CONFIG_H
#define PORT_INPUT_CONFIG_H

#include "common.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The bindable actions: the 14 N64 buttons in Pad/PAD_* order, followed by
 * the four keyboard directions for the analog stick. */
#define PORT_INPUT_ACTION_COUNT   18
#define PORT_INPUT_PAD_BINDINGS   14
#define PORT_INPUT_BINDING_MAX    32

typedef enum PortInputAction {
    PORT_INPUT_ACTION_A = 0,
    PORT_INPUT_ACTION_B,
    PORT_INPUT_ACTION_Z,
    PORT_INPUT_ACTION_START,
    PORT_INPUT_ACTION_L,
    PORT_INPUT_ACTION_R,
    PORT_INPUT_ACTION_DUP,
    PORT_INPUT_ACTION_DDOWN,
    PORT_INPUT_ACTION_DLEFT,
    PORT_INPUT_ACTION_DRIGHT,
    PORT_INPUT_ACTION_CUP,
    PORT_INPUT_ACTION_CDOWN,
    PORT_INPUT_ACTION_CLEFT,
    PORT_INPUT_ACTION_CRIGHT,
    PORT_INPUT_ACTION_STICK_UP,
    PORT_INPUT_ACTION_STICK_DOWN,
    PORT_INPUT_ACTION_STICK_LEFT,
    PORT_INPUT_ACTION_STICK_RIGHT
} PortInputAction;

/* Port enhancement settings (the [enhancements] section of config.ini;
 * right_stick_camera*_ stay in [input] for compatibility).  The numeric
 * values are the persisted/menu indices; port_settings.c applies them to
 * the renderer, audio, camera rig and presentation loop. */
enum PortInterpolationMode {
    PORT_INTERP_OFF = 0,
    PORT_INTERP_DISPLAY = 1,
    PORT_INTERP_FIXED = 2
};

enum PortTextureFilterMode {
    PORT_TEXFILTER_NEAREST = 0,
    PORT_TEXFILTER_BILINEAR = 1,
    PORT_TEXFILTER_TRILINEAR = 2
};

enum PortUpscaleFilterMode {
    PORT_UPSCALE_AUTO = 0,
    PORT_UPSCALE_CRISP = 1,
    PORT_UPSCALE_SMOOTH = 2,
    PORT_UPSCALE_CRT = 3
};

/* Analog stick dead zone before calibration to the N64 [-80, 80] range. */
enum PortStickDeadzoneMode {
    PORT_DEADZONE_OFF = 0,
    PORT_DEADZONE_LOW = 1,
    PORT_DEADZONE_MEDIUM = 2,
    PORT_DEADZONE_HIGH = 3
};

enum PortMoveSensitivityMode {
    PORT_MOVESENS_LOW = 0,
    PORT_MOVESENS_NORMAL = 1,
    PORT_MOVESENS_HIGH = 2
};

/* Renderer multisample anti-aliasing (the scene FBO, resolved before the
 * window blit). */
enum PortMsaaMode {
    PORT_MSAA_OFF = 0,
    PORT_MSAA_2X = 1,
    PORT_MSAA_4X = 2,
    PORT_MSAA_8X = 3
};

/* Auto-turn follow camera (camUpdate's run/idle turn behind the player).
 * Only takes effect while the right-stick camera is enabled; see
 * portSettingsCameraAutoTurnFactor(). */
enum PortCameraAutoTurnMode {
    PORT_AUTOTURN_OFF = 0,
    PORT_AUTOTURN_REDUCED = 1,
    PORT_AUTOTURN_FULL = 2
};

/* Internal render resolution: match the window, or a multiple of the
 * original 320x240. */
enum PortRenderResolutionMode {
    PORT_RENDERRES_WINDOW = 0,
    PORT_RENDERRES_1X = 1,
    PORT_RENDERRES_2X = 2,
    PORT_RENDERRES_4X = 3,
    PORT_RENDERRES_8X = 4
};

enum PortCameraSensitivityMode {
    PORT_CAMSENS_LOW = 0,
    PORT_CAMSENS_NORMAL = 1,
    PORT_CAMSENS_HIGH = 2
};

typedef struct PortInputConfig {
    /* Keyboard bindings (SDL3 scancode names, e.g. "X", "Left Shift",
     * "Return").  All 18 actions are bindable. */
    char key_binding[PORT_INPUT_ACTION_COUNT][PORT_INPUT_BINDING_MAX];
    /* Gamepad bindings (see config.ini notes in port/README.md): SDL3
     * gamepad button names such as SOUTH/EAST/START/LEFT_SHOULDER/DPAD_UP,
     * or the virtual bindings LEFT_TRIGGER/RIGHT_TRIGGER (analog trigger
     * threshold) and RIGHT_STICK_UP/DOWN/LEFT/RIGHT (digital right stick;
     * reserved for the analog right-stick camera while it is enabled). */
    char pad_binding[PORT_INPUT_PAD_BINDINGS][PORT_INPUT_BINDING_MAX];
    int debug_controls;
    /* Analog right-stick camera (default on): the right stick orbits and
     * pitches the port camera instead of pressing digital C buttons.
     * invert_y flips the pitch direction. */
    int right_stick_camera;
    int right_stick_camera_invert_y;
    int right_stick_camera_invert_x;
    /* Analog input shaping (live in the SDL backend). */
    int stick_deadzone;         /* enum PortStickDeadzoneMode */
    int move_sensitivity;       /* enum PortMoveSensitivityMode */
    /* [enhancements] settings (defaults preserve the pre-menu port:
     * interpolation off, trilinear textures, automatic upscale filtering,
     * full auto-turn, normal sensitivity, audio on). */
    int interpolation;          /* enum PortInterpolationMode */
    int interpolation_hz;       /* fixed presentation rate, 1..1000 */
    int texture_filter;         /* enum PortTextureFilterMode */
    int upscale_filter;         /* enum PortUpscaleFilterMode */
    int fullscreen;
    int fullscreen_borderless;  /* 1 = borderless desktop, 0 = exclusive */
    int display_width;          /* exclusive fullscreen resolution; 0 = desktop */
    int display_height;
    int monitor;                /* 0 = auto, 1..N display index */
    int vsync;
    int msaa;                   /* enum PortMsaaMode */
    int widescreen;
    int render_resolution;      /* enum PortRenderResolutionMode */
    int camera_auto_turn;       /* enum PortCameraAutoTurnMode */
    int camera_sensitivity;     /* enum PortCameraSensitivityMode */
    int camera_fov;             /* degrees; 0 keeps the ROM's gViewFov */
    int master_volume;          /* 0..100 percent */
    int mute;
} PortInputConfig;

/* Fill `config` with the documented default bindings. */
void portInputConfigDefaults(PortInputConfig *config);

/* Result of portInputConfigLoadRecover(). */
typedef enum PortConfigLoadOutcome {
    PORT_CONFIG_LOAD_FAILED = 0, /* path unresolvable; defaults in memory */
    PORT_CONFIG_LOADED = 1,      /* file valid, or absent (defaults) */
    PORT_CONFIG_RECOVERED = 2    /* file bad: moved aside, defaults used */
} PortConfigLoadOutcome;

/* Strict load of `<save-dir>/config.ini` (beside glover.sav; $GLOVER_CONFIG
 * or the --config path wins when set, and a legacy `<user-data>/config.ini`
 * is read and copied over once if the standard file is absent), over the
 * defaults.  A missing file is not an error; malformed/invalid files return
 * 0, leave *config at the defaults, and set portInputConfigLastError() to
 * "<path>:<line>: <reason>". */
int portInputConfigLoad(PortInputConfig *config, const char *path);

/* Runtime load with recovery: behaves like portInputConfigLoad(), but a
 * config file that cannot be read or fails validation is renamed aside to
 * "<path>.bad" (then .bad.1, .bad.2 ...) and defaults are returned instead,
 * so a damaged config never blocks startup or saving.  The warning text is
 * still available from portInputConfigLastError(), and the backup path
 * from portInputConfigLastBackup() (empty if the rename failed). */
PortConfigLoadOutcome portInputConfigLoadRecover(PortInputConfig *config,
                                                 const char *path);
const char *portInputConfigLastBackup(void);
const char *portInputConfigPath(void);

/* Write the whole configuration (bindings, [input] booleans and the
 * [enhancements] section) to `path` (NULL: the path Load resolved, else
 * the default config.ini path), creating parent directories.  Out-of-range
 * enum/rate values are written as their safe defaults.  The write goes
 * through a sibling temp file and atomically replaces the target; on
 * failure the old file is left untouched and portInputConfigLastError()
 * describes the problem. */
int portInputConfigSave(const PortInputConfig *config, const char *path);

/* Apply `text` over the current bindings; `source` is used in diagnostics. */
int portInputConfigParse(PortInputConfig *config, const char *text,
                         const char *source);
const char *portInputConfigLastError(void);

/* Set one binding to `name` (or "NONE").  If another action already uses
 * that binding, the two actions swap bindings so no binding is silently
 * shared.  Returns 1 on success, 0 for an invalid action/name. */
int portInputConfigSetBinding(PortInputConfig *config, int is_pad,
                              int action, const char *name);

const char *portInputActionName(PortInputAction action);

/* Calibrate a raw SDL axis value (-32768..32767) to the N64 [-80, 80] range. */
s8 portInputAxisToStick(s32 raw_axis);

#ifdef __cplusplus
}
#endif

#endif /* PORT_INPUT_CONFIG_H */
