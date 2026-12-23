/*
 * Moves the panel between the GPUs. Kept apart from gmux_protocol.h so that code which
 * only reads the gmux cannot switch it by accident.
 *
 * Ports, values and order as in Linux's apple-gmux driver. Like Linux on Macs with
 * Thunderbolt, it leaves the external outputs alone. It never touches GPU power.
 */
#ifndef GMUX_SWITCH_H
#define GMUX_SWITCH_H

#include "gmux_protocol.h"

#define GMUX_CMD_WRITE8 0x41    /* 0x40 | size */

#define GMUX_DDC_INTEL      1
#define GMUX_DDC_AMD        2
#define GMUX_DISPLAY_INTEL  2
#define GMUX_DISPLAY_AMD    3

static __inline GMUX_RESULT GmuxWritePort8(const GMUX_IO *Io, unsigned char Port, unsigned char Value)
{
    GMUX_RESULT result = GmuxWaitIdle(Io);

    if (result != GMUX_OK) {
        return result;
    }
    Io->Write8(Io->Context, GMUX_MMIO_DATA, Value);
    Io->Write8(Io->Context, GMUX_MMIO_PORT_SELECT, Port);
    Io->Write8(Io->Context, GMUX_MMIO_COMMAND_SEND, GMUX_CMD_WRITE8);
    return GmuxWaitIdle(Io);
}

/* Succeeds only if the gmux then reports the panel on the wanted GPU. */
static __inline GMUX_RESULT GmuxMovePanel(const GMUX_IO *Io, int ToIntel)
{
    unsigned char now;
    GMUX_RESULT r;

    if ((r = GmuxWritePort8(Io, GMUX_PORT_SWITCH_DDC, ToIntel ? GMUX_DDC_INTEL : GMUX_DDC_AMD)) != GMUX_OK) return r;
    if ((r = GmuxWritePort8(Io, GMUX_PORT_SWITCH_DISPLAY, ToIntel ? GMUX_DISPLAY_INTEL : GMUX_DISPLAY_AMD)) != GMUX_OK) return r;
    if ((r = GmuxReadPort8(Io, GMUX_PORT_SWITCH_DISPLAY, &now)) != GMUX_OK) return r;
    return GMUX_DISPLAY_IS_DISCRETE(now) == !ToIntel ? GMUX_OK : GMUX_REFUSED;
}

#endif
