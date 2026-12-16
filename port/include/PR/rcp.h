#ifndef _RCP_H_
#define _RCP_H_

/* RCP register addresses, as the SDK names them. Only the ones this ROM's
 * library objects actually touch are listed; each was read off the
 * disassembly rather than copied in bulk. */

#define SP_MEM_ADDR_REG      0x04040000
#define SP_DRAM_ADDR_REG     0x04040004
#define SP_RD_LEN_REG        0x04040008
#define SP_WR_LEN_REG        0x0404000C

/* The PI status register and the two busy bits pirawread.c spins on. The mask
 * in the ROM is a literal 0x3, read off the "andi $v0, $v0, 0x3" at
 * 0x801D0420 and 0x801D0434; the split into the two named bits is the SDK's. */
#define PI_STATUS_REG        0x04600010

/* The rest of the PI block, all four of them immediates in
 * __osPiRawStartDma (0x801D0610) and __osEPiRawStartDma (0x801D06E0):
 * 0xA4600000 takes osVirtualToPhysical's result, 0xA4600004 takes the
 * cartridge address, and the direction switch stores size-1 to 0xA460000C for
 * OS_READ or 0xA4600008 for OS_WRITE. */
#define PI_DRAM_ADDR_REG     0x04600000
#define PI_CART_ADDR_REG     0x04600004
#define PI_RD_LEN_REG        0x04600008
#define PI_WR_LEN_REG        0x0460000C

/* The two PI bus-timing register sets. Which name goes with which address is
 * fixed by __osEPiRawStartDma (0x801D0738-0x801D0818), which copies four
 * OSPiHandle bytes out to them: latency (+0x05) to 0x14/0x24, pageSize (+0x06)
 * to 0x1C/0x2C, relDuration (+0x07) to 0x20/0x30 and pulse (+0x08) to
 * 0x18/0x28. The DOM1 set is the one it uses when handle->domain is 0.
 * osLeoDiskInit writes the DOM2 four directly, with the same values it puts in
 * its own handle. */
#define PI_BSD_DOM1_LAT_REG  0x04600014
#define PI_BSD_DOM1_PWD_REG  0x04600018
#define PI_BSD_DOM1_PGS_REG  0x0460001C
#define PI_BSD_DOM1_RLS_REG  0x04600020
#define PI_BSD_DOM2_LAT_REG  0x04600024
#define PI_BSD_DOM2_PWD_REG  0x04600028
#define PI_BSD_DOM2_PGS_REG  0x0460002C
#define PI_BSD_DOM2_RLS_REG  0x04600030

#define PI_STATUS_DMA_BUSY   0x1
#define PI_STATUS_IO_BUSY    0x2

/* The bit io/devmgr.c stores into PI_STATUS_REG at 0x801D15AC, and the name
 * the reference rcp.h gives it there ("sw $s4, 0x0($v1)" with $v1 =
 * PI_STATUS_REG | 0xA0000000 -- the same $s4 that holds the device type 2).
 */
#define PI_CLR_INTR          0x2

/* The SP control block. SP_STATUS_REG's halt bit is the one __osSpSetPc
 * refuses on; the 0x1C triple __osSpDeviceBusy masks is DMA_BUSY | DMA_FULL |
 * IO_FULL. SP_PC_REG lives in its own 0x04080000 block, which is why the ROM
 * reaches it with a bare lui: its low halfword is zero. */
#define SP_STATUS_REG        0x04040010
#define SP_PC_REG            0x04080000

#define SP_STATUS_HALT       0x0001

/* The audio interface. Every one of these five is an address some object in
 * lib/libultra/src/io touches: osAiGetLength reads LEN, __osAiDeviceBusy reads
 * STATUS, osAiSetNextBuffer writes DRAM_ADDR and LEN, and osAiSetFrequency
 * writes CONTROL, DACRATE and BITRATE. */
#define AI_DRAM_ADDR_REG     0x04500000
#define AI_LEN_REG           0x04500004
#define AI_CONTROL_REG       0x04500008
#define AI_STATUS_REG        0x0450000C
#define AI_DACRATE_REG       0x04500010
#define AI_BITRATE_REG       0x04500014

/* AI_STATUS_REG's top bit, the one __osAiDeviceBusy returns. It is spelled as
 * a SHIFT and not as 0x80000000, and that is a fact the ROM spells rather than
 * a style choice: `1 << 31` has type int, so `(s32)status & AI_STATUS_FIFO_FULL`
 * ands against a negative constant, gcc's integer_pow2p rejects it, the
 * frontend's single-bit-test-to-shift shortcut never fires, and combine folds
 * the surviving `(and x signbit) != 0` into `x < 0` -- which is the
 * "slti $v0, $v0, 0" at 0x801CE4E0. Written 0x80000000 (unsigned) the shortcut
 * fires instead and the function ends "srl $v0, $v0, 31". */
#define AI_STATUS_FIFO_FULL  (1 << 31)

/* The three constants osAiSetFrequency works to, all read off its immediates:
 * the 0x84 of "sltiu $v0, $a2, 0x84", the 0x10 of the "addiu $a3, $zero, 0x10"
 * in the annulled delay slot at 0x801CE3B4, and the 1 it writes to
 * AI_CONTROL_REG to turn DMA on. */
#define AI_MIN_DAC_RATE      132
#define AI_MAX_BIT_RATE      16
#define AI_CONTROL_DMA_ON    1

/* The two VI registers io/vi.c touches directly: __osViInit spins on
 * VI_CURRENT_REG until the current half-line is 10 or less, then blanks the
 * display by writing 0 to VI_CONTROL_REG. */
#define VI_CONTROL_REG       0x04400000
#define VI_CURRENT_REG       0x04400010

/* The rest of the VI register block, which only io/viswapcontext.c writes. The
 * names come from which OSViMode field the ROM stores into each. */
#define VI_ORIGIN_REG        0x04400004
#define VI_WIDTH_REG         0x04400008
#define VI_INTR_REG          0x0440000C
#define VI_BURST_REG         0x04400014
#define VI_V_SYNC_REG        0x04400018
#define VI_H_SYNC_REG        0x0440001C
#define VI_LEAP_REG          0x04400020
#define VI_H_START_REG       0x04400024
#define VI_V_START_REG       0x04400028
#define VI_V_BURST_REG       0x0440002C
#define VI_X_SCALE_REG       0x04400030
#define VI_Y_SCALE_REG       0x04400034

/* The VI control-register bits io/visetspecial.c sets and clears. Each is an
 * immediate in osViSetSpecialFeatures: ori 0x8 / andi -0x9 for gamma, ori 0x4 /
 * andi -0x5 for gamma dither, ori 0x10 / andi -0x11 for divot, lui 0x1 (that
 * is 0x10000) and "addiu $v1, $zero, -0x301" for the dither filter and the
 * anti-alias field it clears with it. */
#define VI_CTRL_GAMMA_DITHER_ON  0x00004
#define VI_CTRL_GAMMA_ON         0x00008
#define VI_CTRL_DIVOT_ON         0x00010
#define VI_CTRL_ANTIALIAS_MASK   0x00300
#define VI_CTRL_DITHER_FILTER_ON 0x10000

#define SI_DRAM_ADDR_REG     0x04800000
#define SI_PIF_ADDR_RD64B_REG 0x04800004
#define SI_PIF_ADDR_WR64B_REG 0x04800010
/* 0xA4800018 is the address __osSiDeviceBusy materialises with lui/ori at
 * 0x801CF4A0, i.e. 0x04800018 through IO_READ's 0xA0000000 or. */
#define SI_STATUS_REG        0x04800018

#define PIF_RAM_START        0x1FC007C0

#endif
