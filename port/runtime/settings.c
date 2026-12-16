/*
 * Port enhancement settings (see port_settings.h).
 *
 * One live copy of PortInputConfig, loaded from the same config.ini the
 * input backend uses, pushed to the subsystems it controls, and written
 * back whole (bindings preserved) whenever the Enhancements menu changes
 * a value.  Hardware-backed settings (texture filters, upscale filtering,
 * fullscreen, mute, right-stick camera) apply immediately; interpolation
 * and the camera factors are polled by the host loop / camera rig.
 */
#include <stdio.h>

#include "port_settings.h"
#include "port_input.h"
#include "port_gfx.h"
#include "port_audio.h"

static PortInputConfig sConfig;
static int sInitialised; /* defaults filled / loaded */
static int sLoadedFromFile;
static int sPresentationOverride = PORT_PRESENTATION_AUTO;
static int sMuteOverride = -1;

static void settings_ensure(void) {
    if (!sInitialised) {
        portInputConfigDefaults(&sConfig);
        sLoadedFromFile = 0;
        sInitialised = 1;
    }
}

static int clamp_mode(int value, int lo, int hi, int fallback) {
    return value >= lo && value <= hi ? value : fallback;
}

int portSettingsInit(const char *config_path) {
    PortConfigLoadOutcome outcome;
    char error[256];

    portInputConfigDefaults(&sConfig);
    sInitialised = 1;
    sPresentationOverride = PORT_PRESENTATION_AUTO;
    sMuteOverride = -1;
    outcome = portInputConfigLoadRecover(&sConfig, config_path);
    if (outcome == PORT_CONFIG_RECOVERED) {
        const char *backup = portInputConfigLastBackup();
        snprintf(error, sizeof(error), "%s", portInputConfigLastError());
        if (backup[0] != '\0') {
            fprintf(stderr,
                    "glover_port: warning: %s; moved bad config to '%s', "
                    "using default settings\n", error, backup);
        } else {
            fprintf(stderr,
                    "glover_port: warning: %s; using default settings\n",
                    error);
        }
        /* Load already restored defaults and resolved sConfigPath; allow a
         * later menu change to write a fresh valid file. */
        sLoadedFromFile = portInputConfigPath()[0] != '\0';
        return sLoadedFromFile;
    }
    if (outcome != PORT_CONFIG_LOADED) {
        snprintf(error, sizeof(error), "%s", portInputConfigLastError());
        fprintf(stderr, "glover_port: warning: %s; using default settings\n",
                error);
        portInputConfigDefaults(&sConfig);
        sLoadedFromFile = 0;
        return 0;
    }
    sLoadedFromFile = 1;
    /* The file may be missing (defaults in place); sConfigPath is already
     * the standard location beside glover.sav for the first save. */
    return 1;
}

void portSettingsShutdown(void) {
    sInitialised = 0;
    sLoadedFromFile = 0;
    sPresentationOverride = PORT_PRESENTATION_AUTO;
    sMuteOverride = -1;
    portInputConfigDefaults(&sConfig);
    sInitialised = 1;
}

int portSettingsLoaded(void) {
    settings_ensure();
    return sLoadedFromFile;
}

const PortInputConfig *portSettingsConfig(void) {
    settings_ensure();
    return &sConfig;
}

void portSettingsAdoptConfig(const PortInputConfig *config) {
    settings_ensure();
    if (config != NULL) {
        sConfig = *config;
    }
}

int portSettingsSave(void) {
    settings_ensure();
    if (!sLoadedFromFile) {
        return 0;
    }
    if (!portInputConfigSave(&sConfig, NULL)) {
        fprintf(stderr, "glover_port: warning: cannot save settings: %s\n",
                portInputConfigLastError());
        return 0;
    }
    return 1;
}

void portSettingsApplyHardware(void) {
    settings_ensure();
    portGfxSetTextureFilter(sConfig.texture_filter);
    portGfxSetUpscaleFilter(sConfig.upscale_filter);
    portGfxSetFullscreenBorderless(sConfig.fullscreen_borderless);
    portGfxSetDisplayResolution(sConfig.display_width, sConfig.display_height);
    portGfxSetMonitor(sConfig.monitor);
    portGfxSetVsync(sConfig.vsync);
    portGfxSetMsaa(sConfig.msaa);
    portGfxSetCameraFov(sConfig.camera_fov);
    portGfxSetFullscreen(sConfig.fullscreen);
    portGfxSetWidescreen(sConfig.widescreen);
    portGfxSetRenderResolution(sConfig.render_resolution);
    portAudioSetMasterVolume(sConfig.master_volume);
    portAudioSetMuted(portSettingsMuteEnabled());
}

void portSettingsSetPresentationOverride(int hz) {
    sPresentationOverride = hz;
}

int portSettingsPresentationHz(void) {
    settings_ensure();
    if (sPresentationOverride != PORT_PRESENTATION_AUTO) {
        return sPresentationOverride;
    }
    switch (sConfig.interpolation) {
    case PORT_INTERP_DISPLAY:
        return -1;
    case PORT_INTERP_FIXED:
        return sConfig.interpolation_hz > 0 ? sConfig.interpolation_hz : 144;
    default:
        return 0;
    }
}

void portSettingsSetMuteOverride(int muted) {
    sMuteOverride = muted < 0 ? -1 : (muted != 0);
}

int portSettingsMuteEnabled(void) {
    settings_ensure();
    return sMuteOverride >= 0 ? sMuteOverride : sConfig.mute;
}

void portSettingsSetInterpolation(int mode, int hz) {
    settings_ensure();
    sConfig.interpolation = clamp_mode(mode, 0, 2, PORT_INTERP_OFF);
    if (hz >= 1 && hz <= 1000) {
        sConfig.interpolation_hz = hz;
    }
    sPresentationOverride = PORT_PRESENTATION_AUTO;
    portSettingsSave();
}

void portSettingsSetTextureFilter(int mode) {
    settings_ensure();
    sConfig.texture_filter = clamp_mode(mode, 0, 2, PORT_TEXFILTER_TRILINEAR);
    portGfxSetTextureFilter(sConfig.texture_filter);
    portSettingsSave();
}

void portSettingsSetUpscaleFilter(int mode) {
    settings_ensure();
    sConfig.upscale_filter = clamp_mode(mode, 0, 3, PORT_UPSCALE_AUTO);
    portGfxSetUpscaleFilter(sConfig.upscale_filter);
    portSettingsSave();
}

void portSettingsSetFullscreen(int enabled) {
    settings_ensure();
    sConfig.fullscreen = enabled != 0;
    portGfxSetFullscreen(sConfig.fullscreen);
    portSettingsSave();
}

void portSettingsSetFullscreenBorderless(int borderless) {
    settings_ensure();
    sConfig.fullscreen_borderless = borderless != 0;
    portGfxSetFullscreenBorderless(sConfig.fullscreen_borderless);
    portSettingsSave();
}

void portSettingsSetDisplayResolution(int width, int height) {
    settings_ensure();
    if (width == 0 || height == 0) {
        sConfig.display_width = 0;
        sConfig.display_height = 0;
    } else {
        if (width < 320) width = 320;
        if (width > 8192) width = 8192;
        if (height < 240) height = 240;
        if (height > 8192) height = 8192;
        sConfig.display_width = width;
        sConfig.display_height = height;
    }
    portGfxSetDisplayResolution(sConfig.display_width, sConfig.display_height);
    portSettingsSave();
}

void portSettingsSetMonitor(int monitor) {
    settings_ensure();
    sConfig.monitor = monitor >= 0 && monitor <= 16 ? monitor : 0;
    portGfxSetMonitor(sConfig.monitor);
    portSettingsSave();
}

void portSettingsSetVsync(int enabled) {
    settings_ensure();
    sConfig.vsync = enabled != 0;
    portGfxSetVsync(sConfig.vsync);
    portSettingsSave();
}

void portSettingsSetMsaa(int mode) {
    settings_ensure();
    sConfig.msaa = clamp_mode(mode, 0, 3, PORT_MSAA_OFF);
    portGfxSetMsaa(sConfig.msaa);
    portSettingsSave();
}

void portSettingsSetWidescreen(int enabled) {
    settings_ensure();
    sConfig.widescreen = enabled != 0;
    portGfxSetWidescreen(sConfig.widescreen);
    portSettingsSave();
}

void portSettingsSetRenderResolution(int mode) {
    settings_ensure();
    sConfig.render_resolution = clamp_mode(mode, 0, 4, PORT_RENDERRES_WINDOW);
    portGfxSetRenderResolution(sConfig.render_resolution);
    portSettingsSave();
}

void portSettingsSyncFullscreenFromRenderer(void) {
    settings_ensure();
    sConfig.fullscreen = portGfxFullscreen();
}

void portSettingsSetCameraAutoTurn(int mode) {
    settings_ensure();
    sConfig.camera_auto_turn = clamp_mode(mode, 0, 2, PORT_AUTOTURN_FULL);
    portSettingsSave();
}

void portSettingsSetCameraSensitivity(int mode) {
    settings_ensure();
    sConfig.camera_sensitivity =
        clamp_mode(mode, 0, 2, PORT_CAMSENS_NORMAL);
    portSettingsSave();
}

void portSettingsSetCameraFov(int degrees) {
    settings_ensure();
    if (degrees == 0) {
        sConfig.camera_fov = 0;
    } else if (degrees >= 40 && degrees <= 110) {
        sConfig.camera_fov = degrees;
    } else {
        sConfig.camera_fov = 0;
    }
    portGfxSetCameraFov(sConfig.camera_fov);
    portSettingsSave();
}

void portSettingsSetMasterVolume(int percent) {
    settings_ensure();
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    sConfig.master_volume = percent;
    portAudioSetMasterVolume(percent);
    portSettingsSave();
}

void portSettingsSetMute(int muted) {
    settings_ensure();
    sConfig.mute = muted != 0;
    sMuteOverride = -1;
    portAudioSetMuted(sConfig.mute);
    portSettingsSave();
}

static void settings_apply_right_stick(void) {
    /* Menu/session state wins over the CLI override from then on, and
     * the SDL backend stops (or resumes) reserving the right stick. */
    portInputSetRightStickCameraConfig(sConfig.right_stick_camera,
                                       sConfig.right_stick_camera_invert_y,
                                       sConfig.right_stick_camera_invert_x);
    portInputSetRightStickCameraOverride(sConfig.right_stick_camera);
    portInputHostSetRightStickCamera(sConfig.right_stick_camera);
}

void portSettingsSetRightStickCamera(int enabled) {
    settings_ensure();
    sConfig.right_stick_camera = enabled != 0;
    settings_apply_right_stick();
    portSettingsSave();
}

void portSettingsSetRightStickCameraInvertY(int inverted) {
    settings_ensure();
    sConfig.right_stick_camera_invert_y = inverted != 0;
    settings_apply_right_stick();
    portSettingsSave();
}

void portSettingsSetRightStickCameraInvertX(int inverted) {
    settings_ensure();
    sConfig.right_stick_camera_invert_x = inverted != 0;
    settings_apply_right_stick();
    portSettingsSave();
}

void portSettingsSetStickDeadzone(int mode) {
    settings_ensure();
    sConfig.stick_deadzone = clamp_mode(mode, 0, 3, PORT_DEADZONE_OFF);
    portSettingsSave();
}

void portSettingsSetMoveSensitivity(int mode) {
    settings_ensure();
    sConfig.move_sensitivity = clamp_mode(mode, 0, 2, PORT_MOVESENS_NORMAL);
    portSettingsSave();
}

int portSettingsSetKeyBinding(int action, const char *name) {
    settings_ensure();
    if (!portInputConfigSetBinding(&sConfig, 0, action, name)) {
        return 0;
    }
    portInputHostRefreshConfig(&sConfig);
    portSettingsSave();
    return 1;
}

int portSettingsSetPadBinding(int action, const char *name) {
    settings_ensure();
    if (!portInputConfigSetBinding(&sConfig, 1, action, name)) {
        return 0;
    }
    portInputHostRefreshConfig(&sConfig);
    portSettingsSave();
    return 1;
}

void portSettingsResetDefaults(void) {
    PortInputConfig fresh;

    settings_ensure();
    portInputConfigDefaults(&fresh);
    sConfig.interpolation = fresh.interpolation;
    sConfig.interpolation_hz = fresh.interpolation_hz;
    sConfig.texture_filter = fresh.texture_filter;
    sConfig.upscale_filter = fresh.upscale_filter;
    sConfig.fullscreen = fresh.fullscreen;
    sConfig.fullscreen_borderless = fresh.fullscreen_borderless;
    sConfig.display_width = fresh.display_width;
    sConfig.display_height = fresh.display_height;
    sConfig.monitor = fresh.monitor;
    sConfig.vsync = fresh.vsync;
    sConfig.msaa = fresh.msaa;
    sConfig.widescreen = fresh.widescreen;
    sConfig.render_resolution = fresh.render_resolution;
    sConfig.camera_auto_turn = fresh.camera_auto_turn;
    sConfig.camera_sensitivity = fresh.camera_sensitivity;
    sConfig.camera_fov = fresh.camera_fov;
    sConfig.master_volume = fresh.master_volume;
    sConfig.mute = fresh.mute;
    sConfig.right_stick_camera = fresh.right_stick_camera;
    sConfig.right_stick_camera_invert_y = fresh.right_stick_camera_invert_y;
    sConfig.right_stick_camera_invert_x = fresh.right_stick_camera_invert_x;
    sConfig.stick_deadzone = fresh.stick_deadzone;
    sConfig.move_sensitivity = fresh.move_sensitivity;
    sPresentationOverride = PORT_PRESENTATION_AUTO;
    sMuteOverride = -1;
    settings_apply_right_stick();
    portSettingsApplyHardware();
    portSettingsSave();
}

float portSettingsCameraSensitivityFactor(void) {
    settings_ensure();
    switch (sConfig.camera_sensitivity) {
    case PORT_CAMSENS_LOW:
        return 0.6f;
    case PORT_CAMSENS_HIGH:
        return 1.5f;
    default:
        return 1.0f;
    }
}

float portSettingsCameraAutoTurnFactor(void) {
    settings_ensure();
    if (!portInputRightStickCameraEnabled()) {
        return 1.0f;
    }
    switch (sConfig.camera_auto_turn) {
    case PORT_AUTOTURN_OFF:
        return 0.0f;
    case PORT_AUTOTURN_REDUCED:
        return 0.35f;
    default:
        return 1.0f;
    }
}

float portSettingsStickDeadzoneFraction(void) {
    settings_ensure();
    switch (sConfig.stick_deadzone) {
    case PORT_DEADZONE_LOW:
        return 0.08f;
    case PORT_DEADZONE_MEDIUM:
        return 0.16f;
    case PORT_DEADZONE_HIGH:
        return 0.25f;
    default:
        return 0.0f;
    }
}

float portSettingsMoveSensitivityFactor(void) {
    settings_ensure();
    switch (sConfig.move_sensitivity) {
    case PORT_MOVESENS_LOW:
        return 0.65f;
    case PORT_MOVESENS_HIGH:
        return 1.35f;
    default:
        return 1.0f;
    }
}
