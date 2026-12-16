/*
 * Host controller input backend (W3).
 *
 * The game reads controllers once per game frame through osContStartReadData
 * and osContGetReadData.  Those shims forward to portInputRead(), which
 * returns the last immutable four-port snapshot latched by this module.  The
 * headless lifecycle drives portInputAdvanceFrame() once per simulated game
 * frame; a real 60 Hz scheduler will call portInputStepVi() per VI and
 * portInputBeginGameFrame() at each frame message instead.
 *
 * Two scripted sources are supported:
 *   - the existing tools/demotest/inputs text streams (VI-duration format),
 *     converted to game frames by sampling the second VI of each game frame
 *     (the frame message's controller-read VI);
 *   - explicit frame-indexed streams selected with the header
 *     "# glover-input: frames" or a ".frames" suffix.
 */
/* Standard headers first: port_input.h pulls in PR/os_cont.h, which undefines
 * the Windows CRT errno macro for the game headers. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port_input.h"

typedef struct PortInputSegment {
    u32 start;       /* start VI (VIS) or start game frame (FRAMES) */
    u32 duration;    /* VI count (VIS only) */
    OSContPad pad;
} PortInputSegment;

typedef struct PortInputScript {
    PortInputFormat format;
    PortInputSegment *segments;
    size_t count;
    size_t capacity;
    u32 total_vi;
} PortInputScript;

static PortInputScript sScript;
static int sScriptLoaded;
static OSContPad sSnapshot[4];
static OSContPad sScriptPad;
static u32 sVi;
static u32 sGameFrame;
static PortInputHostPollFn sHostPoll;
static void *sHostUserdata;
static s8 sRightStickX[4];
static s8 sRightStickY[4];
/* Host buttons observed on any VI since the last game frame, ORed into the
 * snapshot the game consumes at the frame boundary so a tap shorter than
 * one 20/30 Hz logic tick is not lost.  Scripted runs stay tick-exact. */
static u16 sHostFrameButtons[4];
/* Right-stick camera resolution: the CLI override (-1 = auto) wins over
 * the config.ini value the SDL3 backend reports at init (default on). */
static int sRsCameraOverride = -1;
static int sRsCameraConfigEnabled = 1;
static int sRsCameraInvertY;
static int sRsCameraInvertX;
static char sLastError[256];

typedef struct PortInputButtonName {
    const char *name;
    u16 mask;
} PortInputButtonName;

static const PortInputButtonName sButtonNames[] = {
    { "A", A_BUTTON },
    { "B", B_BUTTON },
    { "Z", Z_TRIG },
    { "START", START_BUTTON },
    { "L", L_TRIG },
    { "R", R_TRIG },
    { "DUP", U_JPAD },
    { "DDOWN", D_JPAD },
    { "DLEFT", L_JPAD },
    { "DRIGHT", R_JPAD },
    { "CUP", U_CBUTTONS },
    { "CDOWN", D_CBUTTONS },
    { "CLEFT", L_CBUTTONS },
    { "CRIGHT", R_CBUTTONS },
};

static void input_clear_pads(OSContPad pads[4]) {
    int i;

    for (i = 0; i < 4; i++) {
        pads[i].button = 0;
        pads[i].stick_x = 0;
        pads[i].stick_y = 0;
        pads[i].errno = 0;
    }
}

static void input_clear_right_sticks(void) {
    int i;

    for (i = 0; i < 4; i++) {
        sRightStickX[i] = 0;
        sRightStickY[i] = 0;
    }
}

static void input_neutral_pad(OSContPad *pad) {
    pad->button = 0;
    pad->stick_x = 0;
    pad->stick_y = 0;
    pad->errno = 0;
}

static char input_ascii_lower(char c) {
    if (c >= 'A' && c <= 'Z') {
        return (char)(c - 'A' + 'a');
    }
    return c;
}

static int input_name_equal(const char *start, size_t len, const char *name) {
    size_t i;

    if (strlen(name) != len) {
        return 0;
    }
    for (i = 0; i < len; i++) {
        if (input_ascii_lower(start[i]) != input_ascii_lower(name[i])) {
            return 0;
        }
    }
    return 1;
}

static int input_ends_with_frames_suffix(const char *path) {
    const char *dot;

    if (path == NULL) {
        return 0;
    }
    dot = strrchr(path, '.');
    if (dot == NULL) {
        return 0;
    }
    return input_name_equal(dot, strlen(dot), ".frames");
}

static int input_hex_digit(char c, u32 *value) {
    if (c >= '0' && c <= '9') {
        *value = (u32)(c - '0');
        return 1;
    }
    if (c >= 'a' && c <= 'f') {
        *value = (u32)(c - 'a' + 10);
        return 1;
    }
    if (c >= 'A' && c <= 'F') {
        *value = (u32)(c - 'A' + 10);
        return 1;
    }
    return 0;
}

int portInputParseButtons(const char *spec, u16 *out) {
    const char *p;
    u32 mask = 0;

    if (spec == NULL || out == NULL || spec[0] == '\0') {
        return 0;
    }
    if (strcmp(spec, "-") == 0) {
        *out = 0;
        return 1;
    }
    if (spec[0] == '0' && (spec[1] == 'x' || spec[1] == 'X')) {
        u32 hex_mask = 0;
        size_t digits = 0;

        p = spec + 2;
        while (*p != '\0') {
            u32 digit;
            if (!input_hex_digit(*p, &digit)) {
                return 0;
            }
            hex_mask = (hex_mask << 4) | digit;
            if (hex_mask > 0xFFFFu) {
                return 0;
            }
            digits++;
            p++;
        }
        if (digits == 0) {
            return 0;
        }
        *out = (u16)hex_mask;
        return 1;
    }

    p = spec;
    for (;;) {
        const char *start = p;
        const char *end = p;
        size_t len;
        size_t i;
        int matched = 0;

        while (*end != '\0' && *end != '+') {
            end++;
        }
        len = (size_t)(end - start);
        if (len == 0) {
            return 0;
        }
        for (i = 0; i < sizeof(sButtonNames) / sizeof(sButtonNames[0]); i++) {
            if (input_name_equal(start, len, sButtonNames[i].name)) {
                mask |= sButtonNames[i].mask;
                matched = 1;
                break;
            }
        }
        if (!matched) {
            return 0;
        }
        if (*end == '\0') {
            break;
        }
        p = end + 1;
        if (*p == '\0') {
            return 0; /* trailing '+' */
        }
    }
    *out = (u16)mask;
    return 1;
}

static int input_parse_u32(const char *text, u32 *out) {
    u32 value = 0;
    const char *p = text;

    if (p == NULL || *p == '\0') {
        return 0;
    }
    while (*p != '\0') {
        u32 digit;
        if (*p < '0' || *p > '9') {
            return 0;
        }
        digit = (u32)(*p - '0');
        if (value > (0xFFFFFFFFu - digit) / 10u) {
            return 0;
        }
        value = value * 10u + digit;
        p++;
    }
    *out = value;
    return 1;
}

static int input_parse_stick(const char *text, s8 *out) {
    int negative = 0;
    u32 value = 0;
    const char *p = text;

    if (p == NULL || *p == '\0') {
        return 0;
    }
    if (*p == '+' || *p == '-') {
        negative = (*p == '-');
        p++;
    }
    if (*p == '\0') {
        return 0;
    }
    while (*p != '\0') {
        if (*p < '0' || *p > '9') {
            return 0;
        }
        value = value * 10u + (u32)(*p - '0');
        if (value > 80u) {
            return 0;
        }
        p++;
    }
    if (negative) {
        if (value > 80u) {
            return 0;
        }
        *out = (s8)(-(int)value);
    } else {
        *out = (s8)value;
    }
    return 1;
}

static int input_script_reserve(PortInputScript *script, size_t need) {
    PortInputSegment *grown;
    size_t new_cap;

    if (need <= script->capacity) {
        return 1;
    }
    new_cap = script->capacity == 0 ? 16 : script->capacity;
    while (new_cap < need) {
        if (new_cap > (size_t)-1 / 2u) {
            return 0;
        }
        new_cap *= 2;
    }
    grown = (PortInputSegment *)realloc(script->segments,
                                        new_cap * sizeof(PortInputSegment));
    if (grown == NULL) {
        return 0;
    }
    script->segments = grown;
    script->capacity = new_cap;
    return 1;
}

static int input_script_push(PortInputScript *script, u32 start, u32 duration,
                             const OSContPad *pad) {
    PortInputSegment *segment;

    if (!input_script_reserve(script, script->count + 1)) {
        return 0;
    }
    segment = &script->segments[script->count++];
    segment->start = start;
    segment->duration = duration;
    segment->pad = *pad;
    return 1;
}

static void input_script_free(PortInputScript *script) {
    free(script->segments);
    memset(script, 0, sizeof(*script));
}

static void input_set_error(const char *path, long line, const char *message) {
    if (line > 0) {
        snprintf(sLastError, sizeof(sLastError), "%s:%ld: %s",
                 path != NULL ? path : "<input>", line, message);
    } else {
        snprintf(sLastError, sizeof(sLastError), "%s: %s",
                 path != NULL ? path : "<input>", message);
    }
}

static const PortInputSegment *input_vis_segment(const PortInputScript *script,
                                                 u32 vi) {
    size_t low = 0;
    size_t high = script->count;

    if (script->count == 0 || vi >= script->total_vi) {
        return NULL;
    }
    /* Find the last segment with start <= vi. */
    while (low < high) {
        size_t mid = low + (high - low) / 2u;
        if (script->segments[mid].start <= vi) {
            low = mid + 1u;
        } else {
            high = mid;
        }
    }
    if (low == 0) {
        return NULL;
    }
    {
        const PortInputSegment *segment = &script->segments[low - 1u];
        if ((u64)vi >= (u64)segment->start + (u64)segment->duration) {
            return NULL;
        }
        return segment;
    }
}

static const PortInputSegment *input_frame_segment(const PortInputScript *script,
                                                   u32 frame) {
    size_t low = 0;
    size_t high = script->count;

    if (script->count == 0) {
        return NULL;
    }
    /* Find the last segment with start <= frame; that state holds forward. */
    while (low < high) {
        size_t mid = low + (high - low) / 2u;
        if (script->segments[mid].start <= frame) {
            low = mid + 1u;
        } else {
            high = mid;
        }
    }
    if (low == 0) {
        return NULL;
    }
    return &script->segments[low - 1u];
}

static const PortInputSegment *input_script_segment_at_frame(
    const PortInputScript *script, u32 frame) {
    if (script->format == PORT_INPUT_FORMAT_FRAMES) {
        return input_frame_segment(script, frame);
    }
    {
        u64 sample_vi = (u64)frame * PORT_INPUT_VI_PER_FRAME + 1u;
        if (sample_vi > 0xFFFFFFFFull) {
            return NULL;
        }
        return input_vis_segment(script, (u32)sample_vi);
    }
}

static int input_parse_script(FILE *file, const char *path,
                              PortInputFormat requested,
                              PortInputFormat base_format,
                              PortInputScript *out) {
    char line[512];
    long line_no = 0;
    PortInputFormat format = base_format;
    int saw_data = 0;
    u32 next_vi = 0;
    u32 previous_frame = 0;
    int have_frame = 0;

    memset(out, 0, sizeof(*out));
    out->format = format;

    while (fgets(line, sizeof(line), file) != NULL) {
        char *p;
        char *end;
        char *tok[5];
        int count = 0;
        size_t len;

        line_no++;
        len = strlen(line);
        if (len > 0 && line[len - 1] != '\n' && !feof(file)) {
            input_set_error(path, line_no, "line too long");
            return 0;
        }
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
            line[--len] = '\0';
        }

        p = line;
        while (*p == ' ' || *p == '\t') {
            p++;
        }
        if (*p == '\0') {
            continue;
        }
        if (*p == '#') {
            static const char kDirective[] = "glover-input";
            char *comment = p + 1;
            size_t comment_len;

            while (*comment == ' ' || *comment == '\t') {
                comment++;
            }
            comment_len = strlen(comment);
            if (comment_len >= sizeof(kDirective) - 1u &&
                input_name_equal(comment, sizeof(kDirective) - 1u,
                                 kDirective) &&
                (comment[sizeof(kDirective) - 1u] == '\0' ||
                 comment[sizeof(kDirective) - 1u] == ' ' ||
                 comment[sizeof(kDirective) - 1u] == '\t' ||
                 comment[sizeof(kDirective) - 1u] == ':')) {
                char *rest = comment + (sizeof(kDirective) - 1u);
                char *word;
                char *word_end;
                size_t word_len;

                while (*rest == ' ' || *rest == '\t') {
                    rest++;
                }
                if (*rest == ':') {
                    rest++;
                    while (*rest == ' ' || *rest == '\t') {
                        rest++;
                    }
                }
                word = rest;
                word_end = word;
                while (*word_end != '\0' && *word_end != ' ' &&
                       *word_end != '\t') {
                    word_end++;
                }
                word_len = (size_t)(word_end - word);
                if (word_len == 0) {
                    input_set_error(path, line_no, "missing glover-input format");
                    return 0;
                }
                while (*word_end == ' ' || *word_end == '\t') {
                    word_end++;
                }
                if (*word_end != '\0') {
                    input_set_error(path, line_no,
                                    "trailing text in glover-input directive");
                    return 0;
                }
                if (saw_data) {
                    input_set_error(path, line_no, "format directive after data");
                    return 0;
                }
                if (input_name_equal(word, word_len, "frames")) {
                    if (requested != PORT_INPUT_FORMAT_AUTO &&
                        requested != PORT_INPUT_FORMAT_FRAMES) {
                        input_set_error(path, line_no,
                                        "format directive conflicts with requested format");
                        return 0;
                    }
                    format = PORT_INPUT_FORMAT_FRAMES;
                } else if (input_name_equal(word, word_len, "vis") ||
                           input_name_equal(word, word_len, "vi")) {
                    if (requested != PORT_INPUT_FORMAT_AUTO &&
                        requested != PORT_INPUT_FORMAT_VIS) {
                        input_set_error(path, line_no,
                                        "format directive conflicts with requested format");
                        return 0;
                    }
                    format = PORT_INPUT_FORMAT_VIS;
                } else {
                    input_set_error(path, line_no, "unknown glover-input format");
                    return 0;
                }
                out->format = format;
                continue;
            }
            continue; /* ordinary comment */
        }

        /* Strip an inline comment. */
        end = strchr(p, '#');
        if (end != NULL) {
            *end = '\0';
        }

        /* Tokenize. */
        while (*p != '\0' && *p != '\n' && *p != '\r') {
            while (*p == ' ' || *p == '\t') {
                p++;
            }
            if (*p == '\0') {
                break;
            }
            if (count >= 5) {
                input_set_error(path, line_no, "too many fields");
                return 0;
            }
            tok[count++] = p;
            while (*p != '\0' && *p != ' ' && *p != '\t') {
                p++;
            }
            if (*p != '\0') {
                *p++ = '\0';
            }
        }
        if (count == 0) {
            continue;
        }
        saw_data = 1;
        if (format == PORT_INPUT_FORMAT_VIS) {
            u32 duration;
            u16 buttons;
            s8 stick_x = 0;
            s8 stick_y = 0;
            OSContPad pad;

            if (count != 2 && count != 4) {
                input_set_error(path, line_no, "expected '<VIs> <buttons> [sx sy]'");
                return 0;
            }
            if (!input_parse_u32(tok[0], &duration) || duration == 0) {
                input_set_error(path, line_no, "invalid VI duration");
                return 0;
            }
            if (next_vi > 0xFFFFFFFFu - duration) {
                input_set_error(path, line_no, "VI total overflows 32 bits");
                return 0;
            }
            if (!portInputParseButtons(tok[1], &buttons)) {
                input_set_error(path, line_no, "invalid button expression");
                return 0;
            }
            if (count == 4) {
                if (!input_parse_stick(tok[2], &stick_x) ||
                    !input_parse_stick(tok[3], &stick_y)) {
                    input_set_error(path, line_no, "stick values must be -80..80");
                    return 0;
                }
            }
            input_neutral_pad(&pad);
            pad.button = buttons;
            pad.stick_x = stick_x;
            pad.stick_y = stick_y;
            if (!input_script_push(out, next_vi, duration, &pad)) {
                input_set_error(path, line_no, "out of memory");
                return 0;
            }
            next_vi += duration;
            out->total_vi = next_vi;
        } else {
            u32 frame;
            u16 buttons;
            s8 stick_x = 0;
            s8 stick_y = 0;
            OSContPad pad;

            if (count != 2 && count != 4) {
                input_set_error(path, line_no, "expected '<frame> <buttons> [sx sy]'");
                return 0;
            }
            if (!input_parse_u32(tok[0], &frame)) {
                input_set_error(path, line_no, "invalid frame number");
                return 0;
            }
            if (have_frame && frame <= previous_frame) {
                input_set_error(path, line_no, "frame numbers must strictly increase");
                return 0;
            }
            if (!portInputParseButtons(tok[1], &buttons)) {
                input_set_error(path, line_no, "invalid button expression");
                return 0;
            }
            if (count == 4) {
                if (!input_parse_stick(tok[2], &stick_x) ||
                    !input_parse_stick(tok[3], &stick_y)) {
                    input_set_error(path, line_no, "stick values must be -80..80");
                    return 0;
                }
            }
            input_neutral_pad(&pad);
            pad.button = buttons;
            pad.stick_x = stick_x;
            pad.stick_y = stick_y;
            if (!input_script_push(out, frame, 0, &pad)) {
                input_set_error(path, line_no, "out of memory");
                return 0;
            }
            previous_frame = frame;
            have_frame = 1;
        }
    }

    if (ferror(file)) {
        input_set_error(path, line_no, "read error");
        return 0;
    }
    return 1;
}

static void input_reset_state(void) {
    int i;
    sVi = 0;
    sGameFrame = 0;
    input_neutral_pad(&sScriptPad);
    input_clear_pads(sSnapshot);
    input_clear_right_sticks();
    for (i = 0; i < 4; i++) {
        sHostFrameButtons[i] = 0;
    }
}

static void input_latch_snapshot(void) {
    int i;
    if (sHostPoll != NULL) {
        sHostPoll(sSnapshot, sRightStickX, sRightStickY, sHostUserdata);
        for (i = 0; i < 4; i++) {
            if (!(sScriptLoaded && i == 0)) {
                sHostFrameButtons[i] |= sSnapshot[i].button;
            }
        }
    } else {
        input_clear_pads(sSnapshot);
        input_clear_right_sticks();
    }
    if (sScriptLoaded) {
        sSnapshot[0] = sScriptPad;
        /* Scripted runs stay deterministic: no analog camera input. */
        sRightStickX[0] = 0;
        sRightStickY[0] = 0;
    }
}

int portInputLoadScriptEx(const char *path, PortInputFormat format) {
    FILE *file;
    PortInputScript parsed;
    PortInputFormat base_format;
    int ok;

    if (path == NULL || path[0] == '\0') {
        snprintf(sLastError, sizeof(sLastError), "input script path is empty");
        return 0;
    }
    if (format != PORT_INPUT_FORMAT_AUTO &&
        format != PORT_INPUT_FORMAT_VIS &&
        format != PORT_INPUT_FORMAT_FRAMES) {
        snprintf(sLastError, sizeof(sLastError), "unknown input format");
        return 0;
    }
    file = fopen(path, "rb");
    if (file == NULL) {
        input_set_error(path, 0, "cannot open input script");
        return 0;
    }
    if (format == PORT_INPUT_FORMAT_AUTO) {
        base_format = input_ends_with_frames_suffix(path)
            ? PORT_INPUT_FORMAT_FRAMES
            : PORT_INPUT_FORMAT_VIS;
    } else {
        base_format = format;
    }
    ok = input_parse_script(file, path, format, base_format, &parsed);
    fclose(file);
    if (!ok) {
        input_script_free(&parsed);
        return 0;
    }
    input_script_free(&sScript);
    sScript = parsed;
    sScriptLoaded = 1;
    sLastError[0] = '\0';
    input_reset_state();
    return 1;
}

int portInputLoadScript(const char *path) {
    return portInputLoadScriptEx(path, PORT_INPUT_FORMAT_AUTO);
}

void portInputShutdown(void) {
    input_script_free(&sScript);
    sScriptLoaded = 0;
    sLastError[0] = '\0';
    input_reset_state();
}

int portInputScriptLoaded(void) {
    return sScriptLoaded;
}

const char *portInputLastError(void) {
    return sLastError;
}

int portInputScriptStateAtFrame(u32 frame, OSContPad out[4]) {
    const PortInputSegment *segment;

    if (out == NULL) {
        return 0;
    }
    input_clear_pads(out);
    if (!sScriptLoaded) {
        return 1;
    }
    segment = input_script_segment_at_frame(&sScript, frame);
    if (segment != NULL) {
        out[0] = segment->pad;
    }
    return 1;
}

void portInputReset(void) {
    input_reset_state();
}

void portInputBeginGameFrame(void) {
    const PortInputSegment *segment;
    int i;

    /* Fold any sub-tick host presses into the snapshot this logic tick
     * will read.  A loaded script keeps port 0 exact. */
    for (i = 0; i < 4; i++) {
        if (!(sScriptLoaded && i == 0)) {
            sSnapshot[i].button = (u16)(sSnapshot[i].button |
                                        sHostFrameButtons[i]);
            sHostFrameButtons[i] = 0;
        }
    }
    if (!sScriptLoaded) {
        input_neutral_pad(&sScriptPad);
        return;
    }
    if (sScript.format != PORT_INPUT_FORMAT_FRAMES) {
        return;
    }
    input_neutral_pad(&sScriptPad);
    segment = input_frame_segment(&sScript, sGameFrame);
    if (segment != NULL) {
        sScriptPad = segment->pad;
    }
    if (sGameFrame != 0xFFFFFFFFu) {
        sGameFrame++;
    }
}

void portInputStepVi(void) {
    if (sScriptLoaded && sScript.format == PORT_INPUT_FORMAT_VIS) {
        const PortInputSegment *segment = input_vis_segment(&sScript, sVi);

        input_neutral_pad(&sScriptPad);
        if (segment != NULL) {
            sScriptPad = segment->pad;
        }
    }
    input_latch_snapshot();
    if (sVi != 0xFFFFFFFFu) {
        sVi++;
    }
}

void portInputSetHostSource(PortInputHostPollFn poll, void *userdata) {
    sHostPoll = poll;
    sHostUserdata = userdata;
}

void portInputAdvanceFrame(void) {
    portInputBeginGameFrame();
    portInputStepVi();
    portInputStepVi();
}

int portInputReadRightStick(int pad, s8 *out_x, s8 *out_y) {
    if (pad < 0 || pad > 3 || out_x == NULL || out_y == NULL) {
        return -1;
    }
    *out_x = sRightStickX[pad];
    *out_y = sRightStickY[pad];
    return 0;
}

void portInputSetRightStickCameraConfig(int enabled, int invert_y,
                                        int invert_x) {
    sRsCameraConfigEnabled = enabled != 0;
    sRsCameraInvertY = invert_y != 0;
    sRsCameraInvertX = invert_x != 0;
}

void portInputSetRightStickCameraOverride(int override) {
    sRsCameraOverride = override < 0 ? -1 : (override != 0);
}

int portInputRightStickCameraOverride(void) {
    return sRsCameraOverride;
}

int portInputRightStickCameraEnabled(void) {
    if (sRsCameraOverride >= 0) {
        return sRsCameraOverride;
    }
    return sRsCameraConfigEnabled;
}

int portInputRightStickCameraInvertY(void) {
    return sRsCameraInvertY;
}

int portInputRightStickCameraInvertX(void) {
    return sRsCameraInvertX;
}

int portInputRead(OSContPad out[4]) {
    int i;

    if (out == NULL) {
        return -1;
    }
    for (i = 0; i < 4; i++) {
        out[i] = sSnapshot[i];
    }
    return 0;
}
