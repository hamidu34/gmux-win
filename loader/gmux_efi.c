#include "gmux_efi.h"

#define T2_GMUX_ADDRESS   0xfe0b0200ull     /* from this Mac's ACPI tables */
#define TPL_NOTIFY        16

static unsigned char Read8(void *Context, unsigned long Offset)
{
    (void)Context;
    return *(volatile unsigned char *)(T2_GMUX_ADDRESS + Offset);
}

static unsigned long Read32(void *Context, unsigned long Offset)
{
    (void)Context;
    return *(volatile unsigned long *)(T2_GMUX_ADDRESS + Offset);
}

static void WriteAny(void *Context, unsigned long Offset, unsigned char Value)
{
    (void)Context;
    *(volatile unsigned char *)(T2_GMUX_ADDRESS + Offset) = Value;
}

static void WriteForReading(void *Context, unsigned long Offset, unsigned char Value)
{
    if (GmuxIsAllowedWrite(Offset, Value)) {
        WriteAny(Context, Offset, Value);
    }
}

static void Pause(void *Context, unsigned long Attempt)
{
    (void)Attempt;
    ((EFI_BOOT_SERVICES *)Context)->Stall(1000);
}

int GmuxOpen(EFI_SYSTEM_TABLE *System, int MayWrite, GMUX_IO *Io, UINTN *Level)
{
    static const CHAR16 apple[] = L"Apple";
    int i;

    /* The address means something else on other computers. */
    for (i = 0; i < 6; i++) {
        if (System->FirmwareVendor[i] != apple[i]) {
            return 0;
        }
    }
    Io->Context = System->BootServices;
    Io->Read8 = Read8;
    Io->Read32 = Read32;
    Io->Write8 = MayWrite ? WriteAny : WriteForReading;
    Io->Pause = Pause;
    *Level = System->BootServices->RaiseTpl(TPL_NOTIFY);
    return 1;
}

void GmuxClose(EFI_SYSTEM_TABLE *System, UINTN Level)
{
    System->BootServices->RestoreTpl(Level);
}
