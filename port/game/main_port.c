/*
 * Port game lifecycle: headless bring-up and real-time windowed play.
 *
 * Initialises the same game systems mainproc/gameLoop do, then runs the
 * front-end dispatch loop one game frame at a time.  Headless runs never
 * present a window; windowed runs optionally interpolate at display rate and
 * enable the SDL3 keyboard/gamepad (XInput on Windows) backend by default.
 */
#include "common.h"
#include "types.h"
#include "PR/os_system.h"
#include "actor.h"
#include "anim.h"
#include "ball.h"
#include "camera.h"
#include "crc.h"
#include "debug.h"
#include "draw.h"
#include "game.h"
#include "input.h"
#include "nmetype.h"
#include "jalloc.h"
#include "main.h"
#include "maths.h"
#include "menu.h"
#include "objbank.h"
#include "savegame.h"
#include "texbank.h"
#include "text.h"
#include "port_debug.h"
#include "port_camera.h"
#include "port_game.h"
#include "port_input.h"
#include "port_settings.h"
#include "port_gfx.h"
#include "port_audio.h"
#include "port_save.h"

#include <stdio.h>
#include <string.h>

extern void audioInit(void);
extern u8 gFrameInterval;
extern LevelBest gBestTimes[];
extern u16 *gFramebuffers[];

static void portSaveBootstrap(void) {
    portSaveInit();
    saveQueueClear();
    saveProbe();
    if (gSaveSigned != 0) {
        saveLoadScores();
        saveLoadTimes();
        saveLoadSlots();
        saveLoadChecksums();
        saveRepair();
    } else {
        memcpy((u8 *)gHiScores, (u8 *)gHiScoresDefault, 0x30);
        memcpy((u8 *)gBestTimes, (u8 *)gBestTimesDefault, 0x1E);
        memcpy((u8 *)gBestTimes + 0x1E * 1, (u8 *)gBestTimesDefault + 0x1E * 1, 0x1E);
        memcpy((u8 *)gBestTimes + 0x1E * 2, (u8 *)gBestTimesDefault + 0x1E * 2, 0x1E);
        memcpy((u8 *)gBestTimes + 0x1E * 3, (u8 *)gBestTimesDefault + 0x1E * 3, 0x1E);
        memcpy((u8 *)gBestTimes + 0x1E * 4, (u8 *)gBestTimesDefault + 0x1E * 4, 0x1E);
        memcpy((u8 *)gBestTimes + 0x1E * 5, (u8 *)gBestTimesDefault + 0x1E * 5, 0x1E);
        saveStoreScores();
        saveStoreTimes();
        saveStoreSlots();
        saveStoreSignature();
        saveStoreChecksums();
        gInitials[0] = 0x42;
        gInitials[1] = 0x54;
        gInitials[2] = 0x41;
    }
}

static void portBootInit(void) {
    D_80000300 = OS_TV_NTSC;
    osTvType = OS_TV_NTSC;
    gFog.r = 0;
    gFog.g = 0;
    gFog.b = 0;
    portHeapInit();
    portGameGfxInit();
    crcInit();
    initLevelSystems();
    atanTableInit();
    mtxStackInit();
    camInit();
    portCameraFreeLookReset();
    textQueueInit();
    textLoadFonts();
    audioInit();
    stopDrawing("port boot");
    objBankLoad(OBJ_BANK_SYSTEM);
}

static void portGameStepFrameBody(s32 pad, int interpolate) {
    osContStartReadData(&gSiMesgQ);
    osContGetReadData(gContPads);
    textQueueReap();
    if (gDemoMode == 2) {
        padReadDemo(pad);
    } else {
        padRead(pad);
    }
    if (gGameState[0].mode == GAME_MODE_LEVEL_SELECT) {
        levelSelect();
    } else if (gGameState[0].mode == GAME_MODE_MENU) {
        doMenu();
    } else if (gGameState[0].mode == GAME_MODE_TIME_TRIAL) {
        timeTrial();
    }
    /* Right-stick camera (port-only): take last tick's offset off the eye
     * so the level update below runs on the legacy eye position. */
    portCameraFreeLookBegin();
    switch (gGameState[0].mode) {
    case GAME_MODE_LEVEL_SELECT:
    case GAME_MODE_TIME_TRIAL:
        break;
    case GAME_MODE_MENU:
        gUpdatedSinceDraw = 1;
        D_801EC818 = 0;
        gModeFrames++;
        gModeTicks++;
        break;
    case GAME_MODE_CUTSCENE:
        if (!(gGameState[0].exitFlags & EXIT_FLAG_PENDING) &&
            gGameState[0].level != LEVEL_OUTRO) {
            if (padABStartHeld(gPadPort) != 0 ||
                (gActors.sentinel.next->anim != NULL &&
                 gActors.sentinel.next->anim->ended != 0)) {
                levelExitRequest(EXIT_SKIP_INTRO, 1, 1);
            }
        }
        /* fallthrough */
    case GAME_MODE_LEVEL:
        if (gModeFrames == 1) {
            startDrawing("doPolu");
        }
        portGameLevelUpdate();
        levelLateUpdate();
        gUpdatedSinceDraw = 1;
        D_801EC818 = 1;
        if (gPaused == 0) {
            gModeFrames++;
        }
        gModeTicks++;
        levelTransition();
        if (gGameOverTick != 0) {
            gameOverUpdate();
        }
        gMenuStep = 0;
        break;
    case GAME_MODE_END_OF_LEVEL:
        eolScn();
        break;
    case GAME_MODE_NEXT_LEVEL:
        nextLevelStart();
        break;
    case GAME_MODE_END_OF_WORLD:
        eowScn();
        break;
    case GAME_MODE_TO_WAYROOM:
        wayroomStart();
        break;
    case GAME_MODE_ERROR:
        errorScn();
        break;
    case GAME_MODE_LANGUAGE:
        gUpdatedSinceDraw = 1;
        selLang();
        break;
    }
    /* Apply the rig offset for this tick's render.  The step length comes
     * from the virtual VI clock (gFrameInterval fields per game frame),
     * not the wall clock, so headless runs stay deterministic. */
    portCameraFreeLookEnd((f32)(gFrameInterval != 0 ? (int)gFrameInterval : 2) *
                          (1.0f / 60.0f));
    if (interpolate) {
        portGfxInterpolationTick(gGameState[0].mode, gGameState[0].level,
                                 gModeFrames < 2 || gPaused || gGfxFreeze);
    } else {
        /* Interpolation may have been switched off mid-run (Enhancements
         * menu): drop the capture buffers so this tick renders and
         * presents normally instead of being saved and never shown. */
        portGfxInterpolationDisable();
    }
    portGameGraphicsFrame();
}

/* Headless step: advance the input latch by a nominal two VIs and run one
 * game frame body.  The windowed loop below drives the same body from the
 * 60 Hz VI clock instead (see portGameRun). */
static void portGameStepFrame(s32 pad) {
    portInputAdvanceFrame();
    portGameStepFrameBody(pad, 0);
}

int portGameRun(const PortGameRunOptions *options) {
    PortGameRunOptions opts;
    int render_needed;
    int use_host_input;
    int rendered_frames;
    int failed = 0;
    int mode;
    s32 pad;

    if (options == NULL) {
        return 2;
    }
    opts = *options;
    if (opts.rom_path == NULL || opts.rom_path[0] == '\0') {
        fprintf(stderr, "glover_port: error: no ROM path\n");
        return 2;
    }
    render_needed = (opts.windowed != 0) ||
                    (opts.screenshot_path != NULL && opts.screenshot_path[0] != '\0');
    use_host_input = (opts.host_input != 0) || (opts.windowed != 0);

    if (!portAssetsInit(opts.rom_path)) {
        return 1;
    }
    if (!portDebugInit(NULL)) {
        fprintf(stderr, "glover_port: warning: %s\n", portDebugLastError());
    }
    /* Enhancement settings load before the renderer/input so fullscreen,
     * texture filtering and friends can apply at startup.  Headless
     * scripted runs keep the documented defaults (no file read). */
    if (use_host_input) {
        (void)portSettingsInit(opts.config_path);
    }
    if (render_needed) {
        if (!portGfxInit(opts.windowed ? 2 : 1)) {
            fprintf(stderr, "glover_port: error: renderer: %s\n",
                    portGfxLastError());
            portInputHostShutdown();
            portInputShutdown();
            portDebugShutdown();
            portAssetsShutdown();
            return 2;
        }
    } else if (portGfxReady()) {
        portGfxShutdown();
    }
    if (opts.input_path != NULL && opts.input_path[0] != '\0') {
        if (!portInputLoadScript(opts.input_path)) {
            fprintf(stderr, "glover_port: error: %s\n", portInputLastError());
            portGfxShutdown();
            portDebugShutdown();
            portAssetsShutdown();
            return 2;
        }
    } else {
        portInputShutdown();
    }
    portInputSetRightStickCameraOverride(opts.right_stick_camera);
    /* CLI presentation/mute flags are session overrides over the saved
     * enhancements (the menu replaces them when changed in-game). */
    if (opts.presentation_hz != PORT_PRESENTATION_AUTO) {
        portSettingsSetPresentationOverride(opts.presentation_hz);
    }
    if (opts.mute) {
        portSettingsSetMuteOverride(1);
    }
    if (use_host_input) {
        if (!portInputHostInit(opts.config_path)) {
            fprintf(stderr, "glover_port: error: %s\n", portInputHostError());
            portInputShutdown();
            portGfxShutdown();
            portDebugShutdown();
            portAssetsShutdown();
            return 2;
        }
    } else {
        portInputHostShutdown();
    }
    if (use_host_input) {
        portSettingsApplyHardware();
    }
    if (render_needed && opts.window_width > 0 && opts.window_height > 0) {
        portGfxSetWindowSize(opts.window_width, opts.window_height);
    }

    portBootInit();
    if (opts.windowed && !portSettingsMuteEnabled()) {
        if (!portAudioDeviceOpen(1)) {
            fprintf(stderr, "glover_port: warning: audio output unavailable; continuing silently\n");
        }
    }
    gPadPort = (u8)padInit();
    gCheatsOn = 0;
    gScreenTick = 0;
    portSaveBootstrap();
    portDebugSetPaths(portSaveFilePath(),
                      portInputConfigPath()[0] != '\0'
                          ? portInputConfigPath()
                          : NULL);
    gGameState[0].mode = GAME_MODE_MENU;
    gMenuState = MENU_TITLE;
    gMenuKeepBanks = 0;
    gModeFrames = 0;
    gModeTicks = 0;
    pad = gPadPort;

    if (opts.level >= 0) {
        gSaveSlotIndex = 0;
        gBall.beh = gActBeh;
        gameInitNew();
        stNewLevel(opts.level);
        if (gGameState[0].mode == GAME_MODE_ERROR) {
            fprintf(stderr, "glover_port: level %d failed: %s\n", opts.level,
                    gGameState[0].errorText);
        }
    }

    if (opts.windowed) {
        /* Virtual 60 Hz VI clock, as sched.c runs it: one input latch and
         * one audio field per VI, and a game frame every gFrameInterval
         * fields (2 in the front end = 30 Hz logic, 3 in levels = 20 Hz).
         * A separate deadline allows any display rate, including non-integer
         * multiples of the VI rate. Never advance game state for a present. */
        const uint64_t vi_period_ns = 16666667ull;
        uint64_t next_vi = portGfxTicksNS();
        uint64_t next_present = next_vi, tick_time = next_vi, tick_duration = 1;
        /* The presentation rate is resolved from the live enhancements
         * every iteration, so the menu can toggle/retarget interpolation
         * mid-run (the VI clock above is unaffected either way). */
        double hz = 0;
        uint64_t period = 0;
        int fields_until_frame =
            gFrameInterval != 0 ? (int)gFrameInterval : 2;
        rendered_frames = 0;
        for (;;) {
            uint64_t now;

            if (opts.frames > 0 && rendered_frames >= opts.frames) {
                break;
            }
            if (portGfxPumpEvents() || portGfxShouldQuit()) {
                break;
            }
            now = portGfxTicksNS();
            while (now >= next_vi) {
                if (now - next_vi > vi_period_ns * 4ull) next_vi = now;
                portInputStepVi();
                portAudioAdvanceFields(1);
                if (--fields_until_frame <= 0) {
                    portInputBeginGameFrame();
                    portGameStepFrameBody(pad, portSettingsPresentationHz() != 0);
                    rendered_frames++;
                    fields_until_frame = gFrameInterval ? gFrameInterval : 2;
                    tick_time = next_vi;
                    tick_duration = vi_period_ns * fields_until_frame;
                }
                next_vi += vi_period_ns;
                if (opts.frames > 0 && rendered_frames >= opts.frames) break;
            }
            now = portGfxTicksNS();
            {
                int encoded = portSettingsPresentationHz();
                double want_hz = encoded < 0 ? portGfxRefreshHz()
                                             : (double)encoded;
                uint64_t want_period =
                    encoded != 0 && want_hz > 0
                        ? (uint64_t)(1e9 / want_hz + 0.5)
                        : 0;
                if (want_period != period || (encoded < 0 && want_hz != hz)) {
                    int was_interpolating = period != 0;
                    period = want_period;
                    hz = want_hz;
                    next_present = now;
                    if (period) {
                        printf("glover_port: interpolation target %.3f Hz (%s)\n",
                               hz, encoded < 0 ? "display" : "override");
                    } else if (was_interpolating) {
                        printf("glover_port: interpolation off\n");
                    }
                }
            }
            int last = opts.frames > 0 && rendered_frames >= opts.frames;
            if (period && (now >= next_present || last)) {
                /* Advance against the scheduled start, not the end of the
                 * swap: a slow swap mustn't halve the presentation rate. */
                if (now >= next_present)
                    next_present += ((now - next_present) / period + 1) * period;
                if (rendered_frames) {
                    float t = (float)(now - tick_time) / (float)tick_duration;
                    portGfxPresentInterpolated(last || t > 1 ? 1 : t);
                }
                now = portGfxTicksNS();
            }
            uint64_t wake = period && next_present < next_vi ? next_present : next_vi;
            if (now < wake) portGfxDelayNS(wake - now);
        }
    } else {
        rendered_frames = 0;
        for (;;) {
            if (opts.frames > 0 && rendered_frames >= opts.frames) {
                break;
            }
            portGameStepFrame(pad);
            portAudioAdvanceFields(gFrameInterval != 0 ? (int)gFrameInterval : 2);
            rendered_frames++;
        }
    }

    if (opts.screenshot_path != NULL && opts.screenshot_path[0] != '\0') {
        if (portGfxSaveScreenshot(opts.screenshot_path)) {
            PortGfxStats st;
            portGfxGetStats(&st);
            printf("glover_port: screenshot saved: %s (frames=%lu draws=%lu tris=%lu quads=%lu fills=%lu uploads=%lu)\n",
                   opts.screenshot_path, st.frames, st.draws, st.triangles,
                   st.quads, st.fill_rects, st.textures_uploaded);
        } else {
            fprintf(stderr, "glover_port: error: screenshot: %s\n",
                    portGfxLastError());
            failed = 1;
        }
    }

    mode = gGameState[0].mode;
    if (!opts.windowed) {
        if (opts.level >= 0) {
            printf("glover_port: headless level ok: level=%d frames=%d mode=%d assets=%d\n",
                   opts.level, rendered_frames, mode, portAssetsReady());
        } else {
            printf("glover_port: headless boot ok: %d frames, mode=%d menu=%d level=%d assets=%d\n",
                   rendered_frames, mode, gMenuState, gGameState[0].level,
                   portAssetsReady());
        }
    } else {
        printf("glover_port: window session ended after %d frames (mode=%d menu=%d level=%d)\n",
               rendered_frames, mode, gMenuState, gGameState[0].level);
    }

    portInputHostShutdown();
    portInputShutdown();
    portSettingsShutdown();
    portGfxShutdown();
    portAudioRuntimeShutdown();
    portDebugShutdown();
    portAssetsShutdown();
    portSaveShutdown();

    if (failed) return 1;
    if (!opts.windowed) {
        if (opts.level >= 0) return mode != GAME_MODE_ERROR ? 0 : 1;
        return mode == GAME_MODE_ERROR ? 1 : 0;
    }
    return 0;
}

int portGameRunHeadless(const char *rom_path, const char *input_path,
                        const char *config_path, int host_input,
                        int frames, int level) {
    PortGameRunOptions opts;
    memset(&opts, 0, sizeof(opts));
    opts.rom_path = rom_path;
    opts.input_path = input_path;
    opts.config_path = config_path;
    opts.host_input = host_input;
    opts.frames = frames;
    opts.level = level;
    opts.windowed = 0;
    opts.presentation_hz = PORT_PRESENTATION_AUTO;
    opts.right_stick_camera = -1;
    opts.screenshot_path = NULL;
    return portGameRun(&opts);
}
