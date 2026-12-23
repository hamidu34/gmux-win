/* gmuxstat: asks the gmux driver (gmuxctl or gmuxro) for the gmux state and prints it.
 * Run from an elevated prompt; only administrators may open the device. */
#include <windows.h>
#include <winioctl.h>
#include <initguid.h>
#include <cfgmgr32.h>
#include <stdio.h>
#include "../inc/gmux_ioctl.h"

int main(void)
{
    WCHAR path[512];
    GMUX_STATE s;
    INTEL_PANEL intel;
    BOOL haveIntel;
    DWORD got = 0;
    HANDLE h;
    CONFIGRET cr;

    cr = CM_Get_Device_Interface_ListW((LPGUID)&GUID_DEVINTERFACE_GMUXRO, NULL, path,
                                       ARRAYSIZE(path), CM_GET_DEVICE_INTERFACE_LIST_PRESENT);
    if (cr != CR_SUCCESS) {
        printf("Could not list devices (config manager error %lu).\n", cr);
        return 1;
    }
    if (path[0] == L'\0') {
        printf("No gmux-win driver is running on this machine.\n");
        return 1;
    }

    h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                    OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        printf("Could not open the device (error %lu).%s\n", e,
               e == ERROR_ACCESS_DENIED ? " Run this as administrator." : "");
        return 1;
    }

    if (!DeviceIoControl(h, IOCTL_GMUXRO_GET_STATE, NULL, 0, &s, sizeof(s), &got, NULL) ||
        got != sizeof(s)) {
        printf("Reading the gmux failed (error %lu).\n", GetLastError());
        CloseHandle(h);
        return 1;
    }
    haveIntel = DeviceIoControl(h, IOCTL_GMUXCTL_GET_INTEL_PANEL, NULL, 0, &intel, sizeof(intel), &got, NULL) &&
                got == sizeof(intel);
    CloseHandle(h);

    printf("gmux version    %lu.%lu.%lu (raw 0x%08lx)\n", (s.Version >> 24) & 0xff,
           (s.Version >> 16) & 0xff, (s.Version >> 8) & 0xff, s.Version);
    printf("Display wired to %s (raw %u)\n",
           GMUX_DISPLAY_IS_DISCRETE(s.SwitchDisplay) ? "AMD" : "Intel", s.SwitchDisplay);
    printf("Brightness      %lu of %lu\n", s.Brightness, s.MaxBrightness);

    /* Not decoded: their meaning when read back on T2 is not confirmed. */
    printf("Raw only        DDC=%u external=%u discrete power=%u\n",
           s.SwitchDdc, s.SwitchExternal, s.DiscretePower);
    if (haveIntel) {
        printf("Intel panel     DDI buffer A 0x%08lx, eDP transcoder 0x%08lx, panel power 0x%08lx\n",
               intel.DdiBufferA, intel.TranscoderEdp, intel.PanelPower);
    }
    return 0;
}
