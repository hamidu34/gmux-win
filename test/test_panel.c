/* Runs gmux_panel.h against a simulated T2 gmux. Touches no hardware. */
#include <stdio.h>
#include <string.h>
#include "../inc/gmux_panel.h"

typedef struct SIM {
    unsigned char Ports[256], Data[8], Select, Command;
    int Hang;               /* number of the command that never finishes, 0: none */
    int Absent, IgnoresSwitch;
    int Commands, BadWrites, BusyWrites, EarlyReads;
    char Log[256];          /* finished write commands, in order */
} SIM;

static int failures;
#define CHECK(c) do { if (!(c)) { failures++; printf("  FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static void Finish(SIM *s)
{
    char text[32];
    int size = s->Command & 0x0f;

    if (s->Command & 0x40) {
        sprintf_s(text, sizeof(text), "%02x=%0*x ", s->Select, size * 2,
                  size == 1 ? s->Data[0] : (s->Data[0] << 24) | (s->Data[1] << 16) | (s->Data[2] << 8) | s->Data[3]);
        strcat_s(s->Log, sizeof(s->Log), text);
        if (s->Select == 0x10) {
            /* Reads back as 4 (Intel) or 5 (AMD), as seen on the Mac. */
            if (!s->IgnoresSwitch) s->Ports[0x10] = s->Data[0] == 2 ? 4 : 5;
        } else {
            memcpy(&s->Ports[s->Select], s->Data, size);
        }
    } else {
        memset(s->Data, 0, sizeof(s->Data));
        memcpy(s->Data, &s->Ports[s->Select], size);
    }
    s->Command = 0;
}
static unsigned char SimRead8(void *c, unsigned long off)
{
    SIM *s = c;
    if (s->Absent) return 0xff;
    if (off == GMUX_MMIO_COMMAND_SEND) {
        if (s->Command != 0 && (s->Hang == 0 || s->Commands < s->Hang)) Finish(s);
        return s->Command;
    }
    if (s->Command != 0) s->EarlyReads++;
    return off < 4 ? s->Data[off] : 0;
}
static unsigned long SimRead32(void *c, unsigned long off)
{
    SIM *s = c;
    unsigned long v;
    (void)off;
    if (s->Command != 0) s->EarlyReads++;
    memcpy(&v, s->Data, 4);
    return s->Absent ? 0xfffffffful : v;
}
static void SimWrite8(void *c, unsigned long off, unsigned char v)
{
    SIM *s = c;
    if (!GmuxPanelAllowsWrite(s->Select, s->Data[0], off, v)) s->BadWrites++;
    if (s->Command != 0) s->BusyWrites++;
    if (off < 4) s->Data[off] = v;
    if (off == GMUX_MMIO_PORT_SELECT) s->Select = v;
    if (off == GMUX_MMIO_COMMAND_SEND) { s->Command = v; s->Commands++; }
}
static void SimPause(void *c, unsigned long attempt) { (void)c; (void)attempt; }

static SIM sim;
static GMUX_IO io = { &sim, SimRead8, SimRead32, SimWrite8, SimPause };
static GMUX_PANEL panel;
static GMUX_WAKE wake;

static void Reset(const char *name, int onIntel)
{
    printf("%s\n", name);
    memset(&sim, 0, sizeof(sim));
    memset(&panel, 0, sizeof(panel));
    memset(&wake, 0xcc, sizeof(wake));
    sim.Ports[0x10] = onIntel ? 4 : 5;
    sim.Ports[0x50] = 3;
    sim.Ports[0x76] = 0x73;
    sim.Ports[0x77] = 0x32;     /* brightness 29490 */
}
/* sleep: what the firmware is thought to do to the mux */
static void Sleep_(int display) { sim.Ports[0x10] = (unsigned char)display; memset(&sim.Ports[0x74], 0, 4); sim.Log[0] = 0; }
#define CLEAN() CHECK(sim.BadWrites == 0 && sim.BusyWrites == 0 && sim.EarlyReads == 0 && sim.Ports[0x50] == 3)

int main(void)
{
    int offset, value, port, data, before;

    printf("brightness: same scale as the firmware's, never dark\n");
    CHECK(GmuxBrightnessFromPercent(50) == 29490);      /* read on the Mac at 50% */
    CHECK(GmuxBrightnessFromPercent(100) == 58981 && GmuxBrightnessFromPercent(5000) == 58981);
    CHECK(GmuxBrightnessFromPercent(0) == 1310 && GmuxBrightnessFromPercent(2) == 1310);
    for (value = 1; value <= 100; value++) CHECK(GmuxBrightnessFromPercent(value) >= GmuxBrightnessFromPercent(value - 1));

    Reset("start: sees the panel on Intel, writes nothing", 1);
    CHECK(GmuxPanelStart(&io, &panel) == GMUX_OK && panel.OnIntel && !panel.Known && sim.Log[0] == 0);
    CLEAN();

    Reset("start: sees the panel on AMD, writes nothing", 0);
    CHECK(GmuxPanelStart(&io, &panel) == GMUX_OK && !panel.OnIntel && sim.Log[0] == 0);

    Reset("start: no gmux, sends nothing", 1);
    sim.Absent = 1;
    CHECK(GmuxPanelStart(&io, &panel) == GMUX_ABSENT && !panel.OnIntel && sim.Commands == 0);

    Reset("start: gmux hangs, counts as not on Intel", 1);
    sim.Hang = 1;
    CHECK(GmuxPanelStart(&io, &panel) == GMUX_TIMEOUT && !panel.OnIntel);

    Reset("brightness: on Intel goes to the gmux", 1);
    GmuxPanelStart(&io, &panel);
    CHECK(GmuxPanelBrightness(&io, &panel, 1, 50) == GMUX_OK && strcmp(sim.Log, "74=00007332 ") == 0);
    CHECK(GmuxPanelBrightness(&io, &panel, 1, 100) == GMUX_OK && strcmp(sim.Log, "74=00007332 74=0000e665 ") == 0);
    CLEAN();

    Reset("brightness: impossible value is refused and forgotten", 1);
    GmuxPanelStart(&io, &panel);
    CHECK(GmuxPanelBrightness(&io, &panel, 1, 101) == GMUX_REFUSED && !panel.Known && sim.Log[0] == 0);

    Reset("brightness: on AMD the mailbox is left to the firmware", 0);
    GmuxPanelStart(&io, &panel);
    before = sim.Commands;
    CHECK(GmuxPanelBrightness(&io, &panel, 1, 50) == GMUX_OK && sim.Commands == before);

    Reset("brightness: during sleep only remembered, written at the wake", 1);
    GmuxPanelStart(&io, &panel);
    before = sim.Commands;
    CHECK(GmuxPanelBrightness(&io, &panel, 0, 20) == GMUX_OK && sim.Commands == before);
    GmuxPanelWake(&io, &panel, &wake);
    CHECK(strcmp(sim.Log, "74=00002e14 ") == 0 && !wake.Moved);

    Reset("wake: panel went to AMD, is moved back in Linux's order, brightness returns", 1);
    GmuxPanelStart(&io, &panel);
    GmuxPanelBrightness(&io, &panel, 1, 50);
    Sleep_(5);
    GmuxPanelWake(&io, &panel, &wake);
    CHECK(strcmp(sim.Log, "28=01 10=02 74=00007332 ") == 0);
    CHECK(wake.Before == 5 && wake.After == 4 && wake.Moved == 1 && wake.Result == GMUX_OK && wake.Brightness == 0);
    CLEAN();

    Reset("wake: panel stayed on Intel, only the brightness is written", 1);
    GmuxPanelStart(&io, &panel);
    GmuxPanelBrightness(&io, &panel, 1, 50);
    Sleep_(4);
    GmuxPanelWake(&io, &panel, &wake);
    CHECK(strcmp(sim.Log, "74=00007332 ") == 0 && wake.Before == 4 && wake.After == 4 && !wake.Moved);

    Reset("wake: brightness not known yet, leaves it alone", 1);
    GmuxPanelStart(&io, &panel);
    Sleep_(5);
    GmuxPanelWake(&io, &panel, &wake);
    CHECK(strcmp(sim.Log, "28=01 10=02 ") == 0 && wake.Result == GMUX_OK);

    Reset("wake: panel belongs to AMD, sends nothing at all", 0);
    GmuxPanelStart(&io, &panel);
    GmuxPanelBrightness(&io, &panel, 1, 50);
    before = sim.Commands;
    GmuxPanelWake(&io, &panel, &wake);
    CHECK(sim.Commands == before && wake.Result == GMUX_OK && !wake.Moved);

    Reset("wake: gmux ignores the move, says so and leaves the brightness", 1);
    GmuxPanelStart(&io, &panel);
    GmuxPanelBrightness(&io, &panel, 1, 50);
    Sleep_(5);
    sim.IgnoresSwitch = 1;
    GmuxPanelWake(&io, &panel, &wake);
    CHECK(wake.Result == GMUX_REFUSED && strcmp(sim.Log, "28=01 10=02 ") == 0);

    Reset("wake: gmux hangs, gets no further command", 1);
    GmuxPanelStart(&io, &panel);
    Sleep_(5);
    sim.Hang = sim.Commands + 2;
    before = sim.Commands;
    GmuxPanelWake(&io, &panel, &wake);
    CHECK(wake.Result == GMUX_TIMEOUT && sim.Commands == before + 2);
    CHECK(sim.BusyWrites == 0);

    Reset("wake: gmux gone, sends nothing", 1);
    GmuxPanelStart(&io, &panel);
    sim.Absent = 1;
    before = sim.Commands;
    GmuxPanelWake(&io, &panel, &wake);
    CHECK(wake.Result == GMUX_ABSENT && sim.Commands == before);

    printf("guard: of all possible commands only the known ones pass\n");
    for (port = 0; port < 256; port++) for (data = 0; data < 8; data++) for (value = 0; value < 256; value++) {
        int read = value == 1 || value == 4;
        int write = (value == 0x44 && port == 0x74) ||
                    (value == 0x41 && ((port == 0x28 && data == 1) || (port == 0x10 && data == 2)));
        if (GmuxPanelAllowsWrite((unsigned char)port, (unsigned char)data, GMUX_MMIO_COMMAND_SEND, (unsigned char)value) != (read || write)) {
            CHECK(!"wrong answer of the guard");
            port = data = value = 256;
        }
    }
    for (offset = 4; offset < 16; offset++) if (offset != 0x0e && offset != 0x0f) CHECK(!GmuxPanelAllowsWrite(0x74, 0, offset, 1));

    printf(failures ? "%d check(s) FAILED\n" : "all checks passed\n", failures);
    return failures != 0;
}
