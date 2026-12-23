/* Build tool: turns the VBT of another Coffee Lake-H laptop (System76 addw1, from
 * coreboot) into one that describes the panel of the MacBookPro16,1, and writes it as
 * a C array. The base has a single output, an internal DisplayPort panel on port A
 * with AUX channel A, which is also how this Mac is wired. Block and field layout are
 * from i915's intel_vbt_defs.h. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned char u8;

static u8 vbt[6144];
static unsigned size, bdb, bdbEnd;

#define REQUIRE(c) do { if (!(c)) { fprintf(stderr, "make_vbt: line %d: %s is not true\n", __LINE__, #c); exit(1); } } while (0)

static unsigned Get16(unsigned at) { REQUIRE(at + 2 <= size); return vbt[at] | (vbt[at + 1] << 8); }
static void Put16(unsigned at, unsigned v) { REQUIRE(at + 2 <= size); vbt[at] = (u8)v; vbt[at + 1] = (u8)(v >> 8); }
static void Put(unsigned at, const void *data, unsigned n) { REQUIRE(at + n <= size); memcpy(vbt + at, data, n); }

/* Start of a block's data. Its size must be the one that the offsets below assume. */
static unsigned Block(unsigned id, unsigned expected)
{
    unsigned at = bdb + Get16(bdb + 18);

    while (at + 3 <= bdbEnd) {
        unsigned length = Get16(at + 1);
        if (vbt[at] == id) {
            REQUIRE(length == expected && at + 3 + length <= bdbEnd);
            return at + 3;
        }
        at += 3 + length;
    }
    REQUIRE(!"block found");
    return 0;
}

static u8 Checksum(void)
{
    unsigned i, sum = 0;

    for (i = 0; i < size; i++) sum += vbt[i];
    return (u8)sum;
}

int main(int argc, char **argv)
{
    /* From this panel's EDID: maker, product, serial, date; then its only timing,
     * 3072x1920 at 60 Hz, 373.51 MHz. */
    static const u8 identity[10] = { 0x06, 0x10, 0x44, 0xa0, 0x00, 0x00, 0x00, 0x00, 0x24, 0x1d };
    static const u8 timing[18] = { 0xe7, 0x91, 0x00, 0x50, 0xc0, 0x80, 0x37, 0x70, 0x08, 0x20,
                                   0x98, 0x08, 0x59, 0xd7, 0x10, 0x00, 0x00, 0x1a };
    /* Panel power delays in 0.1 ms, each the longer of this Mac's PP_*_DELAYS registers
     * and the eDP limit: power to AUX, to backlight; backlight off, power off, off time. */
    static const unsigned power[5] = { 2100, 2100, 2500, 5000, 6100 };
    static const unsigned featureWords[] = { 22, 24, 26, 28, 30, 32, 34, 36 };
    unsigned options, edp, pointers, features, child, panel, entry, i;
    FILE *f;

    REQUIRE(argc == 3);
    REQUIRE(fopen_s(&f, argv[1], "rb") == 0);
    REQUIRE(fread(vbt, 1, sizeof(vbt), f) == sizeof(vbt) && fgetc(f) == EOF);
    fclose(f);

    size = sizeof(vbt);
    REQUIRE(memcmp(vbt, "$VBT", 4) == 0);
    size = Get16(24);
    REQUIRE(size <= sizeof(vbt) && Checksum() == 0);
    bdb = Get16(28);
    REQUIRE(memcmp(vbt + bdb, "BIOS_DATA_BLOCK ", 16) == 0 && Get16(bdb + 16) == 228);
    bdbEnd = bdb + Get16(bdb + 20);
    REQUIRE(bdbEnd <= size);

    /* The output: internal panel, DisplayPort, port A, AUX A. No other output. */
    child = Block(2, 317) + 5;
    REQUIRE(vbt[child - 1] == 39 && Get16(child) == 0x0008 && Get16(child + 2) == 0x1806);
    REQUIRE(vbt[child + 16] == 10 && vbt[child + 25] == 0x40);
    for (i = 1; i < 8; i++) REQUIRE(Get16(child + 39 * i + 2) == 0);

    options = Block(40, 30);
    panel = vbt[options];
    REQUIRE(panel == 2 && (vbt[options + 2] & 0x40) != 0);      /* and the panel has an EDID */

    pointers = Block(41, 148) + 1 + 9 * panel;
    REQUIRE(vbt[pointers + 5] == sizeof(timing) && vbt[pointers + 8] == sizeof(identity));
    entry = bdb + Get16(pointers);
    REQUIRE(Get16(entry) == 1024 && Get16(entry + 2) == 768);
    Put16(entry, 3072);
    Put16(entry + 2, 1920);
    Put(bdb + Get16(pointers + 3), timing, sizeof(timing));
    Put(bdb + Get16(pointers + 6), identity, sizeof(identity));

    edp = Block(27, 780);
    for (i = 0; i < 5; i++) Put16(edp + 10 * panel + 2 * i, power[i]);
    vbt[edp + 160] = (u8)((vbt[edp + 160] & ~(3 << (2 * panel))) | (1 << (2 * panel)));     /* 24 bit colour */
    Put16(edp + 164 + 2 * panel, 0x0032);           /* 4 lanes, 5.4 Gbit/s */
    Put16(edp + 748 + 2 * panel, 540000 / 20);      /* the same rate again, for version 224+ */

    /* No power saving that dims or freezes the panel (DPST, PSR, DRRS, LACE and so on). */
    features = Block(44, 54);
    for (i = 0; i < sizeof(featureWords) / sizeof(featureWords[0]); i++) {
        Put16(features + featureWords[i], Get16(features + featureWords[i]) & ~(1u << panel));
    }

    vbt[26] = 0;
    vbt[26] = (u8)(0 - Checksum());
    REQUIRE(Checksum() == 0);

    REQUIRE(fopen_s(&f, argv[2], "w") == 0);
    fprintf(f, "/* Made by make_vbt.c. */\nstatic const unsigned char PanelVbt[%u] = {", size);
    for (i = 0; i < size; i++) fprintf(f, "%s0x%02x,", i % 16 ? " " : "\n    ", vbt[i]);
    fprintf(f, "\n};\n");
    REQUIRE(fclose(f) == 0);
    printf("panel VBT: %u bytes\n", size);
    return 0;
}
