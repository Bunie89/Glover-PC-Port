/*
 * Host EEPROM save backend unit test (ROM-free).
 */
#include "port_save.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#define rmdir _rmdir
#else
#include <unistd.h>
#endif

#define TEST_DIR "test-save-unit"

static int fail(const char *msg) {
    fprintf(stderr, "save test: FAIL: %s\n", msg);
    return 1;
}

static int read_and_check_zero(void) {
    u8 buf[PORT_SAVE_EEPROM_SIZE];
    u32 i;
    if (portSaveRead(0, buf, (u32)sizeof(buf)) != 0) return 0;
    for (i = 0; i < (u32)sizeof(buf); i++) {
        if (buf[i] != 0) return 0;
    }
    return 1;
}

int main(void) {
    u8 pattern[PORT_SAVE_EEPROM_SIZE];
    u8 buf[PORT_SAVE_EEPROM_SIZE];
    u8 header[16];
    u8 marker[8] = {0x47, 0x56, 0x52, 0x38, 1, 2, 3, 4};
    FILE *f;
    u32 i;

    (void)remove(TEST_DIR "/glover.sav");
    (void)remove(TEST_DIR "/glover.sav.tmp");
    (void)remove(TEST_DIR "/glover.sav.bak");
    (void)remove(TEST_DIR "/glover.sav.bak.tmp");
    (void)rmdir(TEST_DIR);

    if (!portSaveSetDirectory(TEST_DIR)) return fail("set directory");
    if (!portSaveInit()) return fail("init");
    if (!read_and_check_zero()) return fail("fresh image is not zero");
    if (portSaveRead(PORT_SAVE_EEPROM_SIZE - 1u, buf, 2) == 0) {
        return fail("out-of-range read accepted");
    }
    if (portSaveWrite(PORT_SAVE_EEPROM_SIZE - 1u, marker, 2) == 0) {
        return fail("out-of-range write accepted");
    }
    if (portSaveWrite(0x20, marker, 8) != 0) return fail("write marker");

    for (i = 0; i < PORT_SAVE_EEPROM_SIZE; i++) {
        pattern[i] = (u8)((i * 37u + 11u) & 0xFFu);
    }
    if (portSaveWrite(0, pattern, PORT_SAVE_EEPROM_SIZE) != 0) {
        return fail("write full image");
    }
    if (portSaveRead(0, buf, PORT_SAVE_EEPROM_SIZE) != 0 ||
        memcmp(buf, pattern, sizeof(pattern)) != 0) {
        return fail("readback mismatch");
    }

    f = fopen(TEST_DIR "/glover.sav", "rb");
    if (f == NULL) return fail("save file missing");
    if (fread(header, 1, sizeof(header), f) != sizeof(header)) {
        fclose(f);
        return fail("short header read");
    }
    fclose(f);
    if (memcmp(header, "GVR8", 4) != 0 ||
        header[4] != PORT_SAVE_VERSION || header[5] != 0 ||
        header[6] != 0 || header[7] != 0 ||
        header[8] != 0 || header[9] != 16 || header[10] != 0 || header[11] != 0 ||
        header[12] != (u8)(portSaveCrc32(header, 12) & 0xFFu)) {
        return fail("container header");
    }

    portSaveShutdown();
    if (!portSaveInit()) return fail("re-init");
    if (portSaveRead(0, buf, PORT_SAVE_EEPROM_SIZE) != 0 ||
        memcmp(buf, pattern, sizeof(pattern)) != 0) {
        return fail("persistence across re-init");
    }
    portSaveShutdown();

    /* The re-init above refreshed glover.sav.bak with the valid image.
     * Flip the header CRC in the live save; it must recover the backup
     * rather than silently starting from zeroes. */
    f = fopen(TEST_DIR "/glover.sav", "r+b");
    if (f == NULL) return fail("reopen for corruption");
    if (fseek(f, 12, SEEK_SET) != 0) {
        fclose(f);
        return fail("seek");
    }
    header[0] ^= 0xFFu;
    if (fwrite(header, 1, 1, f) != 1) {
        fclose(f);
        return fail("corrupt header");
    }
    fclose(f);

    portSaveShutdown();
    if (!portSaveInit()) return fail("init after corruption");
    if (portSaveRead(0, buf, PORT_SAVE_EEPROM_SIZE) != 0 ||
        memcmp(buf, pattern, sizeof(pattern)) != 0) {
        return fail("corrupt save did not recover the backup");
    }
    portSaveShutdown();

    /* Missing live save with a valid backup recovers too. */
    if (remove(TEST_DIR "/glover.sav") != 0) {
        return fail("remove live save for missing-backup test");
    }
    if (!portSaveInit()) return fail("init after missing save");
    if (portSaveRead(0, buf, PORT_SAVE_EEPROM_SIZE) != 0 ||
        memcmp(buf, pattern, sizeof(pattern)) != 0) {
        return fail("missing save did not recover the backup");
    }
    portSaveShutdown();

    /* With neither a valid live save nor a valid backup, the image starts
     * zeroed (fresh cartridge). */
    (void)remove(TEST_DIR "/glover.sav");
    (void)remove(TEST_DIR "/glover.sav.bak");
    if (!portSaveInit()) return fail("init with no save/backup");
    if (!read_and_check_zero()) return fail("no-save image is not zero");
    portSaveShutdown();

    (void)remove(TEST_DIR "/glover.sav");
    (void)remove(TEST_DIR "/glover.sav.tmp");
    (void)remove(TEST_DIR "/glover.sav.bak");
    (void)remove(TEST_DIR "/glover.sav.bak.tmp");
    (void)rmdir(TEST_DIR);
    printf("save test: ok\n");
    return 0;
}
