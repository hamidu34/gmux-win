/*
 * Read side of the T2 (MMIO) gmux protocol.
 *
 * Hardware access goes through GMUX_IO, so the same code runs in the kernel
 * driver and against the simulated gmux in test/test_protocol.c.
 *
 * "Read-only" means no gmux port is ever written. Asking for a port value still
 * takes two mailbox writes (port number, then a read command); nothing here can
 * send the write command (0x40).
 *
 * Register facts come from the Linux apple-gmux driver and its header.
 */
#ifndef GMUX_PROTOCOL_H
#define GMUX_PROTOCOL_H

#include "gmux_ioctl.h"

/* Mailbox layout, as offsets from the MMIO base. ACPI reports 8 bytes, but the
 * select and command registers are at 0x0e and 0x0f, so 16 must be mapped. */
#define GMUX_MMIO_DATA          0x00
#define GMUX_MMIO_PORT_SELECT   0x0e
#define GMUX_MMIO_COMMAND_SEND  0x0f
#define GMUX_MMIO_LENGTH        16

/* A read command is 0x00 | size. */
#define GMUX_CMD_READ8          0x01
#define GMUX_CMD_READ32         0x04

#define GMUX_PORT_VERSION         0x04
#define GMUX_PORT_SWITCH_DISPLAY  0x10
#define GMUX_PORT_SWITCH_DDC      0x28
#define GMUX_PORT_SWITCH_EXTERNAL 0x40
#define GMUX_PORT_DISCRETE_POWER  0x50
#define GMUX_PORT_MAX_BRIGHTNESS  0x70
#define GMUX_PORT_BRIGHTNESS      0x74

#define GMUX_WAIT_ATTEMPTS 60

typedef enum GMUX_RESULT {
    GMUX_OK = 0,
    GMUX_ABSENT,    /* the command register reads 0xff: no gmux here */
    GMUX_TIMEOUT,   /* the mailbox stayed busy */
    GMUX_REFUSED    /* the gmux did not switch (gmux_switch.h) */
} GMUX_RESULT;

typedef struct GMUX_IO {
    void *Context;
    unsigned char (*Read8)(void *Context, unsigned long Offset);
    unsigned long (*Read32)(void *Context, unsigned long Offset);
    void (*Write8)(void *Context, unsigned long Offset, unsigned char Value);
    void (*Pause)(void *Context, unsigned long Attempt);
} GMUX_IO;

/* The only mailbox writes a read needs. The driver checks every write with it. */
static __inline int GmuxIsAllowedWrite(unsigned long Offset, unsigned char Value)
{
    if (Offset == GMUX_MMIO_PORT_SELECT) {
        return 1;
    }
    return Offset == GMUX_MMIO_COMMAND_SEND &&
           (Value == GMUX_CMD_READ8 || Value == GMUX_CMD_READ32);
}

static __inline int GmuxIsPresent(const GMUX_IO *Io)
{
    return Io->Read8(Io->Context, GMUX_MMIO_COMMAND_SEND) != 0xff;
}

static __inline GMUX_RESULT GmuxWaitIdle(const GMUX_IO *Io)
{
    unsigned long attempt;

    for (attempt = 0; attempt < GMUX_WAIT_ATTEMPTS; attempt++) {
        if (Io->Read8(Io->Context, GMUX_MMIO_COMMAND_SEND) == 0) {
            return GMUX_OK;
        }
        Io->Pause(Io->Context, attempt);
    }
    return GMUX_TIMEOUT;
}

static __inline GMUX_RESULT GmuxSendRead(const GMUX_IO *Io, unsigned char Port,
                                         unsigned char Command)
{
    GMUX_RESULT result = GmuxWaitIdle(Io);

    if (result != GMUX_OK) {
        return result;
    }
    Io->Write8(Io->Context, GMUX_MMIO_PORT_SELECT, Port);
    Io->Write8(Io->Context, GMUX_MMIO_COMMAND_SEND, Command);
    return GmuxWaitIdle(Io);
}

static __inline GMUX_RESULT GmuxReadPort8(const GMUX_IO *Io, unsigned char Port,
                                          unsigned char *Value)
{
    GMUX_RESULT result = GmuxSendRead(Io, Port, GMUX_CMD_READ8);

    if (result == GMUX_OK) {
        *Value = Io->Read8(Io->Context, GMUX_MMIO_DATA);
    }
    return result;
}

static __inline GMUX_RESULT GmuxReadPort32(const GMUX_IO *Io, unsigned char Port,
                                           unsigned long *Value)
{
    GMUX_RESULT result = GmuxSendRead(Io, Port, GMUX_CMD_READ32);

    if (result == GMUX_OK) {
        /* The data register is big-endian. */
        unsigned long raw = Io->Read32(Io->Context, GMUX_MMIO_DATA);
        *Value = ((raw & 0x000000fful) << 24) | ((raw & 0x0000ff00ul) << 8) |
                 ((raw & 0x00ff0000ul) >> 8) | ((raw & 0xff000000ul) >> 24);
    }
    return result;
}

/* Stops at the first error, so a stuck mailbox gets no further commands. */
static __inline GMUX_RESULT GmuxReadState(const GMUX_IO *Io, GMUX_STATE *State)
{
    GMUX_RESULT r;

    if (!GmuxIsPresent(Io)) {
        return GMUX_ABSENT;
    }
    if ((r = GmuxReadPort32(Io, GMUX_PORT_VERSION, &State->Version)) != GMUX_OK) return r;
    if ((r = GmuxReadPort8(Io, GMUX_PORT_SWITCH_DISPLAY, &State->SwitchDisplay)) != GMUX_OK) return r;
    if ((r = GmuxReadPort8(Io, GMUX_PORT_SWITCH_DDC, &State->SwitchDdc)) != GMUX_OK) return r;
    if ((r = GmuxReadPort8(Io, GMUX_PORT_SWITCH_EXTERNAL, &State->SwitchExternal)) != GMUX_OK) return r;
    if ((r = GmuxReadPort8(Io, GMUX_PORT_DISCRETE_POWER, &State->DiscretePower)) != GMUX_OK) return r;
    if ((r = GmuxReadPort32(Io, GMUX_PORT_MAX_BRIGHTNESS, &State->MaxBrightness)) != GMUX_OK) return r;
    return GmuxReadPort32(Io, GMUX_PORT_BRIGHTNESS, &State->Brightness);
}

#endif
