/*
 * This Mac's firmware gives the Intel driver a valid OpRegion whose panel description
 * (VBT) is blank, so the driver knows of no internal panel. This fills the blank in.
 * It is a change in memory only and is gone after the next restart.
 */
#include "intel.h"
#include "vbt.h"

_Static_assert(sizeof(PanelVbt) <= OPREGION_VBT_ROOM, "the VBT does not fit in the OpRegion");

PANEL_RESULT InstallPanelDescription(EFI_BOOT_SERVICES *Boot)
{
    UINT8 config[256];
    EFI_PCI *pci = NULL;
    UINT8 *region;
    UINTN i;

    if (EFI_FAILED(ReadIntelConfig(Boot, &pci, config)) || Get32(config) != INTEL_UHD_630 ||
        Get32(&config[0x2c]) != MACBOOKPRO16_1_GPU) {
        return PANEL_OTHER_COMPUTER;
    }
    region = (UINT8 *)(UINTN)OpRegionAddress(config);
    if (region == NULL || !Same(region, "IntelGraphicsMem") || Get32(&region[0x10]) != OPREGION_SIZE / 1024 ||
        region[OPREGION_VERSION + 1] != 2 || (Get32(&region[OPREGION_MAILBOXES]) & 8) == 0) {
        return PANEL_NO_OPREGION;
    }

    if (Get64(&region[OPREGION_VBT_FAR]) != 0) {
        return PANEL_ALREADY_DESCRIBED;
    }
    for (i = 0; i < OPREGION_VBT_ROOM; i++) {
        if (region[OPREGION_VBT + i] != 0) {
            return PANEL_ALREADY_DESCRIBED;
        }
    }
    Boot->CopyMem(&region[OPREGION_VBT], PanelVbt, sizeof(PanelVbt));
    return PANEL_INSTALLED;
}
