/*
 * Input configuration (config.ini) parser and default bindings.
 *
 * Platform-neutral: the SDL3 host backend resolves the stored keyboard
 * scancode/gamepad binding names to SDL enums.  Keeping names as text makes
 * this file unit-testable in headless builds without SDL.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#endif

#include "port_input_config.h"
#include "port_paths.h"
#include "port_save.h"

static const char *const sActionNames[PORT_INPUT_ACTION_COUNT] = {
    "a", "b", "z", "start", "l", "r",
    "dup", "ddown", "dleft", "dright",
    "cup", "cdown", "cleft", "cright",
    "stick_up", "stick_down", "stick_left", "stick_right"
};

static const char *const sDefaultKeys[PORT_INPUT_ACTION_COUNT] = {
    "X", "C", "Left Shift", "Return", "Q", "E",
    "Up", "Down", "Left", "Right",
    "I", "K", "J", "L",
    "W", "S", "A", "D"
};

static const char *const sDefaultPads[PORT_INPUT_PAD_BINDINGS] = {
    "SOUTH", "EAST", "LEFT_TRIGGER", "START", "LEFT_SHOULDER", "RIGHT_SHOULDER",
    "DPAD_UP", "DPAD_DOWN", "DPAD_LEFT", "DPAD_RIGHT",
    /* The C buttons stay on the keyboard (IJKL) by default; on a gamepad
     * the right stick drives the analog camera instead (see
     * right_stick_camera).  Bind pad_cup etc. to spare buttons to restore
     * digital C presses there. */
    "NONE", "NONE", "NONE", "NONE"
};

static char sConfigPath[1024];
static char sConfigError[256];
static char sConfigBackup[1200];

static char config_lower(char c) {
    if (c >= 'A' && c <= 'Z') {
        return (char)(c - 'A' + 'a');
    }
    return c;
}

static int config_ieq(const char *a, const char *b) {
    while (*a != '\0' && *b != '\0') {
        if (config_lower(*a) != config_lower(*b)) {
            return 0;
        }
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static char *config_trim(char *s) {
    char *end;

    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') {
        s++;
    }
    end = s + strlen(s);
    while (end > s &&
           (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r' ||
            end[-1] == '\n')) {
        end--;
    }
    *end = '\0';
    return s;
}

static void config_set_error(const char *source, long line,
                             const char *message) {
    if (line > 0) {
        snprintf(sConfigError, sizeof(sConfigError), "%s:%ld: %s",
                 source != NULL ? source : "<config>", line, message);
    } else {
        snprintf(sConfigError, sizeof(sConfigError), "%s: %s",
                 source != NULL ? source : "<config>", message);
    }
}

void portInputConfigDefaults(PortInputConfig *config) {
    int i;

    if (config == NULL) {
        return;
    }
    memset(config, 0, sizeof(*config));
    for (i = 0; i < PORT_INPUT_ACTION_COUNT; i++) {
        strcpy(config->key_binding[i], sDefaultKeys[i]);
    }
    for (i = 0; i < PORT_INPUT_PAD_BINDINGS; i++) {
        strcpy(config->pad_binding[i], sDefaultPads[i]);
    }
    config->debug_controls = 0;
    config->right_stick_camera = 1;
    config->right_stick_camera_invert_y = 0;
    config->right_stick_camera_invert_x = 0;
    config->stick_deadzone = PORT_DEADZONE_OFF;
    config->move_sensitivity = PORT_MOVESENS_NORMAL;
    config->interpolation = PORT_INTERP_OFF;
    config->interpolation_hz = 144;
    config->texture_filter = PORT_TEXFILTER_TRILINEAR;
    config->upscale_filter = PORT_UPSCALE_AUTO;
    config->fullscreen = 0;
    config->fullscreen_borderless = 1;
    config->display_width = 0;
    config->display_height = 0;
    config->monitor = 0;
    config->vsync = 0;
    config->msaa = PORT_MSAA_OFF;
    config->widescreen = 0;
    config->render_resolution = PORT_RENDERRES_WINDOW;
    config->camera_auto_turn = PORT_AUTOTURN_FULL;
    config->camera_sensitivity = PORT_CAMSENS_NORMAL;
    config->camera_fov = 0;
    config->master_volume = 100;
    config->mute = 0;
}

static int config_parse_bool(const char *value, int *out) {
    if (config_ieq(value, "1") || config_ieq(value, "true") ||
        config_ieq(value, "yes") || config_ieq(value, "on")) {
        *out = 1;
        return 1;
    }
    if (config_ieq(value, "0") || config_ieq(value, "false") ||
        config_ieq(value, "no") || config_ieq(value, "off")) {
        *out = 0;
        return 1;
    }
    return 0;
}

const char *portInputActionName(PortInputAction action) {
    int index = (int)action;
    if (index < 0 || index >= PORT_INPUT_ACTION_COUNT) {
        return "";
    }
    return sActionNames[index];
}

s8 portInputAxisToStick(s32 raw_axis) {
    long scaled;

    if (raw_axis > 32767) {
        raw_axis = 32767;
    } else if (raw_axis < -32768) {
        raw_axis = -32768;
    }
    if (raw_axis == 0) {
        return 0;
    }
    scaled = (long)raw_axis * 80L;
    if (scaled > 0) {
        scaled += 32767L / 2L;
    } else {
        scaled -= 32767L / 2L;
    }
    scaled /= 32767L;
    if (scaled > 80L) {
        scaled = 80L;
    } else if (scaled < -80L) {
        scaled = -80L;
    }
    return (s8)scaled;
}

static int config_find_action(const char *name, size_t len) {
    int i;

    for (i = 0; i < PORT_INPUT_ACTION_COUNT; i++) {
        const char *candidate = sActionNames[i];
        if (strlen(candidate) == len) {
            size_t k;
            int match = 1;
            for (k = 0; k < len; k++) {
                if (config_lower(name[k]) != candidate[k]) {
                    match = 0;
                    break;
                }
            }
            if (match) {
                return i;
            }
        }
    }
    return -1;
}

enum ConfigSection {
    CONFIG_SECTION_OTHER = 0,
    CONFIG_SECTION_INPUT = 1,
    CONFIG_SECTION_ENHANCEMENTS = 2
};

static int config_parse_int_range(const char *value, long lo, long hi,
                                  int *out) {
    char *end;
    long parsed = strtol(value, &end, 10);

    if (*end != '\0' || parsed < lo || parsed > hi) {
        return 0;
    }
    *out = (int)parsed;
    return 1;
}

static int config_apply_enhancement(PortInputConfig *config, const char *key,
                                    const char *value, const char *source,
                                    long line_no) {
    int parsed;

    if (config_ieq(key, "interpolation")) {
        if (config_ieq(value, "off") || config_ieq(value, "none")) {
            config->interpolation = PORT_INTERP_OFF;
        } else if (config_ieq(value, "display") || config_ieq(value, "on") ||
                   config_ieq(value, "auto")) {
            config->interpolation = PORT_INTERP_DISPLAY;
        } else if (config_ieq(value, "fixed")) {
            config->interpolation = PORT_INTERP_FIXED;
        } else if (config_parse_int_range(value, 1, 1000, &parsed)) {
            config->interpolation = PORT_INTERP_FIXED;
            config->interpolation_hz = parsed;
        } else {
            config_set_error(source, line_no, "invalid interpolation value");
            return 0;
        }
        return 1;
    }
    if (config_ieq(key, "interpolation_hz") || config_ieq(key, "fps")) {
        if (!config_parse_int_range(value, 1, 1000, &parsed)) {
            config_set_error(source, line_no, "invalid interpolation_hz value");
            return 0;
        }
        config->interpolation_hz = parsed;
        return 1;
    }
    if (config_ieq(key, "texture_filter")) {
        if (config_ieq(value, "nearest") || config_ieq(value, "point")) {
            config->texture_filter = PORT_TEXFILTER_NEAREST;
        } else if (config_ieq(value, "bilinear") || config_ieq(value, "linear")) {
            config->texture_filter = PORT_TEXFILTER_BILINEAR;
        } else if (config_ieq(value, "trilinear") || config_ieq(value, "mipmap")) {
            config->texture_filter = PORT_TEXFILTER_TRILINEAR;
        } else {
            config_set_error(source, line_no, "invalid texture_filter value");
            return 0;
        }
        return 1;
    }
    if (config_ieq(key, "upscale_filter")) {
        if (config_ieq(value, "auto")) {
            config->upscale_filter = PORT_UPSCALE_AUTO;
        } else if (config_ieq(value, "crisp") || config_ieq(value, "nearest")) {
            config->upscale_filter = PORT_UPSCALE_CRISP;
        } else if (config_ieq(value, "smooth") || config_ieq(value, "linear")) {
            config->upscale_filter = PORT_UPSCALE_SMOOTH;
        } else if (config_ieq(value, "crt") || config_ieq(value, "scanlines")) {
            config->upscale_filter = PORT_UPSCALE_CRT;
        } else {
            config_set_error(source, line_no, "invalid upscale_filter value");
            return 0;
        }
        return 1;
    }
    if (config_ieq(key, "stick_deadzone")) {
        if (config_ieq(value, "off") || config_ieq(value, "none")) {
            config->stick_deadzone = PORT_DEADZONE_OFF;
        } else if (config_ieq(value, "low")) {
            config->stick_deadzone = PORT_DEADZONE_LOW;
        } else if (config_ieq(value, "medium") || config_ieq(value, "med")) {
            config->stick_deadzone = PORT_DEADZONE_MEDIUM;
        } else if (config_ieq(value, "high")) {
            config->stick_deadzone = PORT_DEADZONE_HIGH;
        } else {
            config_set_error(source, line_no, "invalid stick_deadzone value");
            return 0;
        }
        return 1;
    }
    if (config_ieq(key, "move_sensitivity")) {
        if (config_ieq(value, "low")) {
            config->move_sensitivity = PORT_MOVESENS_LOW;
        } else if (config_ieq(value, "normal")) {
            config->move_sensitivity = PORT_MOVESENS_NORMAL;
        } else if (config_ieq(value, "high")) {
            config->move_sensitivity = PORT_MOVESENS_HIGH;
        } else {
            config_set_error(source, line_no, "invalid move_sensitivity value");
            return 0;
        }
        return 1;
    }
    if (config_ieq(key, "msaa") || config_ieq(key, "anti_aliasing")) {
        if (config_ieq(value, "off") || config_ieq(value, "none") ||
            config_ieq(value, "0")) {
            config->msaa = PORT_MSAA_OFF;
        } else if (config_ieq(value, "2x") || config_ieq(value, "2")) {
            config->msaa = PORT_MSAA_2X;
        } else if (config_ieq(value, "4x") || config_ieq(value, "4")) {
            config->msaa = PORT_MSAA_4X;
        } else if (config_ieq(value, "8x") || config_ieq(value, "8")) {
            config->msaa = PORT_MSAA_8X;
        } else {
            config_set_error(source, line_no, "invalid msaa value");
            return 0;
        }
        return 1;
    }
    if (config_ieq(key, "camera_fov") || config_ieq(key, "fov")) {
        if (config_ieq(value, "default") || config_ieq(value, "original") ||
            config_ieq(value, "off")) {
            config->camera_fov = 0;
        } else if (config_parse_int_range(value, 40, 110, &parsed)) {
            config->camera_fov = parsed;
        } else {
            config_set_error(source, line_no, "invalid camera_fov value");
            return 0;
        }
        return 1;
    }
    if (config_ieq(key, "master_volume")) {
        if (!config_parse_int_range(value, 0, 100, &parsed)) {
            config_set_error(source, line_no, "invalid master_volume value");
            return 0;
        }
        config->master_volume = parsed;
        return 1;
    }
    if (config_ieq(key, "monitor")) {
        if (config_ieq(value, "auto") || config_ieq(value, "0")) {
            config->monitor = 0;
        } else if (config_parse_int_range(value, 1, 16, &parsed)) {
            config->monitor = parsed;
        } else {
            config_set_error(source, line_no, "invalid monitor value");
            return 0;
        }
        return 1;
    }
    if (config_ieq(key, "display_resolution") ||
        config_ieq(key, "fullscreen_resolution")) {
        int w = 0, h = 0;
        if (config_ieq(value, "desktop") || config_ieq(value, "auto") ||
            config_ieq(value, "0") || config_ieq(value, "0x0")) {
            config->display_width = 0;
            config->display_height = 0;
        } else if (sscanf(value, "%dx%d", &w, &h) == 2 &&
                   w >= 320 && w <= 8192 && h >= 240 && h <= 8192) {
            config->display_width = w;
            config->display_height = h;
        } else {
            config_set_error(source, line_no, "invalid display_resolution value");
            return 0;
        }
        return 1;
    }
    if (config_ieq(key, "render_resolution") ||
        config_ieq(key, "render_scale")) {
        if (config_ieq(value, "window") || config_ieq(value, "native") ||
            config_ieq(value, "match") || config_ieq(value, "0")) {
            config->render_resolution = PORT_RENDERRES_WINDOW;
        } else if (config_ieq(value, "1x") || config_ieq(value, "1")) {
            config->render_resolution = PORT_RENDERRES_1X;
        } else if (config_ieq(value, "2x") || config_ieq(value, "2")) {
            config->render_resolution = PORT_RENDERRES_2X;
        } else if (config_ieq(value, "4x") || config_ieq(value, "4")) {
            config->render_resolution = PORT_RENDERRES_4X;
        } else if (config_ieq(value, "8x") || config_ieq(value, "8")) {
            config->render_resolution = PORT_RENDERRES_8X;
        } else {
            config_set_error(source, line_no, "invalid render_resolution value");
            return 0;
        }
        return 1;
    }
    if (config_ieq(key, "camera_auto_turn")) {
        if (config_ieq(value, "off") || config_ieq(value, "none")) {
            config->camera_auto_turn = PORT_AUTOTURN_OFF;
        } else if (config_ieq(value, "reduced") || config_ieq(value, "partial")) {
            config->camera_auto_turn = PORT_AUTOTURN_REDUCED;
        } else if (config_ieq(value, "full") || config_ieq(value, "on")) {
            config->camera_auto_turn = PORT_AUTOTURN_FULL;
        } else {
            config_set_error(source, line_no, "invalid camera_auto_turn value");
            return 0;
        }
        return 1;
    }
    if (config_ieq(key, "camera_sensitivity")) {
        if (config_ieq(value, "low")) {
            config->camera_sensitivity = PORT_CAMSENS_LOW;
        } else if (config_ieq(value, "normal")) {
            config->camera_sensitivity = PORT_CAMSENS_NORMAL;
        } else if (config_ieq(value, "high")) {
            config->camera_sensitivity = PORT_CAMSENS_HIGH;
        } else {
            config_set_error(source, line_no, "invalid camera_sensitivity value");
            return 0;
        }
        return 1;
    }
    if (config_ieq(key, "fullscreen") || config_ieq(key, "widescreen") ||
        config_ieq(key, "fullscreen_borderless") || config_ieq(key, "vsync") ||
        config_ieq(key, "mute") ||
        config_ieq(key, "right_stick_camera") ||
        config_ieq(key, "right_stick_camera_invert_y") ||
        config_ieq(key, "right_stick_camera_invert_x")) {
        if (!config_parse_bool(value, &parsed)) {
            config_set_error(source, line_no, "invalid boolean value");
            return 0;
        }
        if (config_ieq(key, "fullscreen")) {
            config->fullscreen = parsed;
        } else if (config_ieq(key, "widescreen")) {
            config->widescreen = parsed;
        } else if (config_ieq(key, "fullscreen_borderless")) {
            config->fullscreen_borderless = parsed;
        } else if (config_ieq(key, "vsync")) {
            config->vsync = parsed;
        } else if (config_ieq(key, "mute")) {
            config->mute = parsed;
        } else if (config_ieq(key, "right_stick_camera")) {
            config->right_stick_camera = parsed;
        } else if (config_ieq(key, "right_stick_camera_invert_y")) {
            config->right_stick_camera_invert_y = parsed;
        } else {
            config->right_stick_camera_invert_x = parsed;
        }
        return 1;
    }
    config_set_error(source, line_no, "unknown enhancements key");
    return 0;
}

static int config_apply_line(PortInputConfig *config, char *line,
                             const char *source, long line_no,
                             int *section) {
    char *p = config_trim(line);
    char *eq;
    char *key;
    char *value;
    size_t value_len;

    if (*p == '\0' || *p == '#' || *p == ';') {
        return 1;
    }
    if (*p == '[') {
        char *close = strchr(p + 1, ']');
        char *name;
        if (close == NULL) {
            config_set_error(source, line_no, "malformed section header");
            return 0;
        }
        *close = '\0';
        name = config_trim(p + 1);
        if (*name == '\0') {
            config_set_error(source, line_no, "empty section name");
            return 0;
        }
        if (config_ieq(name, "input")) {
            *section = CONFIG_SECTION_INPUT;
        } else if (config_ieq(name, "enhancements")) {
            *section = CONFIG_SECTION_ENHANCEMENTS;
        } else {
            *section = CONFIG_SECTION_OTHER;
        }
        return 1;
    }
    eq = strchr(p, '=');
    if (eq == NULL) {
        config_set_error(source, line_no, "expected key = value");
        return 0;
    }
    *eq = '\0';
    key = config_trim(p);
    value = config_trim(eq + 1);
    if (*key == '\0') {
        config_set_error(source, line_no, "empty key");
        return 0;
    }
    if (*section == CONFIG_SECTION_OTHER) {
        return 1; /* ignore other sections for forward compatibility */
    }
    if (*value == '"' || *value == '\'') {
        char quote = *value;
        size_t len = strlen(value);
        if (len < 2u || value[len - 1u] != quote) {
            config_set_error(source, line_no, "unterminated quoted value");
            return 0;
        }
        value[len - 1u] = '\0';
        value++;
    }
    if (*value == '\0') {
        config_set_error(source, line_no, "empty value");
        return 0;
    }

    if (*section == CONFIG_SECTION_ENHANCEMENTS) {
        return config_apply_enhancement(config, key, value, source, line_no);
    }

    if (config_ieq(key, "stick_deadzone") ||
        config_ieq(key, "move_sensitivity")) {
        return config_apply_enhancement(config, key, value, source, line_no);
    }

    if (config_ieq(key, "debug_controls") ||
        config_ieq(key, "right_stick_camera") ||
        config_ieq(key, "right_stick_camera_invert_y") ||
        config_ieq(key, "right_stick_camera_invert_x")) {
        int parsed;
        if (!config_parse_bool(value, &parsed)) {
            config_set_error(source, line_no, "invalid boolean value");
            return 0;
        }
        if (config_ieq(key, "debug_controls")) {
            config->debug_controls = parsed;
        } else if (config_ieq(key, "right_stick_camera")) {
            config->right_stick_camera = parsed;
        } else if (config_ieq(key, "right_stick_camera_invert_y")) {
            config->right_stick_camera_invert_y = parsed;
        } else {
            config->right_stick_camera_invert_x = parsed;
        }
        return 1;
    }

    if (strncmp(key, "key_", 4u) == 0 || strncmp(key, "pad_", 4u) == 0) {
        int is_pad = (key[0] == 'p' || key[0] == 'P');
        const char *suffix = key + 4;
        int action = config_find_action(suffix, strlen(suffix));
        if (action < 0) {
            config_set_error(source, line_no, "unknown input action");
            return 0;
        }
        if (is_pad && action >= PORT_INPUT_PAD_BINDINGS) {
            config_set_error(source, line_no,
                             "stick directions have no gamepad binding key");
            return 0;
        }
        value_len = strlen(value);
        if (value_len >= PORT_INPUT_BINDING_MAX) {
            config_set_error(source, line_no, "binding name too long");
            return 0;
        }
        if (is_pad) {
            memcpy(config->pad_binding[action], value, value_len + 1u);
        } else {
            memcpy(config->key_binding[action], value, value_len + 1u);
        }
        return 1;
    }

    config_set_error(source, line_no, "unknown input key");
    return 0;
}

int portInputConfigParse(PortInputConfig *config, const char *text,
                         const char *source) {
    const char *cursor;
    long line_no = 0;
    int section = CONFIG_SECTION_OTHER;
    PortInputConfig working;

    if (config == NULL || text == NULL) {
        snprintf(sConfigError, sizeof(sConfigError), "invalid config arguments");
        return 0;
    }
    /* Parse into a copy so a failure part-way through a file never leaves
     * the caller's configuration half-applied. */
    working = *config;
    cursor = text;
    while (*cursor != '\0') {
        const char *newline = strchr(cursor, '\n');
        size_t len = newline != NULL ? (size_t)(newline - cursor)
                                     : strlen(cursor);
        char line[512];

        line_no++;
        if (len >= sizeof(line)) {
            config_set_error(source, line_no, "config line too long");
            return 0;
        }
        memcpy(line, cursor, len);
        line[len] = '\0';
        if (!config_apply_line(&working, line, source, line_no, &section)) {
            return 0;
        }
        if (newline == NULL) {
            break;
        }
        cursor = newline + 1;
    }
    *config = working;
    sConfigError[0] = '\0';
    return 1;
}

static int config_default_path(char *out, size_t cap) {
    const char *env = getenv("GLOVER_CONFIG");
    char base[1024];
    int written;

    if (env != NULL && env[0] != '\0') {
        if (strlen(env) + 1u > cap) {
            return 0;
        }
        strcpy(out, env);
        return 1;
    }
    /* Standard location: beside the regular save file (glover.sav), so
     * --save-dir / $GLOVER_SAVE_DIR carry the config with the save. */
    if (!portSaveResolveDirectory(base, sizeof(base))) {
        if (!portPathsUserDataDir(base, sizeof(base))) {
            return 0;
        }
    }
    written = snprintf(out, cap, "%s%cconfig.ini", base,
#ifdef _WIN32
                       '\\'
#else
                       '/'
#endif
                       );
    return written > 0 && (size_t)written < cap;
}

/* Pre-2026-12-16 default: <user-data>/config.ini, one level above the
 * saves directory.  Still read once when the new location is missing. */
static int config_legacy_path(char *out, size_t cap) {
    char base[1024];
    int written;

    if (!portPathsUserDataDir(base, sizeof(base))) {
        return 0;
    }
    written = snprintf(out, cap, "%s%cconfig.ini", base,
#ifdef _WIN32
                       '\\'
#else
                       '/'
#endif
                       );
    return written > 0 && (size_t)written < cap;
}

/* 1 = read, 0 = missing, -1 = I/O or allocation error, -2 = too large,
 * -3 = binary data (embedded NUL). */
static int config_read_whole_file(const char *path, char **out) {
    FILE *file;
    char *buffer = NULL;
    size_t length = 0;
    size_t capacity = 0;

    file = fopen(path, "rb");
    if (file == NULL) {
        return errno == ENOENT ? 0 : -1;
    }
    for (;;) {
        size_t got;
        if (length + 4096u + 1u > capacity) {
            size_t new_capacity = capacity == 0 ? 4096u : capacity * 2u;
            char *grown = (char *)realloc(buffer, new_capacity);
            if (grown == NULL) {
                free(buffer);
                fclose(file);
                return -1;
            }
            buffer = grown;
            capacity = new_capacity;
        }
        got = fread(buffer + length, 1, 4096u, file);
        length += got;
        if (got < 4096u) {
            if (ferror(file)) {
                free(buffer);
                fclose(file);
                return -1;
            }
            break;
        }
        if (length > 1024u * 1024u) {
            free(buffer);
            fclose(file);
            return -2;
        }
    }
    fclose(file);
    if (buffer == NULL) {
        buffer = (char *)malloc(1);
        if (buffer == NULL) {
            return -1;
        }
    }
    if (length > 0 && memchr(buffer, '\0', length) != NULL) {
        free(buffer);
        return -3;
    }
    buffer[length] = '\0';
    *out = buffer;
    return 1;
}

static int config_file_exists(const char *path) {
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return 0;
    }
    fclose(file);
    return 1;
}

/* Move a damaged config aside to "<path>.bad" (or .bad.1 ... .bad.99 so an
 * older good backup is never overwritten).  Never overwrites the target. */
static int config_backup_file(const char *path, char *out, size_t cap) {
    size_t i;

    for (i = 0; i < 100u; i++) {
        int written;
        if (i == 0) {
            written = snprintf(out, cap, "%s.bad", path);
        } else {
            written = snprintf(out, cap, "%s.bad.%lu", path,
                               (unsigned long)i);
        }
        if (written <= 0 || (size_t)written >= cap) {
            return 0;
        }
        if (config_file_exists(out)) {
            continue;
        }
#ifdef _WIN32
        if (!MoveFileExA(path, out, MOVEFILE_WRITE_THROUGH)) {
            return 0;
        }
#else
        if (rename(path, out) != 0) {
            return 0;
        }
#endif
        return 1;
    }
    return 0;
}

const char *portInputConfigPath(void) {
    return sConfigPath;
}

const char *portInputConfigLastBackup(void) {
    return sConfigBackup;
}

static PortConfigLoadOutcome config_load_impl(PortInputConfig *config,
                                              const char *path, int recover) {
    char *text = NULL;
    char source[1024];
    char backup[1200];
    int status;
    int parsed;
    int default_path = path == NULL || path[0] == '\0';
    int used_legacy = 0;

    sConfigBackup[0] = '\0';
    if (config == NULL) {
        snprintf(sConfigError, sizeof(sConfigError), "null config");
        return PORT_CONFIG_LOAD_FAILED;
    }
    portInputConfigDefaults(config);
    sConfigPath[0] = '\0';
    if (default_path) {
        if (!config_default_path(sConfigPath, sizeof(sConfigPath))) {
            snprintf(sConfigError, sizeof(sConfigError),
                     "config path is too long");
            return PORT_CONFIG_LOAD_FAILED;
        }
    } else {
        if (strlen(path) >= sizeof(sConfigPath)) {
            snprintf(sConfigError, sizeof(sConfigError),
                     "config path is too long");
            return PORT_CONFIG_LOAD_FAILED;
        }
        strcpy(sConfigPath, path);
    }
    strcpy(source, sConfigPath);
    status = config_read_whole_file(source, &text);
    if (status == 0 && default_path) {
        /* First run after the move: pick up a config left at the old
         * <user-data>/config.ini location, then copy it beside the save so
         * sConfigPath (and every later write) uses the standard file. */
        const char *env = getenv("GLOVER_CONFIG");
        if (env == NULL || env[0] == '\0') {
            char legacy[1024];
            if (config_legacy_path(legacy, sizeof(legacy)) &&
                strcmp(legacy, sConfigPath) != 0) {
                int legacy_status = config_read_whole_file(legacy, &text);
                if (legacy_status != 0) {
                    status = legacy_status;
                    strcpy(source, legacy);
                    used_legacy = 1;
                }
            }
        }
    }
    if (status == 0) {
        sConfigError[0] = '\0';
        return PORT_CONFIG_LOADED; /* missing config.ini: defaults */
    }
    if (status < 0) {
        if (status == -2) {
            config_set_error(source, 0,
                             "config file is too large (limit 1 MiB)");
        } else if (status == -3) {
            config_set_error(source, 0, "config file contains binary data");
        } else {
            config_set_error(source, 0, "cannot read config file");
        }
    } else {
        parsed = portInputConfigParse(config, text, source);
        free(text);
        text = NULL;
        if (parsed) {
            if (used_legacy) {
                (void)portInputConfigSave(config, sConfigPath);
            }
            sConfigError[0] = '\0';
            return PORT_CONFIG_LOADED;
        }
    }
    if (!recover) {
        return PORT_CONFIG_LOAD_FAILED;
    }
    /* Damaged file: keep a copy for inspection, fall back to defaults, and
     * leave sConfigPath pointing at the standard target so the next menu
     * change can write a fresh valid file. */
    portInputConfigDefaults(config);
    if (config_backup_file(source, backup, sizeof(backup))) {
        strcpy(sConfigBackup, backup);
    }
    return PORT_CONFIG_RECOVERED;
}

int portInputConfigLoad(PortInputConfig *config, const char *path) {
    return config_load_impl(config, path, 0) == PORT_CONFIG_LOADED ? 1 : 0;
}

PortConfigLoadOutcome portInputConfigLoadRecover(PortInputConfig *config,
                                                 const char *path) {
    return config_load_impl(config, path, 1);
}

static const char *config_bool_name(int value) {
    return value ? "on" : "off";
}

int portInputConfigSave(const PortInputConfig *config, const char *path) {
    static const char *const kTextureFilter[] = {
        "nearest", "bilinear", "trilinear",
    };
    static const char *const kAutoTurn[] = { "off", "reduced", "full" };
    static const char *const kSensitivity[] = { "low", "normal", "high" };
    static const char *const kInterpolationName[] = {
        "off", "display", "fixed",
    };
    char resolved[1024];
    char tmp_path[1100];
    const char *target;
    FILE *file;
    int i;
    int written;

    if (config == NULL) {
        config_set_error(path, 0, "null config to save");
        return 0;
    }
    if (path != NULL && path[0] != '\0') {
        target = path;
    } else if (sConfigPath[0] != '\0') {
        target = sConfigPath;
    } else if (config_default_path(resolved, sizeof(resolved))) {
        target = resolved;
    } else {
        config_set_error(path, 0, "cannot resolve config path to save");
        return 0;
    }
    if (strlen(target) + 5u >= sizeof(tmp_path)) {
        config_set_error(target, 0, "config path too long to save");
        return 0;
    }
    {
        char parent[1024];
        char *sep = NULL;
        char *scan;
        const char *src = target;

        snprintf(parent, sizeof(parent), "%s", src);
        for (scan = parent; *scan != '\0'; scan++) {
            if (*scan == '/' || *scan == '\\') {
                sep = scan;
            }
        }
        if (sep != NULL && sep != parent) {
            *sep = '\0';
            if (!portPathsEnsureDir(parent)) {
                config_set_error(target, 0, "cannot create config directory");
                return 0;
            }
        }
    }
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", target);
    file = fopen(tmp_path, "wb");
    if (file == NULL) {
        char message[192];
        snprintf(message, sizeof(message),
                 "cannot open config file for writing: %s", strerror(errno));
        config_set_error(target, 0, message);
        return 0;
    }
    fprintf(file, "; Glover PC port configuration (written by the port;\n");
    fprintf(file, "; edit bindings here or in the Enhancements menu).\n\n");
    fprintf(file, "[input]\n");
    for (i = 0; i < PORT_INPUT_ACTION_COUNT; i++) {
        fprintf(file, "key_%s = %s\n", sActionNames[i],
                config->key_binding[i]);
    }
    for (i = 0; i < PORT_INPUT_PAD_BINDINGS; i++) {
        fprintf(file, "pad_%s = %s\n", sActionNames[i],
                config->pad_binding[i]);
    }
    fprintf(file, "debug_controls = %s\n", config_bool_name(config->debug_controls));
    fprintf(file, "right_stick_camera = %s\n",
            config_bool_name(config->right_stick_camera));
    fprintf(file, "right_stick_camera_invert_y = %s\n",
            config_bool_name(config->right_stick_camera_invert_y));
    fprintf(file, "right_stick_camera_invert_x = %s\n",
            config_bool_name(config->right_stick_camera_invert_x));
    fprintf(file, "stick_deadzone = %s\n",
            config->stick_deadzone == PORT_DEADZONE_LOW ? "low" :
            config->stick_deadzone == PORT_DEADZONE_MEDIUM ? "medium" :
            config->stick_deadzone == PORT_DEADZONE_HIGH ? "high" : "off");
    fprintf(file, "move_sensitivity = %s\n",
            config->move_sensitivity == PORT_MOVESENS_LOW ? "low" :
            config->move_sensitivity == PORT_MOVESENS_HIGH ? "high" : "normal");
    fprintf(file, "\n[enhancements]\n");
    written = config->interpolation;
    if (written < 0 || written > 2) written = 0;
    {
        int hz = config->interpolation_hz;
        if (hz < 1 || hz > 1000) {
            hz = 144;
        }
        if (written == PORT_INTERP_FIXED) {
            fprintf(file, "interpolation = %d\n", hz);
        } else {
            fprintf(file, "interpolation = %s\n", kInterpolationName[written]);
        }
        fprintf(file, "interpolation_hz = %d\n", hz);
    }
    i = config->texture_filter;
    fprintf(file, "texture_filter = %s\n",
            kTextureFilter[i >= 0 && i <= 2 ? i : PORT_TEXFILTER_TRILINEAR]);
    i = config->upscale_filter;
    fprintf(file, "upscale_filter = %s\n",
            i == PORT_UPSCALE_CRISP ? "crisp" :
            i == PORT_UPSCALE_SMOOTH ? "smooth" :
            i == PORT_UPSCALE_CRT ? "crt" : "auto");
    fprintf(file, "fullscreen = %s\n", config_bool_name(config->fullscreen));
    fprintf(file, "fullscreen_borderless = %s\n",
            config_bool_name(config->fullscreen_borderless));
    if (config->display_width >= 320 && config->display_width <= 8192 &&
        config->display_height >= 240 && config->display_height <= 8192) {
        fprintf(file, "display_resolution = %dx%d\n",
                config->display_width, config->display_height);
    } else {
        fprintf(file, "display_resolution = desktop\n");
    }
    if (config->monitor < 0 || config->monitor > 16) {
        fprintf(file, "monitor = auto\n");
    } else {
        fprintf(file, "monitor = %d\n", config->monitor);
    }
    fprintf(file, "vsync = %s\n", config_bool_name(config->vsync));
    {
        static const char *const kMsaa[] = { "off", "2x", "4x", "8x" };
        i = config->msaa;
        fprintf(file, "msaa = %s\n", kMsaa[i >= 0 && i <= 3 ? i : PORT_MSAA_OFF]);
    }
    fprintf(file, "widescreen = %s\n", config_bool_name(config->widescreen));
    {
        static const char *const kRenderRes[] = {
            "window", "1x", "2x", "4x", "8x",
        };
        i = config->render_resolution;
        fprintf(file, "render_resolution = %s\n",
                kRenderRes[i >= 0 && i <= 4 ? i : PORT_RENDERRES_WINDOW]);
    }
    i = config->camera_auto_turn;
    fprintf(file, "camera_auto_turn = %s\n",
            kAutoTurn[i >= 0 && i <= 2 ? i : PORT_AUTOTURN_FULL]);
    i = config->camera_sensitivity;
    fprintf(file, "camera_sensitivity = %s\n",
            kSensitivity[i >= 0 && i <= 2 ? i : PORT_CAMSENS_NORMAL]);
    if (config->camera_fov == 0) {
        fprintf(file, "camera_fov = default\n");
    } else if (config->camera_fov >= 40 && config->camera_fov <= 110) {
        fprintf(file, "camera_fov = %d\n", config->camera_fov);
    } else {
        fprintf(file, "camera_fov = default\n");
    }
    {
        int vol = config->master_volume;
        if (vol < 0 || vol > 100) vol = 100;
        fprintf(file, "master_volume = %d\n", vol);
    }
    fprintf(file, "mute = %s\n", config_bool_name(config->mute));
    if (fflush(file) != 0 || ferror(file) != 0) {
        char message[192];
        snprintf(message, sizeof(message),
                 "cannot finish writing config file: %s", strerror(errno));
        fclose(file);
        remove(tmp_path);
        config_set_error(target, 0, message);
        return 0;
    }
    if (fclose(file) != 0) {
        remove(tmp_path);
        config_set_error(target, 0, "cannot finish writing config file");
        return 0;
    }
#ifdef _WIN32
    if (!MoveFileExA(tmp_path, target,
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        remove(tmp_path);
        config_set_error(target, 0, "cannot replace config file");
        return 0;
    }
#else
    if (rename(tmp_path, target) != 0) {
        char message[192];
        snprintf(message, sizeof(message),
                 "cannot replace config file: %s", strerror(errno));
        remove(tmp_path);
        config_set_error(target, 0, message);
        return 0;
    }
#endif
    /* Migration and menu saves can pass the current path back to us.
     * snprintf with overlapping input/output clears it on glibc. */
    if (target != sConfigPath) {
        snprintf(sConfigPath, sizeof(sConfigPath), "%s", target);
    }
    sConfigError[0] = '\0';
    return 1;
}

const char *portInputConfigLastError(void) {
    return sConfigError;
}

int portInputConfigSetBinding(PortInputConfig *config, int is_pad,
                              int action, const char *name) {
    int limit = is_pad ? PORT_INPUT_PAD_BINDINGS : PORT_INPUT_ACTION_COUNT;
    char (*slots)[PORT_INPUT_BINDING_MAX];
    char incoming[PORT_INPUT_BINDING_MAX];
    char previous[PORT_INPUT_BINDING_MAX];
    int other;

    if (config == NULL || name == NULL || action < 0 || action >= limit) {
        return 0;
    }
    if (name[0] == '\0' || strlen(name) >= PORT_INPUT_BINDING_MAX) {
        return 0;
    }
    strcpy(incoming, name);
    slots = is_pad ? config->pad_binding : config->key_binding;
    if (config_ieq(incoming, "none") || config_ieq(incoming, "-")) {
        /* NONE is intentionally shared by unbound actions: clearing one
         * binding must not swap with another action's NONE. */
        strcpy(slots[action], "NONE");
        return 1;
    }
    if (config_ieq(slots[action], incoming)) {
        return 1; /* already bound; keep the stored spelling */
    }
    strcpy(previous, slots[action]);
    /* Swap with the action that currently owns the requested binding, so a
     * rebind never leaves two actions sharing one key or button. */
    for (other = 0; other < limit; other++) {
        if (other != action && config_ieq(slots[other], incoming)) {
            strcpy(slots[other], previous);
            break;
        }
    }
    strcpy(slots[action], incoming);
    return 1;
}
