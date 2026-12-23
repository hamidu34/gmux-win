/*
 * gmuxro: read-only KMDF driver for the T2 Mac graphics mux (ACPI\APP000B).
 *
 * It has one IOCTL, which returns a snapshot of the gmux ports. There is no path
 * that switches a GPU, changes power or sets the backlight, and HwWrite8 drops
 * any mailbox write that is not part of a read.
 */
#include <ntddk.h>
#include <wdf.h>
#include <initguid.h>
#include "../inc/gmux_ioctl.h"
#include "../inc/gmux_protocol.h"

typedef struct DEVICE_CONTEXT {
    volatile UCHAR *Base;
    GMUX_IO Io;
} DEVICE_CONTEXT;

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(DEVICE_CONTEXT, GetDeviceContext)

DRIVER_INITIALIZE DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD EvtDeviceAdd;
EVT_WDF_DEVICE_PREPARE_HARDWARE EvtPrepareHardware;
EVT_WDF_DEVICE_RELEASE_HARDWARE EvtReleaseHardware;
EVT_WDF_IO_QUEUE_IO_DEVICE_CONTROL EvtIoDeviceControl;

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

    if (!GmuxIsAllowedWrite(Offset, Value)) {
        NT_ASSERT(FALSE);
        return;
    }
    WRITE_REGISTER_UCHAR(ctx->Base + Offset, Value);
}

/* Spin briefly, as commands normally finish fast, then sleep between polls.
 * The queue below runs at PASSIVE_LEVEL, so sleeping is allowed. */
static void HwPause(void *Context, unsigned long Attempt)
{
    LARGE_INTEGER interval;

    UNREFERENCED_PARAMETER(Context);
    if (Attempt < 40) {
        KeStallExecutionProcessor(10);
        return;
    }
    interval.QuadPart = -10000;     /* 1 ms, relative */
    KeDelayExecutionThread(KernelMode, FALSE, &interval);
}

NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
    WDF_DRIVER_CONFIG config;

    WDF_DRIVER_CONFIG_INIT(&config, EvtDeviceAdd);
    return WdfDriverCreate(DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES,
                           &config, WDF_NO_HANDLE);
}

NTSTATUS EvtDeviceAdd(WDFDRIVER Driver, PWDFDEVICE_INIT DeviceInit)
{
    WDF_PNPPOWER_EVENT_CALLBACKS pnp;
    WDF_OBJECT_ATTRIBUTES attributes;
    WDF_IO_QUEUE_CONFIG queueConfig;
    DEVICE_CONTEXT *ctx;
    WDFDEVICE device;
    NTSTATUS status;

    UNREFERENCED_PARAMETER(Driver);

    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnp);
    pnp.EvtDevicePrepareHardware = EvtPrepareHardware;
    pnp.EvtDeviceReleaseHardware = EvtReleaseHardware;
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

    /* Sequential: one snapshot at a time, so mailbox commands never interleave.
     * Power-managed (the default): no access while the device is asleep. */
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

    if (ctx->Base != NULL) {
        MmUnmapIoSpace((PVOID)ctx->Base, GMUX_MMIO_LENGTH);
        ctx->Base = NULL;
    }
    return STATUS_SUCCESS;
}

VOID EvtIoDeviceControl(WDFQUEUE Queue, WDFREQUEST Request, size_t OutputLength,
                        size_t InputLength, ULONG IoControlCode)
{
    DEVICE_CONTEXT *ctx = GetDeviceContext(WdfIoQueueGetDevice(Queue));
    GMUX_STATE state;
    GMUX_STATE *out;
    NTSTATUS status;

    UNREFERENCED_PARAMETER(OutputLength);
    UNREFERENCED_PARAMETER(InputLength);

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
    switch (GmuxReadState(&ctx->Io, &state)) {
    case GMUX_OK:
        *out = state;
        WdfRequestCompleteWithInformation(Request, STATUS_SUCCESS, sizeof(*out));
        return;
    case GMUX_TIMEOUT:
        WdfRequestComplete(Request, STATUS_IO_TIMEOUT);
        return;
    default:
        WdfRequestComplete(Request, STATUS_DEVICE_NOT_CONNECTED);
        return;
    }
}
