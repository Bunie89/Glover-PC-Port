/*
 * Host EEPROM save backend.
 *
 * The game addresses a 4 KiB EEPROM through osEepromLongRead/Write.  This
 * module keeps that raw image in memory and persists it as a small versioned
 * container:
 *
 *   offset  size  field
 *   0x00    4     magic "GVR8"
 *   0x04    4     version (LE u32, currently 1)
 *   0x08    4     payload length (LE u32, 4096)
 *   0x0C    4     CRC-32 (IEEE) of bytes 0x00..0x0B (LE u32)
 *   0x10    4096  raw EEPROM image in host byte order
 *
 * A missing, truncated or invalid file starts as a zeroed image, which is how
 * the game sees a fresh cartridge: it fails the GVR8 signature check and
 * writes its default tables, creating/repairing the file through the normal
 * path.  Writes are synchronous in memory and flushed by temp-file + rename.
 */
#include "common.h"
#include "port_save.h"
#include "port_paths.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#else
#include <sys/stat.h>
#include <sys/types.h>
#endif

#define SAVE_HEADER_SIZE 16u
#define SAVE_FILE_NAME   "glover.sav"

static u8   sImage[PORT_SAVE_EEPROM_SIZE];
static char sDir[1024];
static char sPath[1200];
static int  sReady;
static int  sHaveDirectoryOverride;
static int  sWriteWarned;

static void save_le32_write(u8 *p, u32 v) {
    p[0] = (u8)(v & 0xFFu);
    p[1] = (u8)((v >> 8) & 0xFFu);
    p[2] = (u8)((v >> 16) & 0xFFu);
    p[3] = (u8)((v >> 24) & 0xFFu);
}

static u32 save_le32_read(const u8 *p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

u32 portSaveCrc32(const void *data, u32 len) {
    const u8 *p = (const u8 *)data;
    u32 crc = 0xFFFFFFFFu;
    u32 i;
    int bit;

    for (i = 0; i < len; i++) {
        crc ^= (u32)p[i];
        for (bit = 0; bit < 8; bit++) {
            if (crc & 1u) {
                crc = (crc >> 1) ^ 0xEDB88320u;
            } else {
                crc >>= 1;
            }
        }
    }
    return ~crc;
}

static int save_mkdir_one(const char *path) {
#ifdef _WIN32
    if (_mkdir(path) == 0) {
        return 1;
    }
#else
    if (mkdir(path, 0700) == 0) {
        return 1;
    }
#endif
    return errno == EEXIST;
}

static int save_mkdir_p(const char *dir) {
    char buf[1024];
    size_t len;
    size_t i;

    if (dir == NULL || dir[0] == '\0') {
        return 0;
    }
    len = strlen(dir);
    if (len >= sizeof(buf)) {
        return 0;
    }
    memcpy(buf, dir, len + 1u);

    /* Strip trailing separators while keeping a root drive/volume intact. */
    while (len > 1u && (buf[len - 1u] == '/' || buf[len - 1u] == '\\')) {
        if (len == 3u && buf[1] == ':') {
            break;
        }
        buf[--len] = '\0';
    }

    for (i = 1u; i < len; i++) {
        if (buf[i] == '/' || buf[i] == '\\') {
            char saved = buf[i];
            /* Skip root slash and drive prefix like C:\ */
            if (i == 1u && buf[0] == '\\') {
                continue;
            }
            if (i == 2u && buf[1] == ':') {
                continue;
            }
            buf[i] = '\0';
            if (!save_mkdir_one(buf)) {
                return 0;
            }
            buf[i] = saved;
        }
    }
    return save_mkdir_one(buf);
}

int portSaveResolveDirectory(char *out, size_t cap) {
    const char *base;
    char data_dir[1024];
    int written;

    if (out == NULL || cap == 0) {
        return 0;
    }
    if (sHaveDirectoryOverride) {
        if (strlen(sDir) + 1u > cap) return 0;
        strcpy(out, sDir);
        return 1;
    }
    base = getenv("GLOVER_SAVE_DIR");
    if (base != NULL && base[0] != '\0') {
        if (strlen(base) + 1u > cap) return 0;
        strcpy(out, base);
        return 1;
    }
    if (!portPathsUserDataDir(data_dir, sizeof(data_dir))) {
        return 0;
    }
    written = snprintf(out, cap, "%s%csaves", data_dir,
#ifdef _WIN32
                       '\\'
#else
                       '/'
#endif
                       );
    return written > 0 && (size_t)written < cap;
}

int portSaveSetDirectory(const char *dir) {
    if (dir == NULL || dir[0] == '\0') {
        sHaveDirectoryOverride = 0;
        return 1;
    }
    if (strlen(dir) >= sizeof(sDir)) {
        return 0;
    }
    strcpy(sDir, dir);
    sHaveDirectoryOverride = 1;
    sReady = 0;
    return 1;
}

const char *portSaveDirectory(void) {
    return sDir;
}

const char *portSaveFilePath(void) {
    return sPath;
}

static int save_read_container(const char *path, u8 *image) {
    FILE *f;
    u8 header[SAVE_HEADER_SIZE];
    u8 payload[PORT_SAVE_EEPROM_SIZE];
    u32 version;
    u32 length;
    u32 crc;

    f = fopen(path, "rb");
    if (f == NULL) {
        return 0;
    }
    if (fread(header, 1, sizeof(header), f) != sizeof(header)) {
        fclose(f);
        return 0;
    }
    if (memcmp(header, "GVR8", 4) != 0) {
        fclose(f);
        return 0;
    }
    version = save_le32_read(header + 4);
    length = save_le32_read(header + 8);
    crc = save_le32_read(header + 12);
    if (version != PORT_SAVE_VERSION || length != PORT_SAVE_EEPROM_SIZE ||
        crc != portSaveCrc32(header, 12)) {
        fclose(f);
        return 0;
    }
    if (fread(payload, 1, sizeof(payload), f) != sizeof(payload)) {
        fclose(f);
        return 0;
    }
    fclose(f);
    memcpy(image, payload, sizeof(payload));
    return 1;
}

static int save_write_container(const char *target, const u8 *image) {
    FILE *f;
    u8 header[SAVE_HEADER_SIZE];
    char tmpPath[1200];
    size_t written;
    int n;

    n = snprintf(tmpPath, sizeof(tmpPath), "%s.tmp", target);
    if (n <= 0 || (size_t)n >= sizeof(tmpPath)) {
        return -1;
    }
    f = fopen(tmpPath, "wb");
    if (f == NULL) {
        return -1;
    }
    memcpy(header, "GVR8", 4);
    save_le32_write(header + 4, PORT_SAVE_VERSION);
    save_le32_write(header + 8, PORT_SAVE_EEPROM_SIZE);
    save_le32_write(header + 12, portSaveCrc32(header, 12));
    written = fwrite(header, 1, sizeof(header), f);
    if (written == sizeof(header)) {
        written = fwrite(image, 1, PORT_SAVE_EEPROM_SIZE, f);
    }
    if (written != PORT_SAVE_EEPROM_SIZE || fflush(f) != 0) {
        fclose(f);
        remove(tmpPath);
        return -1;
    }
    if (fclose(f) != 0) {
        remove(tmpPath);
        return -1;
    }
#ifdef _WIN32
    if (!MoveFileExA(tmpPath, target,
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        remove(tmpPath);
        return -1;
    }
#else
    if (rename(tmpPath, target) != 0) {
        remove(tmpPath);
        return -1;
    }
#endif
    return 0;
}

static int save_backup_path(char *out, size_t cap) {
    int n = snprintf(out, cap, "%s.bak", sPath);
    return n > 0 && (size_t)n < cap;
}

static int save_refresh_backup(const u8 *image) {
    char backup[sizeof(sPath) + 8];
    if (!save_backup_path(backup, sizeof(backup))) {
        return -1;
    }
    return save_write_container(backup, image);
}

static int save_flush_container(void) {
    if (save_write_container(sPath, sImage) != 0) {
        if (!sWriteWarned) {
            fprintf(stderr,
                    "glover_port: warning: cannot write save file '%s' "
                    "(previous save kept)\n", sPath);
            sWriteWarned = 1;
        }
        return -1;
    }
    return 0;
}

int portSaveInit(void) {
    char sep;
    char backup[sizeof(sPath) + 8];

    if (sReady) {
        return 1;
    }
    if (!sHaveDirectoryOverride) {
        char dir[1024];
        if (!portSaveResolveDirectory(dir, sizeof(dir))) {
            strcpy(dir, "saves");
        }
        strcpy(sDir, dir);
    }
    if (!save_mkdir_p(sDir)) {
        fprintf(stderr, "glover_port: warning: cannot create save directory '%s'\n", sDir);
    }
#ifdef _WIN32
    sep = '\\';
#else
    sep = '/';
#endif
    if (snprintf(sPath, sizeof(sPath), "%s%c%s", sDir, sep, SAVE_FILE_NAME) >= (int)sizeof(sPath)) {
        fprintf(stderr, "glover_port: warning: save path too long\n");
        sPath[0] = '\0';
        return 0;
    }
    memset(sImage, 0, sizeof(sImage));
    if (save_read_container(sPath, sImage)) {
        /* Keep a last-known-good copy beside the live save so a later
         * corruption/truncation can be recovered instead of starting from
         * zeroes. */
        if (save_refresh_backup(sImage) != 0 && save_backup_path(backup, sizeof(backup))) {
            fprintf(stderr,
                    "glover_port: warning: cannot update save backup '%s'\n",
                    backup);
        }
    } else {
        FILE *probe = fopen(sPath, "rb");
        int present = probe != NULL;
        if (present) {
            fclose(probe);
        }
        if (save_backup_path(backup, sizeof(backup)) &&
            save_read_container(backup, sImage)) {
            fprintf(stderr,
                    "glover_port: warning: %s save container '%s'; restored %s\n",
                    present ? "invalid" : "missing", sPath, backup);
        } else if (present) {
            fprintf(stderr,
                    "glover_port: warning: ignoring invalid save container '%s' "
                    "(no usable backup)\n", sPath);
        }
    }
    sWriteWarned = 0;
    sReady = 1;
    return 1;
}

void portSaveShutdown(void) {
    sReady = 0;
    sPath[0] = '\0';
}

int portSaveRead(u32 address, u8 *dst, u32 len) {
    if (!sReady) {
        return -1;
    }
    if (len == 0) {
        return 0;
    }
    if (dst == NULL || address > PORT_SAVE_EEPROM_SIZE ||
        len > PORT_SAVE_EEPROM_SIZE - address) {
        return -1;
    }
    memcpy(dst, sImage + address, len);
    return 0;
}

int portSaveWrite(u32 address, const u8 *src, u32 len) {
    if (!sReady) {
        return -1;
    }
    if (len == 0) {
        return 0;
    }
    if (src == NULL || address > PORT_SAVE_EEPROM_SIZE ||
        len > PORT_SAVE_EEPROM_SIZE - address) {
        return -1;
    }
    memcpy(sImage + address, src, len);
    return save_flush_container();
}
