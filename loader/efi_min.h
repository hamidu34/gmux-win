/* The few UEFI definitions that the loader uses, laid out as in the UEFI spec.
 * Table slots that it does not use are kept as padding. x64 only. */
#ifndef EFI_MIN_H
#define EFI_MIN_H

#include <stddef.h>

typedef unsigned char UINT8;
typedef unsigned int UINT32;
typedef unsigned long long UINT64;
typedef UINT64 UINTN;
typedef UINT64 EFI_STATUS;
typedef void *EFI_HANDLE;
typedef wchar_t CHAR16;

typedef struct { UINT32 A; unsigned short B, C; UINT8 D[8]; } EFI_GUID;

#define EFI_SUCCESS            0ull
#define EFI_ERR(n)             (0x8000000000000000ull | (n))
#define EFI_LOAD_ERROR         EFI_ERR(1)
#define EFI_INVALID_PARAMETER  EFI_ERR(2)
#define EFI_UNSUPPORTED        EFI_ERR(3)
#define EFI_OUT_OF_RESOURCES   EFI_ERR(9)
#define EFI_NOT_FOUND          EFI_ERR(14)
#define EFI_SECURITY_VIOLATION EFI_ERR(26)
#define EFI_FAILED(s)          (((s) >> 63) != 0)

#define EFI_LOADER_DATA        2
#define EFI_BY_PROTOCOL        2
#define EFI_ACPI_TABLE_MEMORY  9       /* EfiACPIReclaimMemory */
#define EFI_BELOW_ADDRESS      1       /* AllocateMaxAddress */

typedef struct { UINT8 Type, SubType, Length[2]; } EFI_DEVICE_PATH;
#define DEVICE_PATH_MEDIA      0x04
#define DEVICE_PATH_FILE       0x04
#define DEVICE_PATH_END        0x7f
#define DEVICE_PATH_END_ALL    0xff

typedef struct {
    UINT64 Header[3];
    UINTN (*RaiseTpl)(UINTN Level);
    void (*RestoreTpl)(UINTN Level);
    EFI_STATUS (*AllocatePages)(UINT32 How, UINT32 Type, UINTN Pages, UINT64 *Address);
    EFI_STATUS (*FreePages)(UINT64 Address, UINTN Pages);
    void *Slots1;
    EFI_STATUS (*AllocatePool)(UINT32 Type, UINTN Size, void **Buffer);
    EFI_STATUS (*FreePool)(void *Buffer);
    void *Slots2[9];
    EFI_STATUS (*HandleProtocol)(EFI_HANDLE Handle, const EFI_GUID *Protocol, void **Interface);
    void *Slots3[5];
    EFI_STATUS (*LoadImage)(UINT8 BootPolicy, EFI_HANDLE Parent, EFI_DEVICE_PATH *Path,
                            void *Source, UINTN SourceSize, EFI_HANDLE *Image);
    EFI_STATUS (*StartImage)(EFI_HANDLE Image, UINTN *ExitDataSize, CHAR16 **ExitData);
    void *Exit;
    EFI_STATUS (*UnloadImage)(EFI_HANDLE Image);
    void *Slots4[2];
    EFI_STATUS (*Stall)(UINTN Microseconds);
    void *Slots6[7];
    EFI_STATUS (*LocateHandleBuffer)(UINT32 SearchType, const EFI_GUID *Protocol, void *SearchKey,
                                     UINTN *Count, EFI_HANDLE **Handles);
    EFI_STATUS (*LocateProtocol)(const EFI_GUID *Protocol, void *Registration, void **Interface);
    void *Slots5[3];
    void (*CopyMem)(void *Destination, const void *Source, UINTN Length);
    void (*SetMem)(void *Buffer, UINTN Length, UINT8 Value);
} EFI_BOOT_SERVICES;

typedef struct { EFI_GUID Guid; void *Table; } EFI_CONFIGURATION_TABLE;

typedef struct {
    UINT64 Header[3];
    CHAR16 *FirmwareVendor;
    UINT32 FirmwareRevision;
    void *Console[6];
    void *RuntimeServices;      /* never used: see loader.c */
    EFI_BOOT_SERVICES *BootServices;
    UINTN TableCount;
    EFI_CONFIGURATION_TABLE *Tables;
} EFI_SYSTEM_TABLE;

typedef struct {
    UINT32 Revision;
    EFI_HANDLE ParentHandle;
    EFI_SYSTEM_TABLE *SystemTable;
    EFI_HANDLE DeviceHandle;
} EFI_LOADED_IMAGE;     /* later fields are not used */

typedef struct EFI_FILE {
    UINT64 Revision;
    EFI_STATUS (*Open)(struct EFI_FILE *This, struct EFI_FILE **File, const CHAR16 *Name, UINT64 Mode, UINT64 Attributes);
    EFI_STATUS (*Close)(struct EFI_FILE *This);
    void *Slots1[2];
    EFI_STATUS (*Write)(struct EFI_FILE *This, UINTN *Size, const void *Buffer);
} EFI_FILE;             /* later fields are not used */
#define EFI_FILE_CREATE_READ_WRITE 0x8000000000000003ull

typedef struct EFI_FILE_SYSTEM {
    UINT64 Revision;
    EFI_STATUS (*OpenVolume)(struct EFI_FILE_SYSTEM *This, EFI_FILE **Root);
} EFI_FILE_SYSTEM;

/* EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL */
struct EFI_PCI;
typedef EFI_STATUS (*EFI_PCI_ACCESS)(struct EFI_PCI *This, UINT32 Width, UINT64 Address, UINTN Count, void *Buffer);
typedef struct EFI_PCI {
    void *Slots1[3];
    EFI_PCI_ACCESS ReadMemory;
    EFI_PCI_ACCESS WriteMemory;
    void *Slots2[2];
    EFI_PCI_ACCESS ReadConfig;
} EFI_PCI;              /* the other write functions and later fields are not used */
#define EFI_PCI_WIDTH_32 2

/* EFI_GRAPHICS_OUTPUT_PROTOCOL: the screen, for boot programs. */
typedef struct {
    UINT32 Version, Width, Height, Format, Masks[4], RowPixels;
} EFI_GOP_INFO;
#define EFI_GOP_BGRX 1

typedef struct {
    UINT32 ModeCount, Current;
    EFI_GOP_INFO *Info;
    UINTN InfoSize;
    UINT64 Address;             /* of the picture in memory */
    UINTN Size;
} EFI_GOP_MODE;

typedef struct EFI_GOP {
    EFI_STATUS (*QueryMode)(struct EFI_GOP *This, UINT32 Number, UINTN *Size, EFI_GOP_INFO **Answer);
    EFI_STATUS (*SetMode)(struct EFI_GOP *This, UINT32 Number);
    EFI_STATUS (*Blt)(struct EFI_GOP *This, UINT32 *Buffer, UINT32 Operation, UINTN FromX, UINTN FromY,
                      UINTN ToX, UINTN ToY, UINTN Width, UINTN Height, UINTN RowSize);
    EFI_GOP_MODE *Mode;
} EFI_GOP;
#define EFI_BLT_READ 1          /* from the screen to the buffer */

/* Offsets from the UEFI specification. A wrong slot would call the wrong function. */
#define AT(type, field, offset) \
    _Static_assert(offsetof(type, field) == (offset), #type "." #field " is misplaced")
AT(EFI_BOOT_SERVICES, RaiseTpl, 0x18);
AT(EFI_BOOT_SERVICES, RestoreTpl, 0x20);
AT(EFI_BOOT_SERVICES, AllocatePages, 0x28);
AT(EFI_BOOT_SERVICES, FreePages, 0x30);
AT(EFI_BOOT_SERVICES, AllocatePool, 0x40);
AT(EFI_BOOT_SERVICES, FreePool, 0x48);
AT(EFI_BOOT_SERVICES, HandleProtocol, 0x98);
AT(EFI_BOOT_SERVICES, LoadImage, 0xc8);
AT(EFI_BOOT_SERVICES, StartImage, 0xd0);
AT(EFI_BOOT_SERVICES, UnloadImage, 0xe0);
AT(EFI_BOOT_SERVICES, Stall, 0xf8);
AT(EFI_BOOT_SERVICES, LocateHandleBuffer, 0x138);
AT(EFI_BOOT_SERVICES, LocateProtocol, 0x140);
AT(EFI_BOOT_SERVICES, CopyMem, 0x160);
AT(EFI_BOOT_SERVICES, SetMem, 0x168);
AT(EFI_SYSTEM_TABLE, FirmwareVendor, 0x18);
AT(EFI_SYSTEM_TABLE, RuntimeServices, 0x58);
AT(EFI_SYSTEM_TABLE, BootServices, 0x60);
AT(EFI_SYSTEM_TABLE, TableCount, 0x68);
AT(EFI_SYSTEM_TABLE, Tables, 0x70);
AT(EFI_CONFIGURATION_TABLE, Table, 0x10);
AT(EFI_LOADED_IMAGE, DeviceHandle, 0x18);
AT(EFI_FILE, Open, 0x08);
AT(EFI_FILE, Close, 0x10);
AT(EFI_FILE, Write, 0x28);
AT(EFI_FILE_SYSTEM, OpenVolume, 0x08);
AT(EFI_PCI, ReadMemory, 0x18);
AT(EFI_PCI, WriteMemory, 0x20);
AT(EFI_PCI, ReadConfig, 0x38);
AT(EFI_GOP_INFO, RowPixels, 0x20);
AT(EFI_GOP_MODE, Info, 0x08);
AT(EFI_GOP_MODE, Address, 0x18);
AT(EFI_GOP_MODE, Size, 0x20);
AT(EFI_GOP, SetMode, 0x08);
AT(EFI_GOP, Blt, 0x10);
AT(EFI_GOP, Mode, 0x18);

#endif
