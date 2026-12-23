/*
 * Reads what the firmware tells an operating system about the Intel GPU, its panel and
 * the boot picture, and how the gmux is wired, and saves it as one file.
 *
 * It only reads: it calls no write function of the root bridge, and the gmux gets
 * nothing but read commands.
 */
#include "report.h"
#include "gmux_efi.h"
#include "intel.h"

static const EFI_GUID FileSystemGuid = FILE_SYSTEM_GUID;
static const EFI_GUID OutputGuid = GRAPHICS_OUTPUT_GUID;
static const CHAR16 ReportFile[] = REPORT_FILE;

static void ReadGmux(EFI_SYSTEM_TABLE *System, GPU_REPORT *Report)
{
    GMUX_IO io;
    UINTN level;

    Report->GmuxResult = GMUX_ABSENT;
    if (GmuxOpen(System, 0, &io, &level)) {
        Report->GmuxResult = GmuxReadState(&io, &Report->Gmux);
        GmuxClose(System, level);
    }
}

static void ReadRegisters(EFI_PCI *Pci, GPU_REPORT *Report)
{
#define REPORT_OFFSET(offset, name) offset,
    static const UINT32 offsets[] = { REPORT_REGISTERS(REPORT_OFFSET) };
    UINT32 i;

    if ((Report->IntelPci[4] & 2) == 0) {
        return;     /* the GPU does not answer to memory reads */
    }
    Report->RegisterBase = Get64(&Report->IntelPci[0x10]) & ~0xfull;
    for (i = 0; i < REPORT_REGISTER_COUNT && !EFI_FAILED(Report->RegisterStatus); i++) {
        Report->RegisterStatus = Pci->ReadMemory(Pci, EFI_PCI_WIDTH_32, Report->RegisterBase + offsets[i],
                                                 1, &Report->Registers[i]);
    }
}

static void ReadOpRegion(EFI_BOOT_SERVICES *Boot, GPU_REPORT *Report)
{
    const UINT8 *region;
    UINT64 address;
    UINT32 size;

    Report->OpRegionAddress = OpRegionAddress(Report->IntelPci);
    if (Report->OpRegionAddress == 0) {
        return;
    }
    region = (const UINT8 *)(UINTN)Report->OpRegionAddress;
    if (!Same(region, "IntelGraphicsMem")) {
        Boot->CopyMem(Report->OpRegion, region, 16);
        return;
    }
    Boot->CopyMem(Report->OpRegion, region, OPREGION_SIZE);

    address = Get64(&Report->OpRegion[OPREGION_VBT_FAR]);
    size = Get32(&Report->OpRegion[OPREGION_VBT_FAR + 8]);
    if (Report->OpRegion[OPREGION_VERSION + 1] < 2 || address == 0 || size == 0) {
        return;
    }
    if (Report->OpRegion[OPREGION_VERSION + 1] > 2 || Report->OpRegion[OPREGION_VERSION] >= 1) {
        address += Report->OpRegionAddress;     /* relative since version 2.1 */
    }
    Report->VbtAddress = address;
    Report->VbtSize = size;
    if (size <= VBT_MAX && address < 0x100000000ull - VBT_MAX && Same((const void *)address, "$VBT")) {
        Boot->CopyMem(Report->Vbt, (const void *)address, size);
    }
}

static void ReadOutputs(EFI_BOOT_SERVICES *Boot, GPU_REPORT *Report)
{
    EFI_HANDLE *handles = NULL;
    UINTN count = 0;
    UINTN i;

    if (EFI_FAILED(Boot->LocateHandleBuffer(EFI_BY_PROTOCOL, &OutputGuid, NULL, &count, &handles))) {
        return;
    }
    Report->OutputCount = (UINT32)count;
    for (i = 0; i < count && i < REPORT_OUTPUTS; i++) {
        REPORT_OUTPUT *to = &Report->Outputs[i];
        EFI_GOP *output = NULL;

        if (!EFI_FAILED(Boot->HandleProtocol(handles[i], &OutputGuid, (void **)&output)) &&
            output->Mode != NULL && output->Mode->Info != NULL) {
            to->Address = output->Mode->Address;
            to->Size = output->Mode->Size;
            to->Width = output->Mode->Info->Width;
            to->Height = output->Mode->Info->Height;
            to->RowPixels = output->Mode->Info->RowPixels;
            to->Format = output->Mode->Info->Format;
        }
    }
    Boot->FreePool(handles);
}

static void WriteReport(EFI_BOOT_SERVICES *Boot, EFI_HANDLE Partition, const GPU_REPORT *Report)
{
    EFI_FILE_SYSTEM *volume = NULL;
    EFI_FILE *root = NULL;
    EFI_FILE *file = NULL;
    UINTN size = sizeof(*Report);

    if (EFI_FAILED(Boot->HandleProtocol(Partition, &FileSystemGuid, (void **)&volume)) ||
        EFI_FAILED(volume->OpenVolume(volume, &root))) {
        return;
    }
    if (!EFI_FAILED(root->Open(root, &file, ReportFile, EFI_FILE_CREATE_READ_WRITE, 0))) {
        file->Write(file, &size, Report);
        file->Close(file);
    }
    root->Close(root);
}

void SaveReport(EFI_SYSTEM_TABLE *System, EFI_HANDLE Partition, const APPLE_SIGNAL *Signal, PANEL_RESULT Panel,
                SWITCH_RESULT Switch, ACPI_RESULT Acpi)
{
    EFI_BOOT_SERVICES *boot = System->BootServices;
    GPU_REPORT *report = NULL;
    EFI_PCI *pci = NULL;

    if (EFI_FAILED(boot->AllocatePool(EFI_LOADER_DATA, sizeof(*report), (void **)&report))) {
        return;
    }
    boot->SetMem(report, sizeof(*report), 0);
    report->Magic = REPORT_MAGIC;
    report->Signal = *Signal;
    report->PanelResult = Panel;
    report->SwitchResult = Switch;
    report->AcpiResult = Acpi;

    report->PciStatus = ReadIntelConfig(boot, &pci, report->IntelPci);
    if (!EFI_FAILED(report->PciStatus) && Get32(report->IntelPci) == INTEL_UHD_630) {
        ReadRegisters(pci, report);
        ReadOpRegion(boot, report);
    }
    ReadOutputs(boot, report);
    ReadGmux(System, report);

    WriteReport(boot, Partition, report);
    boot->FreePool(report);
}
