/*
 * The Windows side of the table that the loader adds in a start on Intel (loader/acpi).
 * Needs no driver, but administrator rights: Windows lets nobody else use the table (error 5
 * without them, seen on 2026-12-23). In a start on AMD there is no such table, and both
 * programs just end.
 *
 *   panel.exe status            what the gmux and the Intel GPU report, now and at the last wake
 *   panel.exe brightness 50     sets the brightness once
 *   panel.exe stop              ends panelwatch.exe
 *   panelwatch.exe (WATCH)      stays in the background and passes Windows' brightness on to
 *                               the gmux. Writes panelwatch.log next to itself.
 */
#include <windows.h>
#include <powrprof.h>
#include <stdio.h>
#include "../inc/gmux_panel.h"
#include "../inc/panel_wmi.h"

#define STOP_EVENT      L"Local\\gmux-win-panelwatch"
#define WMI_EXECUTE     0x0010                      /* WMIGUID_EXECUTE */
#define NO_SUCH_BLOCK   4200                        /* ERROR_WMI_GUID_NOT_FOUND */

/* Exported by advapi32.dll, but in no header of the SDK. */
typedef ULONG (WINAPI *WMI_OPEN)(const GUID *Block, ULONG Access, HANDLE *Handle);
typedef ULONG (WINAPI *WMI_CALL)(HANDLE Handle, const wchar_t *Instance, ULONG Method, ULONG InSize, void *In,
                                 ULONG *OutSize, void *Out);
static WMI_CALL WmiCall;
static HANDLE Block;

/* Finds the table. Returns a Windows error code. */
static ULONG Connect(void)
{
    static const GUID guid = PANEL_WMI_GUID;
    HMODULE dll = GetModuleHandleW(L"advapi32.dll");
    WMI_OPEN open;

    if (dll == NULL) {
        dll = LoadLibraryExW(L"advapi32.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    }
    if (dll == NULL) {
        return GetLastError();
    }
    *(FARPROC *)&open = GetProcAddress(dll, "WmiOpenBlock");
    *(FARPROC *)&WmiCall = GetProcAddress(dll, "WmiExecuteMethodW");
    if (open == NULL || WmiCall == NULL) {
        return ERROR_PROC_NOT_FOUND;
    }
    return open(&guid, WMI_EXECUTE, &Block);
}

static ULONG GetStatus(PANEL_STATUS *Status)
{
    ULONG in = 0;
    ULONG size = sizeof(*Status);
    ULONG error = WmiCall(Block, PANEL_WMI_INSTANCE, PANEL_GET_STATUS, sizeof(in), &in, &size, Status);

    return error == ERROR_SUCCESS && (size < sizeof(*Status) || Status->Version != 1) ? ERROR_REVISION_MISMATCH : error;
}

static ULONG SetBrightness(ULONG Percent)
{
    ULONG raw = GmuxBrightnessFromPercent(Percent);
    ULONG answer[2] = { 0 };
    ULONG size = sizeof(answer);
    ULONG error = WmiCall(Block, PANEL_WMI_INSTANCE, PANEL_SET_BRIGHTNESS, sizeof(raw), &raw, &size, answer);

    return error == ERROR_SUCCESS && answer[0] == 0 ? ERROR_TIMEOUT : error;
}

static const char *Gpu(ULONG Port)
{
    return Port > 0xff ? "no answer" : GMUX_DISPLAY_IS_DISCRETE(Port) ? "AMD" : "Intel";
}

static void Describe(const PANEL_STATUS *s, char *Text, size_t Size)
{
    sprintf_s(Text, Size,
              "now: panel on %s (%lu), port A 0x%08lx, panel power 0x%08lx, transcoder 0x%08lx, brightness asked %lu\r\n"
              "wakes: %lu\r\n"
              "last wake: panel on %s (%lu), after repair %s (%lu); after the firmware %s (%lu), after repair %s (%lu)\r\n"
              "last wake: Intel GPU command 0x%04lx, address 0x%08lx, port A 0x%08lx, after repair 0x%08lx\r\n",
              Gpu(s->DisplayNow), s->DisplayNow, s->PortANow, s->PanelPowerNow, s->TranscoderNow, s->Brightness, s->Wakes,
              Gpu(s->DisplayAtWake), s->DisplayAtWake, Gpu(s->DisplayRepaired), s->DisplayRepaired,
              Gpu(s->DisplayLater), s->DisplayLater, Gpu(s->DisplayLaterRepaired), s->DisplayLaterRepaired,
              s->GpuCommand, s->GpuAddress, s->PortA, s->PortARepaired);
}

#ifdef WATCH

static const GUID BrightnessSetting = { 0xaded5e82, 0xb909, 0x4619, { 0x99, 0x49, 0xf5, 0xd7, 0x1d, 0xac, 0x0b, 0xcb } };
static const GUID ScreenSetting = { 0x6fe69556, 0x704a, 0x47a0, { 0x8f, 0x24, 0xc2, 0x8d, 0x93, 0x6f, 0xda, 0x47 } };

static CRITICAL_SECTION Lock;       /* guards everything below; Windows calls from its own threads */
static ULONG Percent = 101;         /* not known yet */
static ULONG LastError;
static HANDLE LogFile = INVALID_HANDLE_VALUE;
static HANDLE Woke;

/* Straight to the disk: after a wake the screen may be black, and the Mac switched off by force. */
static void Log(const char *Text)
{
    SYSTEMTIME t;
    DWORD written;
    char line[1024];

    GetLocalTime(&t);
    sprintf_s(line, sizeof(line), "%04u-%02u-%02u %02u:%02u:%02u %s\r\n", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute,
              t.wSecond, Text);
    WriteFile(LogFile, line, (DWORD)strlen(line), &written, NULL);
}

/* Logs only when the result changes, not at every step of the slider. */
static void Apply(void)
{
    char text[64];
    ULONG error;

    if (Percent > 100) {
        return;
    }
    error = SetBrightness(Percent);
    if (error != LastError) {
        sprintf_s(text, sizeof(text), "brightness %lu%%: error %lu", Percent, error);
        Log(text);
        LastError = error;
    }
}

static ULONG CALLBACK OnSetting(void *Context, ULONG Type, void *Data)
{
    const POWERBROADCAST_SETTING *setting = Data;

    (void)Context;
    if (Type == PBT_APMRESUMEAUTOMATIC) {
        SetEvent(Woke);
    }
    if (Type != PBT_POWERSETTINGCHANGE || setting->DataLength < sizeof(ULONG)) {
        return ERROR_SUCCESS;
    }
    EnterCriticalSection(&Lock);
    if (IsEqualGUID(&setting->PowerSetting, &BrightnessSetting) && *(const ULONG *)setting->Data <= 100) {
        Percent = *(const ULONG *)setting->Data;
        Apply();
    } else if (IsEqualGUID(&setting->PowerSetting, &ScreenSetting) && *(const ULONG *)setting->Data == 1) {
        Apply();                    /* the screen went on */
    }
    LeaveCriticalSection(&Lock);
    return ERROR_SUCCESS;
}

static void LogStatus(const char *When)
{
    PANEL_STATUS status = { 0 };
    char text[900];
    ULONG error;

    EnterCriticalSection(&Lock);
    Apply();
    error = GetStatus(&status);
    sprintf_s(text, sizeof(text), "%s: error %lu\r\n", When, error);
    if (error == ERROR_SUCCESS) {
        Describe(&status, text + strlen(text), sizeof(text) - strlen(text));
    }
    Log(text);
    LeaveCriticalSection(&Lock);
}

static HANDLE OpenLog(void)
{
    wchar_t path[MAX_PATH];
    wchar_t *end;
    DWORD length = GetModuleFileNameW(NULL, path, MAX_PATH);

    if (length == 0 || length >= MAX_PATH || (end = wcsrchr(path, L'.')) == NULL || wcscpy_s(end, path + MAX_PATH - end, L".log")) {
        return INVALID_HANDLE_VALUE;
    }
    return CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ, NULL, OPEN_ALWAYS, FILE_FLAG_WRITE_THROUGH, NULL);
}

int WINAPI wWinMain(HINSTANCE Instance, HINSTANCE Previous, wchar_t *Arguments, int Show)
{
    DEVICE_NOTIFY_SUBSCRIBE_PARAMETERS subscribe = { OnSetting, NULL };
    HANDLE events[2];
    HPOWERNOTIFY notify;
    ULONG error;
    int tries;

    (void)Instance; (void)Previous; (void)Arguments; (void)Show;
    events[0] = CreateEventW(NULL, TRUE, FALSE, STOP_EVENT);
    if (events[0] == NULL || GetLastError() == ERROR_ALREADY_EXISTS) {
        return 1;                   /* runs already */
    }
    /* Right after the first start on Intel, Windows may still be setting up the device. */
    for (tries = 0; (error = Connect()) == NO_SUCH_BLOCK && tries < 10; tries++) {
        if (WaitForSingleObject(events[0], 2000) == WAIT_OBJECT_0) {
            return 0;
        }
    }
    if (error == NO_SUCH_BLOCK) {
        return 2;                   /* a start on AMD */
    }
    LogFile = OpenLog();
    InitializeCriticalSection(&Lock);
    events[1] = Woke = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (error != ERROR_SUCCESS || Woke == NULL) {
        char text[64];

        sprintf_s(text, sizeof(text), "cannot open the table: error %lu", error);
        Log(text);
        return 3;
    }
    LogStatus("started");

    /* Each registration calls OnSetting at once with the present value. */
    if ((error = PowerSettingRegisterNotification(&BrightnessSetting, DEVICE_NOTIFY_CALLBACK, &subscribe, &notify)) != 0 ||
        (error = PowerSettingRegisterNotification(&ScreenSetting, DEVICE_NOTIFY_CALLBACK, &subscribe, &notify)) != 0 ||
        (error = PowerRegisterSuspendResumeNotification(DEVICE_NOTIFY_CALLBACK, &subscribe, &notify)) != 0) {
        Log("cannot listen to Windows' power events");
        return 4;
    }
    while (WaitForMultipleObjects(2, events, FALSE, INFINITE) == WAIT_OBJECT_0 + 1) {
        LogStatus("awake");
        if (WaitForSingleObject(events[0], 5000) != WAIT_OBJECT_0) {
            LogStatus("awake for 5 s");
        }
    }
    Log("stopped");
    return 0;                       /* ends the registrations too */
}

#else

int wmain(int Count, wchar_t **Arguments)
{
    const wchar_t *what = Count > 1 ? Arguments[1] : L"";
    PANEL_STATUS status = { 0 };
    char text[800];
    ULONG error;

    if (wcscmp(what, L"stop") == 0) {
        HANDLE stop = OpenEventW(EVENT_MODIFY_STATE, FALSE, STOP_EVENT);

        if (stop == NULL && GetLastError() == ERROR_ACCESS_DENIED) {
            printf("panelwatch runs with administrator rights, so stopping it needs them too.\n");
            return 4;
        }
        printf(stop != NULL && SetEvent(stop) ? "panelwatch stopped.\n" : "panelwatch is not running.\n");
        return 0;
    }
    if (!(wcscmp(what, L"status") == 0 && Count == 2) && !(wcscmp(what, L"brightness") == 0 && Count == 3 && iswdigit(Arguments[2][0]))) {
        printf("panel status | brightness 0-100 | stop\n");
        return 1;
    }
    error = Connect();
    if (error == NO_SUCH_BLOCK) {
        printf("Windows was not started on Intel with the loader's table.\n");
        return 2;
    }
    if (error == ERROR_SUCCESS) {
        error = what[0] == L's' ? GetStatus(&status) : SetBrightness(min(wcstoul(Arguments[2], NULL, 10), 100));
    }
    if (error == ERROR_ACCESS_DENIED) {
        printf("The loader's table is there, but only administrators may use it.\n");
        return 4;
    }
    if (error != ERROR_SUCCESS) {
        printf("The table did not answer: error %lu.\n", error);
        return 3;
    }
    if (what[0] == L's') {
        Describe(&status, text, sizeof(text));
        printf("%s", text);
    }
    return 0;
}

#endif
