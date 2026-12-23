/* Runs the compiled ACPI table (panel.asl) against a pretend gmux and Intel GPU. It has a
 * small interpreter for just the AML that the table uses, and stops at anything else. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "panel_aml.h"
#include "../inc/panel_wmi.h"

typedef unsigned char U8;
typedef unsigned long long U64;

static int failures;
static char calls[1024];            /* what reached the hardware, and calls to the firmware */
#define CHECK(c) do { if (!(c)) { failures++; printf("  FAIL line %d: %s\n      log: %s\n", __LINE__, #c, calls); } } while (0)
static void Log(const char *text) { strcat_s(calls, sizeof(calls), text); strcat_s(calls, sizeof(calls), " "); }
static void Die(const char *why, U64 detail) { printf("  STOPPED: %s 0x%llx\n", why, detail); exit(2); }

/* ---- Pretend hardware ---- */

#define BAR 0x80000000u
static U8 ports[256], data[4], selected, command;
static int gmuxAbsent, hangAt, commands, polls, bad, waited;
static unsigned device, barLow, barHigh, pciCommand, portA;

static void FinishCommand(void)
{
    char text[32];
    int size = command & 0x0f;

    if (command & 0x40) {
        if (size == 1) sprintf_s(text, sizeof(text), "%02x=%02x", selected, data[0]);
        else sprintf_s(text, sizeof(text), "%02x=%02x%02x%02x%02x", selected, data[0], data[1], data[2], data[3]);
        Log(text);
        if (!((selected == 0x28 && command == 0x41 && data[0] == 1) || (selected == 0x10 && command == 0x41 && data[0] == 2) ||
              (selected == 0x74 && command == 0x44))) bad++;
        if (selected == 0x10) ports[0x10] = data[0] == 2 ? 4 : 5; else memcpy(&ports[selected], data, size);
    } else {
        if (command != 1 || selected != 0x10) bad++;
        memcpy(data, &ports[selected], size);
    }
    command = 0;
}

static U64 ReadMemory(U64 address, int size)
{
    if (address >= 0xfe0b0200 && address < 0xfe0b0210 && size == 1) {
        int offset = (int)(address - 0xfe0b0200);
        if (gmuxAbsent) return 0xff;
        if (offset == 0x0f) {
            if (command != 0 && commands != hangAt && ++polls >= 3) FinishCommand();
            return command;
        }
        if (command != 0 || offset >= 4) bad++;     /* data read before the command has ended */
        return offset < 4 ? data[offset] : 0;
    }
    if (address == 0xe0010000 && size == 4) return device;
    if (address == 0xe0010010 && size == 4) return barLow | 4;
    if (address == 0xe0010014 && size == 4) return barHigh;
    if (address == 0xe0010004 && size == 2) return pciCommand;
    if (size == 4 && (address & ~0xffffffull) == BAR) {
        if (!(pciCommand & 2) || barLow != BAR) { bad++; return 0xffffffff; }
        if (address == BAR + 0x64000) return portA;
        if (address == BAR + 0xc7200) return 0x80000008;
        if (address == BAR + 0x6f400) return 0x8a000006;
    }
    Die("read of an unexpected address", address);
    return 0;
}

static void WriteMemory(U64 address, int size, U64 value)
{
    char text[32];

    if (address >= 0xfe0b0200 && address < 0xfe0b0210 && size == 1) {
        int offset = (int)(address - 0xfe0b0200);
        if (command != 0) bad++;                    /* written while a command was running */
        if (offset < 4) data[offset] = (U8)value;
        else if (offset == 0x0e) selected = (U8)value;
        else if (offset == 0x0f) { command = (U8)value; polls = 0; commands++; }
        else bad++;
        return;
    }
    if (address == 0xe0010004 && size == 2) { pciCommand = (unsigned)value; sprintf_s(text, sizeof(text), "cmd=%x", pciCommand); Log(text); return; }
    if (address == 0xe0010010 && size == 4) { barLow = (unsigned)value & ~0xfu; sprintf_s(text, sizeof(text), "bar=%x", barLow); Log(text); return; }
    if (address == BAR + 0x64000 && size == 4 && (pciCommand & 2) && barLow == BAR) {
        if (value != (portA | 0x10)) bad++;
        portA = (unsigned)value;
        sprintf_s(text, sizeof(text), "port=%x", portA);
        Log(text);
        return;
    }
    Die("write to an unexpected address", address);
}

/* ---- Interpreter ---- */

typedef struct VALUE { int IsBuffer; U64 Number; U8 *Bytes; unsigned Length; } VALUE;
typedef enum KIND { NUMBER, TEXT, BUFFER, METHOD, REGION, FIELD, BUFFER_FIELD, MUTEX, DEVICE } KIND;
typedef struct OBJECT {
    char Path[64];
    KIND Kind;
    VALUE Value;                    /* NUMBER, BUFFER; BUFFER_FIELD: the buffer */
    const U8 *Code;                 /* METHOD */
    unsigned Length, Arguments;
    U64 Address;                    /* REGION; BUFFER_FIELD: byte offset */
    struct OBJECT *Region;          /* FIELD */
    unsigned Bit, Bits, Access;
    int Held;                       /* MUTEX */
} OBJECT;
static OBJECT objects[128];
static int objectCount;

typedef struct FRAME { const char *Scope; VALUE Local[8], Argument[7]; int Returned, First; VALUE Result; } FRAME;
typedef struct CODE { const U8 *At, *End; } CODE;

static VALUE Number(U64 n) { VALUE v = { 0 }; v.Number = n; return v; }
static VALUE Term(CODE *c, FRAME *f);
static void Run(CODE c, FRAME *f);

static U8 Next(CODE *c) { if (c->At >= c->End) Die("ran past the end of the code", 0); return *c->At++; }
static const U8 *Package(CODE *c)       /* returns where the package ends */
{
    const U8 *start = c->At;
    unsigned lead = Next(c), size = lead >> 6 ? lead & 0x0f : lead & 0x3f, i;
    for (i = 0; i < lead >> 6; i++) size |= (unsigned)Next(c) << (4 + 8 * i);
    if (start + size > c->End) Die("package too long", size);
    return start + size;
}

/* Full path as written in the code; found says whether it exists (searching upwards). */
static OBJECT *Name(CODE *c, const char *scope, char path[64])
{
    char tail[64] = "";
    int rooted = 0, count = 1, i, k;
    size_t length;

    if (*c->At == '\\') { rooted = 1; c->At++; }
    if (*c->At == 0x2e) { count = 2; c->At++; } else if (*c->At == 0x2f) { c->At++; count = Next(c); }
    for (i = 0; i < count; i++) {
        char part[6] = ".????";
        for (k = 0; k < 4; k++) part[k + 1] = (char)Next(c);
        strcat_s(tail, sizeof(tail), part);
    }
    strcpy_s(path, 64, rooted ? "" : scope);
    strcat_s(path, 64, tail);
    length = rooted || count > 1 ? 0 : strlen(scope);
    for (;;) {
        char candidate[64];
        if (rooted) strcpy_s(candidate, 64, tail);
        else { strncpy_s(candidate, 64, scope, length ? length : (count > 1 ? strlen(scope) : 0)); strcat_s(candidate, 64, tail); }
        for (k = objectCount - 1; k >= 0; k--) if (strcmp(objects[k].Path, candidate) == 0) return &objects[k];
        if (length == 0) return NULL;
        length -= 5;
    }
}
static OBJECT *Create(const char *path, KIND kind)
{
    int i;
    for (i = 0; i < objectCount; i++) if (strcmp(objects[i].Path, path) == 0 && kind != DEVICE) Die("name exists already", (U64)i);
    if (objectCount == 128) Die("too many objects", 0);
    memset(&objects[objectCount], 0, sizeof(OBJECT));
    strcpy_s(objects[objectCount].Path, 64, path);
    objects[objectCount].Kind = kind;
    return &objects[objectCount++];
}
static OBJECT *Find(const char *path)
{
    int i;
    for (i = 0; i < objectCount; i++) if (strcmp(objects[i].Path, path) == 0) return &objects[i];
    Die("no such object", 0);
    return NULL;
}

static VALUE Load(OBJECT *o)
{
    VALUE v = { 0 };
    if (o->Kind == NUMBER || o->Kind == BUFFER || o->Kind == TEXT) return o->Value;
    if (o->Kind == FIELD) {
        unsigned size = o->Access == 1 ? 1 : o->Access == 2 ? 2 : 4;
        if (o->Bits != size * 8 || o->Bit % o->Bits != 0) Die("field of an unexpected size", o->Bits);
        return Number(ReadMemory(o->Region->Address + o->Bit / 8, (int)size));
    }
    if (o->Kind == BUFFER_FIELD) { unsigned n; memcpy(&n, o->Value.Bytes + o->Address, 4); return Number(n); }
    Die("cannot read this kind of object", o->Kind);
    return v;
}
static void Save(OBJECT *o, VALUE v)
{
    if (v.IsBuffer) Die("buffer stored to a named object", o->Kind);
    if (o->Kind == NUMBER) o->Value = v;
    else if (o->Kind == FIELD) WriteMemory(o->Region->Address + o->Bit / 8, (int)(o->Bits / 8), v.Number);
    else if (o->Kind == BUFFER_FIELD) { unsigned n = (unsigned)v.Number; memcpy(o->Value.Bytes + o->Address, &n, 4); }
    else Die("cannot write this kind of object", o->Kind);
}

static VALUE Call(OBJECT *m, const VALUE *arguments)
{
    FRAME f = { 0 };
    CODE c;

    if (strcmp(m->Path, ".XWAK") == 0) {            /* the firmware's own method */
        char text[16];
        VALUE package = { 1, 0, (U8 *)"package", 7 };
        sprintf_s(text, sizeof(text), "XWAK(%llu)", arguments[0].Number);
        Log(text);
        if (arguments[0].Number == 13) ports[0x10] = 5;
        return package;
    }
    f.Scope = m->Path;
    f.First = objectCount;
    memcpy(f.Argument, arguments, m->Arguments * sizeof(VALUE));
    c.At = m->Code;
    c.End = m->Code + m->Length;
    Run(c, &f);
    objectCount = f.First;                          /* names made in the method go with it */
    return f.Result;
}

static void Store(CODE *c, FRAME *f, VALUE v)
{
    U8 op = *c->At;
    char path[64];
    OBJECT *o;

    if (op == 0) { c->At++; return; }
    if (op >= 0x60 && op <= 0x67) { c->At++; f->Local[op - 0x60] = v; return; }
    o = Name(c, f->Scope, path);
    if (o == NULL) Die("store to an unknown name", 0);
    Save(o, v);
}

static VALUE Term(CODE *c, FRAME *f)
{
    VALUE a, b, r = { 0 };
    U8 op = *c->At;

    if (op == '\\' || op == '_' || (op >= 'A' && op <= 'Z') || op == 0x2e || op == 0x2f) {
        VALUE arguments[7] = { 0 };
        char path[64];
        OBJECT *o = Name(c, f->Scope, path);
        unsigned i;

        if (o == NULL) { printf("  unknown name %s\n", path); Die("unknown name", 0); }
        if (o->Kind != METHOD) return Load(o);
        for (i = 0; i < o->Arguments; i++) arguments[i] = Term(c, f);
        return Call(o, arguments);
    }
    c->At++;
    if (op >= 0x60 && op <= 0x67) return f->Local[op - 0x60];
    if (op >= 0x68 && op <= 0x6e) return f->Argument[op - 0x68];
#define TWO() do { a = Term(c, f); b = Term(c, f); if (a.IsBuffer || b.IsBuffer) Die("buffer in arithmetic", op); } while (0)
    switch (op) {
    case 0x00: return Number(0);
    case 0x01: return Number(1);
    case 0xff: return Number(~0ull);
    case 0x0a: return Number(Next(c));
    case 0x0b: r.Number = Next(c); r.Number |= (U64)Next(c) << 8; return r;
    case 0x0c: { int i; for (i = 0; i < 4; i++) r.Number |= (U64)Next(c) << (8 * i); return r; }
    case 0x0d: while (Next(c) != 0) { } return r;
    case 0x11: {
        const U8 *end = Package(c);
        r.IsBuffer = 1;
        r.Length = (unsigned)Term(c, f).Number;
        r.Bytes = calloc(1, r.Length);
        memcpy(r.Bytes, c->At, end - c->At);
        c->At = end;
        return r; }
    case 0x70: a = Term(c, f); Store(c, f, a); return a;
    case 0x72: TWO(); a.Number += b.Number; Store(c, f, a); return a;
    case 0x7a: TWO(); a.Number >>= b.Number; Store(c, f, a); return a;
    case 0x7b: TWO(); a.Number &= b.Number; Store(c, f, a); return a;
    case 0x7d: TWO(); a.Number |= b.Number; Store(c, f, a); return a;
    case 0x75: { CODE target = *c; a = Term(c, f); a.Number++; Store(&target, f, a); return a; }
    case 0x87: a = Term(c, f); if (!a.IsBuffer) Die("size of a number", 0); return Number(a.Length);
    case 0x90: TWO(); return Number(a.Number && b.Number ? ~0ull : 0);
    case 0x91: TWO(); return Number(a.Number || b.Number ? ~0ull : 0);
    case 0x92: a = Term(c, f); return Number(a.Number ? 0 : ~0ull);
    case 0x93: TWO(); return Number(a.Number == b.Number ? ~0ull : 0);
    case 0x94: TWO(); return Number(a.Number > b.Number ? ~0ull : 0);
    case 0x95: TWO(); return Number(a.Number < b.Number ? ~0ull : 0);
    case 0x5b: {
        char path[64];
        OBJECT *o;
        op = Next(c);
        if (op == 0x21 || op == 0x22) { a = Term(c, f); waited += (int)a.Number * (op == 0x22 ? 1000 : 1); if (op == 0x21 && a.Number > 100) bad++; return r; }
        if (op == 0x23) { o = Name(c, f->Scope, path); if (o == NULL || o->Kind != MUTEX || o->Held) Die("mutex", 1); o->Held = 1; Next(c); Next(c); return r; }
        if (op == 0x27) { o = Name(c, f->Scope, path); if (o == NULL || o->Kind != MUTEX || !o->Held) Die("mutex", 2); o->Held = 0; return r; }
        Die("unknown extended opcode", op); }
    }
    Die("unknown opcode", op);
    return r;
}

/* Statements and definitions. */
static void Run(CODE c, FRAME *f)
{
    char path[64];
    OBJECT *o;
    CODE body;

    while (c.At < c.End && !f->Returned) {
        U8 op = *c.At;

        if (op == 0xa0) {
            VALUE v;
            c.At++;
            body.End = Package(&c);
            body.At = c.At;
            v = Term(&body, f);
            c.At = body.End;
            if (c.At < c.End && *c.At == 0xa1) {
                CODE other;
                c.At++;
                other.End = Package(&c);
                other.At = c.At;
                c.At = other.End;
                Run(v.Number ? body : other, f);
            } else if (v.Number) Run(body, f);
        } else if (op == 0xa2) {
            int turns = 0;
            c.At++;
            body.End = Package(&c);
            for (;;) {
                body.At = c.At;
                if (!Term(&body, f).Number || f->Returned) break;
                if (++turns > 1000) Die("endless loop", 0);
                Run(body, f);
                if (f->Returned) return;
            }
            c.At = body.End;
        } else if (op == 0xa4) {
            c.At++;
            f->Result = Term(&c, f);
            f->Returned = 1;
        } else if (op == 0x08) {
            VALUE v;
            c.At++;
            Name(&c, f->Scope, path);
            v = Term(&c, f);
            Create(path, v.IsBuffer ? BUFFER : NUMBER)->Value = v;
        } else if (op == 0x10 || (op == 0x5b && c.At[1] == 0x82)) {
            FRAME inner = { 0 };
            static char scopes[8][64];
            static int depth;
            c.At += op == 0x10 ? 1 : 2;
            body.End = Package(&c);
            Name(&c, f->Scope, path);
            if (op != 0x10) Create(path, DEVICE);
            strcpy_s(scopes[depth], 64, path);
            inner.Scope = scopes[depth++];
            body.At = c.At;
            Run(body, &inner);
            depth--;
            c.At = body.End;
        } else if (op == 0x14) {
            c.At++;
            body.End = Package(&c);
            Name(&c, f->Scope, path);
            o = Create(path, METHOD);
            o->Arguments = Next(&c) & 7;
            o->Code = c.At;
            o->Length = (unsigned)(body.End - c.At);
            c.At = body.End;
        } else if (op == 0x8a) {
            VALUE from, offset;
            c.At++;
            from = Term(&c, f);
            offset = Term(&c, f);
            Name(&c, f->Scope, path);
            if (!from.IsBuffer || offset.Number + 4 > from.Length) Die("field outside its buffer", offset.Number);
            o = Create(path, BUFFER_FIELD);
            o->Value = from;
            o->Address = offset.Number;
        } else if (op == 0x5b && c.At[1] == 0x01) {
            c.At += 2;
            Name(&c, f->Scope, path);
            Next(&c);
            Create(path, MUTEX);
        } else if (op == 0x5b && c.At[1] == 0x80) {
            VALUE address;
            c.At += 2;
            Name(&c, f->Scope, path);
            if (Next(&c) != 0) Die("region that is not system memory", 0);
            address = Term(&c, f);
            Term(&c, f);
            Create(path, REGION)->Address = address.Number;
        } else if (op == 0x5b && c.At[1] == 0x81) {
            OBJECT *region;
            unsigned access, bit = 0;
            c.At += 2;
            body.End = Package(&c);
            region = Name(&c, f->Scope, path);
            if (region == NULL || region->Kind != REGION) Die("field of an unknown region", 0);
            access = Next(&c) & 0x0f;
            while (c.At < body.End) {
                char field[64];
                unsigned lead, bits, i;
                int unnamed = *c.At == 0;
                sprintf_s(field, sizeof(field), "%s.%.4s", f->Scope, unnamed ? "????" : (const char *)c.At);
                c.At += unnamed ? 1 : 4;
                lead = Next(&c);
                bits = lead >> 6 ? lead & 0x0f : lead & 0x3f;
                for (i = 0; i < lead >> 6; i++) bits |= (unsigned)Next(&c) << (4 + 8 * i);
                if (!unnamed) {
                    o = Create(field, FIELD);
                    o->Region = region;
                    o->Bit = bit;
                    o->Bits = bits;
                    o->Access = access;
                }
                bit += bits;
            }
        } else {
            Term(&c, f);
        }
    }
}

/* ---- Tests ---- */

#define DEVICE_PATH "._SB_.GMXW"
static VALUE Invoke(const char *path, U64 argument)
{
    VALUE a = Number(argument);
    return Call(Find(path), &a);
}
static unsigned SetBrightness(unsigned raw, unsigned length)
{
    VALUE a[3] = { 0 };
    a[1] = Number(PANEL_SET_BRIGHTNESS);
    a[2].IsBuffer = 1;
    a[2].Bytes = (U8 *)&raw;
    a[2].Length = length;
    return (unsigned)Call(Find(DEVICE_PATH ".WMGM"), a).Number;
}
static PANEL_STATUS Status(void)
{
    VALUE a[3] = { 0 }, r;
    PANEL_STATUS s = { 0 };
    a[1] = Number(PANEL_GET_STATUS);
    r = Call(Find(DEVICE_PATH ".WMGM"), a);
    CHECK(r.IsBuffer && r.Length == sizeof(s));
    if (r.IsBuffer && r.Length == sizeof(s)) memcpy(&s, r.Bytes, sizeof(s));
    return s;
}

/* A fresh start of Windows, with everything as the loader leaves it. */
static void Start(const char *name)
{
    FRAME root = { 0 };
    CODE table;

    printf("%s\n", name);
    calls[0] = 0;
    memset(ports, 0, sizeof(ports));
    ports[0x10] = 4;
    ports[0x50] = 3;
    command = selected = 0;
    gmuxAbsent = commands = bad = waited = 0;
    hangAt = -1;
    device = 0x3e9b8086;
    barLow = BAR;
    barHigh = 0;
    pciCommand = 7;
    portA = 0x91;
    objectCount = 0;
    Create("._SB_", DEVICE);
    Create(".XWAK", METHOD)->Arguments = 1;
    root.Scope = "";
    table.At = PanelAml + 36;
    table.End = PanelAml + sizeof(PanelAml);
    Run(table, &root);
    if (Find(DEVICE_PATH)->Kind != DEVICE) Die("no device", 0);
}
static void Begin(const char *name) { Start(name); Invoke(DEVICE_PATH "._INI", 0); CHECK(calls[0] == 0 && commands == 0); }
/* What sleep may do: the mux goes to AMD, and the GPU forgets everything. */
static void Asleep(void) { ports[0x10] = 5; barLow = 0; pciCommand = 0; portA = 0x81; }
#define END() CHECK(bad == 0 && !Find(DEVICE_PATH ".GLCK")->Held && ports[0x50] == 3)
#define SLEEP 3

int main(void)
{
    PANEL_STATUS s;
    static const struct { unsigned a; unsigned short b, c; U8 d[8]; } guid = PANEL_WMI_GUID;
    unsigned char sum = 0;
    size_t i;
    VALUE v;

    printf("table: signature, length and checksum are right\n");
    for (i = 0; i < sizeof(PanelAml); i++) sum = (unsigned char)(sum + PanelAml[i]);
    CHECK(memcmp(PanelAml, "SSDT", 4) == 0 && *(const unsigned *)(PanelAml + 4) == sizeof(PanelAml) && sum == 0 && PanelAml[8] == 2);

    Begin("start: changes nothing; Windows finds the device, its number and its methods");
    v = Load(Find(DEVICE_PATH "._WDG"));
    CHECK(v.Length == 20 && memcmp(v.Bytes, &guid, 16) == 0);
    CHECK(memcmp(v.Bytes + 16, "GM\x01\x02", 4) == 0 && Find(DEVICE_PATH ".WMGM")->Arguments == 3);
    CHECK(Load(Find(DEVICE_PATH "._HID")).Number == 0x140cd041 && Find("._WAK")->Arguments == 1);
    END();

    Begin("brightness: goes to the gmux, highest byte first");
    CHECK(SetBrightness(29490, 4) == ~0u || SetBrightness(29490, 4) == 1);
    CHECK(strncmp(calls, "74=00007332 ", 12) == 0 && Status().Brightness == 29490);
    END();

    Begin("brightness: never dark, never above the maximum, nothing for a short request");
    SetBrightness(0, 4);
    SetBrightness(0xfffff, 4);
    CHECK(SetBrightness(29490, 3) == 0);
    CHECK(strcmp(calls, "74=0000051e 74=0000ffff ") == 0);
    END();

    Begin("brightness: gmux stuck, says so");
    hangAt = 1;
    CHECK(SetBrightness(29490, 4) == 0 && commands == 1);

    Begin("wake: gmux on AMD, GPU forgot everything: all repaired before the firmware's method");
    SetBrightness(29490, 4);
    calls[0] = 0;
    Asleep();
    v = Invoke("._WAK", SLEEP);
    CHECK(strcmp(calls, "28=01 10=02 bar=80000000 cmd=2 port=91 cmd=0 bar=0 XWAK(3) 74=00007332 ") == 0);
    CHECK(v.IsBuffer && v.Length == 7 && memcmp(v.Bytes, "package", 7) == 0);
    CHECK(barLow == 0 && pciCommand == 0 && portA == 0x91 && ports[0x10] == 4);
    s = Status();
    CHECK(s.Version == 1 && s.Wakes == 1 && s.DisplayAtWake == 5 && s.DisplayRepaired == 4);
    CHECK(s.DisplayLater == 4 && s.DisplayLaterRepaired == 4 && s.GpuCommand == 0 && s.GpuAddress == 4);
    CHECK(s.PortA == 0x81 && s.PortARepaired == 0x91 && s.DisplayNow == 4);
    CHECK(s.PortANow == ~0u && s.PanelPowerNow == ~0u && s.TranscoderNow == ~0u);
    END();

    Begin("wake: all in order already: only the brightness is written, and the GPU's settings are put back");
    SetBrightness(29490, 4);
    calls[0] = 0;
    Invoke("._WAK", SLEEP);
    CHECK(strcmp(calls, "cmd=7 cmd=7 bar=80000000 XWAK(3) 74=00007332 ") == 0 && portA == 0x91);
    s = Status();
    CHECK(s.DisplayAtWake == 4 && s.PortA == 0x91 && s.PortARepaired == 0x91);
    CHECK(s.PortANow == 0x91 && s.PanelPowerNow == 0x80000008 && s.TranscoderNow == 0x8a000006);
    END();

    Begin("wake: twice, counts both");
    Asleep();
    Invoke("._WAK", SLEEP);
    Asleep();
    Invoke("._WAK", SLEEP);
    CHECK(Status().Wakes == 2 && ports[0x10] == 4);
    END();

    Begin("wake: brightness never set, leaves it alone");
    Asleep();
    Invoke("._WAK", SLEEP);
    CHECK(strstr(calls, "74=") == NULL && Status().Brightness == 0);
    END();

    Begin("wake: the firmware's method gives the panel to AMD, it is taken back");
    Find(DEVICE_PATH ".WAKB");
    Invoke(DEVICE_PATH ".WAKA", 0);
    ports[0x10] = 5;
    Invoke(DEVICE_PATH ".WAKB", 0);
    s = Status();
    CHECK(s.DisplayAtWake == 4 && s.DisplayLater == 5 && s.DisplayLaterRepaired == 4);
    END();

    Begin("other power states (hibernation, shutdown): only the firmware's method runs");
    Asleep();
    for (i = 0; i <= 5; i++) if (i != SLEEP) Invoke("._WAK", i);
    CHECK(strcmp(calls, "XWAK(0) XWAK(1) XWAK(2) XWAK(4) XWAK(5) ") == 0 && commands == 0);
    END();

    Begin("wake: gmux stuck, gets no second command, the wake goes on");
    Asleep();
    hangAt = 1;
    Invoke("._WAK", SLEEP);
    CHECK(commands == 1 && strstr(calls, "XWAK(3)") != NULL && waited < 200000);
    s = Status();
    CHECK(s.DisplayAtWake == 0x100 && s.DisplayRepaired == 0x100);
    END();

    Begin("wake: gmux absent, gets no command, the wake goes on");
    Asleep();
    gmuxAbsent = 1;
    Invoke("._WAK", SLEEP);
    CHECK(commands == 0 && strstr(calls, "XWAK(3)") != NULL);
    END();

    Begin("wake: port A in use, left alone");
    portA = 0x80000081;
    Invoke("._WAK", SLEEP);
    CHECK(portA == 0x80000081 && strstr(calls, "port") == NULL);
    END();

    Begin("wake: the GPU sits at another address, left alone");
    barLow = 0x90000000;
    Invoke("._WAK", SLEEP);
    CHECK(strstr(calls, "cmd") == NULL && strstr(calls, "bar") == NULL && Status().GpuAddress == 0x90000004);
    END();

    Begin("wake: the GPU is above 4 GB, left alone");
    barHigh = 1;
    Invoke("._WAK", SLEEP);
    CHECK(strstr(calls, "cmd") == NULL && strstr(calls, "bar") == NULL);
    END();

    Begin("wake: the GPU is gone, left alone");
    device = 0xffffffff;
    Invoke("._WAK", SLEEP);
    CHECK(strstr(calls, "cmd") == NULL && strstr(calls, "bar") == NULL && strstr(calls, "XWAK(3)") != NULL);
    END();

    Start("another GPU at the start: its registers are never touched");
    device = 0x591b8086;
    Invoke(DEVICE_PATH "._INI", 0);
    Invoke("._WAK", SLEEP);
    CHECK(strstr(calls, "cmd") == NULL && Status().PortANow == ~0u);
    END();

    if (failures) printf("%d check(s) FAILED\n", failures); else printf("all checks passed\n");
    return failures != 0;
}
