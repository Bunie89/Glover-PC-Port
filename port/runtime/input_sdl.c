/*
 * SDL3 host keyboard/gamepad input backend.
 *
 * Produces four N64 OSContPad snapshots per poll from a keyboard on port 0
 * and up to four hot-pluggable SDL gamepads.  Bindings come from
 * config.ini/defaults (port_input_config.c).  The analog stick is calibrated
 * to the N64 [-80, 80] range and the game's padRead retains its own dead zone.
 */
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_scancode.h>
#include <SDL3/SDL_stdinc.h>

#include "port_debug.h"
#include "port_gfx.h"
#include "port_input.h"
#include "port_input_config.h"
#include "port_settings.h"

#define PAD_AXIS_THRESHOLD 16384

typedef enum PadBindingKind {
    PAD_BIND_NONE = 0,
    PAD_BIND_BUTTON,
    PAD_BIND_TRIGGER,
    PAD_BIND_RIGHT_STICK_UP,
    PAD_BIND_RIGHT_STICK_DOWN,
    PAD_BIND_RIGHT_STICK_LEFT,
    PAD_BIND_RIGHT_STICK_RIGHT
} PadBindingKind;

typedef struct PadBinding {
    PadBindingKind kind;
    int value;
} PadBinding;

typedef struct SdlInputContext {
    PortInputConfig config;
    SDL_Scancode key_scancodes[PORT_INPUT_ACTION_COUNT];
    PadBinding pad_bindings[PORT_INPUT_PAD_BINDINGS];
    SDL_Gamepad *gamepads[4];
    SDL_JoystickID gamepad_ids[4];
    int sdl_initialized;
    int active;
    /* Effective right-stick camera setting (CLI override over config). */
    int right_stick_camera;
    /* Interactive binding capture (Controls menu). */
    int capture_active;
    int capture_done;
    int capture_kind;
    int capture_action;
    char capture_name[PORT_INPUT_BINDING_MAX];
    char error[256];
} SdlInputContext;

static SdlInputContext sSdlInput;

static const u16 sActionMasks[PORT_INPUT_PAD_BINDINGS] = {
    A_BUTTON, B_BUTTON, Z_TRIG, START_BUTTON, L_TRIG, R_TRIG,
    U_JPAD, D_JPAD, L_JPAD, R_JPAD,
    U_CBUTTONS, D_CBUTTONS, L_CBUTTONS, R_CBUTTONS
};

static const char *const sPadButtonNames[SDL_GAMEPAD_BUTTON_COUNT] = {
    [SDL_GAMEPAD_BUTTON_SOUTH] = "SOUTH",
    [SDL_GAMEPAD_BUTTON_EAST] = "EAST",
    [SDL_GAMEPAD_BUTTON_WEST] = "WEST",
    [SDL_GAMEPAD_BUTTON_NORTH] = "NORTH",
    [SDL_GAMEPAD_BUTTON_BACK] = "BACK",
    [SDL_GAMEPAD_BUTTON_GUIDE] = "GUIDE",
    [SDL_GAMEPAD_BUTTON_START] = "START",
    [SDL_GAMEPAD_BUTTON_LEFT_STICK] = "LEFT_STICK",
    [SDL_GAMEPAD_BUTTON_RIGHT_STICK] = "RIGHT_STICK",
    [SDL_GAMEPAD_BUTTON_LEFT_SHOULDER] = "LEFT_SHOULDER",
    [SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER] = "RIGHT_SHOULDER",
    [SDL_GAMEPAD_BUTTON_DPAD_UP] = "DPAD_UP",
    [SDL_GAMEPAD_BUTTON_DPAD_DOWN] = "DPAD_DOWN",
    [SDL_GAMEPAD_BUTTON_DPAD_LEFT] = "DPAD_LEFT",
    [SDL_GAMEPAD_BUTTON_DPAD_RIGHT] = "DPAD_RIGHT",
    [SDL_GAMEPAD_BUTTON_MISC1] = "MISC1",
    [SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1] = "RIGHT_PADDLE1",
    [SDL_GAMEPAD_BUTTON_LEFT_PADDLE1] = "LEFT_PADDLE1",
    [SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2] = "RIGHT_PADDLE2",
    [SDL_GAMEPAD_BUTTON_LEFT_PADDLE2] = "LEFT_PADDLE2",
    [SDL_GAMEPAD_BUTTON_TOUCHPAD] = "TOUCHPAD",
    [SDL_GAMEPAD_BUTTON_MISC2] = "MISC2",
    [SDL_GAMEPAD_BUTTON_MISC3] = "MISC3",
    [SDL_GAMEPAD_BUTTON_MISC4] = "MISC4",
    [SDL_GAMEPAD_BUTTON_MISC5] = "MISC5",
    [SDL_GAMEPAD_BUTTON_MISC6] = "MISC6"
};

typedef struct KeyAlias {
    const char *name;
    SDL_Scancode scancode;
} KeyAlias;

static const KeyAlias sKeyAliases[] = {
    { "LSHIFT", SDL_SCANCODE_LSHIFT },
    { "RSHIFT", SDL_SCANCODE_RSHIFT },
    { "LCTRL", SDL_SCANCODE_LCTRL },
    { "RCTRL", SDL_SCANCODE_RCTRL },
    { "LALT", SDL_SCANCODE_LALT },
    { "RALT", SDL_SCANCODE_RALT },
    { "ENTER", SDL_SCANCODE_RETURN },
    { "ESC", SDL_SCANCODE_ESCAPE },
    { "SPACE", SDL_SCANCODE_SPACE },
    { "TAB", SDL_SCANCODE_TAB },
    { "BACKSPACE", SDL_SCANCODE_BACKSPACE },
    { "NONE", SDL_SCANCODE_UNKNOWN },
    { "-", SDL_SCANCODE_UNKNOWN }
};

typedef struct PadAlias {
    const char *name;
    PadBinding binding;
} PadAlias;

static const PadAlias sPadAliases[] = {
    { "NONE", { PAD_BIND_NONE, 0 } },
    { "-", { PAD_BIND_NONE, 0 } },
    { "A", { PAD_BIND_BUTTON, SDL_GAMEPAD_BUTTON_SOUTH } },
    { "B", { PAD_BIND_BUTTON, SDL_GAMEPAD_BUTTON_EAST } },
    { "X", { PAD_BIND_BUTTON, SDL_GAMEPAD_BUTTON_WEST } },
    { "Y", { PAD_BIND_BUTTON, SDL_GAMEPAD_BUTTON_NORTH } },
    { "LB", { PAD_BIND_BUTTON, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER } },
    { "RB", { PAD_BIND_BUTTON, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER } },
    { "LT", { PAD_BIND_TRIGGER, SDL_GAMEPAD_AXIS_LEFT_TRIGGER } },
    { "RT", { PAD_BIND_TRIGGER, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER } },
    { "L3", { PAD_BIND_BUTTON, SDL_GAMEPAD_BUTTON_LEFT_STICK } },
    { "R3", { PAD_BIND_BUTTON, SDL_GAMEPAD_BUTTON_RIGHT_STICK } },
    { "SELECT", { PAD_BIND_BUTTON, SDL_GAMEPAD_BUTTON_BACK } },
    { "UP", { PAD_BIND_BUTTON, SDL_GAMEPAD_BUTTON_DPAD_UP } },
    { "DOWN", { PAD_BIND_BUTTON, SDL_GAMEPAD_BUTTON_DPAD_DOWN } },
    { "LEFT", { PAD_BIND_BUTTON, SDL_GAMEPAD_BUTTON_DPAD_LEFT } },
    { "RIGHT", { PAD_BIND_BUTTON, SDL_GAMEPAD_BUTTON_DPAD_RIGHT } },
    { "LEFT_TRIGGER", { PAD_BIND_TRIGGER, SDL_GAMEPAD_AXIS_LEFT_TRIGGER } },
    { "RIGHT_TRIGGER", { PAD_BIND_TRIGGER, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER } },
    { "RIGHT_STICK_UP", { PAD_BIND_RIGHT_STICK_UP, 0 } },
    { "RIGHT_STICK_DOWN", { PAD_BIND_RIGHT_STICK_DOWN, 0 } },
    { "RIGHT_STICK_LEFT", { PAD_BIND_RIGHT_STICK_LEFT, 0 } },
    { "RIGHT_STICK_RIGHT", { PAD_BIND_RIGHT_STICK_RIGHT, 0 } }
};

static int sdl_ieq(const char *a, const char *b) {
    while (*a != '\0' && *b != '\0') {
        char ca = *a;
        char cb = *b;
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
        if (ca != cb) {
            return 0;
        }
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static void sdl_clear_pads(OSContPad out[4]) {
    int i;
    for (i = 0; i < 4; i++) {
        out[i].button = 0;
        out[i].stick_x = 0;
        out[i].stick_y = 0;
        out[i].errno = 0;
    }
}

static void sdl_close_gamepads(SdlInputContext *ctx) {
    int i;
    for (i = 0; i < 4; i++) {
        if (ctx->gamepads[i] != NULL) {
            SDL_CloseGamepad(ctx->gamepads[i]);
            ctx->gamepads[i] = NULL;
        }
        ctx->gamepad_ids[i] = 0;
    }
}

static int sdl_find_id(const SDL_JoystickID *ids, int count,
                       SDL_JoystickID id) {
    int i;
    for (i = 0; i < count; i++) {
        if (ids[i] == id) {
            return 1;
        }
    }
    return 0;
}

static void sdl_refresh_gamepads(SdlInputContext *ctx) {
    SDL_JoystickID *ids;
    int count = 0;
    int i;
    int slot;

    ids = SDL_GetGamepads(&count);
    if (ids == NULL) {
        count = 0;
    }
    if (count < 0) {
        count = 0;
    }
    /* Drop gamepads that disappeared. */
    for (slot = 0; slot < 4; slot++) {
        if (ctx->gamepads[slot] != NULL &&
            !sdl_find_id(ids, count, ctx->gamepad_ids[slot])) {
            SDL_CloseGamepad(ctx->gamepads[slot]);
            ctx->gamepads[slot] = NULL;
            ctx->gamepad_ids[slot] = 0;
        }
    }
    /* Open newly connected gamepads in the lowest free slots. */
    for (i = 0; i < count && i < 4; i++) {
        int already_open = 0;
        SDL_JoystickID id = ids[i];
        for (slot = 0; slot < 4; slot++) {
            if (ctx->gamepads[slot] != NULL && ctx->gamepad_ids[slot] == id) {
                already_open = 1;
                break;
            }
        }
        if (already_open) {
            continue;
        }
        for (slot = 0; slot < 4; slot++) {
            if (ctx->gamepads[slot] == NULL) {
                SDL_Gamepad *gamepad = SDL_OpenGamepad(id);
                if (gamepad != NULL) {
                    char logbuf[256];
                    const char *gname = SDL_GetGamepadName(gamepad);
                    const char *gtype = SDL_GetGamepadStringForType(
                        SDL_GetGamepadType(gamepad));
                    ctx->gamepads[slot] = gamepad;
                    ctx->gamepad_ids[slot] = id;
                    snprintf(logbuf, sizeof(logbuf),
                             "input: gamepad port %d opened: %s [%s]\n",
                             slot, gname != NULL ? gname : "unknown",
                             gtype != NULL ? gtype : "unknown");
                    portDebugPrint(logbuf);
                }
                break;
            }
        }
    }
    if (ids != NULL) {
        SDL_free(ids);
    }
}

static int sdl_resolve_key(const char *name, SDL_Scancode *out) {
    size_t i;
    SDL_Scancode scancode;

    for (i = 0; i < sizeof(sKeyAliases) / sizeof(sKeyAliases[0]); i++) {
        if (sdl_ieq(name, sKeyAliases[i].name)) {
            *out = sKeyAliases[i].scancode;
            return 1;
        }
    }
    scancode = SDL_GetScancodeFromName(name);
    if (scancode == SDL_SCANCODE_UNKNOWN) {
        return 0;
    }
    *out = scancode;
    return 1;
}

static int sdl_parse_pad_alias(const char *name, PadBinding *out) {
    size_t i;
    for (i = 0; i < sizeof(sPadAliases) / sizeof(sPadAliases[0]); i++) {
        if (sdl_ieq(name, sPadAliases[i].name)) {
            *out = sPadAliases[i].binding;
            return 1;
        }
    }
    return 0;
}

static int sdl_resolve_pad_binding(const char *name, PadBinding *out) {
    int i;
    if (sdl_parse_pad_alias(name, out)) {
        return 1;
    }
    for (i = 0; i < SDL_GAMEPAD_BUTTON_COUNT; i++) {
        if (sPadButtonNames[i] != NULL && sdl_ieq(name, sPadButtonNames[i])) {
            out->kind = PAD_BIND_BUTTON;
            out->value = i;
            return 1;
        }
    }
    return 0;
}

static int sdl_resolve_bindings(SdlInputContext *ctx) {
    PortInputConfig defaults;
    int i;
    int repaired = 0;

    portInputConfigDefaults(&defaults);
    for (i = 0; i < PORT_INPUT_ACTION_COUNT; i++) {
        const char *name = ctx->config.key_binding[i];
        if (!sdl_resolve_key(name, &ctx->key_scancodes[i])) {
            fprintf(stderr,
                    "glover_port: warning: config key_%s binding '%s' is not "
                    "a valid SDL scancode name; using default '%s'\n",
                    portInputActionName((PortInputAction)i), name,
                    defaults.key_binding[i]);
            strcpy(ctx->config.key_binding[i], defaults.key_binding[i]);
            if (!sdl_resolve_key(defaults.key_binding[i],
                                 &ctx->key_scancodes[i])) {
                snprintf(ctx->error, sizeof(ctx->error),
                         "default key_%s binding '%s' could not be resolved",
                         portInputActionName((PortInputAction)i),
                         defaults.key_binding[i]);
                return 0;
            }
            repaired = 1;
        }
    }
    for (i = 0; i < PORT_INPUT_PAD_BINDINGS; i++) {
        const char *name = ctx->config.pad_binding[i];
        if (!sdl_resolve_pad_binding(name, &ctx->pad_bindings[i])) {
            fprintf(stderr,
                    "glover_port: warning: config pad_%s binding '%s' is not "
                    "a valid SDL gamepad binding; using default '%s'\n",
                    portInputActionName((PortInputAction)i), name,
                    defaults.pad_binding[i]);
            strcpy(ctx->config.pad_binding[i], defaults.pad_binding[i]);
            if (!sdl_resolve_pad_binding(defaults.pad_binding[i],
                                         &ctx->pad_bindings[i])) {
                snprintf(ctx->error, sizeof(ctx->error),
                         "default pad_%s binding '%s' could not be resolved",
                         portInputActionName((PortInputAction)i),
                         defaults.pad_binding[i]);
                return 0;
            }
            repaired = 1;
        }
    }
    if (repaired) {
        /* Keep the live settings copy consistent and persist the repair so
         * the warning does not repeat every launch. */
        portSettingsAdoptConfig(&ctx->config);
        (void)portSettingsSave();
    }
    return 1;
}

/* Rebind keys/buttons live from the Controls menu: copy the settings copy
 * into the backend and re-resolve.  Any invalid name falls back to its
 * default (should not happen for names produced by SDL itself). */
void portInputHostRefreshConfig(const PortInputConfig *config) {
    int i;
    if (config == NULL) {
        return;
    }
    sSdlInput.config = *config;
    if (!sSdlInput.active) {
        return;
    }
    for (i = 0; i < PORT_INPUT_ACTION_COUNT; i++) {
        if (!sdl_resolve_key(sSdlInput.config.key_binding[i],
                             &sSdlInput.key_scancodes[i])) {
            PortInputConfig defaults;
            portInputConfigDefaults(&defaults);
            sSdlInput.config.key_binding[i][0] = '\0';
            strcpy(sSdlInput.config.key_binding[i], defaults.key_binding[i]);
            (void)sdl_resolve_key(sSdlInput.config.key_binding[i],
                                  &sSdlInput.key_scancodes[i]);
        }
    }
    for (i = 0; i < PORT_INPUT_PAD_BINDINGS; i++) {
        if (!sdl_resolve_pad_binding(sSdlInput.config.pad_binding[i],
                                     &sSdlInput.pad_bindings[i])) {
            PortInputConfig defaults;
            portInputConfigDefaults(&defaults);
            strcpy(sSdlInput.config.pad_binding[i], defaults.pad_binding[i]);
            (void)sdl_resolve_pad_binding(sSdlInput.config.pad_binding[i],
                                          &sSdlInput.pad_bindings[i]);
        }
    }
}

/* SDL event sink installed into the renderer's event pump.  While a binding
 * capture is active it consumes the next key/button (Escape cancels,
 * Delete/Backspace clears to NONE) and leaves other events to the renderer. */
static int sdl_event_sink(const void *opaque, void *userdata) {
    const SDL_Event *ev = (const SDL_Event *)opaque;
    SdlInputContext *ctx = (SdlInputContext *)userdata;

    if (ctx == NULL || !ctx->capture_active || ev == NULL) {
        return 0;
    }
    if (ev->type == SDL_EVENT_KEY_DOWN) {
        const char *name;
        if (ev->key.repeat) {
            return 1;
        }
        if (ev->key.scancode == SDL_SCANCODE_ESCAPE) {
            ctx->capture_active = 0;
            ctx->capture_done = 0;
            return 1;
        }
        if (ev->key.scancode == SDL_SCANCODE_DELETE ||
            ev->key.scancode == SDL_SCANCODE_BACKSPACE) {
            strcpy(ctx->capture_name, "NONE");
            ctx->capture_active = 0;
            ctx->capture_done = 1;
            return 1;
        }
        if (ctx->capture_kind != PORT_INPUT_CAPTURE_KEY) {
            return 1; /* ignore keys while waiting for a gamepad button */
        }
        name = SDL_GetScancodeName(ev->key.scancode);
        if (name == NULL || name[0] == '\0') {
            return 1;
        }
        snprintf(ctx->capture_name, sizeof(ctx->capture_name), "%s", name);
        ctx->capture_active = 0;
        ctx->capture_done = 1;
        return 1;
    }
    if (ctx->capture_kind != PORT_INPUT_CAPTURE_PAD) {
        return 0;
    }
    if (ev->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
        int button = ev->gbutton.button;
        if (button >= 0 && button < SDL_GAMEPAD_BUTTON_COUNT &&
            sPadButtonNames[button] != NULL) {
            snprintf(ctx->capture_name, sizeof(ctx->capture_name), "%s",
                     sPadButtonNames[button]);
            ctx->capture_active = 0;
            ctx->capture_done = 1;
            return 1;
        }
    }
    if (ev->type == SDL_EVENT_GAMEPAD_AXIS_MOTION &&
        ev->gaxis.value >= PAD_AXIS_THRESHOLD) {
        if (ev->gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER) {
            strcpy(ctx->capture_name, "LEFT_TRIGGER");
            ctx->capture_active = 0;
            ctx->capture_done = 1;
            return 1;
        }
        if (ev->gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) {
            strcpy(ctx->capture_name, "RIGHT_TRIGGER");
            ctx->capture_active = 0;
            ctx->capture_done = 1;
            return 1;
        }
    }
    if (ev->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN ||
        ev->type == SDL_EVENT_GAMEPAD_BUTTON_UP ||
        ev->type == SDL_EVENT_GAMEPAD_AXIS_MOTION) {
        return 1; /* swallow gamepad noise during pad capture */
    }
    return 0;
}

int portInputHostBeginCapture(int kind, int action) {
    if (!sSdlInput.active || sSdlInput.capture_active) {
        return 0;
    }
    if (kind != PORT_INPUT_CAPTURE_KEY && kind != PORT_INPUT_CAPTURE_PAD) {
        return 0;
    }
    sSdlInput.capture_kind = kind;
    sSdlInput.capture_action = action;
    sSdlInput.capture_done = 0;
    sSdlInput.capture_name[0] = '\0';
    sSdlInput.capture_active = 1;
    return 1;
}

void portInputHostCancelCapture(void) {
    sSdlInput.capture_active = 0;
    sSdlInput.capture_done = 0;
    sSdlInput.capture_name[0] = '\0';
}

int portInputHostCaptureActive(void) {
    return sSdlInput.capture_active;
}

int portInputHostTakeCapture(char *name, size_t cap, int *kind, int *action) {
    if (!sSdlInput.capture_done) {
        return 0;
    }
    if (name != NULL && cap > 0) {
        snprintf(name, cap, "%s", sSdlInput.capture_name);
    }
    if (kind != NULL) {
        *kind = sSdlInput.capture_kind;
    }
    if (action != NULL) {
        *action = sSdlInput.capture_action;
    }
    sSdlInput.capture_done = 0;
    sSdlInput.capture_name[0] = '\0';
    return 1;
}

static int sdl_pad_binding_held(const SdlInputContext *ctx,
                                const PadBinding *binding,
                                SDL_Gamepad *gamepad) {
    switch (binding->kind) {
    case PAD_BIND_NONE:
        return 0;
    case PAD_BIND_BUTTON:
        return SDL_GetGamepadButton(gamepad, (SDL_GamepadButton)binding->value)
            ? 1 : 0;
    case PAD_BIND_TRIGGER:
        return SDL_GetGamepadAxis(gamepad, (SDL_GamepadAxis)binding->value) >=
               PAD_AXIS_THRESHOLD ? 1 : 0;
    case PAD_BIND_RIGHT_STICK_UP:
        return SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_RIGHTY) <=
               -PAD_AXIS_THRESHOLD ? 1 : 0;
    case PAD_BIND_RIGHT_STICK_DOWN:
        return SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_RIGHTY) >=
               PAD_AXIS_THRESHOLD ? 1 : 0;
    case PAD_BIND_RIGHT_STICK_LEFT:
        return SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_RIGHTX) <=
               -PAD_AXIS_THRESHOLD ? 1 : 0;
    case PAD_BIND_RIGHT_STICK_RIGHT:
        return SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_RIGHTX) >=
               PAD_AXIS_THRESHOLD ? 1 : 0;
    }
    (void)ctx;
    return 0;
}

/* Apply the stick dead zone and sensitivity in stick units (N64 -80..80)
 * after raw-axis calibration. */
static s8 sdl_shape_stick(s32 raw, float sensitivity, float deadzone) {
    int v = (int)portInputAxisToStick(raw);
    int dz = (int)(deadzone * 80.0f + 0.5f);
    int mag = v < 0 ? -v : v;
    int scaled;

    if (mag <= dz) {
        return 0;
    }
    if (dz > 0) {
        mag = (mag - dz) * 80 / (80 - dz);
    }
    scaled = (int)((float)mag * sensitivity + 0.5f);
    if (scaled > 80) scaled = 80;
    if (scaled < 0) scaled = 0;
    return (s8)(v < 0 ? -scaled : scaled);
}

static void sdl_poll_impl(SdlInputContext *ctx, OSContPad out[4],
                          s8 right_x[4], s8 right_y[4]) {
    const bool *keys = NULL;
    int i;
    int action;

    /* SDL_PollEvent is owned by the OpenGL window host (render_gl.c); refresh
     * the gamepad list here so hotplug still works in headless input tests. */
    sdl_refresh_gamepads(ctx);

    sdl_clear_pads(out);
    for (i = 0; i < 4; i++) {
        right_x[i] = 0;
        right_y[i] = 0;
    }
    if (!ctx->active) {
        return;
    }

    keys = SDL_GetKeyboardState(NULL);
    if (keys != NULL) {
        int dx = 0;
        int dy = 0;

        for (action = 0; action < PORT_INPUT_PAD_BINDINGS; action++) {
            SDL_Scancode scancode = ctx->key_scancodes[action];
            if (scancode != SDL_SCANCODE_UNKNOWN && keys[scancode]) {
                out[0].button = (u16)(out[0].button | sActionMasks[action]);
            }
        }
        if (ctx->key_scancodes[PORT_INPUT_ACTION_STICK_LEFT] != SDL_SCANCODE_UNKNOWN &&
            keys[ctx->key_scancodes[PORT_INPUT_ACTION_STICK_LEFT]]) {
            dx -= 1;
        }
        if (ctx->key_scancodes[PORT_INPUT_ACTION_STICK_RIGHT] != SDL_SCANCODE_UNKNOWN &&
            keys[ctx->key_scancodes[PORT_INPUT_ACTION_STICK_RIGHT]]) {
            dx += 1;
        }
        if (ctx->key_scancodes[PORT_INPUT_ACTION_STICK_UP] != SDL_SCANCODE_UNKNOWN &&
            keys[ctx->key_scancodes[PORT_INPUT_ACTION_STICK_UP]]) {
            dy += 1;
        }
        if (ctx->key_scancodes[PORT_INPUT_ACTION_STICK_DOWN] != SDL_SCANCODE_UNKNOWN &&
            keys[ctx->key_scancodes[PORT_INPUT_ACTION_STICK_DOWN]]) {
            dy -= 1;
        }
        if (dx != 0 || dy != 0) {
            out[0].stick_x = (s8)(dx * 80);
            out[0].stick_y = (s8)(dy * 80);
        }
    }

    {
        const float deadzone = portSettingsStickDeadzoneFraction();
        const float move_sens = portSettingsMoveSensitivityFactor();

        for (i = 0; i < 4; i++) {
            SDL_Gamepad *gamepad = ctx->gamepads[i];
            if (gamepad == NULL) {
                continue;
            }
            for (action = 0; action < PORT_INPUT_PAD_BINDINGS; action++) {
                /* While the analog right-stick camera is on, its directions do
                 * not also press digital C buttons. */
                if (ctx->right_stick_camera &&
                    (ctx->pad_bindings[action].kind == PAD_BIND_RIGHT_STICK_UP ||
                     ctx->pad_bindings[action].kind == PAD_BIND_RIGHT_STICK_DOWN ||
                     ctx->pad_bindings[action].kind == PAD_BIND_RIGHT_STICK_LEFT ||
                     ctx->pad_bindings[action].kind == PAD_BIND_RIGHT_STICK_RIGHT)) {
                    continue;
                }
                if (sdl_pad_binding_held(ctx, &ctx->pad_bindings[action], gamepad)) {
                    out[i].button = (u16)(out[i].button | sActionMasks[action]);
                }
            }
            {
                s8 stick_x = sdl_shape_stick(
                    SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFTX),
                    move_sens, deadzone);
                s8 stick_y = sdl_shape_stick(
                    -SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFTY),
                    move_sens, deadzone);
                if (stick_x != 0 || stick_y != 0) {
                    out[i].stick_x = stick_x;
                    out[i].stick_y = stick_y;
                }
            }
            right_x[i] = sdl_shape_stick(
                SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_RIGHTX),
                1.0f, deadzone);
            right_y[i] = sdl_shape_stick(
                -SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_RIGHTY),
                1.0f, deadzone);
        }
    }
    (void)ctx;
}

static void sdl_input_poll(OSContPad out[4], s8 right_x[4], s8 right_y[4],
                           void *userdata) {
    sdl_poll_impl((SdlInputContext *)userdata, out, right_x, right_y);
}

int portInputHostInit(const char *config_path) {
    (void)config_path; /* settings init already loaded/recovered the shared file */
    if (sSdlInput.active) {
        snprintf(sSdlInput.error, sizeof(sSdlInput.error),
                 "SDL input backend is already active");
        return 0;
    }
    memset(&sSdlInput, 0, sizeof(sSdlInput));
    /* One parsed copy of config.ini is owned by portSettingsInit(); reuse it
     * instead of re-reading the file so recovery and repairs stay in sync. */
    sSdlInput.config = *portSettingsConfig();
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD | SDL_INIT_EVENTS)) {
        snprintf(sSdlInput.error, sizeof(sSdlInput.error),
                 "SDL_InitSubSystem(GAMEPAD|EVENTS) failed: %s",
                 SDL_GetError());
        return 0;
    }
    sSdlInput.sdl_initialized = 1;
    if (!sdl_resolve_bindings(&sSdlInput)) {
        SDL_QuitSubSystem(SDL_INIT_GAMEPAD | SDL_INIT_EVENTS);
        sSdlInput.sdl_initialized = 0;
        return 0;
    }
    {
        int override = portInputRightStickCameraOverride();
        sSdlInput.right_stick_camera =
            override >= 0 ? override : sSdlInput.config.right_stick_camera;
        portInputSetRightStickCameraConfig(
            sSdlInput.config.right_stick_camera,
            sSdlInput.config.right_stick_camera_invert_y,
            sSdlInput.config.right_stick_camera_invert_x);
    }
    sdl_refresh_gamepads(&sSdlInput);
    sSdlInput.active = 1;
    sSdlInput.error[0] = '\0';
    portInputSetHostSource(sdl_input_poll, &sSdlInput);
    portGfxSetEventSink(sdl_event_sink, &sSdlInput);
    return 1;
}

void portInputHostSetRightStickCamera(int enabled) {
    sSdlInput.right_stick_camera = enabled != 0;
}

void portInputHostShutdown(void) {
    if (sSdlInput.active) {
        portGfxSetEventSink(NULL, NULL);
        portInputSetHostSource(NULL, NULL);
    }
    sSdlInput.capture_active = 0;
    sSdlInput.capture_done = 0;
    sSdlInput.capture_name[0] = '\0';
    sdl_close_gamepads(&sSdlInput);
    if (sSdlInput.sdl_initialized) {
        SDL_QuitSubSystem(SDL_INIT_GAMEPAD | SDL_INIT_EVENTS);
        sSdlInput.sdl_initialized = 0;
    }
    sSdlInput.active = 0;
    sSdlInput.error[0] = '\0';
}

const char *portInputHostError(void) {
    return sSdlInput.error;
}
