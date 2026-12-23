/* Finding the Intel GPU and its OpRegion, shared by panel.c and report.c. */
#ifndef INTEL_H
#define INTEL_H

#include "loader.h"

#define INTEL_UHD_630       0x3e9b8086u
#define MACBOOKPRO16_1_GPU  0x019c106bu         /* subsystem ID */
#define INTEL_GPU_ADDRESS   (2ull << 16)        /* bus 0, device 2, function 0 */

/* The OpRegion is where the firmware describes the panel to the Intel driver. The
 * description (VBT) is inside it, or behind a pointer if it is too big. */
#define OPREGION_SIZE       0x2000
#define OPREGION_VERSION    0x16                /* minor, major */
#define OPREGION_MAILBOXES  0x58
#define OPREGION_VBT_FAR    0x3ba               /* address, then size */
#define OPREGION_VBT        0x400
#define OPREGION_VBT_ROOM   0x1800

static __inline UINT32 Get32(const UINT8 *p)
{
    return p[0] | ((UINT32)p[1] << 8) | ((UINT32)p[2] << 16) | ((UINT32)p[3] << 24);
}

static __inline UINT64 Get64(const UINT8 *p)
{
    return Get32(p) | ((UINT64)Get32(p + 4) << 32);
}

static __inline int Same(const void *Memory, const char *Text)
{
    const char *p = Memory;

    while (*Text != 0) {
        if (*p++ != *Text++) {
            return 0;
        }
    }
    return 1;
}

static __inline EFI_STATUS ReadIntelConfig(EFI_BOOT_SERVICES *Boot, EFI_PCI **Pci, UINT8 Config[256])
{
    static const EFI_GUID guid = PCI_ROOT_BRIDGE_GUID;
    EFI_STATUS status = Boot->LocateProtocol(&guid, NULL, (void **)Pci);

    if (EFI_FAILED(status)) {
        return status;
    }
    return (*Pci)->ReadConfig(*Pci, EFI_PCI_WIDTH_32, INTEL_GPU_ADDRESS, 64, Config);
}

/* Address of the OpRegion, or 0 if the firmware offers none. */
static __inline UINT32 OpRegionAddress(const UINT8 Config[256])
{
    UINT32 address = Get32(&Config[0xfc]);

    return address == 0xffffffff ? 0 : address;
}

typedef enum PANEL_RESULT {
    PANEL_INSTALLED = 1,
    PANEL_OTHER_COMPUTER,       /* not the Intel GPU of a MacBookPro16,1 */
    PANEL_NO_OPREGION,          /* none, or not of the kind seen on this Mac */
    PANEL_ALREADY_DESCRIBED     /* the firmware has a VBT; left alone */
} PANEL_RESULT;

PANEL_RESULT InstallPanelDescription(EFI_BOOT_SERVICES *Boot);

#endif
