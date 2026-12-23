/* Read only: lists the GPUs, checks that each can really draw, and lists the display
 * connectors that each driver offers, connected or not. Needs no administrator. */
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <initguid.h>
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <stdio.h>
#include <stdlib.h>

/* Fills a small texture with a known colour on the GPU and reads it back. */
static const char *TryDrawing(IDXGIAdapter1 *adapter, D3D_FEATURE_LEVEL *level)
{
    static const float colour[4] = { 1.0f, 0.0f, 1.0f, 1.0f };
    D3D11_TEXTURE2D_DESC desc = { 64, 64, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, { 1, 0 },
                                  D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0 };
    ID3D11Device *device = NULL;
    ID3D11DeviceContext *context = NULL;
    ID3D11Texture2D *target = NULL, *copy = NULL;
    ID3D11RenderTargetView *view = NULL;
    D3D11_MAPPED_SUBRESOURCE map;
    const char *result = "cannot create a device";

    if (SUCCEEDED(D3D11CreateDevice((IDXGIAdapter *)adapter, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, NULL, 0,
                                    D3D11_SDK_VERSION, &device, level, &context))) {
        result = "cannot create a texture";
        if (SUCCEEDED(ID3D11Device_CreateTexture2D(device, &desc, NULL, &target)) &&
            SUCCEEDED(ID3D11Device_CreateRenderTargetView(device, (ID3D11Resource *)target, NULL, &view))) {
            desc.Usage = D3D11_USAGE_STAGING;
            desc.BindFlags = 0;
            desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            if (SUCCEEDED(ID3D11Device_CreateTexture2D(device, &desc, NULL, &copy))) {
                ID3D11DeviceContext_ClearRenderTargetView(context, view, colour);
                ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *)copy, (ID3D11Resource *)target);
                result = "cannot read the result";
                if (SUCCEEDED(ID3D11DeviceContext_Map(context, (ID3D11Resource *)copy, 0, D3D11_MAP_READ, 0, &map))) {
                    result = *(const UINT32 *)map.pData == 0xffff00ff ? "yes" : "wrong colour";
                    ID3D11DeviceContext_Unmap(context, (ID3D11Resource *)copy, 0);
                }
            }
        }
    }
    if (copy) ID3D11Texture2D_Release(copy);
    if (view) ID3D11RenderTargetView_Release(view);
    if (target) ID3D11Texture2D_Release(target);
    if (context) ID3D11DeviceContext_Release(context);
    if (device) ID3D11Device_Release(device);
    return result;
}

static void PrintGpus(void)
{
    IDXGIFactory1 *factory;
    IDXGIAdapter1 *adapter;
    IDXGIOutput *output;
    DXGI_ADAPTER_DESC1 desc;
    UINT i, outputs;

    if (FAILED(CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&factory))) return;
    for (i = 0; IDXGIFactory1_EnumAdapters1(factory, i, &adapter) == S_OK; i++) {
        D3D_FEATURE_LEVEL level = 0;
        const char *drew;

        IDXGIAdapter1_GetDesc1(adapter, &desc);
        for (outputs = 0; IDXGIAdapter1_EnumOutputs(adapter, outputs, &output) == S_OK; outputs++) IDXGIOutput_Release(output);
        drew = TryDrawing(adapter, &level);
        printf("GPU %u: %ls [%04x:%04x] luid %08lx, screens in use %u, draws: %s, D3D level %x.%x\n",
               i, desc.Description, desc.VendorId, desc.DeviceId, desc.AdapterLuid.LowPart, outputs, drew,
               level >> 12, (level >> 8) & 0xf);
        IDXGIAdapter1_Release(adapter);
    }
    IDXGIFactory1_Release(factory);
}

static const char *Technology(DISPLAYCONFIG_VIDEO_OUTPUT_TECHNOLOGY t)
{
    switch ((UINT32)t) {
    case 4: return "DVI";
    case 5: return "HDMI";
    case 6: return "LVDS (internal)";
    case 10: return "DisplayPort external";
    case 11: return "DisplayPort embedded (internal)";
    case 0x80000000: return "internal";
    case 0xffffffff: return "other";
    default: return "unlisted type";
    }
}

static void PrintConnectors(void)
{
    UINT32 paths = 0, modes = 0, i, j;
    DISPLAYCONFIG_PATH_INFO *path;
    DISPLAYCONFIG_MODE_INFO *mode;
    LONG status;

    if (GetDisplayConfigBufferSizes(QDC_ALL_PATHS, &paths, &modes) != ERROR_SUCCESS) return;
    path = calloc(paths, sizeof(*path));
    mode = calloc(modes, sizeof(*mode));
    if (path == NULL || mode == NULL) return;
    status = QueryDisplayConfig(QDC_ALL_PATHS, &paths, path, &modes, mode, NULL);
    if (status != ERROR_SUCCESS) { printf("QueryDisplayConfig failed: %ld\n", status); return; }

    printf("\nConnectors that the drivers offer (%u paths):\n", paths);
    for (i = 0; i < paths; i++) {
        const DISPLAYCONFIG_PATH_TARGET_INFO *t = &path[i].targetInfo;
        DISPLAYCONFIG_TARGET_DEVICE_NAME name = { 0 };
        int active = 0, seen = 0;

        for (j = 0; j < paths; j++) {
            const DISPLAYCONFIG_PATH_TARGET_INFO *u = &path[j].targetInfo;
            if (u->id != t->id || u->adapterId.LowPart != t->adapterId.LowPart) continue;
            if (j < i) seen = 1;
            if (path[j].flags & DISPLAYCONFIG_PATH_ACTIVE) active = 1;
        }
        if (seen) continue;
        name.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
        name.header.size = sizeof(name);
        name.header.adapterId = t->adapterId;
        name.header.id = t->id;
        DisplayConfigGetDeviceInfo(&name.header);
        printf("  luid %08lx target %-6u %-32s connected %-3s active %-3s %ls\n", t->adapterId.LowPart, t->id,
               Technology(t->outputTechnology), t->targetAvailable ? "yes" : "no", active ? "yes" : "no",
               name.monitorFriendlyDeviceName);
    }
    free(path);
    free(mode);
}

int main(void)
{
    PrintGpus();
    PrintConnectors();
    return 0;
}
