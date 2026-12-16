#ifndef PORT_DEBUG_H
#define PORT_DEBUG_H

#include "common.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Host debug log and SN PC file-server shims (W3).
 *
 * PCopen/PCwrite/PCclose/PCread map the SN development-board file calls to
 * host stdio under <user-data>/debug/, using the legacy path's basename.
 * portDebugPrint() appends game debugPrint output to
 * <user-data>/debug/glover.log; portDebugCrash() logs and aborts. */
int  portDebugInit(const char *debug_dir);
void portDebugShutdown(void);
void portDebugPrint(const char *text);
void portDebugCrash(const char *label);
const char *portDebugLogPath(void);
const char *portDebugLastError(void);
/* Record save/config paths for crash reports (pass NULL to clear). */
void portDebugSetPaths(const char *save_path, const char *config_path);
/* Write a crash report to stderr and <debug>/crash.log (also called by the
 * signal/SEH handlers installed by portDebugInit). */
void portDebugWriteCrashReport(const char *reason);

s32 portPcOpen(const char *name, s32 mode);
s32 portPcClose(s32 fd);
s32 portPcWrite(s32 fd, const u8 *buf, u32 len);
s32 portPcRead(s32 fd, u8 *buf, u32 len);
void portPcShutdownAll(void);

#ifdef __cplusplus
}
#endif

#endif /* PORT_DEBUG_H */
