/* Compiles the configure-time generated D_B0xxxxxx header and checks a
 * representative span of boundaries against the mapped ROM. */
#include "port_rom.h"
#include "asset_addrs.h"

int gp_asset_addrs_selftest(void) {
    if (gPortRom == NULL) {
        return 0;
    }
    return D_B00F6780 == gPortRom + 0x0F6780u &&
           D_B02607C0 == gPortRom + 0x2607C0u &&
           D_B047D680 == gPortRom + 0x47D680u &&
           D_B0492500 == gPortRom + 0x492500u &&
           D_B04D58A0 == gPortRom + 0x4D58A0u &&
           D_B04E3EE0 == gPortRom + 0x4E3EE0u &&
           D_B04DA9A0 == gPortRom + 0x4DA9A0u &&
           D_B06F8720 == gPortRom + 0x6F8720u &&
           D_B077BBE0 == gPortRom + 0x77BBE0u &&
           D_B077DE20 == gPortRom + 0x77DE20u;
}
