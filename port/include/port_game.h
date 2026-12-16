#ifndef PORT_GAME_H
#define PORT_GAME_H

/* Port-side game lifecycle and asset service entry points. */
int  portAssetsInit(const char *rom_path);
void portAssetsShutdown(void);
int  portAssetsReady(void);
const struct gp_rom *portAssetsRom(void);

/* Native texture bridge used by src/game/texbank.c under GLOVER_PORT. */
int  portGameTexBankLoad(int bank);
void portGameTexFind(void *out, int key, int verbose);

/* Native landscape/demo-record loaders used by src/game/objbank.c. */
unsigned char *portGameLoadLandscape(int count);
unsigned char *portGameLoadRecord(int count);

/* Headless lifecycle milestone: initialise the game and run `frames`
 * front-end ticks without a window or audio device.  When `level` is >= 0,
 * start that level directly instead of leaving the front end up.  When
 * `input_path` is non-NULL, port 0 is driven by that scripted input stream;
 * when `host_input` is non-zero, the SDL3 keyboard/gamepad backend is enabled
 * (`config_path` == NULL selects the user config.ini/defaults). */
int portGameRunHeadless(const char *rom_path, const char *input_path,
                        const char *config_path, int host_input,
                        int frames, int level);

/* Unified interactive/offscreen runner.  `windowed` opens the SDL3 window
 * and turns on host keyboard/gamepad input by default.  `frames` == 0 with
 * `windowed` runs until the window is closed/Esc; otherwise the run stops
 * after `frames` game frames.  `screenshot_path` (optional) saves the final
 * rendered frame as BMP (or PPM for a .ppm suffix); it also enables the
 * software renderer in headless capture runs. */
typedef struct PortGameRunOptions {
    const char *rom_path;
    const char *input_path;
    const char *config_path;
    int host_input;
    int frames;
    int level;
    int windowed;
    int presentation_hz; /* -2 saved settings, 0 original, -1 display refresh, positive explicit rate */
    int mute;             /* windowed runs still generate audio; no device output */
    int right_stick_camera; /* -1: config.ini/default, 0: off, 1: on */
    int window_width;       /* 0: default 960x720 */
    int window_height;
    const char *screenshot_path;
} PortGameRunOptions;

int portGameRun(const PortGameRunOptions *options);

/* One in-level logic pass, exported from main.c for the host scheduler. */
void portGameLevelUpdate(void);

/* Host graphics-frame bring-up: initialize main.c's graphics task globals and
 * run one graphics-thread frame (draw/state passes, no scheduler submits). */
void portGameGfxInit(void);
void portGameGraphicsFrame(void);

#endif /* PORT_GAME_H */
