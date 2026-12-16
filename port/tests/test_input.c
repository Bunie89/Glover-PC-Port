/*
 * Scripted input backend unit test (ROM-free).
 */
#include "port_input.h"

#include <stdio.h>
#include <string.h>

#define VIS_FILE       "test-input-unit.vis"
#define ODD_FILE       "test-input-unit-odd.vis"
#define FRAMES_FILE    "test-input-unit-frames.txt"
#define EXT_FILE       "test-input-unit-ext.frames"
#define BAD_FILE       "test-input-unit-bad.txt"

static int fail(const char *msg) {
    fprintf(stderr, "input test: FAIL: %s\n", msg);
    return 1;
}

static int write_text(const char *path, const char *text) {
    FILE *f = fopen(path, "wb");
    size_t len = strlen(text);
    if (f == NULL) {
        return 0;
    }
    if (fwrite(text, 1, len, f) != len) {
        fclose(f);
        return 0;
    }
    return fclose(f) == 0;
}

static int pad_is(const OSContPad *pad, u16 button, int sx, int sy) {
    return pad->button == button && pad->stick_x == (s8)sx &&
           pad->stick_y == (s8)sy && pad->errno == 0;
}

static int others_neutral(const OSContPad pads[4]) {
    int i;
    for (i = 1; i < 4; i++) {
        if (!pad_is(&pads[i], 0, 0, 0)) {
            return 0;
        }
    }
    return 1;
}

static int check_state_at(u32 frame, u16 button, int sx, int sy,
                          const char *label) {
    OSContPad pads[4];
    if (!portInputScriptStateAtFrame(frame, pads)) {
        return fail(label);
    }
    if (!pad_is(&pads[0], button, sx, sy) || !others_neutral(pads)) {
        return fail(label);
    }
    return 0;
}

static int check_runtime_frame(u16 button, int sx, int sy, const char *label) {
    OSContPad pads[4];
    portInputAdvanceFrame();
    if (portInputRead(pads) != 0) {
        return fail(label);
    }
    if (!pad_is(&pads[0], button, sx, sy) || !others_neutral(pads)) {
        return fail(label);
    }
    return 0;
}

static void test_host_poll(OSContPad out[4], s8 right_x[4], s8 right_y[4],
                           void *userdata) {
    int *count = (int *)userdata;
    int i;

    (*count)++;
    for (i = 0; i < 4; i++) {
        out[i].button = 0;
        out[i].stick_x = 0;
        out[i].stick_y = 0;
        out[i].errno = 0;
        right_x[i] = 0;
        right_y[i] = 0;
    }
    out[0].button = B_BUTTON;
    out[0].stick_x = 1;
    out[0].stick_y = 2;
    out[1].button = R_TRIG;
    out[1].stick_x = 3;
    out[1].stick_y = 4;
    right_x[0] = 10;
    right_y[0] = -20;
    right_x[1] = 30;
    right_y[1] = 40;
}

static void test_latch_poll(OSContPad out[4], s8 right_x[4], s8 right_y[4],
                            void *userdata) {
    int *count = (int *)userdata;
    int i;
    for (i = 0; i < 4; i++) {
        out[i].button = 0;
        out[i].stick_x = 0;
        out[i].stick_y = 0;
        out[i].errno = 0;
        right_x[i] = 0;
        right_y[i] = 0;
    }
    /* One-VI press; the next VI already reads neutral. */
    if (*count == 0) {
        out[0].button = A_BUTTON;
    }
    (*count)++;
}

static int test_host_press_latch(void) {
    OSContPad pads[4];
    int polls = 0;

    portInputShutdown();
    portInputSetHostSource(test_latch_poll, &polls);
    portInputReset();
    /* Windowed loop order: VIs latch the host state, then the logic tick
     * boundary folds sub-tick presses into the snapshot the game reads. */
    portInputStepVi();
    portInputStepVi();
    portInputBeginGameFrame();
    if (portInputRead(pads) != 0 || !pad_is(&pads[0], A_BUTTON, 0, 0)) {
        return fail("sub-tick host press was not latched");
    }
    portInputStepVi();
    portInputBeginGameFrame();
    if (portInputRead(pads) != 0 || !pad_is(&pads[0], 0, 0, 0)) {
        return fail("latched press stuck for a second tick");
    }
    portInputSetHostSource(NULL, NULL);
    return 0;
}

static int right_stick_is(int pad, int x, int y) {
    s8 got_x = 0;
    s8 got_y = 0;
    if (portInputReadRightStick(pad, &got_x, &got_y) != 0) {
        return 0;
    }
    return got_x == (s8)x && got_y == (s8)y;
}

static int test_host_source(void) {
    OSContPad pads[4];
    int polls = 0;

    (void)remove(VIS_FILE);
    if (!write_text(VIS_FILE, "3 A 0 80\n")) {
        return fail("write host overlay script");
    }
    portInputShutdown();
    portInputSetHostSource(test_host_poll, &polls);
    portInputReset();
    portInputAdvanceFrame();
    if (polls != 2) return fail("host poll count");
    if (portInputRead(pads) != 0 ||
        !pad_is(&pads[0], B_BUTTON, 1, 2) ||
        !pad_is(&pads[1], R_TRIG, 3, 4) ||
        !pad_is(&pads[2], 0, 0, 0) || !pad_is(&pads[3], 0, 0, 0)) {
        return fail("host pads without script");
    }
    if (!right_stick_is(0, 10, -20) || !right_stick_is(1, 30, 40) ||
        !right_stick_is(2, 0, 0)) {
        return fail("host right sticks without script");
    }
    if (right_stick_is(4, 0, 0) || portInputReadRightStick(-1, NULL, NULL) == 0) {
        return fail("right stick bounds");
    }

    /* A script overrides port 0 while host pads remain on ports 1..3. */
    if (!portInputLoadScript(VIS_FILE)) {
        return fail("load host overlay script");
    }
    polls = 0;
    portInputAdvanceFrame();
    if (polls != 2) return fail("host poll count with script");
    if (portInputRead(pads) != 0 ||
        !pad_is(&pads[0], A_BUTTON, 0, 80) ||
        !pad_is(&pads[1], R_TRIG, 3, 4) ||
        !pad_is(&pads[2], 0, 0, 0) || !pad_is(&pads[3], 0, 0, 0)) {
        return fail("script port 0 override");
    }
    /* Under a script, port 0's right stick reads neutral; other ports
     * keep their host values. */
    if (!right_stick_is(0, 0, 0) || !right_stick_is(1, 30, 40)) {
        return fail("script right stick override");
    }

    portInputShutdown();
    portInputAdvanceFrame();
    if (polls != 4) return fail("host poll count after script shutdown");
    if (portInputRead(pads) != 0 ||
        !pad_is(&pads[0], B_BUTTON, 1, 2) ||
        !pad_is(&pads[1], R_TRIG, 3, 4) ||
        !pad_is(&pads[2], 0, 0, 0) || !pad_is(&pads[3], 0, 0, 0)) {
        return fail("host pads after script shutdown");
    }

    portInputSetHostSource(NULL, NULL);
    portInputReset();
    portInputAdvanceFrame();
    if (portInputRead(pads) != 0 || !pad_is(&pads[0], 0, 0, 0) ||
        !pad_is(&pads[1], 0, 0, 0)) {
        return fail("neutral after host source removal");
    }
    return 0;
}

static int test_parse_buttons(void) {
    u16 mask = 0;

    if (!portInputParseButtons("-", &mask) || mask != 0) return fail("parse '-'");
    if (!portInputParseButtons("A+B+Z+START+L+R", &mask) ||
        mask != (A_BUTTON | B_BUTTON | Z_TRIG | START_BUTTON | L_TRIG | R_TRIG)) {
        return fail("parse named buttons");
    }
    if (!portInputParseButtons("dup+ddown+dleft+dright", &mask) ||
        mask != (U_JPAD | D_JPAD | L_JPAD | R_JPAD)) {
        return fail("parse d-pad buttons");
    }
    if (!portInputParseButtons("CUP+CDOWN+CLEFT+CRIGHT", &mask) ||
        mask != (U_CBUTTONS | D_CBUTTONS | L_CBUTTONS | R_CBUTTONS)) {
        return fail("parse C buttons");
    }
    if (!portInputParseButtons("0x8000", &mask) || mask != A_BUTTON) {
        return fail("parse hex button mask");
    }
    if (!portInputParseButtons("0X0001", &mask) || mask != R_CBUTTONS) {
        return fail("parse uppercase hex button mask");
    }
    if (portInputParseButtons("", &mask)) return fail("accepted empty buttons");
    if (portInputParseButtons("A++B", &mask)) return fail("accepted empty component");
    if (portInputParseButtons("A+", &mask)) return fail("accepted trailing +");
    if (portInputParseButtons("NOPE", &mask)) return fail("accepted unknown button");
    if (portInputParseButtons("0x", &mask)) return fail("accepted empty hex");
    if (portInputParseButtons("0x10000", &mask)) return fail("accepted 17-bit mask");
    return 0;
}

static int test_vi_script(void) {
    if (!write_text(VIS_FILE,
                    "# existing demotest VI-duration format\n"
                    "3 A 0 80\n"
                    "1 -\n"
                    "2 B -40 20\n")) {
        return fail("write VI script");
    }
    if (!portInputLoadScript(VIS_FILE)) {
        return fail("load VI script");
    }
    if (!portInputScriptLoaded()) return fail("VI script not marked loaded");

    /* Frame 0 samples VI 1 (still the first 3-VI entry); frame 1 samples VI 3
     * (the neutral 1-VI entry); frame 2 samples VI 5 (the B entry); past the
     * 6-VI total the stream is neutral. */
    if (check_state_at(0, A_BUTTON, 0, 80, "VI frame 0 state")) return 1;
    if (check_state_at(1, 0, 0, 0, "VI frame 1 state")) return 1;
    if (check_state_at(2, B_BUTTON, -40, 20, "VI frame 2 state")) return 1;
    if (check_state_at(3, 0, 0, 0, "VI frame 3 past end")) return 1;
    if (check_state_at(1000, 0, 0, 0, "VI far past end")) return 1;

    {
        OSContPad pads[4];
        if (portInputRead(pads) != 0 || !pad_is(&pads[0], 0, 0, 0) ||
            !others_neutral(pads)) {
            return fail("initial snapshot not neutral");
        }
    }
    if (check_runtime_frame(A_BUTTON, 0, 80, "VI runtime frame 0")) return 1;
    if (check_runtime_frame(0, 0, 0, "VI runtime frame 1")) return 1;
    if (check_runtime_frame(B_BUTTON, -40, 20, "VI runtime frame 2")) return 1;
    if (check_runtime_frame(0, 0, 0, "VI runtime frame 3")) return 1;

    /* An odd-length VI entry: frame 0 samples VI 1, which belongs to the
     * second entry. */
    if (!write_text(ODD_FILE, "1 A\n1 B\n")) {
        return fail("write odd VI script");
    }
    if (!portInputLoadScript(ODD_FILE)) {
        return fail("load odd VI script");
    }
    if (check_state_at(0, B_BUTTON, 0, 0, "odd VI frame 0")) return 1;
    if (check_state_at(1, 0, 0, 0, "odd VI frame 1")) return 1;
    if (check_runtime_frame(B_BUTTON, 0, 0, "odd VI runtime frame 0")) return 1;
    if (check_runtime_frame(0, 0, 0, "odd VI runtime frame 1")) return 1;
    return 0;
}

static int test_frame_script(void) {
    if (!write_text(FRAMES_FILE,
                    "# glover-input: frames\n"
                    "2 A 10 -20\n"
                    "5 B\n")) {
        return fail("write frame script");
    }
    if (!portInputLoadScript(FRAMES_FILE)) {
        return fail("load frame script");
    }
    if (check_state_at(0, 0, 0, 0, "frame prefix 0")) return 1;
    if (check_state_at(1, 0, 0, 0, "frame prefix 1")) return 1;
    if (check_state_at(2, A_BUTTON, 10, -20, "frame 2 key")) return 1;
    if (check_state_at(4, A_BUTTON, 10, -20, "frame 4 held")) return 1;
    if (check_state_at(5, B_BUTTON, 0, 0, "frame 5 key")) return 1;
    if (check_state_at(100, B_BUTTON, 0, 0, "frame last holds")) return 1;

    if (check_runtime_frame(0, 0, 0, "frame runtime 0")) return 1;
    if (check_runtime_frame(0, 0, 0, "frame runtime 1")) return 1;
    if (check_runtime_frame(A_BUTTON, 10, -20, "frame runtime 2")) return 1;
    if (check_runtime_frame(A_BUTTON, 10, -20, "frame runtime 3")) return 1;
    if (check_runtime_frame(A_BUTTON, 10, -20, "frame runtime 4")) return 1;
    if (check_runtime_frame(B_BUTTON, 0, 0, "frame runtime 5")) return 1;
    if (check_runtime_frame(B_BUTTON, 0, 0, "frame runtime 6")) return 1;

    /* Header without colon and extension-based detection. */
    if (!write_text(EXT_FILE, "0 A\n2 -\n")) {
        return fail("write extension frame script");
    }
    if (!portInputLoadScript(EXT_FILE)) {
        return fail("load extension frame script");
    }
    if (check_state_at(0, A_BUTTON, 0, 0, "ext frame 0")) return 1;
    if (check_state_at(1, A_BUTTON, 0, 0, "ext frame 1")) return 1;
    if (check_state_at(2, 0, 0, 0, "ext frame 2")) return 1;

    if (!write_text(BAD_FILE, "# glover-input frames\n0 A\n")) {
        return fail("write colonless header script");
    }
    if (!portInputLoadScript(BAD_FILE)) {
        return fail("load colonless header script");
    }
    if (check_state_at(0, A_BUTTON, 0, 0, "colonless frame 0")) return 1;
    return 0;
}

static int test_reject_invalid(void) {
    static const struct {
        const char *name;
        const char *text;
    } cases[] = {
        { "zero VI duration", "0 A\n" },
        { "bad button", "10 NOPE\n" },
        { "stick high", "10 A 0 81\n" },
        { "stick low", "10 A -81 0\n" },
        { "three fields", "10 A 0\n" },
        { "too many fields", "10 A 0 0 extra\n" },
        { "frame decreasing", "# glover-input: frames\n3 A\n2 B\n" },
        { "frame duplicate", "# glover-input: frames\n3 A\n3 B\n" },
        { "bad directive", "# glover-input: bogus\n0 -\n" },
        { "directive after data", "# glover-input: frames\n0 A\n# glover-input: vis\n1 B\n" },
        { "negative frame", "# glover-input: frames\n-1 A\n" },
        { "u32 overflow", "4294967296 A\n" },
    };
    size_t i;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        if (!write_text(BAD_FILE, cases[i].text)) {
            return fail("write invalid script");
        }
        if (portInputLoadScript(BAD_FILE)) {
            fprintf(stderr, "input test: accepted invalid case '%s'\n", cases[i].name);
            return 1;
        }
        if (portInputLastError()[0] == '\0') {
            fprintf(stderr, "input test: missing error for '%s'\n", cases[i].name);
            return 1;
        }
    }

    /* Requested format conflicting with the file's directive is rejected. */
    if (!write_text(BAD_FILE, "# glover-input: frames\n0 -\n")) {
        return fail("write conflict script");
    }
    if (portInputLoadScriptEx(BAD_FILE, PORT_INPUT_FORMAT_VIS)) {
        return fail("accepted format conflict");
    }
    if (!portInputLoadScript("test-input-unit-missing.vis")) {
        /* expected failure */
    } else {
        return fail("loaded missing script");
    }
    if (portInputLastError()[0] == '\0') {
        return fail("missing script error text");
    }
    return 0;
}

int main(void) {
    (void)remove(VIS_FILE);
    (void)remove(ODD_FILE);
    (void)remove(FRAMES_FILE);
    (void)remove(EXT_FILE);
    (void)remove(BAD_FILE);
    (void)remove("test-input-unit-missing.vis");

    if (test_parse_buttons() != 0) return 1;
    if (test_vi_script() != 0) return 1;
    if (test_frame_script() != 0) return 1;
    if (test_reject_invalid() != 0) return 1;
    portInputShutdown();
    if (test_host_source() != 0) return 1;
    if (test_host_press_latch() != 0) return 1;

    portInputShutdown();
    portInputSetHostSource(NULL, NULL);
    if (portInputScriptLoaded()) return fail("shutdown left script loaded");
    {
        OSContPad pads[4];
        if (portInputScriptStateAtFrame(0, pads) != 1 ||
            !pad_is(&pads[0], 0, 0, 0) || !others_neutral(pads)) {
            return fail("state after shutdown not neutral");
        }
    }

    (void)remove(VIS_FILE);
    (void)remove(ODD_FILE);
    (void)remove(FRAMES_FILE);
    (void)remove(EXT_FILE);
    (void)remove(BAD_FILE);
    printf("input test: ok\n");
    return 0;
}
