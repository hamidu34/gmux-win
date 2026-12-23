// Prints the events of a graphics boot log (.etl), one per line:
//   etldump file.etl [-p guidprefix] [-x guidprefix] [-from ms] [-to ms] [-count]
// -p shows only this provider, -x leaves one out (both can be repeated), -count gives totals.
// Times are milliseconds from the start of the log. Events without a description are shown as
// text and bytes.
#include <windows.h>
#include <evntrace.h>
#include <evntcons.h>
#include <tdh.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <locale.h>
#pragma comment(lib, "tdh.lib")
#pragma comment(lib, "advapi32.lib")

typedef struct { GUID Id; USHORT Event; UCHAR Opcode; ULONG Count; double First, Last; WCHAR Name[80]; } TOTAL;
static const char *Show[32], *Hide[32];
static int ShowCount, HideCount, CountOnly, TotalCount;
static double From = -1, To = 1e12;
static LONGLONG Start;
static TOTAL Totals[4000];
static BYTE InfoBuffer[65536];
static WCHAR Text[32768];

static int Match(const char **List, int Count, const char *Guid)
{
    for (int i = 0; i < Count; i++) if (_strnicmp(Guid, List[i], strlen(List[i])) == 0) return 1;
    return 0;
}

static ULONG SizeFromProperty(PEVENT_RECORD Event, PTRACE_EVENT_INFO Info, ULONG Index)
{
    PROPERTY_DATA_DESCRIPTOR d = { (ULONGLONG)((BYTE *)Info + Info->EventPropertyInfoArray[Index].NameOffset), ULONG_MAX, 0 };
    ULONG size = 0, value = 0;
    if (TdhGetPropertySize(Event, 0, NULL, 1, &d, &size) || size > sizeof(value)) return 0;
    TdhGetProperty(Event, 0, NULL, 1, &d, size, (BYTE *)&value);
    return value;
}

static void PrintRaw(const BYTE *Data, ULONG Size)
{
    ULONG n = Size > 96 ? 96 : Size;
    printf(" [%lu bytes]", Size);
    for (ULONG i = 0; i < n; i++) printf("%s%02x", i % 4 ? "" : " ", Data[i]);
    // Any run of readable characters, 8 or 16 bits wide.
    for (ULONG step = 1; step <= 2; step++)
        for (ULONG i = 0; i < Size; i++) {
            ULONG k = i, c = 0;
            while (k < Size && Data[k] >= 32 && Data[k] < 127 && (step == 1 || (k + 1 < Size && Data[k + 1] == 0))) { k += step; c++; }
            if (c >= 6) { printf(" \""); for (ULONG j = i; j < k; j += step) putchar(Data[j]); printf("\""); i = k; }
        }
}

static void PrintProperties(PEVENT_RECORD Event, PTRACE_EVENT_INFO Info)
{
    BYTE *data = Event->UserData, *end = data + Event->UserDataLength;
    ULONG pointer = Event->EventHeader.Flags & EVENT_HEADER_FLAG_32_BIT_HEADER ? 4 : 8;
    for (ULONG i = 0; i < Info->TopLevelPropertyCount; i++) {
        EVENT_PROPERTY_INFO *p = &Info->EventPropertyInfoArray[i];
        const WCHAR *name = (const WCHAR *)((BYTE *)Info + p->NameOffset);
        ULONG count = p->Flags & PropertyParamCount ? SizeFromProperty(Event, Info, p->countPropertyIndex) : p->count;
        if (p->Flags & PropertyStruct) { printf(" %ls={struct x%lu}", name, count); PrintRaw(data, (ULONG)(end - data)); return; }
        printf(" %ls=", name);
        for (ULONG k = 0; k < count; k++) {
            ULONG length = p->Flags & PropertyParamLength ? SizeFromProperty(Event, Info, p->lengthPropertyIndex) : p->length;
            ULONG size = sizeof(Text); USHORT used = 0;
            PEVENT_MAP_INFO map = NULL; static BYTE mapBuffer[32768]; ULONG mapSize = sizeof(mapBuffer);
            if (p->nonStructType.MapNameOffset && !TdhGetEventMapInformation(Event, (WCHAR *)((BYTE *)Info + p->nonStructType.MapNameOffset), (PEVENT_MAP_INFO)mapBuffer, &mapSize))
                map = (PEVENT_MAP_INFO)mapBuffer;
            if (p->nonStructType.InType == TDH_INTYPE_BINARY && p->nonStructType.OutType == TDH_OUTTYPE_IPV6 && !length) length = 16;
            ULONG e = TdhFormatProperty(Info, map, pointer, p->nonStructType.InType, p->nonStructType.OutType, (USHORT)length, (USHORT)(end - data), data, &size, Text, &used);
            if (e && map) { size = sizeof(Text); e = TdhFormatProperty(Info, NULL, pointer, p->nonStructType.InType, p->nonStructType.OutType, (USHORT)length, (USHORT)(end - data), data, &size, Text, &used); }
            if (e) { printf("?%lu", e); PrintRaw(data, (ULONG)(end - data)); return; }
            printf("%s%ls", k ? "," : "", Text);
            data += used;
        }
    }
    if (data < end) PrintRaw(data, (ULONG)(end - data));
}

static void WINAPI OnEvent(PEVENT_RECORD Event)
{
    const EVENT_HEADER *h = &Event->EventHeader;
    double ms = (h->TimeStamp.QuadPart - Start) / 10000.0;
    char guid[40]; const GUID *g = &h->ProviderId;
    if (ms < From || ms > To) return;
    sprintf_s(guid, sizeof(guid), "%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x", g->Data1, g->Data2, g->Data3, g->Data4[0], g->Data4[1],
        g->Data4[2], g->Data4[3], g->Data4[4], g->Data4[5], g->Data4[6], g->Data4[7]);
    if ((ShowCount && !Match(Show, ShowCount, guid)) || Match(Hide, HideCount, guid)) return;

    ULONG size = sizeof(InfoBuffer);
    PTRACE_EVENT_INFO info = (PTRACE_EVENT_INFO)InfoBuffer;
    TOTAL *t = NULL;
    if (CountOnly) {
        for (int i = 0; i < TotalCount && !t; i++)
            if (IsEqualGUID(&Totals[i].Id, g) && Totals[i].Event == h->EventDescriptor.Id && Totals[i].Opcode == h->EventDescriptor.Opcode) t = &Totals[i];
        if (t && h->EventDescriptor.Id) { t->Count++; t->Last = ms; return; }
    }
    int known = TdhGetEventInformation(Event, 0, NULL, info, &size) == ERROR_SUCCESS;
    const WCHAR *task = known && info->TaskNameOffset ? (WCHAR *)((BYTE *)info + info->TaskNameOffset) : L"";
    const WCHAR *event = known && info->EventNameOffset && info->DecodingSource == DecodingSourceTlg ? (WCHAR *)((BYTE *)info + info->EventNameOffset) : L"";
    const WCHAR *op = known && info->OpcodeNameOffset ? (WCHAR *)((BYTE *)info + info->OpcodeNameOffset) : L"";
    if (CountOnly) {
        WCHAR name[80]; _snwprintf_s(name, 80, _TRUNCATE, L"%s%s %s", task, *event && wcscmp(event, task) ? event : L"", op);
        t = NULL;
        for (int i = 0; i < TotalCount && !t; i++)
            if (IsEqualGUID(&Totals[i].Id, g) && Totals[i].Event == h->EventDescriptor.Id && Totals[i].Opcode == h->EventDescriptor.Opcode && !wcscmp(Totals[i].Name, name)) t = &Totals[i];
        if (!t && TotalCount < 4000) { t = &Totals[TotalCount++]; t->Id = *g; t->Event = h->EventDescriptor.Id; t->Opcode = h->EventDescriptor.Opcode; t->First = ms; wcscpy_s(t->Name, 80, name); }
        if (t) { t->Count++; t->Last = ms; }
        return;
    }
    printf("%.3f %.8s %u/%u L%u p%lu t%lu %ls%s%ls %ls:", ms, guid, h->EventDescriptor.Id, h->EventDescriptor.Opcode, h->EventDescriptor.Level,
        h->ProcessId, h->ThreadId, task, *event && wcscmp(event, task) ? "/" : "", wcscmp(event, task) ? event : L"", op);
    if (known) PrintProperties(Event, info); else PrintRaw(Event->UserData, Event->UserDataLength);
    putchar('\n');
}

int wmain(int argc, WCHAR **argv)
{
    static char args[64][64];
    setlocale(LC_ALL, ".UTF8");
    if (argc < 2) { puts("etldump file.etl [-p guidprefix] [-x guidprefix] [-from ms] [-to ms] [-count]"); return 2; }
    for (int i = 2; i < argc; i++) {
        if (!wcscmp(argv[i], L"-count")) { CountOnly = 1; continue; }
        if (i + 1 >= argc || i >= 64) return 2;
        sprintf_s(args[i], 64, "%ls", argv[i + 1]);
        if (!wcscmp(argv[i], L"-p") && ShowCount < 32) Show[ShowCount++] = args[i];
        else if (!wcscmp(argv[i], L"-x") && HideCount < 32) Hide[HideCount++] = args[i];
        else if (!wcscmp(argv[i], L"-from")) From = _wtof(argv[i + 1]);
        else if (!wcscmp(argv[i], L"-to")) To = _wtof(argv[i + 1]);
        else return 2;
        i++;
    }
    EVENT_TRACE_LOGFILEW log = { 0 };
    log.LogFileName = argv[1];
    log.ProcessTraceMode = PROCESS_TRACE_MODE_EVENT_RECORD;
    log.EventRecordCallback = OnEvent;
    TRACEHANDLE h = OpenTraceW(&log);
    if (h == INVALID_PROCESSTRACE_HANDLE) { printf("cannot open: %lu\n", GetLastError()); return 1; }
    Start = log.LogfileHeader.StartTime.QuadPart;
    ULONG e = ProcessTrace(&h, 1, NULL, NULL);
    CloseTrace(h);
    for (int i = 0; i < TotalCount; i++) {
        const GUID *g = &Totals[i].Id;
        printf("%08lx %5u/%-3u %8lu  %10.1f %10.1f  %ls\n", g->Data1, Totals[i].Event, Totals[i].Opcode, Totals[i].Count, Totals[i].First, Totals[i].Last, Totals[i].Name);
    }
    if (CountOnly) printf("lost: %lu events, %lu buffers\n", log.LogfileHeader.EventsLost, log.LogfileHeader.BuffersLost);
    if (e) printf("read ended with %lu\n", e);
    return e != 0;
}
