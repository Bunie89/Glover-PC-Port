/*
 * Shared host user-data paths (config, saves, debug logs/files).
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#else
#include <sys/stat.h>
#include <sys/types.h>
#endif

#include "port_paths.h"

static char sUserDataOverride[1024];
static int sHaveOverride;

int portPathsSetUserDataDir(const char *dir) {
    if (dir == NULL || dir[0] == '\0') {
        sHaveOverride = 0;
        sUserDataOverride[0] = '\0';
        return 1;
    }
    if (strlen(dir) >= sizeof(sUserDataOverride)) {
        return 0;
    }
    strcpy(sUserDataOverride, dir);
    sHaveOverride = 1;
    return 1;
}

int portPathsUserDataDir(char *out, size_t cap) {
    const char *base;
    int written;

    if (out == NULL || cap == 0) {
        return 0;
    }
    if (sHaveOverride) {
        if (strlen(sUserDataOverride) + 1u > cap) {
            return 0;
        }
        strcpy(out, sUserDataOverride);
        return 1;
    }
    base = getenv("GLOVER_DATA_DIR");
    if (base != NULL && base[0] != '\0') {
        if (strlen(base) + 1u > cap) {
            return 0;
        }
        strcpy(out, base);
        return 1;
    }
#ifdef _WIN32
    base = getenv("LOCALAPPDATA");
    if (base == NULL || base[0] == '\0') {
        base = getenv("APPDATA");
    }
    if (base != NULL && base[0] != '\0') {
        written = snprintf(out, cap, "%s\\Glover", base);
        return written > 0 && (size_t)written < cap;
    }
#else
    base = getenv("XDG_DATA_HOME");
    if (base != NULL && base[0] != '\0') {
        written = snprintf(out, cap, "%s/glover", base);
        return written > 0 && (size_t)written < cap;
    }
    base = getenv("HOME");
    if (base != NULL && base[0] != '\0') {
        written = snprintf(out, cap, "%s/.local/share/glover", base);
        return written > 0 && (size_t)written < cap;
    }
#endif
    written = snprintf(out, cap, "Glover");
    return written > 0 && (size_t)written < cap;
}

static int paths_mkdir_one(const char *path) {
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

int portPathsEnsureDir(const char *path) {
    char buf[1024];
    size_t len;
    size_t i;

    if (path == NULL || path[0] == '\0') {
        return 0;
    }
    len = strlen(path);
    if (len >= sizeof(buf)) {
        return 0;
    }
    memcpy(buf, path, len + 1u);
    while (len > 1u && (buf[len - 1u] == '/' || buf[len - 1u] == '\\')) {
        if (len == 3u && buf[1] == ':') {
            break;
        }
        buf[--len] = '\0';
    }
    for (i = 1u; i < len; i++) {
        if (buf[i] == '/' || buf[i] == '\\') {
            char saved = buf[i];
            if (i == 1u && buf[0] == '\\') {
                continue;
            }
            if (i == 2u && buf[1] == ':') {
                continue;
            }
            buf[i] = '\0';
            if (!paths_mkdir_one(buf)) {
                return 0;
            }
            buf[i] = saved;
        }
    }
    return paths_mkdir_one(buf);
}

int portPathsEnsureSubdir(const char *subdir, char *out, size_t cap) {
    char base[1024];
#ifdef _WIN32
    const char sep = '\\';
#else
    const char sep = '/';
#endif
    int written;

    if (subdir == NULL || subdir[0] == '\0' || out == NULL) {
        return 0;
    }
    if (!portPathsUserDataDir(base, sizeof(base))) {
        return 0;
    }
    written = snprintf(out, cap, "%s%c%s", base, sep, subdir);
    if (written <= 0 || (size_t)written >= cap) {
        return 0;
    }
    return portPathsEnsureDir(out);
}
