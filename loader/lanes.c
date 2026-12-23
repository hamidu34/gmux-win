/*
 * Sets the port of the internal panel (DDI A) to 4 lanes, until the next restart.
 *
 * The firmware leaves it at 2 lanes when it starts on AMD, too few for this panel. Linux
 * on T2 Macs forces 4 as well (t2linux, "4 lane quirk for mbp15,1").
 */
#include "switch.h"

#define DDI_BUF_CTL_A       0x64000
#define DDI_ENABLED         0x80000000u
#define DDI_FOUR_LANES      0x00000010u
#define DDI_PANEL_DETECTED  0x00000001u

SWITCH_RESULT SetFourLanes(EFI_BOOT_SERVICES *Boot, PANEL_RESULT Panel)
{
    UINT8 config[256];
    EFI_PCI *pci = NULL;
    UINT64 address;
    UINT32 value = 0;

    /* Without a panel description the Intel driver has no use for the port. */
    if ((Panel != PANEL_INSTALLED && Panel != PANEL_ALREADY_DESCRIBED) ||
        EFI_FAILED(ReadIntelConfig(Boot, &pci, config)) || (config[4] & 2) == 0) {
        return SWITCH_REFUSED;
    }
    address = (Get64(&config[0x10]) & ~0xfull) + DDI_BUF_CTL_A;
    if (EFI_FAILED(pci->ReadMemory(pci, EFI_PCI_WIDTH_32, address, 1, &value)) ||
        (value & DDI_PANEL_DETECTED) == 0 || (value & DDI_ENABLED) != 0) {
        return SWITCH_REFUSED;
    }
    if ((value & DDI_FOUR_LANES) == 0) {
        value |= DDI_FOUR_LANES;
        if (EFI_FAILED(pci->WriteMemory(pci, EFI_PCI_WIDTH_32, address, 1, &value)) ||
            EFI_FAILED(pci->ReadMemory(pci, EFI_PCI_WIDTH_32, address, 1, &value)) ||
            (value & DDI_FOUR_LANES) == 0) {
            return SWITCH_NO_LANES;
        }
    }
    return SWITCH_LANES_ONLY;
}
