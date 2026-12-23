/*
 * What the gmux needs while the built-in panel runs on the Intel GPU: Windows' brightness,
 * and the panel's way back after sleep. Windows does neither, because it hands both to the
 * Intel driver, and on this Mac the gmux does them.
 *
 * With the panel on AMD all of this does nothing: the firmware's own methods write the
 * brightness to the same mailbox then, and the two cannot lock each other out.
 *
 * It can write three ports, and no others: DDC and display (only towards Intel), and
 * brightness. GPU power (0x50) is out of reach.
 */
#ifndef GMUX_PANEL_H
#define GMUX_PANEL_H

#include "gmux_switch.h"

#define GMUX_CMD_WRITE32 0x44   /* 0x40 | size */

/* Windows' 0 to 100 becomes 0 to 90% of the gmux's range, as the firmware does it for AMD.
 * The lowest steps are lifted to 2%, so that the picture can never go fully dark. */
#define GMUX_BRIGHTNESS_MAX  0xfffful
#define GMUX_BRIGHTNESS_MIN  (GMUX_BRIGHTNESS_MAX * 2 / 100)

typedef struct GMUX_PANEL {
    int OnIntel;                /* where the panel was when the driver started */
    int Known;                  /* Percent is valid */
    unsigned long Percent;      /* the last brightness that Windows asked for */
} GMUX_PANEL;

/* What happened at a wake, for study afterwards. */
typedef struct GMUX_WAKE {
    unsigned char Before;       /* display port when the Mac woke up */
    unsigned char After;
    unsigned char Moved;        /* 1: the panel had to be moved back */
    unsigned char Result;       /* GMUX_RESULT */
    unsigned long Brightness;   /* raw value when the Mac woke up */
} GMUX_WAKE;

/* Checks every mailbox write of the driver. Selected and Data are what it wrote before to
 * the port select register and to the first data byte. */
static __inline int GmuxPanelAllowsWrite(unsigned char Selected, unsigned char Data,
                                         unsigned long Offset, unsigned char Value)
{
    if (Offset < 4 || GmuxIsAllowedWrite(Offset, Value)) {
        return 1;       /* data and port number do nothing until a command is sent */
    }
    if (Offset != GMUX_MMIO_COMMAND_SEND) {
        return 0;
    }
    if (Value == GMUX_CMD_WRITE32) {
        return Selected == GMUX_PORT_BRIGHTNESS;
    }
    return Value == GMUX_CMD_WRITE8 &&
           ((Selected == GMUX_PORT_SWITCH_DDC && Data == GMUX_DDC_INTEL) ||
            (Selected == GMUX_PORT_SWITCH_DISPLAY && Data == GMUX_DISPLAY_INTEL));
}

static __inline unsigned long GmuxBrightnessFromPercent(unsigned long Percent)
{
    unsigned long raw = (Percent > 100 ? 100 : Percent) * 90 * GMUX_BRIGHTNESS_MAX / 10000;

    return raw < GMUX_BRIGHTNESS_MIN ? GMUX_BRIGHTNESS_MIN : raw;
}

/* One byte at a time, highest first, as the firmware does it. */
static __inline GMUX_RESULT GmuxWriteBrightness(const GMUX_IO *Io, unsigned long Raw)
{
    GMUX_RESULT result = GmuxWaitIdle(Io);
    unsigned long i;

    if (result != GMUX_OK) {
        return result;
    }
    for (i = 0; i < 4; i++) {
        Io->Write8(Io->Context, GMUX_MMIO_DATA + i, (unsigned char)(Raw >> (24 - 8 * i)));
    }
    Io->Write8(Io->Context, GMUX_MMIO_PORT_SELECT, GMUX_PORT_BRIGHTNESS);
    Io->Write8(Io->Context, GMUX_MMIO_COMMAND_SEND, GMUX_CMD_WRITE32);
    return GmuxWaitIdle(Io);
}

/* When the driver starts. Reads only. */
static __inline GMUX_RESULT GmuxPanelStart(const GMUX_IO *Io, GMUX_PANEL *Panel)
{
    unsigned char display = 0;
    GMUX_RESULT result;

    Panel->OnIntel = 0;
    if (!GmuxIsPresent(Io)) {
        return GMUX_ABSENT;
    }
    result = GmuxReadPort8(Io, GMUX_PORT_SWITCH_DISPLAY, &display);
    if (result == GMUX_OK) {
        Panel->OnIntel = !GMUX_DISPLAY_IS_DISCRETE(display);
    }
    return result;
}

/* When Windows changes the brightness. Awake: the hardware may be used now. */
static __inline GMUX_RESULT GmuxPanelBrightness(const GMUX_IO *Io, GMUX_PANEL *Panel, int Awake,
                                                unsigned long Percent)
{
    if (Percent > 100) {
        return GMUX_REFUSED;
    }
    Panel->Percent = Percent;
    Panel->Known = 1;
    if (!Panel->OnIntel || !Awake) {
        return GMUX_OK;         /* asleep: GmuxPanelWake writes it later */
    }
    return GmuxWriteBrightness(Io, GmuxBrightnessFromPercent(Percent));
}

/* When the Mac wakes from sleep (not from hibernation: that is a new start, with a new
 * choice of GPU). Linux writes the same ports again at every wake. */
static __inline void GmuxPanelWake(const GMUX_IO *Io, const GMUX_PANEL *Panel, GMUX_WAKE *Wake)
{
    GMUX_RESULT result;

    Wake->Before = Wake->After = Wake->Moved = 0;
    Wake->Brightness = 0;
    Wake->Result = GMUX_OK;
    if (!Panel->OnIntel) {
        return;
    }
    if (!GmuxIsPresent(Io)) {
        Wake->Result = GMUX_ABSENT;
        return;
    }
    result = GmuxReadPort8(Io, GMUX_PORT_SWITCH_DISPLAY, &Wake->Before);
    if (result == GMUX_OK && GMUX_DISPLAY_IS_DISCRETE(Wake->Before)) {
        Wake->Moved = 1;
        result = GmuxMovePanel(Io, 1);
    }
    if (result == GMUX_OK) {
        result = GmuxReadPort8(Io, GMUX_PORT_SWITCH_DISPLAY, &Wake->After);
    }
    if (result == GMUX_OK) {
        result = GmuxReadPort32(Io, GMUX_PORT_BRIGHTNESS, &Wake->Brightness);
    }
    if (result == GMUX_OK && Panel->Known) {
        result = GmuxWriteBrightness(Io, GmuxBrightnessFromPercent(Panel->Percent));
    }
    Wake->Result = (unsigned char)result;
}

#endif
