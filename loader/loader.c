/*
 * Tells the Mac's firmware that macOS is starting, so that it leaves the Intel GPU
 * on, describes the panel to the Intel driver (see panel.c), and then starts the
 * Windows boot manager. It looks for Windows on its own partition first and then on
 * the others, so it can also run from a USB stick.
 *
 * When Windows is on another partition (so when run from a USB stick), it also saves
 * a report about the Intel GPU on its own partition: see report.c. It writes nothing
 * else, and no firmware variables (T2 Macs can freeze when those are written during
 * boot). If the Apple part fails it still starts Windows. If Windows cannot be started
 * it returns the error to the firmware.
 *
 * gpuselect.efi leaves the panel on the GPU that the firmware chose. The others are for
 * tests, and do more only when run from a USB stick:
 *   gpuselect-lanes.efi (FOUR_LANES)      sets the Intel port to 4 lanes: lanes.c
 *   gpuselect-intel.efi (PANEL_TO_INTEL)  does that and gives the panel and the boot
 *                                         picture to Intel for this one boot: switch.c.
 *                                         Adds what Windows then needs for the brightness
 *                                         and for waking up: acpi.c
 */
#include "loader.h"
#include "report.h"
#include "picture.h"
#include "acpi.h"

static const EFI_GUID SetOsGuid = APPLE_SET_OS_GUID;
static const EFI_GUID LoadedImageGuid = LOADED_IMAGE_GUID;
static const EFI_GUID DevicePathGuid = DEVICE_PATH_GUID;
static const EFI_GUID FileSystemGuid = FILE_SYSTEM_GUID;
static const CHAR16 WindowsPath[] = WINDOWS_BOOT_MANAGER;

/* The code needs no relocations, but some firmware refuses a file that has none.
 * This absolute address gives it one. */
const void *const RelocationAnchor = &WindowsPath;

#define MAX_DEVICE_PATH 4096

/* Same calls, strings and order as Linux (drivers/firmware/efi/libstub/x86-stub.c). */
static void SignalAppleOs(EFI_BOOT_SERVICES *Boot, APPLE_SIGNAL *Signal)
{
    APPLE_SET_OS *setOs = NULL;

    Signal->ProtocolVersion = 0;
    Signal->Vendor = EFI_SUCCESS;
    Signal->Version = EFI_SUCCESS;

    if (EFI_FAILED(Boot->LocateProtocol(&SetOsGuid, NULL, (void **)&setOs)) || setOs == NULL) {
        return;
    }
    Signal->ProtocolVersion = setOs->Version;
    if (setOs->Version >= 2) {
        Signal->Vendor = setOs->SetOsVendor("Apple Inc.");
    }
    if (setOs->Version >= 1) {
        Signal->Version = setOs->SetOsVersion("Mac OS X 10.9");
    }
}

/* Builds "<Partition>\EFI\Microsoft\Boot\bootmgfw.efi". */
static EFI_STATUS BuildWindowsPath(EFI_BOOT_SERVICES *Boot, EFI_HANDLE Partition, EFI_DEVICE_PATH **Path)
{
    const UINTN fileNode = sizeof(EFI_DEVICE_PATH) + sizeof(WindowsPath);
    EFI_DEVICE_PATH *partition = NULL;
    EFI_DEVICE_PATH *node;
    EFI_STATUS status;
    UINTN prefix = 0;
    UINT8 *buffer = NULL;

    status = Boot->HandleProtocol(Partition, &DevicePathGuid, (void **)&partition);
    if (EFI_FAILED(status)) {
        return status;
    }

    for (;;) {
        UINTN length;

        node = (EFI_DEVICE_PATH *)((UINT8 *)partition + prefix);
        if (node->Type == DEVICE_PATH_END) {
            break;
        }
        length = node->Length[0] | ((UINTN)node->Length[1] << 8);
        if (length < sizeof(EFI_DEVICE_PATH) || prefix + length > MAX_DEVICE_PATH) {
            return EFI_LOAD_ERROR;
        }
        prefix += length;
    }

    status = Boot->AllocatePool(EFI_LOADER_DATA, prefix + fileNode + sizeof(EFI_DEVICE_PATH),
                                (void **)&buffer);
    if (EFI_FAILED(status)) {
        return status;
    }
    Boot->CopyMem(buffer, partition, prefix);

    node = (EFI_DEVICE_PATH *)(buffer + prefix);
    node->Type = DEVICE_PATH_MEDIA;
    node->SubType = DEVICE_PATH_FILE;
    node->Length[0] = (UINT8)fileNode;
    node->Length[1] = (UINT8)(fileNode >> 8);
    Boot->CopyMem(node + 1, WindowsPath, sizeof(WindowsPath));

    node = (EFI_DEVICE_PATH *)(buffer + prefix + fileNode);
    node->Type = DEVICE_PATH_END;
    node->SubType = DEVICE_PATH_END_ALL;
    node->Length[0] = sizeof(EFI_DEVICE_PATH);
    node->Length[1] = 0;

    *Path = (EFI_DEVICE_PATH *)buffer;
    return EFI_SUCCESS;
}

static EFI_STATUS LoadWindows(EFI_BOOT_SERVICES *Boot, EFI_HANDLE Image, EFI_HANDLE Partition, EFI_HANDLE *Windows)
{
    EFI_DEVICE_PATH *path = NULL;
    EFI_STATUS status;

    *Windows = NULL;
    status = BuildWindowsPath(Boot, Partition, &path);
    if (EFI_FAILED(status)) {
        return status;
    }
    status = Boot->LoadImage(0, Image, path, NULL, 0, Windows);
    Boot->FreePool(path);
    if (EFI_FAILED(status) && *Windows != NULL) {
        /* On a security violation the firmware loads the image but forbids it. */
        Boot->UnloadImage(*Windows);
        *Windows = NULL;
    }
    return status;
}

EFI_STATUS EfiMain(EFI_HANDLE Image, EFI_SYSTEM_TABLE *System)
{
    EFI_BOOT_SERVICES *boot = System->BootServices;
    EFI_LOADED_IMAGE *self = NULL;
    APPLE_SIGNAL signal;
    PANEL_RESULT panel;
#ifdef PANEL_TO_INTEL
    SWITCH_RESULT moved;
#endif
    int elsewhere = 0;
    EFI_HANDLE *partitions = NULL;
    EFI_HANDLE windows = NULL;
    EFI_STATUS status;
    UINTN count = 0;
    UINTN i;

    SignalAppleOs(boot, &signal);

    status = boot->HandleProtocol(Image, &LoadedImageGuid, (void **)&self);
    if (EFI_FAILED(status)) {
        return status;
    }
    status = LoadWindows(boot, Image, self->DeviceHandle, &windows);
    if (EFI_FAILED(status) &&
        !EFI_FAILED(boot->LocateHandleBuffer(EFI_BY_PROTOCOL, &FileSystemGuid, NULL, &count, &partitions))) {
        for (i = 0; i < count && EFI_FAILED(status); i++) {
            if (partitions[i] != self->DeviceHandle) {
                status = LoadWindows(boot, Image, partitions[i], &windows);
            }
        }
        boot->FreePool(partitions);
        elsewhere = 1;
    }
    if (EFI_FAILED(status)) {
        return status;
    }
    panel = InstallPanelDescription(boot);
    if (elsewhere) {
        SaveReport(System, self->DeviceHandle, &signal, panel, SWITCH_NOT_TRIED, ACPI_NOT_TRIED);
#if defined(PANEL_TO_INTEL)
        /* Last of all, because the screen goes dark. The report above is safe by now. */
        moved = SwitchPanelToIntel(System, panel);
        SaveReport(System, self->DeviceHandle, &signal, panel, moved,
                   moved == SWITCH_DONE ? AddPanelTable(System) : ACPI_NOT_TRIED);
#elif defined(FOUR_LANES)
        SaveReport(System, self->DeviceHandle, &signal, panel, SetFourLanes(boot, panel), ACPI_NOT_TRIED);
#endif
    }
    status = boot->StartImage(windows, NULL, NULL);
#ifdef PANEL_TO_INTEL
    /* Windows did not start, and the firmware goes on without this loader. */
    TakeBackPicture();
    TakeBackPanelTable(boot);
#endif
    return status;
}
