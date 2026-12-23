/*
 * gmuxctl: KMDF driver for the T2 Mac graphics mux (ACPI\APP000B), for starts in which the
 * loader gave the built-in panel to the Intel GPU. It passes Windows' brightness on to the
 * gmux, and brings the panel back to Intel after sleep. In a start on AMD it only reads.
 *
 * inc/gmux_panel.h decides what is written and when; HwWrite8 drops everything else.
 * The two IOCTLs only read: the gmux ports, as in gmuxro, and three Intel GPU registers.
 */
#include <ntddk.h>
#include <wdf.h>
#include <initguid.h>
#include "../inc/gmux_ioctl.h"
#include "../inc/gmux_panel.h"

/* Windows sends these when the user changes the brightness, and once at registration.
 * The value is a ULONG in percent. GUID_DEVICE_POWER_POLICY_VIDEO_BRIGHTNESS. */
static const GUID BrightnessSetting =
    { 0xaded5e82, 0xb909, 0x4619, { 0x99, 0x49, 0xf5, 0xd7, 0x1d, 0xac, 0x0b, 0xcb } };

#define WAKE_TRIES       10
#define WAKE_WAIT_MS     200
#define WAKE_RECHECK_MS  1000

typedef struct DEVICE_CONTEXT {
    volatile UCHAR *Base;
    GMUX_IO Io;
    UCHAR Selected;             /* last port number and data byte written, for the guard */
    UCHAR Data;

    WDFWAITLOCK Lock;           /* one user of the mailbox at a time; guards all below */
    BOOLEAN Awake;
    BOOLEAN Slept;              /* the last power-down was for sleep, not for hibernation */
    GMUX_PANEL Panel;
    GMUX_WAKE Wake;             /* at the first moment after sleep */
    ULONG Wakes;

    WDFWORKITEM AfterWake;
    PVOID Notification;
} DEVICE_CONTEXT;

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(DEVICE_CONTEXT, GetDeviceContext)

DRIVER_INITIALIZE DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD EvtDeviceAdd;
EVT_WDF_DEVICE_PREPARE_HARDWARE EvtPrepareHardware;
EVT_WDF_DEVICE_RELEASE_HARDWARE EvtReleaseHardware;
EVT_WDF_DEVICE_D0_ENTRY EvtD0Entry;
EVT_WDF_DEVICE_D0_EXIT EvtD0Exit;
EVT_WDF_DEVICE_SELF_MANAGED_IO_INIT EvtSelfManagedIoInit;
EVT_WDF_DEVICE_SELF_MANAGED_IO_CLEANUP EvtSelfManagedIoCleanup;
EVT_WDF_WORKITEM EvtAfterWake;
EVT_WDF_IO_QUEUE_IO_DEVICE_CONTROL EvtIoDeviceControl;
POWER_SETTING_CALLBACK OnBrightness;

static unsigned char HwRead8(void *Context, unsigned long Offset)
{
    DEVICE_CONTEXT *ctx = (DEVICE_CONTEXT *)Context;
    return READ_REGISTER_UCHAR(ctx->Base + Offset);
}

static unsigned long HwRead32(void *Context, unsigned long Offset)
{
    DEVICE_CONTEXT *ctx = (DEVICE_CONTEXT *)Context;
    return READ_REGISTER_ULONG((volatile ULONG *)(ctx->Base + Offset));
}

static void HwWrite8(void *Context, unsigned long Offset, unsigned char Value)
{
    DEVICE_CONTEXT *ctx = (DEVICE_CONTEXT *)Context;

    if (!GmuxPanelAllowsWrite(ctx->Selected, ctx->Data, Offset, Value)) {
        NT_ASSERT(FALSE);
        return;
    }
    if (Offset == GMUX_MMIO_PORT_SELECT) {
        ctx->Selected = Value;
    } else if (Offset == GMUX_MMIO_DATA) {
        ctx->Data = Value;
    }
    WRITE_REGISTER_UCHAR(ctx->Base + Offset, Value);
}

static void Sleep(ULONG Milliseconds)
{
    LARGE_INTEGER interval;

    interval.QuadPart = -10000LL * Milliseconds;    /* relative */
    KeDelayExecutionThread(KernelMode, FALSE, &interval);
}

/* Spin briefly, as commands normally finish fast, then sleep between polls. Everything
 * that uses the mailbox runs at PASSIVE_LEVEL, so sleeping is allowed. */
static void HwPause(void *Context, unsigned long Attempt)
{
    UNREFERENCED_PARAMETER(Context);
    if (Attempt < 40) {
        KeStallExecutionProcessor(10);
    } else {
        Sleep(1);
    }
}

NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
    WDF_DRIVER_CONFIG config;

    WDF_DRIVER_CONFIG_INIT(&config, EvtDeviceAdd);
    return WdfDriverCreate(DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES, &config, WDF_NO_HANDLE);
}

NTSTATUS EvtDeviceAdd(WDFDRIVER Driver, PWDFDEVICE_INIT DeviceInit)
{
    WDF_PNPPOWER_EVENT_CALLBACKS pnp;
    WDF_OBJECT_ATTRIBUTES attributes;
    WDF_IO_QUEUE_CONFIG queueConfig;
    WDF_WORKITEM_CONFIG workConfig;
    DEVICE_CONTEXT *ctx;
    WDFDEVICE device;
    NTSTATUS status;

    UNREFERENCED_PARAMETER(Driver);

    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnp);
    pnp.EvtDevicePrepareHardware = EvtPrepareHardware;
    pnp.EvtDeviceReleaseHardware = EvtReleaseHardware;
    pnp.EvtDeviceD0Entry = EvtD0Entry;
    pnp.EvtDeviceD0Exit = EvtD0Exit;
    pnp.EvtDeviceSelfManagedIoInit = EvtSelfManagedIoInit;
    pnp.EvtDeviceSelfManagedIoCleanup = EvtSelfManagedIoCleanup;
    WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &pnp);
    WdfDeviceInitSetCharacteristics(DeviceInit, FILE_DEVICE_SECURE_OPEN, TRUE);

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attributes, DEVICE_CONTEXT);
    status = WdfDeviceCreate(&DeviceInit, &attributes, &device);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    ctx = GetDeviceContext(device);
    ctx->Io.Context = ctx;
    ctx->Io.Read8 = HwRead8;
    ctx->Io.Read32 = HwRead32;
    ctx->Io.Write8 = HwWrite8;
    ctx->Io.Pause = HwPause;

    WDF_OBJECT_ATTRIBUTES_INIT(&attributes);
    attributes.ParentObject = device;
    status = WdfWaitLockCreate(&attributes, &ctx->Lock);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    WDF_WORKITEM_CONFIG_INIT(&workConfig, EvtAfterWake);
    workConfig.AutomaticSerialization = FALSE;
    status = WdfWorkItemCreate(&workConfig, &attributes, &ctx->AfterWake);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&queueConfig, WdfIoQueueDispatchSequential);
    queueConfig.EvtIoDeviceControl = EvtIoDeviceControl;
    WDF_OBJECT_ATTRIBUTES_INIT(&attributes);
    attributes.ExecutionLevel = WdfExecutionLevelPassive;
    status = WdfIoQueueCreate(device, &queueConfig, &attributes, WDF_NO_HANDLE);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    return WdfDeviceCreateDeviceInterface(device, &GUID_DEVINTERFACE_GMUXRO, NULL);
}

NTSTATUS EvtPrepareHardware(WDFDEVICE Device, WDFCMRESLIST Raw, WDFCMRESLIST Translated)
{
    DEVICE_CONTEXT *ctx = GetDeviceContext(Device);
    ULONG count = WdfCmResourceListGetCount(Translated);
    ULONG i;

    UNREFERENCED_PARAMETER(Raw);

    for (i = 0; i < count; i++) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR d = WdfCmResourceListGetDescriptor(Translated, i);

        if (d == NULL || d->Type != CmResourceTypeMemory) {
            continue;
        }
        /* ACPI reports 8 bytes and the mailbox needs 16. Only extend the range
         * inside the page that the firmware already gave to this device. */
        if (PAGE_SIZE - BYTE_OFFSET(d->u.Memory.Start.LowPart) < GMUX_MMIO_LENGTH) {
            return STATUS_DEVICE_CONFIGURATION_ERROR;
        }
        ctx->Base = (volatile UCHAR *)MmMapIoSpaceEx(d->u.Memory.Start, GMUX_MMIO_LENGTH,
                                                     PAGE_READWRITE | PAGE_NOCACHE);
        if (ctx->Base == NULL) {
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        /* On failure KMDF still calls EvtReleaseHardware, which unmaps. */
        return GmuxIsPresent(&ctx->Io) ? STATUS_SUCCESS : STATUS_NOT_SUPPORTED;
    }

    /* Macs before T2 expose I/O ports instead, with a different protocol. */
    return STATUS_NOT_SUPPORTED;
}

NTSTATUS EvtReleaseHardware(WDFDEVICE Device, WDFCMRESLIST Translated)
{
    DEVICE_CONTEXT *ctx = GetDeviceContext(Device);

    UNREFERENCED_PARAMETER(Translated);

    /* Everyone else checks Awake first, which EvtD0Exit cleared. */
    if (ctx->Base != NULL) {
        MmUnmapIoSpace((PVOID)ctx->Base, GMUX_MMIO_LENGTH);
        ctx->Base = NULL;
    }
    return STATUS_SUCCESS;
}

/* Windows calls this at the start and at every wake. */
NTSTATUS EvtD0Entry(WDFDEVICE Device, WDF_POWER_DEVICE_STATE PreviousState)
{
    DEVICE_CONTEXT *ctx = GetDeviceContext(Device);
    BOOLEAN woke = FALSE;

    UNREFERENCED_PARAMETER(PreviousState);

    WdfWaitLockAcquire(ctx->Lock, NULL);
    ctx->Awake = TRUE;
    if (!ctx->Slept) {
        /* A start, or hibernation, after which the firmware chose the GPU again. */
        GmuxPanelStart(&ctx->Io, &ctx->Panel);
    } else if (ctx->Panel.OnIntel) {
        GmuxPanelWake(&ctx->Io, &ctx->Panel, &ctx->Wake);
        ctx->Wakes++;
        woke = TRUE;
    }
    WdfWaitLockRelease(ctx->Lock);

    if (woke) {
        WdfWorkItemEnqueue(ctx->AfterWake);
    }
    /* A gmux that does not answer is no reason to fail: the Mac works without this driver. */
    return STATUS_SUCCESS;
}

NTSTATUS EvtD0Exit(WDFDEVICE Device, WDF_POWER_DEVICE_STATE TargetState)
{
    DEVICE_CONTEXT *ctx = GetDeviceContext(Device);

    UNREFERENCED_PARAMETER(TargetState);

    WdfWaitLockAcquire(ctx->Lock, NULL);
    ctx->Slept = WdfDeviceGetSystemPowerAction(Device) == PowerActionSleep;
    ctx->Awake = FALSE;
    WdfWaitLockRelease(ctx->Lock);
    return STATUS_SUCCESS;
}

/* Reads only. The Intel GPU is always PCI device 0:2.0. */
static void ReadIntelPanel(INTEL_PANEL *Panel)
{
    static const ULONG offsets[] = { 0x64000, 0x6f400, 0xc7200 };
    ULONG *values[] = { &Panel->DdiBufferA, &Panel->TranscoderEdp, &Panel->PanelPower };
    PCI_COMMON_HEADER pci;
    PCI_SLOT_NUMBER slot;
    PHYSICAL_ADDRESS address;
    ULONG i;

    RtlFillMemory(Panel, sizeof(*Panel), 0xff);
    slot.u.AsULONG = 0;
    slot.u.bits.DeviceNumber = 2;
#pragma warning(suppress: 4996)     /* the replacement needs a driver on the GPU's own stack */
    if (HalGetBusDataByOffset(PCIConfiguration, 0, slot.u.AsULONG, &pci, 0, sizeof(pci)) != sizeof(pci) ||
        pci.VendorID != 0x8086 || pci.BaseClass != PCI_CLASS_DISPLAY_CTLR ||
        !(pci.Command & PCI_ENABLE_MEMORY_SPACE)) {
        return;
    }
    address.LowPart = pci.u.type0.BaseAddresses[0] & PCI_ADDRESS_MEMORY_ADDRESS_MASK;
    address.HighPart = (LONG)pci.u.type0.BaseAddresses[1];
    if (address.QuadPart == 0) {
        return;
    }
    for (i = 0; i < ARRAYSIZE(offsets); i++) {
        PHYSICAL_ADDRESS at = address;
        volatile ULONG *mapped;

        at.QuadPart += offsets[i];
        mapped = (volatile ULONG *)MmMapIoSpaceEx(at, sizeof(ULONG), PAGE_READONLY | PAGE_NOCACHE);
        if (mapped != NULL) {
            *values[i] = READ_REGISTER_ULONG(mapped);
            MmUnmapIoSpace((PVOID)mapped, sizeof(ULONG));
        }
    }
}

static void SaveNumber(WDFKEY Key, PCWSTR Name, ULONG Value)
{
    UNICODE_STRING name;

    RtlInitUnicodeString(&name, Name);
    (void)WdfRegistryAssignULong(Key, &name, Value);
}

/* After a wake, when the disk is back: tries again if the gmux was not ready, looks once
 * more in case the firmware changed the mux late, and leaves a note in the registry
 * (Services\gmuxctl\Parameters), because the screen may be black. */
VOID EvtAfterWake(WDFWORKITEM WorkItem)
{
    DEVICE_CONTEXT *ctx = GetDeviceContext(WdfWorkItemGetParentObject(WorkItem));
    GMUX_WAKE first, last;
    INTEL_PANEL intel;
    ULONG wakes, tries;
    WDFKEY key;

    WdfWaitLockAcquire(ctx->Lock, NULL);
    first = last = ctx->Wake;
    wakes = ctx->Wakes;
    WdfWaitLockRelease(ctx->Lock);

    for (tries = 0; tries < WAKE_TRIES; tries++) {
        BOOLEAN late = last.Result == GMUX_OK;

        Sleep(late ? WAKE_RECHECK_MS : WAKE_WAIT_MS);
        WdfWaitLockAcquire(ctx->Lock, NULL);
        if (ctx->Awake) {
            GmuxPanelWake(&ctx->Io, &ctx->Panel, &last);
        }
        WdfWaitLockRelease(ctx->Lock);
        if (late) {
            break;
        }
    }

    ReadIntelPanel(&intel);
    if (!NT_SUCCESS(WdfDriverOpenParametersRegistryKey(WdfDeviceGetDriver(WdfWorkItemGetParentObject(WorkItem)),
                                                       KEY_WRITE, WDF_NO_OBJECT_ATTRIBUTES, &key))) {
        return;
    }
    SaveNumber(key, L"WakeCount", wakes);
    SaveNumber(key, L"WakeDisplayBefore", first.Before);
    SaveNumber(key, L"WakeDisplayAfter", first.After);
    SaveNumber(key, L"WakeMoved", first.Moved);
    SaveNumber(key, L"WakeResult", first.Result);
    SaveNumber(key, L"WakeBrightness", first.Brightness);
    SaveNumber(key, L"LateTries", tries);
    SaveNumber(key, L"LateDisplayBefore", last.Before);
    SaveNumber(key, L"LateDisplayAfter", last.After);
    SaveNumber(key, L"LateResult", last.Result);
    SaveNumber(key, L"LateBrightness", last.Brightness);
    SaveNumber(key, L"LateIntelDdiBufferA", intel.DdiBufferA);
    SaveNumber(key, L"LateIntelTranscoderEdp", intel.TranscoderEdp);
    SaveNumber(key, L"LateIntelPanelPower", intel.PanelPower);
    ZwFlushKey(WdfRegistryWdmGetHandle(key));
    WdfRegistryClose(key);
}

/* Runs at PASSIVE_LEVEL, right away at registration and then at every change. */
NTSTATUS OnBrightness(LPCGUID Setting, PVOID Value, ULONG Length, PVOID Context)
{
    DEVICE_CONTEXT *ctx = (DEVICE_CONTEXT *)Context;

    if (ctx != NULL && Value != NULL && Length == sizeof(ULONG) && IsEqualGUID(Setting, &BrightnessSetting)) {
        WdfWaitLockAcquire(ctx->Lock, NULL);
        GmuxPanelBrightness(&ctx->Io, &ctx->Panel, ctx->Awake, *(ULONG *)Value);
        WdfWaitLockRelease(ctx->Lock);
    }
    return STATUS_SUCCESS;
}

NTSTATUS EvtSelfManagedIoInit(WDFDEVICE Device)
{
    DEVICE_CONTEXT *ctx = GetDeviceContext(Device);

    /* Without this only the brightness is missing, so the driver goes on. */
    if (!NT_SUCCESS(PoRegisterPowerSettingCallback(WdfDeviceWdmGetDeviceObject(Device), &BrightnessSetting,
                                                   OnBrightness, ctx, &ctx->Notification))) {
        ctx->Notification = NULL;
    }
    return STATUS_SUCCESS;
}

VOID EvtSelfManagedIoCleanup(WDFDEVICE Device)
{
    DEVICE_CONTEXT *ctx = GetDeviceContext(Device);

    if (ctx->Notification != NULL) {
        PoUnregisterPowerSettingCallback(ctx->Notification);    /* waits for a running call */
        ctx->Notification = NULL;
    }
    WdfWorkItemFlush(ctx->AfterWake);
}

VOID EvtIoDeviceControl(WDFQUEUE Queue, WDFREQUEST Request, size_t OutputLength, size_t InputLength,
                        ULONG IoControlCode)
{
    DEVICE_CONTEXT *ctx = GetDeviceContext(WdfIoQueueGetDevice(Queue));
    GMUX_RESULT result;
    GMUX_STATE state;
    GMUX_STATE *out;
    NTSTATUS status;

    UNREFERENCED_PARAMETER(OutputLength);
    UNREFERENCED_PARAMETER(InputLength);

    if (IoControlCode == IOCTL_GMUXCTL_GET_INTEL_PANEL) {
        INTEL_PANEL *intel;

        status = WdfRequestRetrieveOutputBuffer(Request, sizeof(*intel), (PVOID *)&intel, NULL);
        if (NT_SUCCESS(status)) {
            ReadIntelPanel(intel);
        }
        WdfRequestCompleteWithInformation(Request, status, NT_SUCCESS(status) ? sizeof(*intel) : 0);
        return;
    }
    if (IoControlCode != IOCTL_GMUXRO_GET_STATE) {
        WdfRequestComplete(Request, STATUS_INVALID_DEVICE_REQUEST);
        return;
    }
    status = WdfRequestRetrieveOutputBuffer(Request, sizeof(*out), (PVOID *)&out, NULL);
    if (!NT_SUCCESS(status)) {
        WdfRequestComplete(Request, status);
        return;
    }

    RtlZeroMemory(&state, sizeof(state));
    WdfWaitLockAcquire(ctx->Lock, NULL);
    result = ctx->Awake ? GmuxReadState(&ctx->Io, &state) : GMUX_ABSENT;
    WdfWaitLockRelease(ctx->Lock);

    if (result == GMUX_OK) {
        *out = state;
        WdfRequestCompleteWithInformation(Request, STATUS_SUCCESS, sizeof(*out));
    } else {
        WdfRequestComplete(Request, result == GMUX_TIMEOUT ? STATUS_IO_TIMEOUT : STATUS_DEVICE_NOT_CONNECTED);
    }
}
