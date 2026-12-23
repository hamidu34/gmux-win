/*
 * Adds acpi/panel.asl to the firmware's ACPI tables, in memory and for this start only.
 * Linked only into gpuselect-intel.efi.
 *
 * That table brings its own _WAK, the method that Windows calls at every wake from sleep.
 * There can be only one, so the firmware's becomes XWAK, which the new one calls. This is
 * one byte in the DSDT. Everything else goes into new memory: a longer list of tables (XSDT)
 * and the table itself. Only the pointer to that list changes.
 */
#include "acpi.h"
#include "intel.h"
#include "panel_aml.h"

#define HEADER          36u         /* of every table: signature, length, ..., checksum at 9 */
#define CHECKSUM        9
#define LIST_MAX        4096u
#define DSDT_MAX        0x100000u
#define RSDP_SIZE       36u
#define RSDP_LIST       24          /* address of the XSDT */
#define RSDP_CHECKSUM   32          /* of all 36 bytes; the first 20 have their own */
#define FADT_DSDT       40
#define FADT_DSDT_64    140
#define PAGE_SIZE       4096u

#define AML_METHOD      0x14
#define AML_ONE_ARG     1

static UINT8 *Root;                 /* the RSDP */
static UINT8 OldRoot[RSDP_SIZE];
static UINT8 *Dsdt;
static UINT32 WakeName;             /* offset of "_WAK" in the DSDT */
static UINT64 Pages;                /* 0: nothing to take back */
static UINTN PageCount;

static UINT8 Sum(const UINT8 *Bytes, UINT32 Length)
{
    UINT8 sum = 0;

    while (Length-- != 0) {
        sum = (UINT8)(sum + *Bytes++);
    }
    return sum;
}

static void Put64(UINT8 *To, UINT64 Value)
{
    int i;

    for (i = 0; i < 8; i++) {
        *(volatile UINT8 *)&To[i] = (UINT8)(Value >> (8 * i));
    }
}

static int IsTable(const UINT8 *Table, const char *Signature, UINT32 Max)
{
    return Table != NULL && Same(Table, Signature) && Get32(Table + 4) >= HEADER && Get32(Table + 4) <= Max &&
           Sum(Table, Get32(Table + 4)) == 0;
}

/* Is the name at Offset that of a method with one argument, which ends inside the table? */
static int IsWakeMethod(const UINT8 *Table, UINT32 Length, UINT32 Offset)
{
    UINT32 bytes, size, i;

    for (bytes = 1; bytes <= 4; bytes++) {
        const UINT8 *package = Table + Offset - bytes;      /* its length, in 1 to 4 bytes */

        if (package[-1] != AML_METHOD || ((UINT32)package[0] >> 6) != bytes - 1) {
            continue;
        }
        size = package[0] & (bytes == 1 ? 0x3f : 0x0f);
        for (i = 1; i < bytes; i++) {
            size |= (UINT32)package[i] << (8 * i - 4);
        }
        return size > bytes + 5 && size <= Length - (Offset - bytes) && (Table[Offset + 4] & 7) == AML_ONE_ARG;
    }
    return 0;
}

/* Offset of the name of the firmware's only _WAK, or 0. */
static UINT32 FindWake(const UINT8 *Table)
{
    UINT32 length = Get32(Table + 4);
    UINT32 found = 0;
    UINT32 i;

    for (i = HEADER + 5; i + 5 <= length; i++) {
        if (Same(Table + i, "XWAK") || (Same(Table + i, "_WAK") && found != 0)) {
            return 0;
        }
        if (Same(Table + i, "_WAK")) {
            found = i;
        }
    }
    return found != 0 && IsWakeMethod(Table, length, found) ? found : 0;
}

static void Rename(char First)
{
    volatile UINT8 *name = &Dsdt[WakeName];

    *(volatile UINT8 *)&Dsdt[CHECKSUM] = (UINT8)(Dsdt[CHECKSUM] + *name - First);
    *name = (UINT8)First;
}

ACPI_RESULT AddPanelTable(EFI_SYSTEM_TABLE *System)
{
    static const EFI_GUID guid = ACPI_GUID;
    EFI_BOOT_SERVICES *boot = System->BootServices;
    const UINT8 *list, *fadt = NULL;
    UINT64 address = 0xffffffff;
    UINT32 length, room, i;
    UINT8 *newList;

    Root = NULL;
    for (i = 0; i < System->TableCount; i++) {
        if (Get64((const UINT8 *)&System->Tables[i].Guid) == Get64((const UINT8 *)&guid) &&
            Get64((const UINT8 *)&System->Tables[i].Guid + 8) == Get64((const UINT8 *)&guid + 8)) {
            Root = System->Tables[i].Table;
        }
    }
    if (Root == NULL || !Same(Root, "RSD PTR ") || Root[15] < 2 || Get32(Root + 20) != RSDP_SIZE) {
        return ACPI_NO_TABLES;
    }
    list = (const UINT8 *)Get64(Root + RSDP_LIST);
    if (Sum(Root, 20) != 0 || Sum(Root, RSDP_SIZE) != 0 || !IsTable(list, "XSDT", LIST_MAX)) {
        return ACPI_BROKEN;
    }
    length = Get32(list + 4);
    for (i = HEADER; i + 8 <= length; i += 8) {
        const UINT8 *table = (const UINT8 *)Get64(list + i);

        if (table != NULL && Same(table, "FACP")) {
            fadt = table;
        }
    }
    if (!IsTable(fadt, "FACP", LIST_MAX) || Get32(fadt + 4) < FADT_DSDT_64 + 8) {
        return ACPI_BROKEN;
    }
    /* The address is there twice, and Windows may use either. */
    Dsdt = (UINT8 *)Get64(fadt + FADT_DSDT_64);
    if ((UINT64)Dsdt != Get32(fadt + FADT_DSDT) || !IsTable(Dsdt, "DSDT", DSDT_MAX)) {
        return ACPI_BROKEN;
    }
    WakeName = FindWake(Dsdt);
    if (WakeName == 0) {
        return ACPI_NO_WAKE;
    }

    room = (length + 8 + 15) & ~15u;
    PageCount = (room + sizeof(PanelAml) + PAGE_SIZE - 1) / PAGE_SIZE;
    if (EFI_FAILED(boot->AllocatePages(EFI_BELOW_ADDRESS, EFI_ACPI_TABLE_MEMORY, PageCount, &address))) {
        return ACPI_NO_MEMORY;
    }
    newList = (UINT8 *)address;
    boot->SetMem(newList, PageCount * PAGE_SIZE, 0);
    boot->CopyMem(newList, list, length);
    boot->CopyMem(newList + room, PanelAml, sizeof(PanelAml));
    Put64(newList + length, address + room);
    newList[4] = (UINT8)(length + 8);
    newList[5] = (UINT8)((length + 8) >> 8);
    newList[CHECKSUM] = (UINT8)(newList[CHECKSUM] - Sum(newList, length + 8));

    boot->CopyMem(OldRoot, Root, RSDP_SIZE);
    Pages = address;
    Rename('X');
    Put64(Root + RSDP_LIST, address);
    *(volatile UINT8 *)&Root[RSDP_CHECKSUM] = (UINT8)(Root[RSDP_CHECKSUM] - Sum(Root, RSDP_SIZE));
    if (!Same(&Dsdt[WakeName], "XWAK") || Sum(Dsdt, Get32(Dsdt + 4)) != 0 ||
        Get64(Root + RSDP_LIST) != address || Sum(Root, RSDP_SIZE) != 0) {
        TakeBackPanelTable(boot);
        return ACPI_READ_ONLY;
    }
    return ACPI_ADDED;
}

void TakeBackPanelTable(EFI_BOOT_SERVICES *Boot)
{
    if (Pages != 0) {
        Boot->CopyMem(Root, OldRoot, RSDP_SIZE);
        if (Dsdt[WakeName] == 'X') {
            Rename('_');
        }
        Boot->FreePages(Pages, PageCount);
        Pages = 0;
    }
}
