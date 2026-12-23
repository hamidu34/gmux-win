/* Runs gmux_protocol.h against a simulated T2 gmux. Touches no hardware. */
#include <stdio.h>
#include <string.h>
#include "../inc/gmux_protocol.h"

typedef struct SIM {
    unsigned char Ports[256];
    unsigned char Data[4];
    unsigned char Select;
    unsigned char Command;
    int BusyPolls;      /* polls that each command stays busy */
    int BusyLeft;
    int Stuck;
    int Absent;
    int Commands;
    int BadWrites;      /* writes outside the read-only set */
    int BusyWrites;     /* writes while a command was still running */
    int EarlyReads;     /* data read while a command was still running */
    int Pauses;
} SIM;

static int failures;

#define CHECK(cond) \
    do { if (!(cond)) { failures++; printf("  FAIL line %d: %s\n", __LINE__, #cond); } } while (0)

static unsigned char SimRead8(void *c, unsigned long off)
{
    SIM *s = (SIM *)c;

    if (s->Absent) return 0xff;
    if (off == GMUX_MMIO_COMMAND_SEND) {
        if (s->Command != 0 && !s->Stuck && s->BusyLeft-- <= 0) {
            /* The command finishes: the port value appears big-endian. */
            memset(s->Data, 0, sizeof(s->Data));
            memcpy(s->Data, &s->Ports[s->Select], s->Command & 0x0f);
            s->Command = 0;
        }
        return s->Command;
    }
    if (s->Command != 0) s->EarlyReads++;
    return off < 4 ? s->Data[off] : 0;
}

static unsigned long SimRead32(void *c, unsigned long off)
{
    SIM *s = (SIM *)c;
    unsigned long v;

    if (s->Absent) return 0xfffffffful;
    if (s->Command != 0) s->EarlyReads++;
    (void)off;
    memcpy(&v, s->Data, 4);     /* little-endian CPU load */
    return v;
}

static void SimWrite8(void *c, unsigned long off, unsigned char v)
{
    SIM *s = (SIM *)c;

    if (!GmuxIsAllowedWrite(off, v)) s->BadWrites++;
    if (s->Command != 0) s->BusyWrites++;
    if (off == GMUX_MMIO_PORT_SELECT) s->Select = v;
    if (off == GMUX_MMIO_COMMAND_SEND) {
        s->Command = v;
        s->BusyLeft = s->BusyPolls;
        s->Commands++;
    }
}

static void SimPause(void *c, unsigned long attempt)
{
    (void)attempt;
    ((SIM *)c)->Pauses++;
}

static void SimInit(SIM *s, GMUX_IO *io)
{
    static const unsigned char version[4] = { 0x05, 0x01, 0x02, 0x00 };
    static const unsigned char maxBright[4] = { 0x00, 0x00, 0xff, 0xff };
    static const unsigned char bright[4] = { 0x00, 0x00, 0x12, 0x34 };

    memset(s, 0, sizeof(*s));
    memcpy(&s->Ports[0x04], version, 4);
    memcpy(&s->Ports[0x70], maxBright, 4);
    memcpy(&s->Ports[0x74], bright, 4);
    s->Ports[0x10] = 3;
    s->Ports[0x28] = 2;
    s->Ports[0x40] = 3;
    s->Ports[0x50] = 1;
    s->BusyPolls = 3;

    io->Context = s;
    io->Read8 = SimRead8;
    io->Read32 = SimRead32;
    io->Write8 = SimWrite8;
    io->Pause = SimPause;
}

static void CheckClean(const SIM *s)
{
    CHECK(s->BadWrites == 0);
    CHECK(s->BusyWrites == 0);
    CHECK(s->EarlyReads == 0);
}

int main(void)
{
    SIM s, before;
    GMUX_IO io;
    GMUX_STATE st;
    int v;

    printf("reads every port and changes none\n");
    SimInit(&s, &io);
    before = s;
    memset(&st, 0, sizeof(st));
    CHECK(GmuxReadState(&io, &st) == GMUX_OK);
    CHECK(st.Version == 0x05010200ul);
    CHECK(st.MaxBrightness == 0xfffful);
    CHECK(st.Brightness == 0x1234ul);
    CHECK(st.SwitchDisplay == 3 && st.SwitchDdc == 2);
    CHECK(st.SwitchExternal == 3 && st.DiscretePower == 1);
    CHECK(memcmp(s.Ports, before.Ports, sizeof(s.Ports)) == 0);
    CHECK(s.Commands == 7);
    CheckClean(&s);

    printf("decodes T2 display values 2 to 5\n");
    for (v = 2; v <= 5; v++) {
        CHECK(GMUX_DISPLAY_IS_DISCRETE(v) == (v == 3 || v == 5));
    }

    printf("waits for a command that was already running\n");
    SimInit(&s, &io);
    s.Command = GMUX_CMD_READ8;
    s.BusyLeft = 10;
    CHECK(GmuxReadState(&io, &st) == GMUX_OK);
    CheckClean(&s);

    printf("sends nothing to a mailbox that is stuck\n");
    SimInit(&s, &io);
    s.Command = GMUX_CMD_READ8;
    s.Stuck = 1;
    CHECK(GmuxReadState(&io, &st) == GMUX_TIMEOUT);
    CHECK(s.Commands == 0);
    CHECK(s.Pauses == GMUX_WAIT_ATTEMPTS);
    CheckClean(&s);

    printf("stops after the first command that hangs\n");
    SimInit(&s, &io);
    s.Stuck = 1;
    CHECK(GmuxReadState(&io, &st) == GMUX_TIMEOUT);
    CHECK(s.Commands == 1);
    CheckClean(&s);

    printf("reports a missing gmux without sending a command\n");
    SimInit(&s, &io);
    s.Absent = 1;
    CHECK(GmuxReadState(&io, &st) == GMUX_ABSENT);
    CHECK(s.Commands == 0);

    printf("allows only read commands\n");
    for (v = 0; v < 256; v++) {
        CHECK(GmuxIsAllowedWrite(GMUX_MMIO_COMMAND_SEND, (unsigned char)v) == (v == 1 || v == 4));
        CHECK(!GmuxIsAllowedWrite(GMUX_MMIO_DATA, (unsigned char)v));
    }

    printf(failures ? "%d check(s) FAILED\n" : "all checks passed\n", failures);
    return failures != 0;
}
