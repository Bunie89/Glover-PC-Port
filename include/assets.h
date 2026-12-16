#ifndef ASSETS_H
#define ASSETS_H

/*
 * the asset pack's symbols (build/assets_syms.ld defines them; no object
 * owns them)
 */

#include "types.h"

#ifdef GLOVER_PORT
/* In the port every D_B0xxxxxx asset symbol is an expression over the mapped
 * ROM image; asset_addrs.h is generated at configure time from the tracked
 * symbol list and needs no ROM to build. */
extern u8 *gPortRom;
#include "asset_addrs.h"
/* Linker aliases for the two shared audio file boundaries (notes:
 * hardcoded_syms.txt). _B04D58A0SegmentRomEnd is the end of the first audio
 * file at the same address D_B04DA9A0 starts; _B04E3EE0SegmentRomStart is
 * the start of the second at D_B04E3EE0. */
#define _B04D58A0SegmentRomEnd (gPortRom + 0x4DA9A0u)
#define _B04E3EE0SegmentRomStart (gPortRom + 0x4E3EE0u)
#else
extern u8 D_B02607C0[];
extern u8 D_B0282600[];
extern u8 D_B0287700[];
extern u8 D_B028C700[];
extern u8 D_B0293680[];
extern u8 D_B02A0200[];
extern u8 D_B02B0440[];
extern u8 D_B02B1B40[];
extern u8 D_B02B92C0[];
extern u8 D_B02C5980[];
extern u8 D_B02CCA00[];
extern u8 D_B02D6980[];
extern u8 D_B02E6540[];
extern u8 D_B02E8BC0[];
extern u8 D_B02EE880[];
extern u8 D_B02F8580[];
extern u8 D_B0304800[];
extern u8 D_B0314A40[];
extern u8 D_B0316400[];
extern u8 D_B0320C80[];
extern u8 D_B0327DC0[];
extern u8 D_B0330840[];
extern u8 D_B0337D80[];
extern u8 D_B033C5C0[];
extern u8 D_B03458C0[];
extern u8 D_B0351400[];
extern u8 D_B035DDC0[];
extern u8 D_B0369000[];
extern u8 D_B036CBC0[];
extern u8 D_B037A100[];
extern u8 D_B037EF00[];
extern u8 D_B038BC40[];
extern u8 D_B0396D80[];
extern u8 D_B039E280[];
extern u8 D_B03AB800[];
extern u8 D_B03B4540[];
extern u8 D_B03BF440[];
extern u8 D_B03CB680[];
extern u8 D_B03CFB40[];
extern u8 D_B03D3D80[];
extern u8 D_B03DB380[];
extern u8 D_B03E15C0[];
extern u8 D_B0402540[];
extern u8 D_B040A540[];
extern u8 D_B0417340[];
extern u8 D_B04239C0[];
extern u8 D_B0430040[];
extern u8 D_B043C6C0[];
extern u8 D_B0448D00[];
extern u8 D_B0455640[];
extern u8 D_B0462040[];
extern u8 D_B0465DC0[];
extern u8 D_B046B180[];
extern u8 D_B047D680[];
extern u8 D_B047DA80[];
extern u8 D_B0485880[];
extern u8 D_B0492500[];
extern u8 D_B04D5890[];
extern u8 D_B04DA9A0[];
extern u8 D_B04E3EE0[];
extern u8 D_B077BBE0[];
extern u8 D_B077DE20[];
#endif /* GLOVER_PORT */

#endif /* ASSETS_H */
