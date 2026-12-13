/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wkw120thprint.h"

#define WK_THREAD_PRINT_REFUSAL "WKW120: thread provider refused "
#include "wkw120thprint_data.h"

#define CHECK(e) do { if (!(e)) { \
    fprintf(stderr, "wkw120thprint_test:%d: %s\n", __LINE__, #e); exit(1); \
} } while (0)

/* The first boots supply the references. Keep the full second-boot
 * windows here to exercise all observed patch and relocation changes. */
static const struct {
    unsigned Profile;
    WK_THREAD_PRINT_SLOT Slot;
    WK_W120_THREAD_WORD Address;
    unsigned char Bytes[WK_THREAD_PRINT_BYTES];
} secondBoots[] = {
    { WKW120_THREAD_SE, WK_THREAD_PRINT_ObfDereferenceObject, 0xC002BEE9UL,
      {
        0x53, 0x56, 0x57, 0x8B, 0xF9, 0x8D, 0x77, 0xE8,
        0x8B, 0xCE, 0xE8, 0xE4, 0xFE, 0xFF, 0xFF, 0x84,
        0xC0, 0x74, 0x0C, 0x57, 0xE8, 0x47, 0x15, 0x26,
        0x00, 0x59, 0xE9, 0x93, 0x00, 0x00, 0x00, 0xFF,
        0x0E, 0x0F, 0x85, 0x8B, 0x00, 0x00, 0x00, 0xE8,
        0x55, 0x0B, 0xFE, 0xFF, 0x8B, 0x4E, 0x08, 0x84,
        0xC0, 0x74, 0x79, 0xB3, 0x01, 0x3A, 0xC3, 0x75,
        0x0D, 0x85, 0xC9, 0x74, 0x09, 0x83, 0xB9, 0x80,
      } },
    { WKW120_THREAD_ME, WK_THREAD_PRINT_ObfDereferenceObject, 0xC002B35FUL,
      {
        0x53, 0x56, 0x57, 0x8B, 0xF9, 0x8D, 0x77, 0xE8,
        0x8B, 0xCE, 0xE8, 0xE1, 0xFE, 0xFF, 0xFF, 0x84,
        0xC0, 0x74, 0x0C, 0x57, 0xE8, 0x25, 0xD5, 0x26,
        0x00, 0x59, 0xE9, 0x93, 0x00, 0x00, 0x00, 0xFF,
        0x0E, 0x0F, 0x85, 0x8B, 0x00, 0x00, 0x00, 0xE8,
        0x93, 0xA6, 0xFE, 0xFF, 0x8B, 0x4E, 0x08, 0x84,
        0xC0, 0x74, 0x79, 0xB3, 0x01, 0x3A, 0xC3, 0x75,
        0x0D, 0x85, 0xC9, 0x74, 0x09, 0x83, 0xB9, 0x80,
      } },
    { WKW120_THREAD_ME, WK_THREAD_PRINT_KeInitializeEvent, 0xC002B9E2UL,
      {
        0x83, 0x7C, 0x24, 0x08, 0x00, 0xFF, 0x74, 0x24,
        0x0C, 0x0F, 0x94, 0xC0, 0x50, 0xFF, 0x74, 0x24,
        0x0C, 0xE8, 0x65, 0x37, 0x00, 0x00, 0x83, 0xC4,
        0x0C, 0xC2, 0x0C, 0x00, 0x8B, 0x44, 0x24, 0x04,
        0x56, 0x50, 0x8B, 0x70, 0x08, 0xE8, 0x74, 0x37,
        0x00, 0x00, 0x59, 0xE8, 0xDD, 0x32, 0x00, 0x00,
        0x3C, 0x02, 0x73, 0x05, 0xE8, 0x9D, 0xB7, 0xFF,
        0xFF, 0x8B, 0xC6, 0x5E, 0xC2, 0x0C, 0x00, 0xFF,
      } },
    { WKW120_THREAD_ME, WK_THREAD_PRINT_KeSetEvent, 0xC002B9FEUL,
      {
        0x8B, 0x44, 0x24, 0x04, 0x56, 0x50, 0x8B, 0x70,
        0x08, 0xE8, 0x74, 0x37, 0x00, 0x00, 0x59, 0xE8,
        0xDD, 0x32, 0x00, 0x00, 0x3C, 0x02, 0x73, 0x05,
        0xE8, 0x9D, 0xB7, 0xFF, 0xFF, 0x8B, 0xC6, 0x5E,
        0xC2, 0x0C, 0x00, 0xFF, 0x74, 0x24, 0x04, 0xE8,
        0x61, 0x37, 0x00, 0x00, 0x59, 0xC2, 0x04, 0x00,
        0xFF, 0x74, 0x24, 0x04, 0xE8, 0x5F, 0x37, 0x00,
        0x00, 0x59, 0xC2, 0x04, 0x00, 0x55, 0x8B, 0xEC,
      } },
};

static const WK_W120_THREAD_WORD firstBootAddresses[2][WK_THREAD_PRINT_COUNT] = {
    {
        0xC02973C3UL, 0xC029748DUL, 0xC002BF9FUL, 0xC002C064UL,
        0xC002BE5FUL, 0xC002BEE9UL, 0xC028D7A2UL, 0xC002C6AFUL,
        0xC002C74AUL, 0xC002C6AFUL, 0xC00248ADUL, 0xC002C4B6UL,
        0xC002C4D3UL, 0xC00248B3UL, 0xC000CA6AUL, 0xC002774FUL,
        0xC00277C5UL,
    },
    {
        0xC02A3097UL, 0xC02A3172UL, 0xC002B415UL, 0xC002B4F2UL,
        0xC002B2D5UL, 0xC002B35FUL, 0xC0298C4DUL, 0xC002BF46UL,
        0xC002BFE2UL, 0xC002BF46UL, 0xC0023811UL, 0xC002B9E2UL,
        0xC002B9FEUL, 0xC0023817UL, 0xC0015A1EUL, 0xC0026850UL,
        0xC00268E6UL,
    },
};

static WK_W120_THREAD_WORD addresses[WK_THREAD_PRINT_COUNT];
static unsigned char windows[WK_THREAD_PRINT_COUNT][WK_THREAD_PRINT_BYTES];
static unsigned reads, readable, firstReadSlot, logs;
static char lines[WK_THREAD_PRINT_COUNT][256];

static int WK_CDECL readWindow(WK_W120_THREAD_WORD address, unsigned char *bytes)
{
    CHECK(reads < WK_THREAD_PRINT_COUNT && address == addresses[firstReadSlot + reads]);
    if (!readable) {
        ++reads;
        return 0;
    }
    memcpy(bytes, windows[firstReadSlot + reads], WK_THREAD_PRINT_BYTES);
    ++reads;
    return 1;
}

static void loadFirstBoot(unsigned profile)
{
    unsigned i;
    unsigned index = profile == WKW120_THREAD_SE ? 0 : 1;

    memcpy(addresses, firstBootAddresses[index], sizeof(addresses));
    for (i = 0; i < WK_THREAD_PRINT_COUNT; ++i)
        memcpy(windows[i], wkThreadPrints[i].Bytes[index], WK_THREAD_PRINT_BYTES);
    readable = 1;
    firstReadSlot = 0;
}

static void WK_CDECL logLine(const char *line)
{
    CHECK(logs < WK_THREAD_PRINT_COUNT && strlen(line) < sizeof(lines[0]));
    strcpy(lines[logs++], line);
}

static int checkProfile(unsigned profile)
{
    reads = 0;
    logs = 0;
    return WkW120CheckThreadPrint(profile, addresses, readWindow, logLine);
}

static void checkLogName(unsigned index, const char *name)
{
    char prefix[80];

    sprintf(prefix, WK_THREAD_PRINT_REFUSAL "%s offset=", name);
    CHECK(!strncmp(lines[index], prefix, strlen(prefix)));
}

static void checkMismatchLog(unsigned index, unsigned slot, unsigned offset)
{
    char expected[256];
    char *out;
    unsigned i;

    out = expected + sprintf(expected, WK_THREAD_PRINT_REFUSAL "%.*s offset=%u live=",
        (int)sizeof(wkThreadPrints[slot].Name) - 1, wkThreadPrints[slot].Name, offset);
    for (i = 0; i < WK_THREAD_PRINT_BYTES; ++i)
        out += sprintf(out, "%02X", (unsigned)windows[slot][i]);
    sprintf(out, " address=0x%0*lX\r\n", (int)(2 * sizeof(addresses[slot])),
        (unsigned long)addresses[slot]);
    CHECK(!strcmp(lines[index], expected));
}

static void checkUnavailableLog(unsigned index, unsigned slot)
{
    char expected[256];

    sprintf(expected, WK_THREAD_PRINT_REFUSAL
        "%.*s offset=unavailable live=unavailable address=0x%0*lX\r\n",
        (int)sizeof(wkThreadPrints[slot].Name) - 1, wkThreadPrints[slot].Name,
        (int)(2 * sizeof(addresses[slot])),
        (unsigned long)addresses[slot]);
    CHECK(!strcmp(lines[index], expected));
}

static int sharesFingerprint(unsigned slot)
{
    return slot == WK_THREAD_PRINT_ExFreePool || slot == WK_THREAD_PRINT_IoGetCurrentProcess ||
        slot == WK_THREAD_PRINT_KeGetCurrentIrql || slot == WK_THREAD_PRINT_KeGetCurrentThread ||
        slot == WK_THREAD_PRINT_KeWaitForMultipleObjects || slot == WK_THREAD_PRINT_KeSetEvent ||
        slot == WK_THREAD_PRINT_ObfDereferenceObject || slot == WK_THREAD_PRINT_ObfReferenceObject;
}

static void checkSlot(unsigned profile, unsigned slot, int matches)
{
    CHECK(checkProfile(profile) == matches);
    CHECK(reads == WK_THREAD_PRINT_COUNT && logs == (unsigned)!matches);
    if (!matches)
        checkLogName(0, wkThreadPrints[slot].Name);
}

static void checkBoots(void)
{
    unsigned i, slot, profile, other, index;
    int matches;

    for (profile = WKW120_THREAD_SE; profile <= WKW120_THREAD_ME; ++profile) {
        other = profile == WKW120_THREAD_SE ? WKW120_THREAD_ME : WKW120_THREAD_SE;
        index = profile == WKW120_THREAD_SE ? 0 : 1;
        loadFirstBoot(profile);
        checkSlot(profile, 0, 1);
        CHECK(!checkProfile(other) && reads == WK_THREAD_PRINT_COUNT && logs > 1);
        checkLogName(0, wkThreadPrints[0].Name);

        for (slot = 0; slot < WK_THREAD_PRINT_COUNT; ++slot) {
            loadFirstBoot(other);
            addresses[slot] = firstBootAddresses[index][slot];
            memcpy(windows[slot], wkThreadPrints[slot].Bytes[index], WK_THREAD_PRINT_BYTES);
            matches = sharesFingerprint(slot);
            checkSlot(other, slot, matches);
        }

        for (i = 0; i < sizeof(secondBoots) / sizeof(secondBoots[0]); ++i) {
            if (secondBoots[i].Profile != profile) continue;
            slot = secondBoots[i].Slot;
            loadFirstBoot(profile);
            addresses[slot] = secondBoots[i].Address;
            memcpy(windows[slot], secondBoots[i].Bytes, WK_THREAD_PRINT_BYTES);
            checkSlot(profile, slot, 1);
            loadFirstBoot(other);
            addresses[slot] = secondBoots[i].Address;
            memcpy(windows[slot], secondBoots[i].Bytes, WK_THREAD_PRINT_BYTES);
            matches = sharesFingerprint(slot);
            checkSlot(other, slot, matches);
        }
    }
}

static void checkMask(void)
{
    unsigned slot = WK_THREAD_PRINT_PsCreateSystemThread;
    unsigned char *bytes = windows[slot];

    loadFirstBoot(WKW120_THREAD_SE);
    bytes[0] ^= 1;
    checkSlot(WKW120_THREAD_SE, slot, 0);
    bytes[0] ^= 1;
    bytes[19] ^= 1; /* Rel32 following E9. */
    bytes[15] ^= 1; /* Low byte of a four-byte window ending in C0. */
    checkSlot(WKW120_THREAD_SE, slot, 1);

    slot = WK_THREAD_PRINT_KeGetCurrentIrql;
    bytes = windows[slot];
    CHECK(bytes[45] == 0xCD && bytes[46] == 0x20);
    bytes[45] = 0xFF;
    bytes[46] = 0x15;
    bytes[47] ^= 1;
    checkSlot(WKW120_THREAD_SE, slot, 1);
    bytes[46] = 0x20;
    checkSlot(WKW120_THREAD_SE, slot, 0);
    checkMismatchLog(0, slot, 46);
    bytes[0] ^= 1;
    checkSlot(WKW120_THREAD_SE, slot, 0);
    checkMismatchLog(0, slot, 0);

    /* A dynalink entirely in the ignored tail needs no validation. */
    loadFirstBoot(WKW120_THREAD_SE);
    slot = WK_THREAD_PRINT_KeWaitForMultipleObjects;
    bytes = windows[slot];
    CHECK(bytes[61] == 0xCD && bytes[62] == 0x20);
    bytes[61] ^= 1;
    bytes[62] ^= 1;
    bytes[63] ^= 1;
    checkSlot(WKW120_THREAD_SE, slot, 1);

    slot = WK_THREAD_PRINT_ExAllocatePoolWithTag;
    bytes = windows[slot];
    CHECK(bytes[60] == 0x85 && bytes[61] == 0x70 && bytes[62] == 0x26 && bytes[63] == 0x02);
    bytes[61] ^= 1;
    bytes[62] ^= 1;
    bytes[63] ^= 1;
    checkSlot(WKW120_THREAD_SE, slot, 1);
    bytes[60] ^= 1;
    checkSlot(WKW120_THREAD_SE, slot, 0);
    checkMismatchLog(0, slot, 60);
}

static void checkAllRefusals(void)
{
    unsigned slot;

    loadFirstBoot(WKW120_THREAD_SE);
    for (slot = 0; slot < WK_THREAD_PRINT_COUNT; ++slot)
        windows[slot][0] ^= 1;
    CHECK(!checkProfile(WKW120_THREAD_SE));
    CHECK(reads == WK_THREAD_PRINT_COUNT && logs == WK_THREAD_PRINT_COUNT);
    for (slot = 0; slot < WK_THREAD_PRINT_COUNT; ++slot)
        checkMismatchLog(slot, slot, 0);
    reads = 0;
    CHECK(!WkW120CheckThreadPrint(WKW120_THREAD_SE, addresses, readWindow, NULL));
    CHECK(reads == WK_THREAD_PRINT_COUNT);
}

static void checkBounds(void)
{
    static const WK_W120_THREAD_WORD rejected[] = {
        0, WK_THREAD_PRINT_FIRST - 1, WK_THREAD_PRINT_END - WK_THREAD_PRINT_BYTES + 1,
        WK_THREAD_PRINT_END, WK_THREAD_PRINT_END + 1
    };
    unsigned i;

    loadFirstBoot(WKW120_THREAD_SE);
    firstReadSlot = 1;
    for (i = 0; i < sizeof(rejected) / sizeof(rejected[0]); ++i) {
        addresses[0] = rejected[i];
        CHECK(!checkProfile(WKW120_THREAD_SE));
        CHECK(reads == WK_THREAD_PRINT_COUNT - 1 && logs == 1);
        checkUnavailableLog(0, 0);
    }
    firstReadSlot = 0;
    addresses[0] = WK_THREAD_PRINT_FIRST;
    checkSlot(WKW120_THREAD_SE, 0, 1);
    addresses[0] = WK_THREAD_PRINT_END - WK_THREAD_PRINT_BYTES;
    checkSlot(WKW120_THREAD_SE, 0, 1);
    readable = 0;
    CHECK(!checkProfile(WKW120_THREAD_SE));
    CHECK(reads == WK_THREAD_PRINT_COUNT && logs == WK_THREAD_PRINT_COUNT);
    for (i = 0; i < WK_THREAD_PRINT_COUNT; ++i)
        checkUnavailableLog(i, i);
    CHECK(!checkProfile(0) && !reads && logs == 1);
    CHECK(!strcmp(lines[0], WK_THREAD_PRINT_REFUSAL "unknown profile\r\n"));
}

int main(void)
{
    checkBoots();
    puts("PASS: WKW120 thread provider fingerprints match SE and Me boots and reject cross-profile groups");
    checkMask();
    checkBounds();
    puts("PASS: WKW120 thread provider masks, ignored tail, dynalink forms, arena bounds and unknown profile");
    checkAllRefusals();
    puts("PASS: WKW120 thread provider checks and logs all 17 entries on refusal");
    return 0;
}
