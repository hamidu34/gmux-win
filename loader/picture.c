/*
 * Moves the boot picture into the Intel GPU's memory. Linked only into gpuselect-intel.efi.
 *
 * Windows takes the GPU whose PCI memory holds the boot picture as the start-up GPU, and
 * accepts a built-in panel only from that one (README, "Why the Intel driver fails"). The
 * firmware draws with AMD, so Windows refuses the panel when it is wired to Intel.
 *
 * The picture goes where Intel's own firmware driver would put it: at the start of the
 * memory that is reserved for this GPU. Nobody sees it, because the screen is dark until
 * the Intel driver in Windows lights it. Nothing is stored; a restart undoes it all.
 */
#include "picture.h"

/* The panel's own resolution, 4 bytes per pixel. */
#define WIDTH           3072u
#define HEIGHT          1920u
#define PICTURE_SIZE    (WIDTH * HEIGHT * 4)

/* The GPU's page table (GTT): 8 bytes per page, behind the registers. Page n of the
 * GPU's memory window in PCI space (the aperture) is what entry n points to. */
#define GTT             0x800000
#define GTT_PRESENT     1u
#define PAGE_SIZE       4096u
#define PAGES           (PICTURE_SIZE / PAGE_SIZE)
#define PAGES_AT_ONCE   64
#define GTT_FLUSH       0x101008            /* GFX_FLSH_CNTL in i915 */
_Static_assert(PAGES % PAGES_AT_ONCE == 0, "the last write would go too far");

#define MAX_OUTPUTS     8

static const EFI_GUID OutputGuid = GRAPHICS_OUTPUT_GUID;
static EFI_BOOT_SERVICES *Services;
static EFI_GOP *Outputs[MAX_OUTPUTS];
static EFI_GOP Originals[MAX_OUTPUTS];
static UINTN OutputCount;
static EFI_GOP_INFO Info;
static EFI_GOP_MODE Mode;

/* The answers to Windows' boot programs. There is one mode, and it is always on. */
static EFI_STATUS QueryMode(EFI_GOP *This, UINT32 Number, UINTN *Size, EFI_GOP_INFO **Answer)
{
    EFI_STATUS status;

    (void)This;
    if (Number != 0) {
        return EFI_INVALID_PARAMETER;
    }
    status = Services->AllocatePool(EFI_LOADER_DATA, sizeof(Info), (void **)Answer);
    if (!EFI_FAILED(status)) {
        Services->CopyMem(*Answer, &Info, sizeof(Info));
        *Size = sizeof(Info);
    }
    return status;
}

static EFI_STATUS SetMode(EFI_GOP *This, UINT32 Number)
{
    (void)This;
    return Number == 0 ? EFI_SUCCESS : EFI_UNSUPPORTED;
}

/* The screen is dark, so drawing does nothing and reading gives black. */
static EFI_STATUS Blt(EFI_GOP *This, UINT32 *Buffer, UINT32 Operation, UINTN FromX, UINTN FromY,
                      UINTN ToX, UINTN ToY, UINTN Width, UINTN Height, UINTN RowSize)
{
    UINTN row;

    (void)This; (void)FromX; (void)FromY;
    if (Operation == EFI_BLT_READ) {
        if (RowSize == 0) {
            RowSize = Width * 4;
        }
        for (row = ToY; row < ToY + Height; row++) {
            Services->SetMem((UINT8 *)Buffer + row * RowSize + ToX * 4, Width * 4, 0);
        }
    }
    return EFI_SUCCESS;
}

/* Remembers every graphics output of the firmware. Windows uses the first that suits it. */
static int FindOutputs(void)
{
    EFI_HANDLE *handles = NULL;
    UINTN count = 0;
    UINTN i;

    OutputCount = 0;
    if (EFI_FAILED(Services->LocateHandleBuffer(EFI_BY_PROTOCOL, &OutputGuid, NULL, &count, &handles))) {
        return 0;
    }
    for (i = 0; i < count && count <= MAX_OUTPUTS; i++) {
        if (!EFI_FAILED(Services->HandleProtocol(handles[i], &OutputGuid, (void **)&Outputs[OutputCount]))) {
            Originals[OutputCount] = *Outputs[OutputCount];
            OutputCount++;
        }
    }
    Services->FreePool(handles);
    return OutputCount != 0;
}

/* Points the first pages of the aperture to the reserved memory. */
static int MapPages(EFI_PCI *Pci, UINT64 Registers, UINT32 Reserved)
{
    UINT32 entries[2 * PAGES_AT_ONCE];
    UINT32 flush = 1;
    UINT32 page;
    UINT32 i;

    for (page = 0; page < PAGES; page += PAGES_AT_ONCE) {
        for (i = 0; i < PAGES_AT_ONCE; i++) {
            entries[2 * i] = (Reserved + (page + i) * PAGE_SIZE) | GTT_PRESENT;
            entries[2 * i + 1] = 0;
        }
        if (EFI_FAILED(Pci->WriteMemory(Pci, EFI_PCI_WIDTH_32, Registers + GTT + page * 8,
                                        2 * PAGES_AT_ONCE, entries))) {
            return 0;
        }
    }
    return !EFI_FAILED(Pci->WriteMemory(Pci, EFI_PCI_WIDTH_32, Registers + GTT_FLUSH, 1, &flush));
}

/* Writes the first and the last pixel, then reads both. */
static int HoldsPicture(EFI_PCI *Pci, UINT64 Aperture)
{
    UINT32 first = 0x00123456;
    UINT32 last = 0x00fedcba;
    UINT32 seenFirst = 0;
    UINT32 seenLast = 0;

    return !EFI_FAILED(Pci->WriteMemory(Pci, EFI_PCI_WIDTH_32, Aperture, 1, &first)) &&
           !EFI_FAILED(Pci->WriteMemory(Pci, EFI_PCI_WIDTH_32, Aperture + PICTURE_SIZE - 4, 1, &last)) &&
           !EFI_FAILED(Pci->ReadMemory(Pci, EFI_PCI_WIDTH_32, Aperture, 1, &seenFirst)) &&
           !EFI_FAILED(Pci->ReadMemory(Pci, EFI_PCI_WIDTH_32, Aperture + PICTURE_SIZE - 4, 1, &seenLast)) &&
           seenFirst == first && seenLast == last;
}

int PreparePicture(EFI_BOOT_SERVICES *Boot)
{
    UINT8 config[256];
    EFI_PCI *pci = NULL;
    UINT64 aperture;
    UINT32 reserved;

    Services = Boot;
    if (!FindOutputs() || EFI_FAILED(ReadIntelConfig(Boot, &pci, config))) {
        return 0;
    }
    aperture = Get64(&config[0x18]) & ~0xfull;
    reserved = Get32(&config[0x5c]) & 0xfff00000;
    /* Byte 0x51: reserved memory in units of 32 MB, other units from 0xf0 on. The top
     * bits of byte 0x50: size of the page table. */
    if (aperture == 0 || reserved == 0 || config[0x51] == 0 || config[0x51] >= 0xf0 || (config[0x50] & 0xc0) == 0 ||
        !MapPages(pci, Get64(&config[0x10]) & ~0xfull, reserved) || !HoldsPicture(pci, aperture)) {
        return 0;
    }
    Info.Width = WIDTH;
    Info.Height = HEIGHT;
    Info.Format = EFI_GOP_BGRX;
    Info.RowPixels = WIDTH;
    Mode.ModeCount = 1;
    Mode.Info = &Info;
    Mode.InfoSize = sizeof(Info);
    Mode.Address = aperture;
    Mode.Size = PICTURE_SIZE;
    return 1;
}

void OfferPicture(void)
{
    UINTN i;

    for (i = 0; i < OutputCount; i++) {
        Outputs[i]->QueryMode = QueryMode;
        Outputs[i]->SetMode = SetMode;
        Outputs[i]->Blt = Blt;
        Outputs[i]->Mode = &Mode;
    }
}

void TakeBackPicture(void)
{
    UINTN i;

    for (i = 0; i < OutputCount; i++) {
        *Outputs[i] = Originals[i];
    }
}
