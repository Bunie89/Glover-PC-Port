/*
 * Host debug log / PC file-server / user-data path unit test (ROM-free).
 */
#include "port_debug.h"
#include "port_paths.h"

#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#define rmdir _rmdir
#else
#include <unistd.h>
#endif

#define TEST_ROOT  "test-debug-unit"
#define TEST_LOG   "test-debug-unit/debug/glover.log"
#define TEST_MOO   "test-debug-unit/debug/test_level.moo"
#define TEST_EVIL  "test-debug-unit/debug/evil.moo"

static int fail(const char *msg) {
    fprintf(stderr, "debug test: FAIL: %s\n", msg);
    return 1;
}

static int read_file(const char *path, char *buf, size_t cap, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    size_t got;
    if (f == NULL) {
        return 0;
    }
    got = fread(buf, 1, cap - 1u, f);
    fclose(f);
    buf[got] = '\0';
    if (out_len != NULL) {
        *out_len = got;
    }
    return 1;
}

static int file_exists(const char *path) {
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        return 0;
    }
    fclose(f);
    return 1;
}

static void cleanup(void) {
    (void)remove(TEST_LOG);
    (void)remove(TEST_MOO);
    (void)remove(TEST_EVIL);
    (void)remove(TEST_ROOT "/evil.moo");
    (void)rmdir(TEST_ROOT "/debug");
    (void)rmdir(TEST_ROOT);
}

static int test_paths(void) {
    char out[1024];

    if (!portPathsSetUserDataDir(TEST_ROOT)) return fail("set data dir");
    if (!portPathsUserDataDir(out, sizeof(out)) ||
        strcmp(out, TEST_ROOT) != 0) {
        return fail("user data dir override");
    }
    if (!portPathsEnsureSubdir("debug", out, sizeof(out))) {
        return fail("ensure debug subdir");
    }
    if (strstr(out, TEST_ROOT) == NULL || strstr(out, "debug") == NULL) {
        return fail("debug subdir path");
    }
    return 0;
}

static int test_log(void) {
    char buf[256];
    size_t len = 0;

    if (!portDebugInit(NULL)) return fail("debug init");
    if (strstr(portDebugLogPath(), "glover.log") == NULL) {
        return fail("debug log path");
    }
    portDebugPrint("alpha\n");
    portDebugPrint("beta\n");
    portDebugShutdown();
    if (!read_file(TEST_LOG, buf, sizeof(buf), &len) ||
        len != 11u || strcmp(buf, "alpha\nbeta\n") != 0) {
        return fail("log contents");
    }
    if (!portDebugInit(NULL)) return fail("debug re-init");
    portDebugPrint("gamma\n");
    portDebugShutdown();
    if (!read_file(TEST_LOG, buf, sizeof(buf), &len) ||
        len != 17u || strcmp(buf, "alpha\nbeta\ngamma\n") != 0) {
        return fail("log append");
    }
    return 0;
}

static int test_pc_files(void) {
    static const u8 payload[5] = { 1, 2, 3, 4, 5 };
    static const u8 evil[2] = { 'E', 'V' };
    u8 buf[32];
    char text[64];
    size_t len = 0;
    s32 fd;

    if (!portDebugInit(NULL)) return fail("debug init for PC files");
    fd = portPcOpen("c:\\n64\\oddballs\\incbins\\records\\test_level.moo", 0);
    if (fd < 0) return fail("PCopen write legacy path");
    if (portPcWrite(fd, payload, sizeof(payload)) != (s32)sizeof(payload)) {
        return fail("PCwrite payload");
    }
    if (portPcClose(fd) != 0) return fail("PCclose write");
    if (!read_file(TEST_MOO, text, sizeof(text), &len) ||
        len != sizeof(payload) || memcmp(text, payload, sizeof(payload)) != 0) {
        return fail("legacy path basename contents");
    }

    fd = portPcOpen("c:/n64/other/test_level.moo", 1);
    if (fd < 0) return fail("PCopen read");
    memset(buf, 0, sizeof(buf));
    if (portPcRead(fd, buf, sizeof(buf)) != (s32)sizeof(payload) ||
        memcmp(buf, payload, sizeof(payload)) != 0) {
        return fail("PCread payload");
    }
    if (portPcRead(fd, buf, sizeof(buf)) != 0) {
        return fail("PCread EOF");
    }
    if (portPcClose(fd) != 0) return fail("PCclose read");

    fd = portPcOpen("c:\\n64\\..\\evil.moo", 0);
    if (fd < 0) return fail("PCopen sanitized basename");
    if (portPcWrite(fd, evil, sizeof(evil)) != (s32)sizeof(evil)) {
        return fail("PCwrite evil");
    }
    if (portPcClose(fd) != 0) return fail("PCclose evil");
    if (!file_exists(TEST_EVIL)) return fail("sanitized file missing");
    if (file_exists(TEST_ROOT "/evil.moo")) return fail("path escaped debug dir");

    if (portPcOpen(NULL, 0) >= 0) return fail("PCopen NULL accepted");
    if (portPcOpen("", 0) >= 0) return fail("PCopen empty accepted");
    if (portPcOpen("c:\\n64\\records\\.", 0) >= 0) {
        return fail("PCopen dot accepted");
    }
    if (portPcClose(-1) >= 0) return fail("PCclose invalid fd accepted");
    if (portPcWrite(-1, payload, 1) >= 0) return fail("PCwrite invalid fd accepted");
    if (portPcRead(-1, buf, 1) >= 0) return fail("PCread invalid fd accepted");
    if (portPcWrite(fd, payload, 1) >= 0) {
        return fail("PCwrite closed fd accepted");
    }
    portPcShutdownAll();
    portDebugShutdown();
    return 0;
}

int main(void) {
    cleanup();
    if (test_paths() != 0) return 1;
    if (test_log() != 0) return 1;
    if (test_pc_files() != 0) return 1;
    portDebugShutdown();
    (void)portPathsSetUserDataDir(NULL);
    cleanup();
    printf("debug test: ok\n");
    return 0;
}
