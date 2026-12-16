#ifndef LIBSN_H
#define LIBSN_H

/*
 * libsn's public header: the PC file-server calls of lib/libsn/src/libsn.c,
 * SN Systems' PC file-server/debugger client (SN's library code, not the
 * game's; its hand-written half is lib/libsn/src/exception.s). Original file
 * name unknown.
 */

#include "common.h"

s32 PCopen(char *name, s32 mode);
s32 PCclose(s32 fd);
s32 PCwrite(s32 fd, u8 *buf, u32 len);
#ifdef GLOVER_PORT
s32 PCread(s32 fd, u8 *buf, u32 len);
#endif

#endif /* LIBSN_H */
