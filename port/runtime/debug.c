/*
 * Host debug output and the SN PC file-server shims.
 *
 * The game's legacy PCopen paths are Windows development-board paths such as
 * "c:\\n64\\oddballs\\incbins\\records\\level.moo"; only their sanitized
 * basename is used, under <user-data>/debug/.  debugPrint messages are
 * appended to <user-data>/debug/glover.log.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <io.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#endif

#include "port_debug.h"
#include "port_paths.h"

#define PORT_DEBUG_MAX_FILES 32

typedef struct PortDebugFile {
    FILE *file;
} PortDebugFile;

static PortDebugFile sFiles[PORT_DEBUG_MAX_FILES];
static char sDebugDir[1024];
static char sLogPath[1100];
static char sCrashPath[1100];
static char sCrashSavePath[1200];
static char sCrashConfigPath[1200];
static char sLastError[256];
static FILE *sLogFile;
static int sInitialized;
static int sCrashHandlersInstalled;

static void debug_close_files(void) {
    int i;
    for (i = 0; i < PORT_DEBUG_MAX_FILES; i++) {
        if (sFiles[i].file != NULL) {
            fclose(sFiles[i].file);
            sFiles[i].file = NULL;
        }
    }
}

static int debug_ensure_dir(void) {
    if (sDebugDir[0] != '\0') {
        return 1;
    }
    if (!portPathsEnsureSubdir("debug", sDebugDir, sizeof(sDebugDir))) {
        snprintf(sLastError, sizeof(sLastError),
                 "cannot create debug directory under user data");
        sDebugDir[0] = '\0';
        return 0;
    }
    return 1;
}

void portDebugSetPaths(const char *save_path, const char *config_path) {
    if (save_path != NULL) {
        snprintf(sCrashSavePath, sizeof(sCrashSavePath), "%s", save_path);
    } else {
        sCrashSavePath[0] = '\0';
    }
    if (config_path != NULL) {
        snprintf(sCrashConfigPath, sizeof(sCrashConfigPath), "%s", config_path);
    } else {
        sCrashConfigPath[0] = '\0';
    }
}

void portDebugWriteCrashReport(const char *reason) {
    char message[1024];
    size_t len;
    int written;

    written = snprintf(message, sizeof(message),
                       "\nCRASH: %s\nsave: %s\nconfig: %s\nlog: %s\n",
                       reason != NULL ? reason : "unknown",
                       sCrashSavePath[0] != '\0' ? sCrashSavePath : "(unknown)",
                       sCrashConfigPath[0] != '\0' ? sCrashConfigPath : "(unknown)",
                       sLogPath[0] != '\0' ? sLogPath : "(unknown)");
    if (written <= 0) {
        return;
    }
    len = (size_t)written;
    if (len >= sizeof(message)) {
        len = sizeof(message) - 1u;
    }
    if (sLogFile != NULL) {
        (void)fwrite(message, 1, len, sLogFile);
        (void)fflush(sLogFile);
    }
    (void)fprintf(stderr, "%s", message);
    (void)fflush(stderr);
    if (sCrashPath[0] != '\0') {
#ifdef _WIN32
        FILE *f = fopen(sCrashPath, "ab");
        if (f != NULL) {
            (void)fwrite(message, 1, len, f);
            (void)fclose(f);
        }
#else
        int fd = open(sCrashPath, O_WRONLY | O_CREAT | O_APPEND, 0600);
        if (fd >= 0) {
            (void)write(fd, message, len);
            (void)close(fd);
        }
#endif
    }
}

#ifndef _WIN32
static const char *sCrashSignalName;
static void debug_signal_handler(int sig) {
    char reason[64];
    snprintf(reason, sizeof(reason), "signal %d%s%s", sig,
             sCrashSignalName != NULL ? " (" : "",
             sCrashSignalName != NULL ? sCrashSignalName : "");
    if (sCrashSignalName != NULL) {
        size_t n = strlen(reason);
        if (n + 2u < sizeof(reason)) {
            reason[n] = ')';
            reason[n + 1] = '\0';
        }
    }
    portDebugWriteCrashReport(reason);
    signal(sig, SIG_DFL);
    raise(sig);
}
#else
static LONG WINAPI debug_unhandled_filter(EXCEPTION_POINTERS *info) {
    char reason[128];
    unsigned long code = 0;
    void *address = NULL;
    if (info != NULL && info->ExceptionRecord != NULL) {
        code = (unsigned long)info->ExceptionRecord->ExceptionCode;
        address = info->ExceptionRecord->ExceptionAddress;
    }
    snprintf(reason, sizeof(reason),
             "unhandled exception 0x%08lX at %p", code, address);
    portDebugWriteCrashReport(reason);
    return EXCEPTION_EXECUTE_HANDLER;
}
#endif

static void debug_install_crash_handlers(void) {
    if (sCrashHandlersInstalled) {
        return;
    }
#ifdef _WIN32
    SetUnhandledExceptionFilter(debug_unhandled_filter);
#else
    signal(SIGSEGV, debug_signal_handler);
    signal(SIGABRT, debug_signal_handler);
    signal(SIGFPE, debug_signal_handler);
    signal(SIGILL, debug_signal_handler);
#ifdef SIGBUS
    signal(SIGBUS, debug_signal_handler);
#endif
#endif
    sCrashHandlersInstalled = 1;
}

int portDebugInit(const char *debug_dir) {
    if (sLogFile != NULL) {
        fclose(sLogFile);
        sLogFile = NULL;
    }
    sDebugDir[0] = '\0';
    sLogPath[0] = '\0';
    sCrashPath[0] = '\0';
    sLastError[0] = '\0';
    sInitialized = 1;
    if (debug_dir != NULL && debug_dir[0] != '\0') {
        if (strlen(debug_dir) >= sizeof(sDebugDir)) {
            snprintf(sLastError, sizeof(sLastError), "debug directory path too long");
            return 0;
        }
        strcpy(sDebugDir, debug_dir);
        if (!portPathsEnsureDir(sDebugDir)) {
            snprintf(sLastError, sizeof(sLastError),
                     "cannot create debug directory '%s'", sDebugDir);
            sDebugDir[0] = '\0';
            return 0;
        }
    } else if (!debug_ensure_dir()) {
        return 0;
    }
    if (snprintf(sLogPath, sizeof(sLogPath), "%s%cglover.log", sDebugDir,
#ifdef _WIN32
                 '\\'
#else
                 '/'
#endif
                 ) >= (int)sizeof(sLogPath)) {
        snprintf(sLastError, sizeof(sLastError), "debug log path too long");
        sLogPath[0] = '\0';
        return 0;
    }
    if (snprintf(sCrashPath, sizeof(sCrashPath), "%s%ccrash.log", sDebugDir,
#ifdef _WIN32
                 '\\'
#else
                 '/'
#endif
                 ) >= (int)sizeof(sCrashPath)) {
        sCrashPath[0] = '\0';
    }
    sLogFile = fopen(sLogPath, "ab");
    if (sLogFile == NULL) {
        snprintf(sLastError, sizeof(sLastError),
                 "cannot open debug log '%s'", sLogPath);
        return 0;
    }
    debug_install_crash_handlers();
    return 1;
}

void portDebugShutdown(void) {
    debug_close_files();
    if (sLogFile != NULL) {
        fclose(sLogFile);
        sLogFile = NULL;
    }
    sDebugDir[0] = '\0';
    sLogPath[0] = '\0';
    sInitialized = 0;
}

void portPcShutdownAll(void) {
    debug_close_files();
}

void portDebugPrint(const char *text) {
    size_t len;

    if (text == NULL) {
        return;
    }
    if (!sInitialized || sLogFile == NULL) {
        if (!sInitialized) {
            if (!portDebugInit(NULL)) {
                return;
            }
        } else if (sLogFile == NULL) {
            return;
        }
    }
    len = strlen(text);
    if (len != 0) {
        (void)fwrite(text, 1, len, sLogFile);
        (void)fflush(sLogFile);
    }
}

void portDebugCrash(const char *label) {
    char message[512];

    snprintf(message, sizeof(message), "\n\nCRASHED %s!!!!!!!!!!!!!!!\n",
             label != NULL ? label : "(null)");
    portDebugPrint(message);
    if (sLogFile != NULL) {
        (void)fflush(sLogFile);
    }
    fprintf(stderr, "glover_port: fatal: CRASHED %s!!!!!!!!!!!!!!!\n",
            label != NULL ? label : "(null)");
    fflush(stderr);
    /* Log the reason to crash.log without recursing through the abort
     * signal handler. */
    {
        char reason[256];
        snprintf(reason, sizeof(reason), "CRASHED %s",
                 label != NULL ? label : "(null)");
        if (sCrashPath[0] != '\0') {
#ifdef _WIN32
            FILE *f = fopen(sCrashPath, "ab");
            if (f != NULL) {
                fprintf(f, "\nCRASH: %s\nsave: %s\nconfig: %s\nlog: %s\n",
                        reason,
                        sCrashSavePath[0] != '\0' ? sCrashSavePath : "(unknown)",
                        sCrashConfigPath[0] != '\0' ? sCrashConfigPath : "(unknown)",
                        sLogPath);
                fclose(f);
            }
#else
            char report[768];
            int fd;
            int n = snprintf(report, sizeof(report),
                             "\nCRASH: %s\nsave: %s\nconfig: %s\nlog: %s\n",
                             reason,
                             sCrashSavePath[0] != '\0' ? sCrashSavePath : "(unknown)",
                             sCrashConfigPath[0] != '\0' ? sCrashConfigPath : "(unknown)",
                             sLogPath);
            fd = open(sCrashPath, O_WRONLY | O_CREAT | O_APPEND, 0600);
            if (fd >= 0 && n > 0) {
                (void)write(fd, report, (size_t)n < sizeof(report) ? (size_t)n : sizeof(report) - 1u);
                (void)close(fd);
            }
#endif
        }
    }
    abort();
}

const char *portDebugLogPath(void) {
    return sLogPath;
}

const char *portDebugLastError(void) {
    return sLastError;
}

static int debug_basename(const char *name, char *out, size_t cap) {
    const char *p = name;
    const char *base = name;
    size_t len;
    size_t i;

    if (name == NULL || name[0] == '\0') {
        return 0;
    }
    for (p = name; *p != '\0'; p++) {
        if (*p == '\\' || *p == '/') {
            base = p + 1;
        }
    }
    len = strlen(base);
    if (len == 0 || len >= cap) {
        return 0;
    }
    if (strcmp(base, ".") == 0 || strcmp(base, "..") == 0) {
        return 0;
    }
    for (i = 0; i < len; i++) {
        unsigned char c = (unsigned char)base[i];
        if (c < 0x20u || c == '<' || c == '>' || c == ':' || c == '"' ||
            c == '|' || c == '?' || c == '*') {
            out[i] = '_';
        } else {
            out[i] = (char)c;
        }
    }
    out[len] = '\0';
    return 1;
}

static int debug_file_path(const char *name, char *out, size_t cap) {
    char base[256];
#ifdef _WIN32
    const char sep = '\\';
#else
    const char sep = '/';
#endif
    int written;

    if (!debug_ensure_dir()) {
        return 0;
    }
    if (!debug_basename(name, base, sizeof(base))) {
        snprintf(sLastError, sizeof(sLastError), "invalid legacy PC file name");
        return 0;
    }
    written = snprintf(out, cap, "%s%c%s", sDebugDir, sep, base);
    if (written <= 0 || (size_t)written >= cap) {
        snprintf(sLastError, sizeof(sLastError), "debug file path too long");
        return 0;
    }
    return 1;
}

s32 portPcOpen(const char *name, s32 mode) {
    char path[1400];
    const char *mode_str;
    s32 i;

    if (name == NULL) {
        return -1;
    }
    if (!debug_file_path(name, path, sizeof(path))) {
        return -1;
    }
    /* Mode 0 is the game's create/truncate write mode; 1 is read; 2 is
     * read/update.  The original board's other mode bits are not used. */
    if (mode == 0) {
        mode_str = "wb";
    } else if (mode == 1) {
        mode_str = "rb";
    } else if (mode == 2) {
        mode_str = "r+b";
    } else {
        mode_str = "wb";
    }
    for (i = 0; i < PORT_DEBUG_MAX_FILES; i++) {
        if (sFiles[i].file == NULL) {
            sFiles[i].file = fopen(path, mode_str);
            if (sFiles[i].file == NULL) {
                snprintf(sLastError, sizeof(sLastError),
                         "cannot open debug file '%s'", path);
                return -1;
            }
            return i;
        }
    }
    snprintf(sLastError, sizeof(sLastError), "too many open PC files");
    return -1;
}

s32 portPcClose(s32 fd) {
    if (fd < 0 || fd >= PORT_DEBUG_MAX_FILES || sFiles[fd].file == NULL) {
        return -1;
    }
    if (fclose(sFiles[fd].file) != 0) {
        sFiles[fd].file = NULL;
        return -1;
    }
    sFiles[fd].file = NULL;
    return 0;
}

s32 portPcWrite(s32 fd, const u8 *buf, u32 len) {
    size_t written;

    if (fd < 0 || fd >= PORT_DEBUG_MAX_FILES || sFiles[fd].file == NULL ||
        (buf == NULL && len != 0)) {
        return -1;
    }
    if (len == 0) {
        return 0;
    }
    written = fwrite(buf, 1, len, sFiles[fd].file);
    return (s32)written;
}

s32 portPcRead(s32 fd, u8 *buf, u32 len) {
    size_t got;

    if (fd < 0 || fd >= PORT_DEBUG_MAX_FILES || sFiles[fd].file == NULL ||
        (buf == NULL && len != 0)) {
        return -1;
    }
    if (len == 0) {
        return 0;
    }
    got = fread(buf, 1, len, sFiles[fd].file);
    return (s32)got;
}
