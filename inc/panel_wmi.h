/* How a Windows program talks to the table that the loader added (loader/acpi/panel.asl),
 * through Windows' own ACPI-WMI driver. */
#ifndef PANEL_WMI_H
#define PANEL_WMI_H

/* {5d9c1a52-7e0f-4b6b-8c7e-9f3a2b61d04e} */
#define PANEL_WMI_GUID \
    { 0x5d9c1a52, 0x7e0f, 0x4b6b, { 0x8c, 0x7e, 0x9f, 0x3a, 0x2b, 0x61, 0xd0, 0x4e } }
#define PANEL_WMI_INSTANCE   L"ACPI\\PNP0C14\\GMUX_0"

#define PANEL_SET_BRIGHTNESS 1      /* in: 32-bit raw value; out: 32 bits, 1 if the gmux took it */
#define PANEL_GET_STATUS     2      /* out: PANEL_STATUS */

/* A gmux port that could not be read is 0x100. Display port: odd is AMD, even is Intel. */
typedef struct PANEL_STATUS {
    unsigned long Version;          /* 1 */
    unsigned long Wakes;            /* since Windows started; the next 8 are from the last one */
    unsigned long DisplayAtWake;
    unsigned long DisplayRepaired;
    unsigned long DisplayLater;     /* after the firmware's own wake method */
    unsigned long DisplayLaterRepaired;
    unsigned long GpuCommand;       /* the Intel GPU's PCI command register */
    unsigned long GpuAddress;       /* its memory address (BAR 0) */
    unsigned long PortA;            /* DDI_BUF_CTL_A: bit 31 on, bit 4 four lanes */
    unsigned long PortARepaired;
    unsigned long DisplayNow;
    unsigned long PortANow;         /* these three are all ones if the GPU is asleep */
    unsigned long PanelPowerNow;    /* PP_STATUS: bit 31 on */
    unsigned long TranscoderNow;    /* TRANS_DDI_FUNC_CTL_EDP: bit 31 on, bits 3:1 lanes - 1 */
    unsigned long Brightness;       /* raw, last asked for; 0: never */
} PANEL_STATUS;

#endif
