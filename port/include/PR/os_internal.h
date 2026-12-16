#ifndef _OS_INTERNAL_H_
#define _OS_INTERNAL_H_

#include "common.h"

/* The native port has no MMIO register window; the calls that used these
 * accessors are replaced by the port runtime/OS shims. */
#define IO_READ(addr)  (0u)
#define IO_WRITE(addr, data) ((void)0)

#define OS_READ  0
#define OS_WRITE 1

#define K0_TO_PHYS(x) ((uintptr_t)(x))

extern uint32_t osRomBase;
uintptr_t osVirtualToPhysical(void *addr);

#endif /* _OS_INTERNAL_H_ */
