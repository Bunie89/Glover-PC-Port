#ifndef PORT_SETTINGS_H
#define PORT_SETTINGS_H

#include "port_input_config.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Port enhancement settings: the live, persisted owner of the
 * [enhancements] keys of config.ini (plus the right-stick camera keys of
 * [input], which the Enhancements menu also edits).
 *
 * Load once at boot (windowed/host-input runs) from the same config file
 * the SDL3 input backend loads.  CLI flags (--interpolate/--fps,
 * --no-interpolate, --mute, --right-stick-camera) install session
 * overrides through the *Override setters; the menu setters replace them
 * and persist to config.ini immediately.
 *
 * When never initialised (plain headless runs) the getters report the
 * documented defaults and setters apply live but do not save. */

/* Presentation encoding shared with the CLI: -2 = use settings,
 * 0 = original rate (off), -1 = display refresh, >0 = fixed Hz. */
#define PORT_PRESENTATION_AUTO (-2)

/* Load the shared config.ini (same file and recovery rules as
 * portInputConfigLoadRecover: a corrupt/invalid file is moved aside to
 * config.ini.bad and defaults are used, with a warning on stderr).
 * Returns 1 when settings are usable in memory, 0 only if the config path
 * could not be resolved. */
int  portSettingsInit(const char *config_path);
void portSettingsShutdown(void);
int  portSettingsLoaded(void);
const PortInputConfig *portSettingsConfig(void);
/* Replace the in-memory config (e.g. the SDL backend repairing an invalid
 * binding name at startup); does not write the file by itself. */
void portSettingsAdoptConfig(const PortInputConfig *config);

/* Persist the current settings to the loaded config.ini (1 on success;
 * 0 when the path was never resolved or the write fails; the warning with
 * the reason is printed to stderr). */
int  portSettingsSave(void);

/* Push the hardware-backed settings (texture/upscale filters, fullscreen,
 * mute) to the renderer/audio.  Called at boot and by the setters. */
void portSettingsApplyHardware(void);

void portSettingsSetPresentationOverride(int hz); /* PORT_PRESENTATION_AUTO clears */
int  portSettingsPresentationHz(void);            /* -2 never returned: resolved */
void portSettingsSetMuteOverride(int muted);      /* -1 clears */
int  portSettingsMuteEnabled(void);

void portSettingsSetInterpolation(int mode, int hz);
void portSettingsSetTextureFilter(int mode);
void portSettingsSetUpscaleFilter(int mode);
void portSettingsSetFullscreen(int enabled);
void portSettingsSetFullscreenBorderless(int borderless);
void portSettingsSetDisplayResolution(int width, int height);
void portSettingsSetMonitor(int monitor);
void portSettingsSetVsync(int enabled);
void portSettingsSetMsaa(int mode);
void portSettingsSetWidescreen(int enabled);
void portSettingsSetRenderResolution(int mode);
void portSettingsSetCameraAutoTurn(int mode);
void portSettingsSetCameraSensitivity(int mode);
void portSettingsSetCameraFov(int degrees);
void portSettingsSetMasterVolume(int percent);
void portSettingsSetMute(int muted);
void portSettingsSetRightStickCamera(int enabled);
void portSettingsSetRightStickCameraInvertY(int inverted);
void portSettingsSetRightStickCameraInvertX(int inverted);
void portSettingsSetStickDeadzone(int mode);
void portSettingsSetMoveSensitivity(int mode);
/* Rebind one action live; conflicting bindings swap actions.  Returns 1
 * when the binding was applied (and persisted if a config is loaded). */
int  portSettingsSetKeyBinding(int action, const char *name);
int  portSettingsSetPadBinding(int action, const char *name);
void portSettingsResetDefaults(void); /* enhancements only; bindings kept */

/* Mirror the renderer's live fullscreen state (F11) into the stored
 * setting without saving. */
void portSettingsSyncFullscreenFromRenderer(void);

float portSettingsCameraSensitivityFactor(void); /* 0.6 / 1.0 / 1.5 */
/* 1.0 while the right-stick camera is off (the menu item is disabled
 * then); otherwise 0.0 / 0.35 / 1.0 for off / reduced / full. */
float portSettingsCameraAutoTurnFactor(void);
/* Analog stick dead-zone fraction of full deflection: 0, .08, .16, .25. */
float portSettingsStickDeadzoneFraction(void);
float portSettingsMoveSensitivityFactor(void); /* 0.65 / 1.0 / 1.35 */

#ifdef __cplusplus
}
#endif

#endif /* PORT_SETTINGS_H */
