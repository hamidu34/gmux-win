/* Interface shared by the driver and the status app. Include after the Windows
 * or WDK headers when the IOCTL code is needed. */
#ifndef GMUX_IOCTL_H
#define GMUX_IOCTL_H

/* Raw port values. The app does the decoding. */
typedef struct GMUX_STATE {
    unsigned long Version;
    unsigned long MaxBrightness;
    unsigned long Brightness;
    unsigned char SwitchDisplay;
    unsigned char SwitchDdc;
    unsigned char SwitchExternal;
    unsigned char DiscretePower;
} GMUX_STATE;

/* Bit 0 of the display port: set = discrete (AMD), clear = integrated (Intel). */
#define GMUX_DISPLAY_IS_DISCRETE(v) (((v) & 1) != 0)

/* {6E0B5B0E-6B53-4C7B-9C0E-2B7C4B1D9A51} */
#ifdef DEFINE_GUID
DEFINE_GUID(GUID_DEVINTERFACE_GMUXRO,
    0x6e0b5b0e, 0x6b53, 0x4c7b, 0x9c, 0x0e, 0x2b, 0x7c, 0x4b, 0x1d, 0x9a, 0x51);
#endif

/* Registers of the Intel GPU that tell whether its driver has the built-in panel running,
 * and on how many lanes. All ones: the GPU did not answer. */
typedef struct INTEL_PANEL {
    unsigned long DdiBufferA;       /* 0x64000 DDI_BUF_CTL_A: bit 31 on, bit 4 four lanes */
    unsigned long TranscoderEdp;    /* 0x6f400 TRANS_DDI_FUNC_CTL_EDP: bit 31 on, bits 3:1 lanes - 1 */
    unsigned long PanelPower;       /* 0xc7200 PP_STATUS: bit 31 panel power on */
} INTEL_PANEL;

/* No input, one GMUX_STATE or one INTEL_PANEL out. Only gmuxctl knows the second. */
#ifdef CTL_CODE
#define IOCTL_GMUXRO_GET_STATE \
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x900, METHOD_BUFFERED, FILE_READ_ACCESS)
#define IOCTL_GMUXCTL_GET_INTEL_PANEL \
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x901, METHOD_BUFFERED, FILE_READ_ACCESS)
#endif

#endif
