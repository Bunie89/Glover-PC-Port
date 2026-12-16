#ifndef _OS_H_
#define _OS_H_

#include "common.h"

/* On the host there is no KSEG0/KSEG1 split: a game address is already the
 * host address that the display-list or DMA command carries. */
#define OS_K0_TO_PHYSICAL(x) ((uintptr_t)(x))

s32 osSetIntMask(s32 mask);

#endif /* _OS_H_ */
