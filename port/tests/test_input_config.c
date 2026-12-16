/*
 * Input config/binding parser unit test (ROM-free, SDL-free).
 */
#include "port_input_config.h"
#include "port_paths.h"
#include "port_save.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#include <stdlib.h>
#define SETENV(name, value) _putenv_s((name), (value))
#define TEST_SEP '\\'
#define rmdir _rmdir
#else
#include <unistd.h>
#define SETENV(name, value) setenv((name), (value), 1)
#define TEST_SEP '/'
#endif

#define CONFIG_TEST_FILE "test-input-config.ini"

static int fail(const char *msg) {
    fprintf(stderr, "input config test: FAIL: %s\n", msg);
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

static int write_bytes(const char *path, const void *data, size_t len) {
    FILE *f = fopen(path, "wb");
    if (f == NULL) {
        return 0;
    }
    if (fwrite(data, 1, len, f) != len) {
        fclose(f);
        return 0;
    }
    return fclose(f) == 0;
}

static int file_exists(const char *path) {
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        return 0;
    }
    fclose(f);
    return 1;
}

static int test_defaults(void) {
    PortInputConfig config;
    portInputConfigDefaults(&config);
    if (strcmp(config.key_binding[PORT_INPUT_ACTION_A], "X") != 0 ||
        strcmp(config.key_binding[PORT_INPUT_ACTION_B], "C") != 0 ||
        strcmp(config.key_binding[PORT_INPUT_ACTION_Z], "Left Shift") != 0 ||
        strcmp(config.key_binding[PORT_INPUT_ACTION_START], "Return") != 0 ||
        strcmp(config.key_binding[PORT_INPUT_ACTION_L], "Q") != 0 ||
        strcmp(config.key_binding[PORT_INPUT_ACTION_R], "E") != 0 ||
        strcmp(config.key_binding[PORT_INPUT_ACTION_DUP], "Up") != 0 ||
        strcmp(config.key_binding[PORT_INPUT_ACTION_CUP], "I") != 0 ||
        strcmp(config.key_binding[PORT_INPUT_ACTION_CDOWN], "K") != 0 ||
        strcmp(config.key_binding[PORT_INPUT_ACTION_CLEFT], "J") != 0 ||
        strcmp(config.key_binding[PORT_INPUT_ACTION_CRIGHT], "L") != 0 ||
        strcmp(config.key_binding[PORT_INPUT_ACTION_STICK_UP], "W") != 0 ||
        strcmp(config.key_binding[PORT_INPUT_ACTION_STICK_RIGHT], "D") != 0) {
        return fail("keyboard defaults");
    }
    if (strcmp(config.pad_binding[PORT_INPUT_ACTION_A], "SOUTH") != 0 ||
        strcmp(config.pad_binding[PORT_INPUT_ACTION_B], "EAST") != 0 ||
        strcmp(config.pad_binding[PORT_INPUT_ACTION_Z], "LEFT_TRIGGER") != 0 ||
        strcmp(config.pad_binding[PORT_INPUT_ACTION_START], "START") != 0 ||
        strcmp(config.pad_binding[PORT_INPUT_ACTION_L], "LEFT_SHOULDER") != 0 ||
        strcmp(config.pad_binding[PORT_INPUT_ACTION_R], "RIGHT_SHOULDER") != 0 ||
        strcmp(config.pad_binding[PORT_INPUT_ACTION_DUP], "DPAD_UP") != 0 ||
        /* The right stick drives the analog camera by default, so the
         * gamepad C buttons default to unbound. */
        strcmp(config.pad_binding[PORT_INPUT_ACTION_CUP], "NONE") != 0 ||
        strcmp(config.pad_binding[PORT_INPUT_ACTION_CLEFT], "NONE") != 0 ||
        config.debug_controls != 0 ||
        config.right_stick_camera != 1 ||
        config.right_stick_camera_invert_y != 0 ||
        config.right_stick_camera_invert_x != 0 ||
        config.stick_deadzone != PORT_DEADZONE_OFF ||
        config.move_sensitivity != PORT_MOVESENS_NORMAL ||
        config.fullscreen_borderless != 1 ||
        config.display_width != 0 ||
        config.display_height != 0 ||
        config.monitor != 0 ||
        config.vsync != 0 ||
        config.msaa != PORT_MSAA_OFF ||
        config.camera_fov != 0 ||
        config.master_volume != 100 ||
        config.interpolation != PORT_INTERP_OFF ||
        config.interpolation_hz != 144 ||
        config.texture_filter != PORT_TEXFILTER_TRILINEAR ||
        config.upscale_filter != PORT_UPSCALE_AUTO ||
        config.fullscreen != 0 ||
        config.widescreen != 0 ||
        config.render_resolution != PORT_RENDERRES_WINDOW ||
        config.camera_auto_turn != PORT_AUTOTURN_FULL ||
        config.camera_sensitivity != PORT_CAMSENS_NORMAL ||
        config.mute != 0) {
        return fail("gamepad defaults");
    }
    if (strcmp(portInputActionName(PORT_INPUT_ACTION_STICK_LEFT), "stick_left") != 0 ||
        strcmp(portInputActionName((PortInputAction)99), "") != 0) {
        return fail("action names");
    }
    return 0;
}

static int test_axis_calibration(void) {
    if (portInputAxisToStick(0) != 0 ||
        portInputAxisToStick(32767) != 80 ||
        portInputAxisToStick(-32768) != -80 ||
        portInputAxisToStick(16384) != 40 ||
        portInputAxisToStick(-16384) != -40 ||
        portInputAxisToStick(99999) != 80 ||
        portInputAxisToStick(-99999) != -80) {
        return fail("axis calibration");
    }
    return 0;
}

static int test_parse_and_load(void) {
    PortInputConfig config;
    const char *text =
        "; comment\r\n"
        "[other]\n"
        "key_a = Z\n"
        "unknown_key = whatever\n"
        "\n"
        "[input]\n"
        "key_a = Return\n"
        "key_z = \"Left Shift\"\n"
        "pad_b = WEST\n"
        "pad_stick_up = W\n"
        "debug_controls = yes\n";

    portInputConfigDefaults(&config);
    /* pad_stick_up must be rejected: stick directions have no pad key. */
    if (portInputConfigParse(&config, text, "test.ini")) {
        return fail("accepted pad_stick_up");
    }
    if (portInputConfigLastError()[0] == '\0') {
        return fail("missing parse error");
    }

    {
        const char *good =
            "; comment\r\n"
            "[other]\n"
            "key_a = Z\n"
            "unknown_key = whatever\n"
            "\n"
            "[input]\n"
            "key_a = Return\n"
            "key_z = \"Left Shift\"\n"
            "pad_b = WEST\n"
            "debug_controls = yes\n"
            "right_stick_camera = off\n"
            "right_stick_camera_invert_y = true\n"
            "right_stick_camera_invert_x = on\n"
            "stick_deadzone = medium\n"
            "move_sensitivity = high\n"
            "[enhancements]\n"
            "interpolation = 120\n"
            "texture_filter = nearest\n"
            "upscale_filter = crt\n"
            "fullscreen = yes\n"
            "fullscreen_borderless = off\n"
            "display_resolution = 1920x1080\n"
            "monitor = 2\n"
            "vsync = on\n"
            "msaa = 4x\n"
            "widescreen = on\n"
            "render_resolution = 2x\n"
            "camera_auto_turn = reduced\n"
            "camera_sensitivity = high\n"
            "camera_fov = 75\n"
            "master_volume = 60\n"
            "mute = on\n";
        portInputConfigDefaults(&config);
        if (!portInputConfigParse(&config, good, "test.ini")) {
            return fail("parse valid config");
        }
        if (strcmp(config.key_binding[PORT_INPUT_ACTION_A], "Return") != 0 ||
            strcmp(config.key_binding[PORT_INPUT_ACTION_Z], "Left Shift") != 0 ||
            strcmp(config.key_binding[PORT_INPUT_ACTION_B], "C") != 0 ||
            strcmp(config.pad_binding[PORT_INPUT_ACTION_B], "WEST") != 0 ||
            config.debug_controls != 1 ||
            config.right_stick_camera != 0 ||
            config.right_stick_camera_invert_y != 1 ||
            config.right_stick_camera_invert_x != 1 ||
            config.stick_deadzone != PORT_DEADZONE_MEDIUM ||
            config.move_sensitivity != PORT_MOVESENS_HIGH ||
            config.interpolation != PORT_INTERP_FIXED ||
            config.interpolation_hz != 120 ||
            config.texture_filter != PORT_TEXFILTER_NEAREST ||
            config.upscale_filter != PORT_UPSCALE_CRT ||
            config.fullscreen != 1 ||
            config.fullscreen_borderless != 0 ||
            config.display_width != 1920 ||
            config.display_height != 1080 ||
            config.monitor != 2 ||
            config.vsync != 1 ||
            config.msaa != PORT_MSAA_4X ||
            config.widescreen != 1 ||
            config.render_resolution != PORT_RENDERRES_2X ||
            config.camera_auto_turn != PORT_AUTOTURN_REDUCED ||
            config.camera_sensitivity != PORT_CAMSENS_HIGH ||
            config.camera_fov != 75 ||
            config.master_volume != 60 ||
            config.mute != 1) {
            return fail("parsed overrides");
        }
        /* Save round-trips bindings and both sections. */
        if (!portInputConfigSave(&config, CONFIG_TEST_FILE)) {
            return fail("save config");
        }
        {
            PortInputConfig reloaded;
            if (!portInputConfigLoad(&reloaded, CONFIG_TEST_FILE)) {
                return fail("reload saved config");
            }
            if (strcmp(reloaded.key_binding[PORT_INPUT_ACTION_A], "Return") != 0 ||
                strcmp(reloaded.pad_binding[PORT_INPUT_ACTION_B], "WEST") != 0 ||
                reloaded.right_stick_camera != 0 ||
                reloaded.right_stick_camera_invert_y != 1 ||
                reloaded.right_stick_camera_invert_x != 1 ||
                reloaded.stick_deadzone != PORT_DEADZONE_MEDIUM ||
                reloaded.move_sensitivity != PORT_MOVESENS_HIGH ||
                reloaded.interpolation != PORT_INTERP_FIXED ||
                reloaded.interpolation_hz != 120 ||
                reloaded.texture_filter != PORT_TEXFILTER_NEAREST ||
                reloaded.upscale_filter != PORT_UPSCALE_CRT ||
                reloaded.fullscreen != 1 ||
                reloaded.fullscreen_borderless != 0 ||
                reloaded.display_width != 1920 ||
                reloaded.display_height != 1080 ||
                reloaded.monitor != 2 ||
                reloaded.vsync != 1 ||
                reloaded.msaa != PORT_MSAA_4X ||
                reloaded.widescreen != 1 ||
                reloaded.render_resolution != PORT_RENDERRES_2X ||
                reloaded.camera_auto_turn != PORT_AUTOTURN_REDUCED ||
                reloaded.camera_sensitivity != PORT_CAMSENS_HIGH ||
                reloaded.camera_fov != 75 ||
                reloaded.master_volume != 60 ||
                reloaded.mute != 1) {
                return fail("saved config values");
            }
        }
    }

    if (!write_text(CONFIG_TEST_FILE,
                    "[input]\n"
                    "key_b = V\n"
                    "pad_a = NORTH\n"
                    "debug_controls = false\n")) {
        return fail("write config file");
    }
    if (!portInputConfigLoad(&config, CONFIG_TEST_FILE)) {
        return fail("load config file");
    }
    if (strcmp(config.key_binding[PORT_INPUT_ACTION_A], "X") != 0 ||
        strcmp(config.key_binding[PORT_INPUT_ACTION_B], "V") != 0 ||
        strcmp(config.pad_binding[PORT_INPUT_ACTION_A], "NORTH") != 0 ||
        config.debug_controls != 0) {
        return fail("file overrides/defaults");
    }
    if (strcmp(portInputConfigPath(), CONFIG_TEST_FILE) != 0) {
        return fail("config path tracking");
    }
    (void)remove(CONFIG_TEST_FILE);

    /* Missing file leaves defaults and is not an error. */
    if (!portInputConfigLoad(&config, "test-input-config-missing.ini")) {
        return fail("missing config rejected");
    }
    if (strcmp(config.key_binding[PORT_INPUT_ACTION_A], "X") != 0) {
        return fail("missing config did not restore defaults");
    }

    /* $GLOVER_CONFIG selects the default path. */
    if (!write_text(CONFIG_TEST_FILE, "[input]\nkey_r = F\n")) {
        return fail("rewrite config file");
    }
    (void)SETENV("GLOVER_CONFIG", CONFIG_TEST_FILE);
    if (!portInputConfigLoad(&config, NULL)) {
        return fail("load via GLOVER_CONFIG");
    }
    if (strcmp(portInputConfigPath(), CONFIG_TEST_FILE) != 0 ||
        strcmp(config.key_binding[PORT_INPUT_ACTION_R], "F") != 0) {
        return fail("GLOVER_CONFIG override");
    }
    (void)SETENV("GLOVER_CONFIG", "");
    (void)remove(CONFIG_TEST_FILE);
    return 0;
}

static int test_parse_errors(void) {
    static const char *const cases[] = {
        "[input\n",
        "[]\n",
        "[input]\nkey_a\n",
        "[input]\n= X\n",
        "[input]\nkey_a =\n",
        "[input]\nkey_a = \"X\n",
        "[input]\nkey_nope = X\n",
        "[input]\npad_stick_up = W\n",
        "[input]\ndebug_controls = maybe\n",
        "[input]\nright_stick_camera = perhaps\n",
        "[enhancements]\ninterpolation = sometime\n",
        "[enhancements]\ninterpolation_hz = 0\n",
        "[enhancements]\ntexture_filter = fuzzy\n",
        "[enhancements]\ncamera_auto_turn = sometimes\n",
        "[enhancements]\nrender_resolution = 16x\n",
        "[enhancements]\nupscale_filter = smeared\n",
        "[enhancements]\nstick_deadzone = huge\n",
        "[enhancements]\nmove_sensitivity = turbo\n",
        "[enhancements]\nmsaa = 16x\n",
        "[enhancements]\ncamera_fov = 200\n",
        "[enhancements]\nmaster_volume = 101\n",
        "[enhancements]\ndisplay_resolution = huge\n",
        "[enhancements]\nmonitor = -1\n",
        "[enhancements]\nwarp_drive = on\n",
        "[input]\nkey_a = 1234567890123456789012345678901234567890\n"
    };
    PortInputConfig config;
    size_t i;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        portInputConfigDefaults(&config);
        if (portInputConfigParse(&config, cases[i], "bad.ini")) {
            fprintf(stderr, "input config test: accepted invalid case %lu\n",
                    (unsigned long)i);
            return 1;
        }
        if (portInputConfigLastError()[0] == '\0') {
            fprintf(stderr, "input config test: missing error for case %lu\n",
                    (unsigned long)i);
            return 1;
        }
    }
    return 0;
}

static int test_binding_swap(void) {
    PortInputConfig config;
    portInputConfigDefaults(&config);
    /* Rebinding A to C's key swaps B onto A's old key (X). */
    if (!portInputConfigSetBinding(&config, 0, PORT_INPUT_ACTION_A, "C")) {
        return fail("set binding A=C");
    }
    if (strcmp(config.key_binding[PORT_INPUT_ACTION_A], "C") != 0 ||
        strcmp(config.key_binding[PORT_INPUT_ACTION_B], "X") != 0) {
        return fail("binding swap did not swap conflict");
    }
    if (!portInputConfigSetBinding(&config, 0, PORT_INPUT_ACTION_A, "NONE") ||
        strcmp(config.key_binding[PORT_INPUT_ACTION_A], "NONE") != 0) {
        return fail("binding clear to NONE");
    }
    /* Clearing a gamepad binding must not swap with another action's NONE. */
    if (!portInputConfigSetBinding(&config, 1, PORT_INPUT_ACTION_A, "NONE") ||
        strcmp(config.pad_binding[PORT_INPUT_ACTION_A], "NONE") != 0 ||
        strcmp(config.pad_binding[PORT_INPUT_ACTION_CUP], "NONE") != 0) {
        return fail("pad binding clear to NONE");
    }
    /* Restore the pad default for the swap check below. */
    portInputConfigDefaults(&config);
    /* Gamepad swaps use the pad table, not the keyboard table. */
    if (!portInputConfigSetBinding(&config, 1, PORT_INPUT_ACTION_A, "EAST") ||
        strcmp(config.pad_binding[PORT_INPUT_ACTION_A], "EAST") != 0 ||
        strcmp(config.pad_binding[PORT_INPUT_ACTION_B], "SOUTH") != 0 ||
        strcmp(config.key_binding[PORT_INPUT_ACTION_A], "X") != 0) {
        return fail("pad binding swap");
    }
    /* Pad stick directions are not valid gamepad binding actions. */
    if (portInputConfigSetBinding(&config, 1, PORT_INPUT_ACTION_STICK_UP, "SOUTH")) {
        return fail("accepted pad binding for stick direction");
    }
    if (portInputConfigSetBinding(&config, 0, PORT_INPUT_ACTION_A, "")) {
        return fail("accepted empty binding");
    }
    return 0;
}

static int test_parse_transactional(void) {
    PortInputConfig config;
    const char *bad =
        "[input]\n"
        "key_a = Z\n"
        "[enhancements]\n"
        "interpolation = sometimes\n";

    portInputConfigDefaults(&config);
    if (!portInputConfigParse(&config, "[input]\nkey_a = Q\n", "ok.ini")) {
        return fail("parse baseline before transactional test");
    }
    if (portInputConfigParse(&config, bad, "bad.ini")) {
        return fail("accepted invalid config in transactional test");
    }
    /* The valid first line must not have been applied on failure. */
    if (strcmp(config.key_binding[PORT_INPUT_ACTION_A], "Q") != 0 ||
        config.interpolation != PORT_INTERP_OFF) {
        return fail("failed parse left partial changes");
    }
    return 0;
}

#define RECOVER_TEST_FILE "test-input-config-recover.ini"
#define RECOVER_TEST_BACKUP RECOVER_TEST_FILE ".bad"
#define RECOVER_TEST_BACKUP1 RECOVER_TEST_FILE ".bad.1"
#define RECOVER_TEST_TMP RECOVER_TEST_FILE ".tmp"

static int test_recovery(void) {
    PortInputConfig config;
    const char *bad = "[enhancements]\ninterpolation = sometimes\n";

    (void)remove(RECOVER_TEST_FILE);
    (void)remove(RECOVER_TEST_TMP);
    (void)remove(RECOVER_TEST_BACKUP);
    (void)remove(RECOVER_TEST_BACKUP1);

    /* Strict load reports the exact line and leaves defaults in memory. */
    if (!write_text(RECOVER_TEST_FILE, bad)) {
        return fail("write corrupt config");
    }
    if (portInputConfigLoad(&config, RECOVER_TEST_FILE)) {
        return fail("strict load accepted corrupt config");
    }
    if (strstr(portInputConfigLastError(), ":2:") == NULL ||
        strstr(portInputConfigLastError(), "interpolation") == NULL ||
        config.interpolation != PORT_INTERP_OFF) {
        return fail("strict corrupt load diagnostics/defaults");
    }
    /* Recovery moves the bad file aside and returns defaults; saving later
     * writes a fresh valid config at the original path. */
    if (portInputConfigLoadRecover(&config, RECOVER_TEST_FILE) !=
        PORT_CONFIG_RECOVERED) {
        return fail("recover corrupt config");
    }
    if (strcmp(portInputConfigLastBackup(), RECOVER_TEST_BACKUP) != 0 ||
        strcmp(portInputConfigPath(), RECOVER_TEST_FILE) != 0 ||
        file_exists(RECOVER_TEST_FILE) ||
        !file_exists(RECOVER_TEST_BACKUP) ||
        config.interpolation != PORT_INTERP_OFF) {
        return fail("corrupt config backup/path state");
    }
    if (portInputConfigLastError()[0] == '\0') {
        return fail("missing warning text after recovery");
    }
    config.interpolation = PORT_INTERP_FIXED;
    config.interpolation_hz = 120;
    if (!portInputConfigSave(&config, NULL)) {
        return fail("save after recovery");
    }
    {
        PortInputConfig reloaded;
        if (!portInputConfigLoad(&reloaded, RECOVER_TEST_FILE) ||
            reloaded.interpolation != PORT_INTERP_FIXED ||
            reloaded.interpolation_hz != 120) {
            return fail("reload saved config after recovery");
        }
    }

    /* A second bad file gets the next free backup suffix instead of
     * overwriting the earlier backup. */
    if (!write_text(RECOVER_TEST_FILE, bad)) {
        return fail("write second corrupt config");
    }
    if (portInputConfigLoadRecover(&config, RECOVER_TEST_FILE) !=
            PORT_CONFIG_RECOVERED ||
        strcmp(portInputConfigLastBackup(), RECOVER_TEST_BACKUP1) != 0 ||
        !file_exists(RECOVER_TEST_BACKUP)) {
        return fail("second corrupt config backup suffix");
    }
    (void)remove(RECOVER_TEST_FILE);
    (void)remove(RECOVER_TEST_TMP);
    (void)remove(RECOVER_TEST_BACKUP);
    (void)remove(RECOVER_TEST_BACKUP1);

    /* Binary data with an embedded NUL is rejected instead of being
     * silently truncated at the NUL and accepted. */
    {
        static const char binary[] =
            "[input]\nkey_a = F\n\0[enhancements]\ninterpolation = off\n";
        if (!write_bytes(RECOVER_TEST_FILE, binary, sizeof(binary) - 1u)) {
            return fail("write binary config");
        }
    }
    if (portInputConfigLoad(&config, RECOVER_TEST_FILE) ||
        strstr(portInputConfigLastError(), "binary") == NULL) {
        return fail("binary config not rejected");
    }
    if (portInputConfigLoadRecover(&config, RECOVER_TEST_FILE) !=
            PORT_CONFIG_RECOVERED ||
        strcmp(config.key_binding[PORT_INPUT_ACTION_A], "X") != 0) {
        return fail("binary config recovery");
    }
    (void)remove(RECOVER_TEST_FILE);
    (void)remove(RECOVER_TEST_TMP);
    (void)remove(RECOVER_TEST_BACKUP);
    (void)remove(RECOVER_TEST_BACKUP1);

    /* Save sanitises out-of-range enum/rate values from in-memory config. */
    portInputConfigDefaults(&config);
    config.interpolation = 99;
    config.interpolation_hz = 0;
    config.texture_filter = 99;
    if (!portInputConfigSave(&config, RECOVER_TEST_FILE)) {
        return fail("save sanitised config");
    }
    {
        PortInputConfig reloaded;
        if (!portInputConfigLoad(&reloaded, RECOVER_TEST_FILE) ||
            reloaded.interpolation != PORT_INTERP_OFF ||
            reloaded.interpolation_hz != 144 ||
            reloaded.texture_filter != PORT_TEXFILTER_TRILINEAR) {
            return fail("saved config did not sanitise out-of-range values");
        }
    }
    (void)remove(RECOVER_TEST_FILE);
    return 0;
}

#define SAVE_CONFIG_DIR "test-input-config-beside-save"
#define SAVE_CONFIG_SELECTED_DIR "test-input-config-save-dir-flag"
#define LEGACY_DATA_DIR "test-input-config-legacy-data"

static int test_default_path_beside_save(void) {
    PortInputConfig config;
    char expected[256];
    char env_dir[256];
    FILE *f;

    /* A missing standard config keeps defaults and resolves beside the
     * save directory from $GLOVER_SAVE_DIR. */
    (void)SETENV("GLOVER_CONFIG", "");
    (void)SETENV("GLOVER_SAVE_DIR", SAVE_CONFIG_DIR);
    (void)remove(SAVE_CONFIG_DIR "/config.ini");
    (void)remove(SAVE_CONFIG_DIR "/config.ini.tmp");
    (void)rmdir(SAVE_CONFIG_DIR);
    if (!portInputConfigLoad(&config, NULL)) {
        return fail("load default beside save dir");
    }
    snprintf(expected, sizeof(expected), "%s%cconfig.ini", SAVE_CONFIG_DIR,
             TEST_SEP);
    if (strcmp(portInputConfigPath(), expected) != 0) {
        return fail("default config path not beside GLOVER_SAVE_DIR");
    }
    /* Saving writes the standard file next to where glover.sav lives. */
    config.interpolation = PORT_INTERP_FIXED;
    config.interpolation_hz = 120;
    if (!portInputConfigSave(&config, NULL)) {
        return fail("save default beside save dir");
    }
    f = fopen(expected, "rb");
    if (f == NULL) {
        return fail("default config file not created in save dir");
    }
    fclose(f);

    /* --save-dir (portSaveSetDirectory) carries the config along too. */
    (void)SETENV("GLOVER_SAVE_DIR", "");
    (void)remove(SAVE_CONFIG_SELECTED_DIR "/config.ini");
    (void)remove(SAVE_CONFIG_SELECTED_DIR "/config.ini.tmp");
    (void)rmdir(SAVE_CONFIG_SELECTED_DIR);
    if (!portSaveSetDirectory(SAVE_CONFIG_SELECTED_DIR)) {
        return fail("set save directory");
    }
    if (!portInputConfigLoad(&config, NULL)) {
        return fail("load default beside selected save dir");
    }
    snprintf(expected, sizeof(expected), "%s%cconfig.ini",
             SAVE_CONFIG_SELECTED_DIR, TEST_SEP);
    if (strcmp(portInputConfigPath(), expected) != 0) {
        return fail("default config path not beside --save-dir");
    }
    (void)portSaveSetDirectory(NULL);

    /* $GLOVER_CONFIG still wins over the save-adjacent default. */
    (void)SETENV("GLOVER_SAVE_DIR", SAVE_CONFIG_DIR);
    (void)SETENV("GLOVER_CONFIG", CONFIG_TEST_FILE);
    if (!portInputConfigLoad(&config, NULL)) {
        return fail("load explicit GLOVER_CONFIG over save dir");
    }
    if (strcmp(portInputConfigPath(), CONFIG_TEST_FILE) != 0) {
        return fail("GLOVER_CONFIG did not win over save dir");
    }
    (void)SETENV("GLOVER_CONFIG", "");
    (void)SETENV("GLOVER_SAVE_DIR", "");
    snprintf(env_dir, sizeof(env_dir), "%s%cconfig.ini", SAVE_CONFIG_DIR,
             TEST_SEP);
    (void)remove(env_dir);
    (void)remove(SAVE_CONFIG_DIR "/config.ini.tmp");
    (void)rmdir(SAVE_CONFIG_DIR);
    (void)remove(SAVE_CONFIG_SELECTED_DIR "/config.ini");
    (void)remove(SAVE_CONFIG_SELECTED_DIR "/config.ini.tmp");
    (void)rmdir(SAVE_CONFIG_SELECTED_DIR);
    return 0;
}

static int test_legacy_config_migration(void) {
    PortInputConfig config;
    char legacy_path[256];
    char standard_path[256];
    char standard_tmp[300];
    char saves_dir[256];
    FILE *f;

    snprintf(saves_dir, sizeof(saves_dir), "%s%csaves", LEGACY_DATA_DIR,
             TEST_SEP);
    snprintf(legacy_path, sizeof(legacy_path), "%s%cconfig.ini",
             LEGACY_DATA_DIR, TEST_SEP);
    snprintf(standard_path, sizeof(standard_path), "%s%cconfig.ini",
             saves_dir, TEST_SEP);
    snprintf(standard_tmp, sizeof(standard_tmp), "%s.tmp", standard_path);
    (void)remove(standard_path);
    (void)remove(legacy_path);
    (void)rmdir(saves_dir);
    (void)rmdir(LEGACY_DATA_DIR);
    if (!portPathsSetUserDataDir(LEGACY_DATA_DIR) ||
        !portPathsEnsureDir(LEGACY_DATA_DIR) ||
        !write_text(legacy_path, "[input]\nkey_r = F\n")) {
        return fail("prepare legacy config");
    }
    (void)SETENV("GLOVER_CONFIG", "");
    (void)SETENV("GLOVER_SAVE_DIR", "");
    (void)portSaveSetDirectory(NULL);
    if (!portInputConfigLoad(&config, NULL)) {
        portPathsSetUserDataDir(NULL);
        return fail("load legacy config fallback");
    }
    if (strcmp(config.key_binding[PORT_INPUT_ACTION_R], "F") != 0 ||
        strcmp(portInputConfigPath(), standard_path) != 0) {
        portPathsSetUserDataDir(NULL);
        return fail("legacy config values/path");
    }
    /* The legacy file was copied to the standard location beside the save. */
    f = fopen(standard_path, "rb");
    if (f == NULL) {
        portPathsSetUserDataDir(NULL);
        return fail("legacy config not copied beside save");
    }
    fclose(f);
    (void)remove(standard_path);
    (void)remove(standard_tmp);
    (void)remove(legacy_path);
    (void)rmdir(saves_dir);
    (void)rmdir(LEGACY_DATA_DIR);
    (void)portPathsSetUserDataDir(NULL);
    return 0;
}

int main(void) {
    (void)remove(CONFIG_TEST_FILE);
    if (test_defaults() != 0) return 1;
    if (test_axis_calibration() != 0) return 1;
    if (test_parse_and_load() != 0) return 1;
    if (test_parse_errors() != 0) return 1;
    if (test_binding_swap() != 0) return 1;
    if (test_parse_transactional() != 0) return 1;
    if (test_recovery() != 0) return 1;
    if (test_default_path_beside_save() != 0) return 1;
    if (test_legacy_config_migration() != 0) return 1;
    (void)remove(CONFIG_TEST_FILE);
    printf("input config test: ok\n");
    return 0;
}
