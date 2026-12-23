/* The file that the loader leaves on its USB stick, for study in Windows. */
#ifndef REPORT_H
#define REPORT_H

#include "intel.h"
#include "switch.h"
#include "acpi.h"
#include "../inc/gmux_protocol.h"

#define REPORT_FILE   L"\\GPUREPORT.BIN"
#define REPORT_MAGIC  0x3530504552555047ull     /* changes with the layout */
#define VBT_MAX       0x10000

/* Intel display registers, as offsets in the GPU's memory BAR (names from i915). */
#define REPORT_REGISTERS(X) \
    X(0x45400, HSW_PWR_WELL_CTL1) X(0x45404, HSW_PWR_WELL_CTL2) \
    X(0x46000, CDCLK_CTL)         X(0x46010, LCPLL1_CTL) \
    X(0x64000, DDI_BUF_CTL_A)     X(0x64100, DDI_BUF_CTL_B)     X(0x64200, DDI_BUF_CTL_C) \
    X(0x64300, DDI_BUF_CTL_D)     X(0x64400, DDI_BUF_CTL_E)     X(0x6f400, TRANS_DDI_FUNC_CTL_EDP) \
    X(0xc2014, SFUSE_STRAP)       X(0xc4000, SDEISR) \
    X(0xc7200, PP_STATUS)         X(0xc7204, PP_CONTROL) \
    X(0xc7208, PP_ON_DELAYS)      X(0xc720c, PP_OFF_DELAYS) \
    X(0xc8250, BLC_PWM_CTL)       X(0xc8254, BLC_PWM_FREQ)      X(0xc8258, BLC_PWM_DUTY) \
    X(0x800000, GTT_FIRST_PAGE)   X(0x80b3f8, GTT_LAST_PAGE)    /* of the picture: picture.c */
#define REPORT_COUNT(offset, name) + 1
#define REPORT_REGISTER_COUNT (0 REPORT_REGISTERS(REPORT_COUNT))

typedef struct APPLE_SIGNAL {
    UINT64 ProtocolVersion;     /* 0: the firmware has no such protocol */
    EFI_STATUS Vendor;          /* results of the two calls, 0 if not made */
    EFI_STATUS Version;
} APPLE_SIGNAL;

/* A graphics output of the firmware, where Windows' boot programs draw. */
#define REPORT_OUTPUTS 4
typedef struct REPORT_OUTPUT {
    UINT64 Address;
    UINT64 Size;
    UINT32 Width, Height, RowPixels, Format;
} REPORT_OUTPUT;

typedef struct GPU_REPORT {
    UINT64 Magic;
    APPLE_SIGNAL Signal;
    EFI_STATUS PciStatus;       /* reading IntelPci */
    EFI_STATUS RegisterStatus;  /* first failure in Registers */
    UINT64 RegisterBase;        /* 0: registers not read */
    UINT64 VbtAddress;          /* only for a VBT outside the OpRegion */
    UINT32 VbtSize;
    UINT32 OpRegionAddress;     /* 0: the firmware offers none */
    UINT32 PanelResult;         /* PANEL_RESULT; OpRegion is as it was afterwards */
    UINT32 SwitchResult;        /* SWITCH_RESULT; everything below is as it was afterwards */
    UINT32 GmuxResult;          /* GMUX_RESULT */
    UINT32 AcpiResult;          /* ACPI_RESULT */
    GMUX_STATE Gmux;
    UINT32 Registers[REPORT_REGISTER_COUNT];
    UINT32 OutputCount;         /* can be more than fit in Outputs */
    REPORT_OUTPUT Outputs[REPORT_OUTPUTS];
    UINT8 IntelPci[256];
    UINT8 OpRegion[OPREGION_SIZE];
    UINT8 Vbt[VBT_MAX];
} GPU_REPORT;

/* Reads the GPU state and saves it on Partition. Failures are ignored. */
void SaveReport(EFI_SYSTEM_TABLE *System, EFI_HANDLE Partition, const APPLE_SIGNAL *Signal, PANEL_RESULT Panel,
                SWITCH_RESULT Switch, ACPI_RESULT Acpi);

#endif
