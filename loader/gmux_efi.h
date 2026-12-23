/* Access to this Mac's gmux from the loader. */
#ifndef GMUX_EFI_H
#define GMUX_EFI_H

#include "efi_min.h"
#include "../inc/gmux_protocol.h"

/* Fills in Io and keeps the firmware's own timer code away from the gmux until
 * GmuxClose. Returns 0, with nothing to close, if this is not an Apple computer.
 * With MayWrite clear, anything but reading a port is dropped. */
int GmuxOpen(EFI_SYSTEM_TABLE *System, int MayWrite, GMUX_IO *Io, UINTN *Level);
void GmuxClose(EFI_SYSTEM_TABLE *System, UINTN Level);

#endif
