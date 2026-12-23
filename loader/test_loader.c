/* Runs a finished loader (gpuselect.efi, -lanes or -intel) inside Windows, against a
 * pretend firmware. A second argument names a file with a real DSDT to use in it.
 * Every call is written to a log, so the order can be checked too. */
#define WIN32_LEAN_AND_MEAN
#define NOUSER
#define NOGDI
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "loader.h"
#include "report.h"
#include "vbt.h"
#include "panel_aml.h"

static int failures;
static char calls[512];
#define CHECK(c) do { if (!(c)) { failures++; printf("  FAIL line %d: %s\n      log: %s\n", __LINE__, #c, calls); } } while (0)
static void Log(const char *s) { strcat_s(calls, sizeof(calls), s); strcat_s(calls, sizeof(calls), " "); }

static EFI_STATUS (*entry)(EFI_HANDLE, EFI_SYSTEM_TABLE *);

/* Partitions: "own" holds the loader. Each has its own device path. */
enum { OWN, OTHER1, OTHER2, PARTITIONS };
static int partition[PARTITIONS];
static const UINT8 *partitionPath[PARTITIONS];
static int imageHandle, windowsHandle;

/* Pretend firmware settings, reset before each case. */
static UINT64 protocolVersion;      /* 0 = no Apple protocol */
static EFI_STATUS setOsResult, poolResult, searchResult;
static EFI_STATUS loadResult[PARTITIONS];
static int imageDespiteError, allocations, badCalls;
static const wchar_t *vendor;
static UINT8 seenPath[512];
static size_t seenPathSize;

static const EFI_GUID setOsGuid = APPLE_SET_OS_GUID, loadedGuid = LOADED_IMAGE_GUID,
    pathGuid = DEVICE_PATH_GUID, fileSystemGuid = FILE_SYSTEM_GUID, pciGuid = PCI_ROOT_BRIDGE_GUID,
    outputGuid = GRAPHICS_OUTPUT_GUID;

/* PCI root, PCI device, partition node (its last byte is the partition number), end marker. */
#define PATH(n) { 0x02, 0x01, 0x0c, 0x00, 0xd0, 0x41, 0x03, 0x0a, 0, 0, 0, 0, \
                  0x01, 0x01, 0x06, 0x00, 0x00, 0x1b, \
                  0x04, 0x01, 0x08, 0x00, 1, 2, 3, n, \
                  0x7f, 0xff, 0x04, 0x00 }
static const UINT8 goodPath[PARTITIONS][30] = { PATH(OWN), PATH(OTHER1), PATH(OTHER2) };
#define PREFIX (sizeof(goodPath[0]) - 4)
static const UINT8 zeroLengthPath[] = { 0x02, 0x01, 0x00, 0x00, 0x7f, 0xff, 0x04, 0x00 };
static UINT8 endlessPath[8192];

static EFI_STATUS SetVersion(const char *v) { Log(strcmp(v, "Mac OS X 10.9") ? "version?" : "version"); return setOsResult; }
static EFI_STATUS SetVendor(const char *v) { Log(strcmp(v, "Apple Inc.") ? "vendor?" : "vendor"); return setOsResult; }

/* Pretend hardware: memory at the real addresses of the gmux and the OpRegion. */
#define GMUX_PAGE     0xfe0b0000ull
#define GMUX          ((volatile UINT8 *)(GMUX_PAGE + 0x200))
#define OPREGION      0x7a000000ull     /* with room for a VBT behind it */
#define REGISTER_BASE 0x90000000ull
static UINT8 intelPci[256];
static UINTN level;
static int gmuxStuck, gmuxCommands, openFiles;
static int intelVersion;                    /* testing the loader that moves the panel */
static int lanesVersion;                    /* testing the one that only sets 4 lanes */
static UINT8 muxDisplay, muxDdc;            /* odd display: AMD */
static int muxIgnoresSwitch, muxHangsOnSwitch, lanesFixed;
static UINT32 portA;                        /* DDI_BUF_CTL_A */

/* The Intel GPU's memory window (aperture) leads through its page table to the reserved memory. */
#define APERTURE        0xa0000000ull
#define APERTURE_PAGES  0x10000             /* 256 MB */
#define RESERVED        0x7c000000ull
#define RESERVED_SIZE   0x4000000
#define PICTURE_BYTES   (3072 * 1920 * 4)
static UINT64 *pageTable;
static UINT8 *reservedMemory;
static int mapping, flushed, tried;         /* since the last case began */
static int mapFails, flushFails, deadPage;  /* deadPage: page of the aperture that reads as ones, or -1 */

/* The firmware's graphics outputs, which draw with AMD. */
#define AMD_PICTURE     0xb0000000ull
#define OUTPUTS_MAX     9
static EFI_GOP outputs[OUTPUTS_MAX], firmwareOutput;
static int outputCount;
static EFI_STATUS outputsResult, startResult;
static struct { UINT64 Address, Size; UINT32 Width, Height, RowPixels, Format; } seen;  /* by Windows */
static EFI_STATUS pciResult, volumeResult, openResult, writeResult, registerResult, reportPoolResult;
static GPU_REPORT saved;
static UINT8 regionBefore[OPREGION_SIZE];
static UINT8 vbtAtStart;       /* first byte of the VBT when Windows starts */

/* The firmware's ACPI tables, and the page that it hands out for new ones. */
#define ACPI_SIZE       0x10000
#define ACPI_NEW        0x7b100000ull
#define RSDP            (acpi + 0x10)
#define XSDT            (acpi + 0x100)
#define FADT            (acpi + 0x200)
#define OTHER_TABLE     (acpi + 0x400)
#define DSDT            (acpi + 0x800)
static UINT8 *const acpi = (UINT8 *)0x7b000000ull;
static UINT8 acpiBefore[ACPI_SIZE], realDsdt[ACPI_SIZE - 0x800];
static size_t realDsdtSize;
static UINT32 wakeAt;                       /* offset of _WAK in the DSDT */
static EFI_CONFIGURATION_TABLE configuration[3];
static EFI_STATUS pagesResult;
static UINTN pagesUsed;
static struct { int Valid, Count, Added, Renamed, Clean; } acpiSeen;       /* by Windows */

static int MapHardware(void)
{
    if (VirtualAlloc((void *)GMUX_PAGE, 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) != NULL &&
        VirtualAlloc((void *)OPREGION, 0x20000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) != NULL &&
        VirtualAlloc(acpi, ACPI_SIZE, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) != NULL &&
        VirtualAlloc((void *)ACPI_NEW, 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) != NULL &&
        (pageTable = malloc(APERTURE_PAGES * sizeof(*pageTable))) != NULL &&
        (reservedMemory = malloc(RESERVED_SIZE)) != NULL) return 1;
    printf("cannot place the pretend hardware: error %lu\n", GetLastError());
    return 0;
}

static void Put32(UINT8 *p, UINT32 v) { memcpy(p, &v, 4); }
static void Put64(UINT8 *p, UINT64 v) { memcpy(p, &v, 8); }

static UINT8 SumOf(const UINT8 *p, size_t n) { UINT8 s = 0; while (n-- != 0) s = (UINT8)(s + *p++); return s; }
static void Seal(UINT8 *table) { table[9] = (UINT8)(table[9] - SumOf(table, *(UINT32 *)(table + 4))); }
static void SealRoot(void) { RSDP[8] = (UINT8)(RSDP[8] - SumOf(RSDP, 20)); RSDP[32] = (UINT8)(RSDP[32] - SumOf(RSDP, 36)); }
static void KeepAcpi(void) { memcpy(acpiBefore, acpi, ACPI_SIZE); }

/* A DSDT with a short method, then _WAK with a length in 2 bytes, as on the Mac. */
static void ResetAcpi(void)
{
    static const EFI_GUID acpiGuid = ACPI_GUID, smbios = { 0xeb9d2d31, 0x2d88, 0x11d3, { 0x9a, 0x16, 0, 0x90, 0x27, 0x3f, 0xc1, 0x4d } };
    const UINT8 *lists[] = { OTHER_TABLE, FADT, OTHER_TABLE };
    int i;

    memset(acpi, 0, ACPI_SIZE);
    memcpy(DSDT, "DSDT", 4);
    memset(DSDT + 36, 0xa3, 200);
    memcpy(DSDT + 36, "\x14\x08_PTS\x01\xa3\xa3", 9);
    memcpy(DSDT + 60, "\x14\x42\x05_WAK\x01", 8);
    wakeAt = 63;
    Put32(DSDT + 4, 236);
    Seal(DSDT);
    if (realDsdtSize != 0) {
        memcpy(DSDT, realDsdt, realDsdtSize);
        for (wakeAt = 36; memcmp(DSDT + wakeAt, "_WAK", 4) != 0; wakeAt++) { }
    }
    memcpy(OTHER_TABLE, "SSDT", 4);
    Put32(OTHER_TABLE + 4, 40);
    Seal(OTHER_TABLE);
    memcpy(FADT, "FACP", 4);
    Put32(FADT + 4, 244);
    Put32(FADT + 40, (UINT32)(UINT64)DSDT);
    Put64(FADT + 140, (UINT64)DSDT);
    Seal(FADT);
    memcpy(XSDT, "XSDT", 4);
    Put32(XSDT + 4, 36 + sizeof(lists));
    for (i = 0; i < 3; i++) Put64(XSDT + 36 + 8 * i, (UINT64)lists[i]);
    Seal(XSDT);
    memcpy(RSDP, "RSD PTR ", 8);
    RSDP[15] = 2;
    Put32(RSDP + 20, 36);
    Put64(RSDP + 24, (UINT64)XSDT);
    SealRoot();
    KeepAcpi();
    configuration[0].Guid = configuration[2].Guid = smbios;
    configuration[1].Guid = acpiGuid;
    configuration[0].Table = configuration[2].Table = NULL;
    configuration[1].Table = RSDP;
    pagesResult = EFI_SUCCESS;
    pagesUsed = 0;
    memset(&acpiSeen, 0, sizeof(acpiSeen));
}

/* Follows the tables the way Windows does. */
static void LookAtAcpi(void)
{
    const UINT8 *list = (const UINT8 *)*(UINT64 *)(RSDP + 24), *last;
    UINT32 length = *(UINT32 *)(list + 4);
    size_t i;

    acpiSeen.Valid = SumOf(RSDP, 20) == 0 && SumOf(RSDP, 36) == 0 && memcmp(list, "XSDT", 4) == 0 && SumOf(list, length) == 0 &&
                     SumOf(DSDT, *(UINT32 *)(DSDT + 4)) == 0 && memcmp(list + 36, acpiBefore + 0x100 + 36, 24) == 0;
    acpiSeen.Count = (length - 36) / 8;
    last = (const UINT8 *)*(UINT64 *)(list + length - 8);
    acpiSeen.Added = memcmp(last, PanelAml, sizeof(PanelAml)) == 0;
    acpiSeen.Renamed = memcmp(DSDT + wakeAt, "XWAK", 4) == 0;
    /* Apart from the pointer to the list, the name and the checksums, nothing may differ. */
    acpiSeen.Clean = 1;
    for (i = 0; i < ACPI_SIZE; i++) {
        size_t root = i - 0x10, dsdt = i - 0x800;
        if (acpi[i] != acpiBefore[i] && !(root >= 24 && root < 33) && dsdt != 9 && dsdt != wakeAt) acpiSeen.Clean = 0;
    }
}

/* The firmware's own answers. Setting a mode brings its picture back. */
static EFI_GOP_INFO amdInfo = { 0, 3584, 2240, EFI_GOP_BGRX, { 0 }, 3584 };
static EFI_GOP_MODE amdMode;
static EFI_STATUS AmdQueryMode(EFI_GOP *g, UINT32 n, UINTN *size, EFI_GOP_INFO **out)
{
    (void)g;
    if (n != 0) return EFI_INVALID_PARAMETER;
    *out = malloc(sizeof(amdInfo));
    allocations++;
    **out = amdInfo;
    *size = sizeof(amdInfo);
    return EFI_SUCCESS;
}
static EFI_STATUS AmdSetMode(EFI_GOP *g, UINT32 n) { g->Mode = &amdMode; return n == 0 ? EFI_SUCCESS : EFI_UNSUPPORTED; }
static EFI_STATUS AmdBlt(EFI_GOP *g, UINT32 *b, UINT32 op, UINTN fx, UINTN fy, UINTN tx, UINTN ty, UINTN w, UINTN h, UINTN row)
{ (void)g; (void)b; (void)op; (void)fx; (void)fy; (void)tx; (void)ty; (void)w; (void)h; (void)row; return EFI_SUCCESS; }

static void ResetHardware(void)
{
    int i;

    amdMode.ModeCount = 1;
    amdMode.Info = &amdInfo;
    amdMode.InfoSize = sizeof(amdInfo);
    amdMode.Address = AMD_PICTURE;
    amdMode.Size = 3584 * 2240 * 4;
    firmwareOutput.QueryMode = AmdQueryMode;
    firmwareOutput.SetMode = AmdSetMode;
    firmwareOutput.Blt = AmdBlt;
    firmwareOutput.Mode = &amdMode;
    for (i = 0; i < OUTPUTS_MAX; i++) outputs[i] = firmwareOutput;
    outputCount = 2;
    outputsResult = startResult = EFI_SUCCESS;
    memset(&seen, 0, sizeof(seen));
    memset(pageTable, 0, APERTURE_PAGES * sizeof(*pageTable));
    memset(reservedMemory, 0xee, RESERVED_SIZE);
    mapping = flushed = tried = mapFails = flushFails = 0;
    deadPage = -1;

    vendor = L"Apple";
    level = 4;
    gmuxStuck = gmuxCommands = openFiles = 0;
    pciResult = volumeResult = openResult = writeResult = registerResult = reportPoolResult = EFI_SUCCESS;
    memset(&saved, 0, sizeof(saved));
    memset((void *)GMUX, 0, 16);
    muxDisplay = 5;
    muxDdc = 0;
    muxIgnoresSwitch = muxHangsOnSwitch = lanesFixed = 0;
    portA = 0x81;

    memset(intelPci, 0, sizeof(intelPci));
    Put32(intelPci, 0x3e9b8086);
    intelPci[4] = 6;
    Put32(&intelPci[0x2c], 0x019c106b);
    Put64(&intelPci[0x10], REGISTER_BASE | 4);
    Put32(&intelPci[0xfc], (UINT32)OPREGION);
    Put64(&intelPci[0x18], APERTURE | 0xc);
    Put32(&intelPci[0x50], 0x02c1);
    Put32(&intelPci[0x5c], (UINT32)RESERVED | 1);

    memset((void *)OPREGION, 0, 0x20000);
    memcpy((void *)OPREGION, "IntelGraphicsMem", 16);
    *(UINT8 *)(OPREGION + 0x17) = 2;
    Put32((UINT8 *)(OPREGION + 0x10), 8);
    Put32((UINT8 *)(OPREGION + 0x58), 0x1f);
    memcpy(regionBefore, (void *)OPREGION, OPREGION_SIZE);
    vbtAtStart = 0;
    ResetAcpi();
}

/* Only the loader that moves the panel may write, and only these two ports. */
static void GmuxWrite(UINT8 port, UINT8 value)
{
    char text[32];

    if (!intelVersion || !((port == 0x28 && (value == 1 || value == 2)) || (port == 0x10 && (value == 2 || value == 3)))) {
        badCalls++;
        return;
    }
    sprintf_s(text, sizeof(text), "%s=%s", port == 0x28 ? "ddc" : "display", value == (port == 0x28 ? 1 : 2) ? "intel" : "amd");
    Log(text);
    if (muxIgnoresSwitch) return;
    if (port == 0x28) muxDdc = value;
    else muxDisplay = value == 2 ? 4 : 5;
}

/* The gmux answers while the loader waits. */
static EFI_STATUS Stall(UINTN us)
{
    const struct { UINT8 port, size; UINT32 value; } ports[] = {
        { 0x04, 4, 0x05000000 }, { 0x10, 1, muxDisplay }, { 0x28, 1, muxDdc }, { 0x40, 1, 1 },
        { 0x50, 1, 3 }, { 0x70, 4, 0xffff }, { 0x74, 4, 29490 } };
    size_t i;

    if (us == 0 || us > 10000 || level != 16) badCalls++;
    if (gmuxStuck || GMUX[0x0f] == 0) return EFI_SUCCESS;
    if (GMUX[0x0f] == 0x41) {
        if (muxHangsOnSwitch) return EFI_SUCCESS;
        GmuxWrite(GMUX[0x0e], GMUX[0]);
        GMUX[0x0f] = 0;
        return EFI_SUCCESS;
    }
    for (i = 0; i < sizeof(ports) / sizeof(ports[0]); i++) {
        if (ports[i].port != GMUX[0x0e]) continue;
        /* Anything else must be a read of the right size. */
        if (GMUX[0x0f] != ports[i].size) badCalls++;
        if (ports[i].size == 1) GMUX[0] = (UINT8)ports[i].value;
        else *(volatile UINT32 *)GMUX = _byteswap_ulong(ports[i].value);
        gmuxCommands++;
        GMUX[0x0f] = 0;
        return EFI_SUCCESS;
    }
    badCalls++;
    return EFI_SUCCESS;
}
static UINTN RaiseTpl(UINTN n) { UINTN old = level; if (n < old) badCalls++; level = n; return old; }
static void RestoreTpl(UINTN n) { level = n; }

static EFI_STATUS ReadConfig(EFI_PCI *p, UINT32 width, UINT64 address, UINTN count, void *out)
{
    (void)p;
    if (width != 2 || address != 0x20000 || count != 64) badCalls++;
    memcpy(out, intelPci, sizeof(intelPci));
    return EFI_SUCCESS;
}
#define TABLE (REGISTER_BASE + 0x800000)
#define IN_TABLE(a) ((a) >= TABLE && (a) < TABLE + APERTURE_PAGES * 8)
#define IN_APERTURE(a) ((a) >= APERTURE && (a) < APERTURE + APERTURE_PAGES * 4096ull)
/* What the page table makes of an address in the aperture. NULL: nothing there. */
static UINT32 *Behind(UINT64 address)
{
    UINT64 page = (address - APERTURE) / 4096, target = pageTable[page] & ~0xfffull;

    if (!tried) Log("try");
    tried = 1;
    if (!intelVersion || !flushed || (pageTable[page] & 0xfff) != 1 || target < RESERVED || target >= RESERVED + RESERVED_SIZE) {
        badCalls++;
        return NULL;
    }
    return (UINT32 *)(reservedMemory + (target - RESERVED) + address % 4096);
}

static EFI_STATUS ReadMemory(EFI_PCI *p, UINT32 width, UINT64 address, UINTN count, void *out)
{
    (void)p;
    if (width == 2 && count == 1 && IN_APERTURE(address)) {
        UINT32 *from = Behind(address);
        *(UINT32 *)out = from == NULL || (int)((address - APERTURE) / 4096) == deadPage ? 0xffffffff : *from;
        return EFI_SUCCESS;
    }
    if (width != 2 || count != 1 || address < REGISTER_BASE || (address >= REGISTER_BASE + 0x200000 && !IN_TABLE(address))) badCalls++;
    if (EFI_FAILED(registerResult)) return registerResult;
    if (IN_TABLE(address)) { memcpy(out, (UINT8 *)pageTable + (address - TABLE), 4); return EFI_SUCCESS; }
    *(UINT32 *)out = address == REGISTER_BASE + 0x64000 ? portA : (UINT32)(address - REGISTER_BASE) | 1;
    return EFI_SUCCESS;
}
/* Registers that may be written: the port, only to add the 4-lane bit; and, by the loader
 * that moves the panel, the page table and its flush. The panel must still be on AMD then. */
static EFI_STATUS WriteMemory(EFI_PCI *p, UINT32 width, UINT64 address, UINTN count, void *data)
{
    (void)p;
    if (intelVersion && width == 2 && muxDisplay == 5) {
        if (IN_TABLE(address) && address % 8 == 0 && count % 2 == 0 && address + count * 4 <= TABLE + APERTURE_PAGES * 8) {
            if (!mapping) Log("map");
            mapping = 1;
            flushed = 0;
            if (mapFails) return EFI_LOAD_ERROR;
            memcpy((UINT8 *)pageTable + (address - TABLE), data, count * 4);
            return EFI_SUCCESS;
        }
        if (address == REGISTER_BASE + 0x101008 && count == 1 && *(UINT32 *)data == 1) {
            Log("flush");
            flushed = 1;
            return flushFails ? EFI_LOAD_ERROR : EFI_SUCCESS;
        }
        if (IN_APERTURE(address) && count == 1) {
            UINT32 *to = Behind(address);
            if (to != NULL) *to = *(UINT32 *)data;
            return EFI_SUCCESS;
        }
    }
    if (!(intelVersion || lanesVersion) || width != 2 || count != 1 || address != REGISTER_BASE + 0x64000 ||
        *(UINT32 *)data != (portA | 0x10)) { badCalls++; return EFI_LOAD_ERROR; }
    Log("lanes");
    if (!lanesFixed) portA = *(UINT32 *)data;
    return EFI_SUCCESS;
}
static EFI_PCI pci = { { 0 }, ReadMemory, WriteMemory, { 0 }, ReadConfig };

static EFI_FILE file, root;
static EFI_STATUS Open(EFI_FILE *f, EFI_FILE **out, const CHAR16 *name, UINT64 mode, UINT64 attributes)
{
    if (f != &root || wcscmp(name, L"\\GPUREPORT.BIN") != 0 || mode != 0x8000000000000003 || attributes != 0) badCalls++;
    if (EFI_FAILED(openResult)) return openResult;
    openFiles++;
    *out = &file;
    return EFI_SUCCESS;
}
static EFI_STATUS Close(EFI_FILE *f) { (void)f; openFiles--; return EFI_SUCCESS; }
static EFI_STATUS Write(EFI_FILE *f, UINTN *size, const void *data)
{
    Log("save");
    if (f != &file || *size != sizeof(saved)) { badCalls++; return EFI_LOAD_ERROR; }
    memcpy(&saved, data, sizeof(saved));
    return writeResult;
}
static EFI_FILE file = { 0, NULL, Close, { 0 }, Write }, root = { 0, Open, Close, { 0 }, NULL };
static EFI_STATUS OpenVolume(EFI_FILE_SYSTEM *f, EFI_FILE **out) { (void)f; openFiles++; *out = &root; return EFI_SUCCESS; }
static EFI_FILE_SYSTEM fileSystem = { 0, OpenVolume };

static EFI_STATUS LocateProtocol(const EFI_GUID *g, void *r, void **out)
{
    static APPLE_SET_OS setOs = { 0, SetVersion, SetVendor };

    if (r != NULL) badCalls++;
    if (memcmp(g, &pciGuid, sizeof(*g)) == 0) { *out = &pci; return pciResult; }
    if (memcmp(g, &setOsGuid, sizeof(*g)) != 0) badCalls++;
    if (protocolVersion == 0) return EFI_NOT_FOUND;
    setOs.Version = protocolVersion;
    *out = &setOs;
    return EFI_SUCCESS;
}

static EFI_STATUS HandleProtocol(EFI_HANDLE h, const EFI_GUID *g, void **out)
{
    static EFI_LOADED_IMAGE loaded;
    int i;

    if (h == &imageHandle && memcmp(g, &loadedGuid, sizeof(*g)) == 0) {
        loaded.DeviceHandle = &partition[OWN];
        *out = &loaded;
        return EFI_SUCCESS;
    }
    for (i = 0; i < outputCount; i++) {
        if (h == &outputs[i] && memcmp(g, &outputGuid, sizeof(*g)) == 0) { *out = &outputs[i]; return EFI_SUCCESS; }
    }
    if (h == &partition[OWN] && memcmp(g, &fileSystemGuid, sizeof(*g)) == 0) { *out = &fileSystem; return volumeResult; }
    for (i = 0; i < PARTITIONS; i++) {
        if (h == &partition[i] && memcmp(g, &pathGuid, sizeof(*g)) == 0) {
            *out = (void *)partitionPath[i];
            return EFI_SUCCESS;
        }
    }
    badCalls++;
    return EFI_NOT_FOUND;
}

static EFI_STATUS AllocatePages(UINT32 how, UINT32 type, UINTN count, UINT64 *address)
{
    if (how != 1 || type != 9 || count != 1 || *address != 0xffffffff || pagesUsed != 0) badCalls++;
    if (EFI_FAILED(pagesResult)) return pagesResult;
    memset((void *)ACPI_NEW, 0xcc, 0x1000);
    *address = ACPI_NEW;
    pagesUsed = count;
    return EFI_SUCCESS;
}
static EFI_STATUS FreePages(UINT64 address, UINTN count)
{
    if (address != ACPI_NEW || count != pagesUsed || count == 0) badCalls++;
    pagesUsed = 0;
    return EFI_SUCCESS;
}
static EFI_STATUS AllocatePool(UINT32 type, UINTN size, void **out)
{
    if (type != EFI_LOADER_DATA) badCalls++;
    if (EFI_FAILED(poolResult)) return poolResult;
    if (size == sizeof(GPU_REPORT) && EFI_FAILED(reportPoolResult)) return reportPoolResult;
    *out = malloc(size);
    memset(*out, 0xcc, size);
    allocations++;
    return EFI_SUCCESS;
}
static EFI_STATUS FreePool(void *p) { free(p); allocations--; return EFI_SUCCESS; }
static void CopyMem(void *d, const void *s, UINTN n) { memcpy(d, s, n); }
static void SetMem(void *d, UINTN n, UINT8 v) { memset(d, v, n); }

static EFI_STATUS LocateHandleBuffer(UINT32 type, const EFI_GUID *g, void *key, UINTN *count, EFI_HANDLE **out)
{
    int i;

    if (type == 2 && key == NULL && memcmp(g, &outputGuid, sizeof(*g)) == 0) {
        if (EFI_FAILED(outputsResult)) return outputsResult;
        *out = malloc(OUTPUTS_MAX * sizeof(EFI_HANDLE));
        allocations++;
        for (i = 0; i < outputCount; i++) (*out)[i] = &outputs[i];
        *count = outputCount;
        return EFI_SUCCESS;
    }
    Log("search");
    if (type != 2 || memcmp(g, &fileSystemGuid, sizeof(*g)) != 0 || key != NULL) badCalls++;
    if (EFI_FAILED(searchResult)) return searchResult;
    *out = malloc(PARTITIONS * sizeof(EFI_HANDLE));
    allocations++;
    for (i = 0; i < PARTITIONS; i++) (*out)[i] = &partition[i];
    *count = PARTITIONS;
    return EFI_SUCCESS;
}

static EFI_STATUS LoadImage(UINT8 policy, EFI_HANDLE parent, EFI_DEVICE_PATH *p, void *src, UINTN n, EFI_HANDLE *out)
{
    static const char *const names[PARTITIONS] = { "load-own", "load-other1", "load-other2" };
    const UINT8 *b = (const UINT8 *)p;
    int which = b[PREFIX - 1];

    Log(names[which]);
    if (policy != 0 || parent != &imageHandle || src != NULL || n != 0) badCalls++;
    for (seenPathSize = 0; b[seenPathSize] != 0x7f; seenPathSize += b[seenPathSize + 2] | (b[seenPathSize + 3] << 8)) { }
    seenPathSize += 4;
    memcpy(seenPath, b, seenPathSize);
    if (!EFI_FAILED(loadResult[which]) || imageDespiteError) *out = &windowsHandle;
    return loadResult[which];
}
/* Asks every output the way Windows' boot programs do: the modes, then the current one after
 * setting it. All outputs must give the same answer. */
static void LookAtScreen(void)
{
    UINT32 square[16];
    EFI_GOP_INFO *info;
    UINTN size;
    int i, k;

    for (i = 0; i < outputCount; i++) {
        EFI_GOP *g = &outputs[i];

        CHECK(g->Mode->ModeCount == 1 && g->Mode->Current == 0 && g->Mode->InfoSize == sizeof(EFI_GOP_INFO));
        CHECK(g->QueryMode(g, 1, &size, &info) == EFI_INVALID_PARAMETER);
        CHECK(g->SetMode(g, 1) == EFI_UNSUPPORTED);
        size = 0;
        CHECK(g->QueryMode(g, 0, &size, &info) == EFI_SUCCESS && size == sizeof(EFI_GOP_INFO));
        CHECK(memcmp(info, g->Mode->Info, sizeof(*info)) == 0);
        FreePool(info);
        CHECK(g->SetMode(g, 0) == EFI_SUCCESS);
        CHECK(i == 0 || seen.Address == g->Mode->Address);
        seen.Address = g->Mode->Address;
        seen.Size = g->Mode->Size;
        seen.Width = g->Mode->Info->Width;
        seen.Height = g->Mode->Info->Height;
        seen.RowPixels = g->Mode->Info->RowPixels;
        seen.Format = g->Mode->Info->Format;
        if (seen.Address != APERTURE) continue;
        /* Drawing does nothing. Reading 2 x 2 pixels to (1, 1) of a 4 x 4 buffer blackens those only. */
        memset(square, 0xff, sizeof(square));
        CHECK(g->Blt(g, square, 2, 0, 0, 5, 5, 4, 4, 0) == EFI_SUCCESS);
        CHECK(g->Blt(g, square, 1, 7, 7, 1, 1, 2, 2, 16) == EFI_SUCCESS);
        for (k = 0; k < 16; k++) CHECK(square[k] == (k == 5 || k == 6 || k == 9 || k == 10 ? 0 : 0xffffffff));
        /* Row size 0 means rows without a gap. */
        memset(square, 0xff, sizeof(square));
        CHECK(g->Blt(g, square, 1, 0, 0, 0, 0, 2, 2, 0) == EFI_SUCCESS);
        for (k = 0; k < 16; k++) CHECK(square[k] == (k < 4 ? 0 : 0xffffffff));
    }
}

static EFI_STATUS StartImage(EFI_HANDLE h, UINTN *n, CHAR16 **d)
{
    Log("start");
    vbtAtStart = *(UINT8 *)(OPREGION + 0x400);
    LookAtScreen();
    LookAtAcpi();
    if (h != &windowsHandle || n || d) badCalls++;
    return startResult;
}
static EFI_STATUS UnloadImage(EFI_HANDLE h) { Log("unload"); if (h != &windowsHandle) badCalls++; return EFI_SUCCESS; }

static void Reset(const char *name)
{
    int i;

    printf("%s\n", name);
    calls[0] = 0;
    protocolVersion = 2;
    setOsResult = poolResult = searchResult = EFI_SUCCESS;
    imageDespiteError = allocations = badCalls = 0;
    for (i = 0; i < PARTITIONS; i++) {
        loadResult[i] = EFI_SUCCESS;
        partitionPath[i] = goodPath[i];
    }
    seenPathSize = 0;
    ResetHardware();
}

static EFI_STATUS Run(void)
{
    /* Slots that the loader should not use stay NULL, runtime services too, so
     * using one crashes the test. */
    EFI_BOOT_SERVICES boot = { 0 };
    EFI_SYSTEM_TABLE table = { 0 };
    EFI_STATUS status;
    int i;

    boot.RaiseTpl = RaiseTpl;
    boot.RestoreTpl = RestoreTpl;
    boot.Stall = Stall;
    boot.SetMem = SetMem;
    boot.AllocatePages = AllocatePages;
    boot.FreePages = FreePages;
    boot.AllocatePool = AllocatePool;
    boot.FreePool = FreePool;
    boot.HandleProtocol = HandleProtocol;
    boot.LoadImage = LoadImage;
    boot.StartImage = StartImage;
    boot.UnloadImage = UnloadImage;
    boot.LocateHandleBuffer = LocateHandleBuffer;
    boot.LocateProtocol = LocateProtocol;
    boot.CopyMem = CopyMem;
    table.BootServices = &boot;
    table.FirmwareVendor = (CHAR16 *)vendor;
    table.TableCount = 3;
    table.Tables = configuration;
    status = entry(&imageHandle, &table);
    CHECK(badCalls == 0);
    CHECK(allocations == 0);
    CHECK(openFiles == 0);
    CHECK(level == 4);
    /* The firmware goes on, so its tables must be as before. */
    CHECK(memcmp(acpi, acpiBefore, ACPI_SIZE) == 0);
    CHECK(pagesUsed == 0);
    CHECK(!acpiSeen.Added || intelVersion);
    /* The loader is gone now, so the firmware must have its own functions back. */
    for (i = 0; i < OUTPUTS_MAX; i++) CHECK(memcmp(&outputs[i], &firmwareOutput, sizeof(EFI_GOP)) == 0);
    return status;
}

/* Maps the .efi away from its preferred address, as the firmware will. */
static int LoadEfi(const char *path)
{
    const IMAGE_NT_HEADERS64 *nt;
    void *preferred = (void *)0x180000000;
    UINT8 *base;

    VirtualAlloc(preferred, 0x10000, MEM_RESERVE, PAGE_NOACCESS);
    base = (UINT8 *)LoadLibraryExA(path, NULL, DONT_RESOLVE_DLL_REFERENCES);
    if (base == NULL) {
        printf("cannot map %s: error %lu\n", path, GetLastError());
        return 0;
    }
    nt = (const IMAGE_NT_HEADERS64 *)(base + ((const IMAGE_DOS_HEADER *)base)->e_lfanew);
    printf("%s mapped at %p\n", strrchr(path, '\\') + 1, (void *)base);
    CHECK(base != preferred);
    CHECK(nt->FileHeader.Machine == IMAGE_FILE_MACHINE_AMD64);
    CHECK((nt->FileHeader.Characteristics & IMAGE_FILE_RELOCS_STRIPPED) == 0);
    CHECK(nt->OptionalHeader.Subsystem == IMAGE_SUBSYSTEM_EFI_APPLICATION);
    CHECK(nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC].Size != 0);
    CHECK(nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].Size == 0);
    *(void **)&entry = base + nt->OptionalHeader.AddressOfEntryPoint;
    return 1;
}

static void TestLoader(void)
{
    static const wchar_t bootManager[] = L"\\EFI\\Microsoft\\Boot\\bootmgfw.efi";
    size_t i;

    Reset("signals Apple first, then starts Windows from its own partition");
    CHECK(Run() == EFI_SUCCESS);
    CHECK(strcmp(calls, "vendor version load-own start ") == 0);

    printf("asks for the boot manager by its full path\n");
    CHECK(seenPathSize == PREFIX + 4 + sizeof(bootManager) + 4);
    CHECK(memcmp(seenPath, goodPath[OWN], PREFIX) == 0);
    CHECK(seenPath[PREFIX] == 0x04 && seenPath[PREFIX + 1] == 0x04);
    CHECK((size_t)(seenPath[PREFIX + 2] | (seenPath[PREFIX + 3] << 8)) == 4 + sizeof(bootManager));
    CHECK(memcmp(seenPath + PREFIX + 4, bootManager, sizeof(bootManager)) == 0);
    CHECK(memcmp(seenPath + seenPathSize - 4, "\x7f\xff\x04\x00", 4) == 0);

    Reset("on a USB stick: finds Windows on another partition, stops at the first");
    loadResult[OWN] = EFI_NOT_FOUND;
    CHECK(Run() == EFI_SUCCESS);
    CHECK(strcmp(calls, "vendor version load-own search load-other1 save start ") == 0);
    CHECK(memcmp(seenPath, goodPath[OTHER1], PREFIX) == 0);

    Reset("skips partitions without Windows");
    loadResult[OWN] = loadResult[OTHER1] = EFI_NOT_FOUND;
    CHECK(Run() == EFI_SUCCESS);
    CHECK(strcmp(calls, "vendor version load-own search load-other1 load-other2 save start ") == 0);

    Reset("old protocol: sets the version only");
    protocolVersion = 1;
    CHECK(Run() == EFI_SUCCESS);
    CHECK(strcmp(calls, "version load-own start ") == 0);

    Reset("no Apple protocol: still starts Windows");
    protocolVersion = 0;
    CHECK(Run() == EFI_SUCCESS);
    CHECK(strcmp(calls, "load-own start ") == 0);

    Reset("Apple protocol fails: still starts Windows");
    setOsResult = EFI_LOAD_ERROR;
    CHECK(Run() == EFI_SUCCESS);
    CHECK(strcmp(calls, "vendor version load-own start ") == 0);

    Reset("no Windows anywhere: returns the error to the firmware");
    for (i = 0; i < PARTITIONS; i++) loadResult[i] = EFI_NOT_FOUND;
    CHECK(Run() == EFI_NOT_FOUND);
    CHECK(strstr(calls, "start") == NULL);

    Reset("search fails: returns the error to the firmware");
    loadResult[OWN] = EFI_NOT_FOUND;
    searchResult = EFI_OUT_OF_RESOURCES;
    CHECK(Run() == EFI_NOT_FOUND);
    CHECK(strcmp(calls, "vendor version load-own search ") == 0);

    Reset("Windows forbidden: unloads it and does not start it");
    for (i = 0; i < PARTITIONS; i++) loadResult[i] = EFI_SECURITY_VIOLATION;
    imageDespiteError = 1;
    CHECK(Run() == EFI_SECURITY_VIOLATION);
    CHECK(strcmp(calls, "vendor version load-own unload search load-other1 unload load-other2 unload ") == 0);

    Reset("out of memory: returns the error");
    poolResult = EFI_OUT_OF_RESOURCES;
    CHECK(Run() == EFI_OUT_OF_RESOURCES);

    Reset("broken partition path (zero length): goes on to the next partition");
    partitionPath[OWN] = zeroLengthPath;
    CHECK(Run() == EFI_SUCCESS);
    CHECK(strcmp(calls, "vendor version search load-other1 save start ") == 0);

    Reset("broken partition path (no end): stops at the limit, goes on to the next");
    for (i = 0; i + 8 <= sizeof(endlessPath); i += 8) memcpy(endlessPath + i, "\x02\x01\x08\x00\x00\x00\x00\x00", 8);
    partitionPath[OWN] = endlessPath;
    CHECK(Run() == EFI_SUCCESS);
    CHECK(strcmp(calls, "vendor version search load-other1 save start ") == 0);

#define USB_CASE(name) Reset(name); loadResult[OWN] = EFI_NOT_FOUND
#define STARTED_AND_SAVED() do { CHECK(Run() == EFI_SUCCESS); \
        CHECK(strcmp(calls, "vendor version load-own search load-other1 save start ") == 0); } while (0)
    USB_CASE("report: has the signal, the gmux, the registers and the OpRegion");
    STARTED_AND_SAVED();
    CHECK(saved.Magic == REPORT_MAGIC && memcmp(&saved, "GPUREP05", 8) == 0 && saved.SwitchResult == SWITCH_NOT_TRIED);
    CHECK(saved.AcpiResult == ACPI_NOT_TRIED && acpiSeen.Valid && acpiSeen.Count == 3 && !acpiSeen.Renamed);
    CHECK(saved.Signal.ProtocolVersion == 2 && saved.Signal.Vendor == 0 && saved.Signal.Version == 0);
    CHECK(saved.GmuxResult == GMUX_OK && gmuxCommands == 7);
    CHECK(saved.Gmux.Version == 0x05000000 && saved.Gmux.SwitchDisplay == 5 && saved.Gmux.DiscretePower == 3);
    CHECK(saved.Gmux.MaxBrightness == 0xffff && saved.Gmux.Brightness == 29490);
    CHECK(memcmp(saved.IntelPci, intelPci, sizeof(intelPci)) == 0);
    CHECK(saved.RegisterBase == REGISTER_BASE && saved.RegisterStatus == 0);
    CHECK(saved.OpRegionAddress == OPREGION && memcmp(saved.OpRegion, (void *)OPREGION, OPREGION_SIZE) == 0);
    CHECK(saved.VbtAddress == 0 && saved.VbtSize == 0);
    CHECK(REPORT_REGISTER_COUNT == 21 && saved.Registers[0] == 0x45401 && saved.Registers[18] == 0xc8259);
    CHECK(saved.OutputCount == 2 && saved.Outputs[1].Address == AMD_PICTURE && saved.Outputs[1].Size == 3584 * 2240 * 4);
    CHECK(saved.Outputs[0].Width == 3584 && saved.Outputs[0].Height == 2240 && saved.Outputs[0].RowPixels == 3584);
    CHECK(saved.Outputs[0].Format == EFI_GOP_BGRX && saved.Outputs[2].Address == 0 && seen.Address == AMD_PICTURE);

    USB_CASE("report: more graphics outputs than it has room for");
    outputCount = OUTPUTS_MAX;
    STARTED_AND_SAVED();
    CHECK(saved.OutputCount == OUTPUTS_MAX && saved.Outputs[REPORT_OUTPUTS - 1].Address == AMD_PICTURE);

    USB_CASE("report: no graphics output");
    outputsResult = EFI_NOT_FOUND;
    outputCount = 0;
    STARTED_AND_SAVED();
    CHECK(saved.OutputCount == 0 && saved.Outputs[0].Address == 0 && saved.GmuxResult == GMUX_OK);

    USB_CASE("report: follows the pointer to a big VBT (OpRegion 2.0, absolute)");
    memcpy((void *)(OPREGION + 0x4000), "$VBT outside", 12);
    Put64((UINT8 *)(OPREGION + 0x3ba), OPREGION + 0x4000);
    Put32((UINT8 *)(OPREGION + 0x3c2), 0x1800);
    STARTED_AND_SAVED();
    CHECK(saved.VbtAddress == OPREGION + 0x4000 && saved.VbtSize == 0x1800 && memcmp(saved.Vbt, "$VBT outside", 12) == 0);

    USB_CASE("report: the same pointer in OpRegion 2.1 is relative");
    memcpy((void *)(OPREGION + 0x4000), "$VBT outside", 12);
    *(UINT8 *)(OPREGION + 0x16) = 1;
    Put64((UINT8 *)(OPREGION + 0x3ba), 0x4000);
    Put32((UINT8 *)(OPREGION + 0x3c2), 0x1800);
    STARTED_AND_SAVED();
    CHECK(saved.VbtAddress == OPREGION + 0x4000 && memcmp(saved.Vbt, "$VBT outside", 12) == 0);

    USB_CASE("report: does not copy a VBT of impossible size");
    memcpy((void *)(OPREGION + 0x4000), "$VBT outside", 12);
    Put64((UINT8 *)(OPREGION + 0x3ba), OPREGION + 0x4000);
    Put32((UINT8 *)(OPREGION + 0x3c2), VBT_MAX + 1);
    STARTED_AND_SAVED();
    CHECK(saved.VbtSize == VBT_MAX + 1 && saved.Vbt[0] == 0);

    USB_CASE("report: firmware without an OpRegion");
    Put32(&intelPci[0xfc], 0);
    STARTED_AND_SAVED();
    CHECK(saved.OpRegionAddress == 0 && saved.OpRegion[0] == 0);

    USB_CASE("report: OpRegion without its signature, keeps the first 16 bytes only");
    memcpy((void *)OPREGION, "SomethingElse...", 16);
    STARTED_AND_SAVED();
    CHECK(memcmp(saved.OpRegion, "SomethingElse...", 16) == 0 && saved.OpRegion[0x400] == 0);

    USB_CASE("report: Intel GPU missing, touches no Intel register or memory");
    memset(intelPci, 0xff, sizeof(intelPci));
    STARTED_AND_SAVED();
    CHECK(saved.RegisterBase == 0 && saved.OpRegionAddress == 0 && saved.IntelPci[0] == 0xff);

    USB_CASE("report: Intel memory switched off, reads no register");
    intelPci[4] = 0;
    STARTED_AND_SAVED();
    CHECK(saved.RegisterBase == 0 && saved.OpRegionAddress == OPREGION);

    USB_CASE("report: registers cannot be read, goes on");
    registerResult = EFI_NOT_FOUND;
    STARTED_AND_SAVED();
    CHECK(saved.RegisterStatus == EFI_NOT_FOUND && saved.OpRegionAddress == OPREGION);

    USB_CASE("report: no PCI access, still has the gmux");
    pciResult = EFI_NOT_FOUND;
    STARTED_AND_SAVED();
    CHECK(saved.PciStatus == EFI_NOT_FOUND && saved.GmuxResult == GMUX_OK);

    USB_CASE("report: gmux stuck, gets one command only");
    gmuxStuck = 1;
    STARTED_AND_SAVED();
    CHECK(saved.GmuxResult == GMUX_TIMEOUT && GMUX[0x0e] == 0x04 && GMUX[0x0f] == 0x04);

    USB_CASE("report: gmux absent, gets no command");
    memset((void *)GMUX, 0xff, 16);
    STARTED_AND_SAVED();
    CHECK(saved.GmuxResult == GMUX_ABSENT && GMUX[0x0e] == 0xff);

    USB_CASE("report: not an Apple computer, leaves the gmux address alone");
    vendor = L"Apple Clone";
    STARTED_AND_SAVED();
    CHECK(saved.GmuxResult == GMUX_ABSENT && gmuxCommands == 0 && GMUX[0x0e] == 0);

    Reset("no report when Windows is on the loader's own partition");
    CHECK(Run() == EFI_SUCCESS);
    CHECK(strstr(calls, "save") == NULL && gmuxCommands == 0);

    USB_CASE("report cannot be saved (no file system): still starts Windows");
    volumeResult = EFI_NOT_FOUND;
    CHECK(Run() == EFI_SUCCESS && strstr(calls, "load-other1 start") != NULL);

    USB_CASE("report cannot be saved (file not opened): still starts Windows");
    openResult = EFI_SECURITY_VIOLATION;
    CHECK(Run() == EFI_SUCCESS && strstr(calls, "load-other1 start") != NULL);

    USB_CASE("report cannot be saved (write fails): still starts Windows");
    writeResult = EFI_OUT_OF_RESOURCES;
    CHECK(Run() == EFI_SUCCESS && strstr(calls, "save start") != NULL);

    USB_CASE("no memory for the report: still starts Windows");
    reportPoolResult = EFI_OUT_OF_RESOURCES;
    CHECK(Run() == EFI_SUCCESS && strstr(calls, "load-other1 start") != NULL);

#define PANEL_ROOM ((UINT8 *)(OPREGION + 0x400))
#define UNTOUCHED() (memcmp(regionBefore, (void *)OPREGION, OPREGION_SIZE) == 0)
    Reset("panel: fills the blank description, and nothing else in the OpRegion");
    memset(regionBefore + 0x400, 0, 0x1800);
    memcpy(regionBefore + 0x400, PanelVbt, sizeof(PanelVbt));
    CHECK(Run() == EFI_SUCCESS);
    CHECK(UNTOUCHED());
    CHECK(vbtAtStart == '$' && strstr(calls, "save") == NULL);

    USB_CASE("panel: also from a USB stick, and the report shows it");
    STARTED_AND_SAVED();
    CHECK(vbtAtStart == '$' && saved.PanelResult == PANEL_INSTALLED);
    CHECK(memcmp(&saved.OpRegion[0x400], PanelVbt, sizeof(PanelVbt)) == 0);

#define NOT_INSTALLED(result) do { STARTED_AND_SAVED(); CHECK(UNTOUCHED() && saved.PanelResult == (result)); } while (0)
#define KEEP_REGION() memcpy(regionBefore, (void *)OPREGION, OPREGION_SIZE)
    USB_CASE("panel: keeps a description that the firmware made");
    memcpy(PANEL_ROOM, "$VBT from firmware", 18);
    KEEP_REGION();
    NOT_INSTALLED(PANEL_ALREADY_DESCRIBED);

    USB_CASE("panel: keeps its hands off if even the last byte is in use");
    PANEL_ROOM[0x17ff] = 1;
    KEEP_REGION();
    NOT_INSTALLED(PANEL_ALREADY_DESCRIBED);

    USB_CASE("panel: keeps a description that is outside the OpRegion");
    Put64((UINT8 *)(OPREGION + 0x3ba), OPREGION + 0x4000);
    KEEP_REGION();
    NOT_INSTALLED(PANEL_ALREADY_DESCRIBED);

    USB_CASE("panel: another Mac with the same GPU gets nothing");
    Put32(&intelPci[0x2c], 0x018a106b);
    NOT_INSTALLED(PANEL_OTHER_COMPUTER);

    USB_CASE("panel: another Intel GPU gets nothing");
    Put32(intelPci, 0x591b8086);
    NOT_INSTALLED(PANEL_OTHER_COMPUTER);

    USB_CASE("panel: no PCI access, gets nothing");
    pciResult = EFI_NOT_FOUND;
    NOT_INSTALLED(PANEL_OTHER_COMPUTER);

    USB_CASE("panel: firmware without an OpRegion");
    Put32(&intelPci[0xfc], 0);
    NOT_INSTALLED(PANEL_NO_OPREGION);

    USB_CASE("panel: OpRegion of another version gets nothing");
    *(UINT8 *)(OPREGION + 0x17) = 3;
    KEEP_REGION();
    NOT_INSTALLED(PANEL_NO_OPREGION);

    USB_CASE("panel: OpRegion that has no room for a description");
    Put32((UINT8 *)(OPREGION + 0x58), 0x17);
    KEEP_REGION();
    NOT_INSTALLED(PANEL_NO_OPREGION);

    Reset("panel: nothing changes when Windows cannot be started");
    for (i = 0; i < PARTITIONS; i++) loadResult[i] = EFI_NOT_FOUND;
    CHECK(Run() == EFI_NOT_FOUND && UNTOUCHED());
}

#define SWITCHED(log, result) do { CHECK(Run() == EFI_SUCCESS); \
        CHECK(strcmp(calls, "vendor version load-own search load-other1 save " log "save start ") == 0); \
        CHECK(saved.SwitchResult == (result)); } while (0)

/* The rest of these two loaders is the same code as above. The pretend gmux counts any
 * write as a mistake while this one runs. */
static void TestLanesLoader(void)
{
    USB_CASE("lanes: sets 4 lanes, leaves the panel on AMD, starts Windows");
    SWITCHED("lanes ", SWITCH_LANES_ONLY);
    CHECK(muxDisplay == 5 && portA == 0x91 && saved.Registers[4] == 0x91 && vbtAtStart == '$');
    CHECK(saved.Gmux.SwitchDisplay == 5 && saved.PanelResult == PANEL_INSTALLED);

    USB_CASE("lanes: already 4, writes nothing");
    portA = 0x91;
    SWITCHED("", SWITCH_LANES_ONLY);

    USB_CASE("lanes: the port refuses");
    lanesFixed = 1;
    SWITCHED("lanes ", SWITCH_NO_LANES);

    USB_CASE("lanes: no panel wired to the port, writes nothing");
    portA = 0x80;
    SWITCHED("", SWITCH_REFUSED);

    USB_CASE("lanes: port in use, writes nothing");
    portA = 0x80000001;
    SWITCHED("", SWITCH_REFUSED);

    USB_CASE("lanes: registers cannot be read, writes nothing");
    registerResult = EFI_NOT_FOUND;
    SWITCHED("", SWITCH_REFUSED);

    USB_CASE("lanes: Intel memory switched off, writes nothing");
    intelPci[4] = 0;
    SWITCHED("", SWITCH_REFUSED);

    USB_CASE("lanes: another Mac, writes nothing");
    Put32(&intelPci[0x2c], 0x018a106b);
    SWITCHED("", SWITCH_REFUSED);

    Reset("lanes: writes nothing when Windows is on the loader's own partition");
    CHECK(Run() == EFI_SUCCESS && portA == 0x81);
    CHECK(strcmp(calls, "vendor version load-own start ") == 0);
}

/* Log of moving the boot picture. */
#define MAPPED "map flush try "

static void TestIntelLoader(void)
{
    size_t i;

    USB_CASE("switch: saves a report, sets 4 lanes, moves the panel, saves again, starts Windows");
    SWITCHED("lanes " MAPPED "ddc=intel display=intel ", SWITCH_DONE);
    CHECK(muxDisplay == 4 && muxDdc == 1 && portA == 0x91 && vbtAtStart == '$');
    CHECK(saved.Gmux.SwitchDisplay == 4 && saved.Gmux.SwitchDdc == 1 && saved.Gmux.DiscretePower == 3);
    CHECK(saved.Registers[4] == 0x91 && saved.PanelResult == PANEL_INSTALLED);

    USB_CASE("switch: 4 lanes already set, does not write them again");
    portA = 0x91;
    SWITCHED(MAPPED "ddc=intel display=intel ", SWITCH_DONE);

    USB_CASE("switch: firmware has its own panel description, still moves the panel");
    memcpy(PANEL_ROOM, "$VBT from firmware", 18);
    SWITCHED("lanes " MAPPED "ddc=intel display=intel ", SWITCH_DONE);

    USB_CASE("switch: the report cannot be saved, still works");
    writeResult = EFI_OUT_OF_RESOURCES;
    SWITCHED("lanes " MAPPED "ddc=intel display=intel ", SWITCH_DONE);

    USB_CASE("picture: Windows finds it in Intel's memory, in the panel's own size");
    SWITCHED("lanes " MAPPED "ddc=intel display=intel ", SWITCH_DONE);
    CHECK(seen.Address == APERTURE && seen.Size == PICTURE_BYTES && seen.Format == EFI_GOP_BGRX);
    CHECK(seen.Width == 3072 && seen.Height == 1920 && seen.RowPixels == 3072);

    printf("picture: every page of it leads to the reserved memory, no other page is touched\n");
    for (i = 0; i < PICTURE_BYTES / 4096; i++) if (pageTable[i] != ((RESERVED + i * 4096) | 1)) break;
    CHECK(i == PICTURE_BYTES / 4096);
    for (; i < APERTURE_PAGES; i++) if (pageTable[i] != 0) break;
    CHECK(i == APERTURE_PAGES);
    for (i = PICTURE_BYTES; i < RESERVED_SIZE; i++) if (reservedMemory[i] != 0xee) break;
    CHECK(i == RESERVED_SIZE);

    printf("picture: the report shows it\n");
    CHECK(saved.OutputCount == 2 && saved.Outputs[0].Address == APERTURE && saved.Outputs[1].Address == APERTURE);
    CHECK(saved.Outputs[0].Size == PICTURE_BYTES && saved.Outputs[0].Width == 3072 && saved.Outputs[0].RowPixels == 3072);
    CHECK(saved.Registers[19] == (RESERVED | 1));
    CHECK(saved.Registers[20] == ((RESERVED + PICTURE_BYTES - 4096) | 1));

    USB_CASE("picture: Windows does not start, the firmware gets its screen back");
    startResult = EFI_LOAD_ERROR;
    CHECK(Run() == EFI_LOAD_ERROR && seen.Address == APERTURE);
    CHECK(acpiSeen.Added && acpiSeen.Renamed && saved.AcpiResult == ACPI_ADDED);

#define MOVED "lanes " MAPPED "ddc=intel display=intel "
    USB_CASE("tables: Windows finds the new one behind the others, and the firmware's _WAK as XWAK");
    SWITCHED(MOVED, SWITCH_DONE);
    CHECK(acpiSeen.Valid && acpiSeen.Count == 4 && acpiSeen.Added && acpiSeen.Renamed);
    CHECK(saved.AcpiResult == ACPI_ADDED);
    printf("tables: nothing else in them differs\n");
    CHECK(acpiSeen.Clean);

#define NO_TABLE(result) do { SWITCHED(MOVED, SWITCH_DONE); \
        CHECK(!acpiSeen.Added && acpiSeen.Clean && !acpiSeen.Renamed && acpiSeen.Count == 3 && saved.AcpiResult == (result)); } while (0)
    USB_CASE("tables: the firmware offers none, Windows starts without the new one");
    configuration[1].Guid.A++;
    NO_TABLE(ACPI_NO_TABLES);

    USB_CASE("tables: ACPI 1.0 only");
    RSDP[15] = 0;
    SealRoot();
    KeepAcpi();
    NO_TABLE(ACPI_NO_TABLES);

    USB_CASE("tables: no memory for the new one");
    pagesResult = EFI_OUT_OF_RESOURCES;
    NO_TABLE(ACPI_NO_MEMORY);

#define BREAK_TABLE(name, change, result) USB_CASE(name); change; KeepAcpi(); NO_TABLE(result)
    BREAK_TABLE("tables: wrong checksum in the first pointer", RSDP[9]++, ACPI_BROKEN);
    BREAK_TABLE("tables: wrong checksum in the long pointer", RSDP[33]++, ACPI_BROKEN);
    BREAK_TABLE("tables: wrong checksum in the list", XSDT[10]++, ACPI_BROKEN);
    BREAK_TABLE("tables: wrong checksum in the FADT", FADT[50]++, ACPI_BROKEN);
    BREAK_TABLE("tables: wrong checksum in the DSDT", DSDT[50]++, ACPI_BROKEN);
    BREAK_TABLE("tables: no FADT", (memcpy(FADT, "FACX", 4), Seal(FADT)), ACPI_BROKEN);
    BREAK_TABLE("tables: old, short FADT", (Put32(FADT + 4, 132), Seal(FADT)), ACPI_BROKEN);
    BREAK_TABLE("tables: two different addresses of the DSDT", (FADT[40] ^= 0x10, Seal(FADT)), ACPI_BROKEN);
    if (realDsdtSize == 0) {
        BREAK_TABLE("tables: no _WAK", (DSDT[wakeAt] = 'Q', Seal(DSDT)), ACPI_NO_WAKE);
        BREAK_TABLE("tables: _WAK twice", (memcpy(DSDT + 200, "\x14\x08_WAK\x01\xa3\xa3", 9), Seal(DSDT)), ACPI_NO_WAKE);
        BREAK_TABLE("tables: XWAK exists already", (memcpy(DSDT + 200, "XWAK", 4), Seal(DSDT)), ACPI_NO_WAKE);
        BREAK_TABLE("tables: _WAK is not a method", (DSDT[60] = 0x08, Seal(DSDT)), ACPI_NO_WAKE);
        BREAK_TABLE("tables: _WAK with two arguments", (DSDT[wakeAt + 4] = 2, Seal(DSDT)), ACPI_NO_WAKE);
        BREAK_TABLE("tables: _WAK longer than its table", (DSDT[62] = 0x50, Seal(DSDT)), ACPI_NO_WAKE);
    }

#define STAYS_ON_AMD(log, result) do { SWITCHED(log, result); \
        CHECK(!acpiSeen.Added && saved.AcpiResult == ACPI_NOT_TRIED); \
        CHECK(muxDisplay == 5 && (outputCount == 0 || seen.Address == AMD_PICTURE)); } while (0)
    USB_CASE("picture: no graphics output, panel stays on AMD");
    outputsResult = EFI_NOT_FOUND;
    outputCount = 0;
    STAYS_ON_AMD("lanes ", SWITCH_NO_PICTURE);

    USB_CASE("picture: more graphics outputs than the loader can remember, panel stays on AMD");
    outputCount = OUTPUTS_MAX;
    STAYS_ON_AMD("lanes ", SWITCH_NO_PICTURE);

    USB_CASE("picture: Intel GPU without a memory window, panel stays on AMD");
    Put64(&intelPci[0x18], 0xc);
    STAYS_ON_AMD("lanes ", SWITCH_NO_PICTURE);

    USB_CASE("picture: no address of the reserved memory, panel stays on AMD");
    Put32(&intelPci[0x5c], 1);
    STAYS_ON_AMD("lanes ", SWITCH_NO_PICTURE);

    USB_CASE("picture: no reserved memory, panel stays on AMD");
    intelPci[0x51] = 0;
    STAYS_ON_AMD("lanes ", SWITCH_NO_PICTURE);

    USB_CASE("picture: reserved memory in the small units (4 MB), panel stays on AMD");
    intelPci[0x51] = 0xf0;
    STAYS_ON_AMD("lanes ", SWITCH_NO_PICTURE);

    USB_CASE("picture: no page table, panel stays on AMD");
    intelPci[0x50] = 1;
    STAYS_ON_AMD("lanes ", SWITCH_NO_PICTURE);

    USB_CASE("picture: page table cannot be written, panel stays on AMD");
    mapFails = 1;
    STAYS_ON_AMD("lanes map ", SWITCH_NO_PICTURE);

    USB_CASE("picture: page table cannot be flushed, panel stays on AMD");
    flushFails = 1;
    STAYS_ON_AMD("lanes map flush ", SWITCH_NO_PICTURE);

    USB_CASE("picture: first page does not hold what was written, panel stays on AMD");
    deadPage = 0;
    STAYS_ON_AMD("lanes " MAPPED, SWITCH_NO_PICTURE);

    USB_CASE("picture: last page does not hold what was written, panel stays on AMD");
    deadPage = PICTURE_BYTES / 4096 - 1;
    STAYS_ON_AMD("lanes " MAPPED, SWITCH_NO_PICTURE);

    USB_CASE("switch: the gmux ignores it, is told to go back to AMD");
    muxIgnoresSwitch = 1;
    STAYS_ON_AMD("lanes " MAPPED "ddc=intel display=intel ddc=amd display=amd ", SWITCH_TAKEN_BACK);

    USB_CASE("switch: the gmux hangs, gets no second command");
    muxHangsOnSwitch = 1;
    STAYS_ON_AMD("lanes " MAPPED, SWITCH_TAKEN_BACK);
    CHECK(GMUX[0x0e] == 0x28 && GMUX[0x0f] == 0x41 && saved.GmuxResult == GMUX_TIMEOUT);

    USB_CASE("switch: port A refuses 4 lanes, panel stays on AMD");
    lanesFixed = 1;
    STAYS_ON_AMD("lanes ", SWITCH_NO_LANES);

    USB_CASE("switch: no panel wired to port A, panel stays on AMD");
    portA = 0x80;
    STAYS_ON_AMD("", SWITCH_REFUSED);

    USB_CASE("switch: port A is in use, panel stays on AMD");
    portA = 0x80000001;
    STAYS_ON_AMD("", SWITCH_REFUSED);

    USB_CASE("switch: registers cannot be read, panel stays on AMD");
    registerResult = EFI_NOT_FOUND;
    STAYS_ON_AMD("", SWITCH_REFUSED);

    USB_CASE("switch: Intel memory switched off, panel stays on AMD");
    intelPci[4] = 0;
    STAYS_ON_AMD("", SWITCH_REFUSED);

    USB_CASE("switch: gmux stuck, panel stays on AMD");
    gmuxStuck = 1;
    STAYS_ON_AMD("", SWITCH_NO_GMUX);
    CHECK(portA == 0x81);

    USB_CASE("switch: gmux absent, panel stays on AMD");
    memset((void *)GMUX, 0xff, 16);
    STAYS_ON_AMD("", SWITCH_NO_GMUX);

    USB_CASE("switch: Intel GPU hidden, panel stays on AMD");
    memset(intelPci, 0xff, sizeof(intelPci));
    STAYS_ON_AMD("", SWITCH_REFUSED);

    USB_CASE("switch: another Mac, panel stays on AMD");
    Put32(&intelPci[0x2c], 0x018a106b);
    STAYS_ON_AMD("", SWITCH_REFUSED);

    USB_CASE("switch: no room for the panel description, panel stays on AMD");
    Put32(&intelPci[0xfc], 0);
    STAYS_ON_AMD("", SWITCH_REFUSED);

    USB_CASE("switch: not an Apple computer, leaves the gmux address alone");
    vendor = L"Apple Clone";
    STAYS_ON_AMD("", SWITCH_REFUSED);
    CHECK(gmuxCommands == 0 && GMUX[0x0e] == 0);

    Reset("switch: does nothing when Windows is on the loader's own partition");
    CHECK(Run() == EFI_SUCCESS && muxDisplay == 5 && portA == 0x81 && seen.Address == AMD_PICTURE);
    CHECK(strcmp(calls, "vendor version load-own start ") == 0);

    Reset("switch: does nothing when Windows cannot be started");
    for (i = 0; i < PARTITIONS; i++) loadResult[i] = EFI_NOT_FOUND;
    CHECK(Run() == EFI_NOT_FOUND && muxDisplay == 5 && portA == 0x81);
}

int main(int argc, char **argv)
{
    if (argc < 2 || !LoadEfi(argv[1]) || !MapHardware()) return 2;
    if (argc > 2) {
        FILE *f = NULL;

        if (fopen_s(&f, argv[2], "rb") != 0 || (realDsdtSize = fread(realDsdt, 1, sizeof(realDsdt), f)) < 36) return 2;
        fclose(f);
        printf("with the DSDT from %s, %zu bytes\n", argv[2], realDsdtSize);
    }
    intelVersion = strstr(argv[1], "gpuselect-intel.efi") != NULL;
    lanesVersion = strstr(argv[1], "gpuselect-lanes.efi") != NULL;
    if (intelVersion) TestIntelLoader(); else if (lanesVersion) TestLanesLoader(); else TestLoader();

    if (failures) printf("%d check(s) FAILED\n", failures); else printf("all checks passed\n");
    return failures != 0;
}
