#ifndef PORT_SAVE_H
#define PORT_SAVE_H

#include "common.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PORT_SAVE_EEPROM_SIZE 4096u
#define PORT_SAVE_VERSION     1u

/* Host EEPROM/save backend (W3).  The game's osEeprom* shims forward to the
 * 4 KiB image below; portSaveWrite persists it atomically in the versioned
 * GVR8 container under the selected save directory. */
int  portSaveSetDirectory(const char *dir);
/* Resolve the save directory without touching the filesystem: the
 * portSaveSetDirectory() override, else $GLOVER_SAVE_DIR, else
 * <user-data>/saves.  config.ini defaults to <resolved>/config.ini so it
 * sits beside glover.sav. */
int  portSaveResolveDirectory(char *out, size_t cap);
int  portSaveInit(void);
void portSaveShutdown(void);
int  portSaveRead(u32 address, u8 *dst, u32 len);
int  portSaveWrite(u32 address, const u8 *src, u32 len);
const char *portSaveDirectory(void);
const char *portSaveFilePath(void);
u32  portSaveCrc32(const void *data, u32 len);

#ifdef __cplusplus
}
#endif

#endif /* PORT_SAVE_H */
