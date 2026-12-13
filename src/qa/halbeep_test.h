/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
typedef struct {
    USHORT Port;
    UCHAR Value;
} TEST_BEEP_WRITE;

static TEST_BEEP_WRITE beepWrites[5];
static unsigned beepWriteCount, beepReadCount, beepRestoreCount;
static BOOLEAN beepActive, beepMasked;

static ULONG beepTestDisable(void)
{
    CHECK(!beepMasked);
    beepMasked = TRUE;
    return 0x200;
}

static VOID beepTestRestore(ULONG token)
{
    CHECK(beepMasked && token == 0x200);
    beepMasked = FALSE;
    ++beepRestoreCount;
}

static UCHAR beepTestRead(USHORT port)
{
    CHECK(beepMasked && port == 0x61);
    CHECK(beepWriteCount == (beepReadCount ? 4u : 0u));
    return beepReadCount++ ? 0x80 : 0x57;
}

static VOID beepTestWrite(USHORT port, UCHAR value)
{
    CHECK(beepMasked && beepWriteCount < sizeof(beepWrites) / sizeof(beepWrites[0]));
    if (beepWriteCount < sizeof(beepWrites) / sizeof(beepWrites[0])) {
        beepWrites[beepWriteCount].Port = port;
        beepWrites[beepWriteCount++].Value = value;
    }
}

static void testHalBeep(PVOID address)
{
    static const struct {
        ULONG Frequency;
        BOOLEAN Result;
        BOOLEAN ProgramsTimer;
        USHORT Divisor;
    } cases[] = {
        { 0, TRUE, FALSE, 0 },
        { 1, FALSE, FALSE, 0 },
        { 18, FALSE, FALSE, 0 },
        { 19, TRUE, TRUE, 0xf54e },
        { 440, TRUE, TRUE, 0x0a97 },
        { 1193167, TRUE, TRUE, 1 },
        { 1193168, TRUE, TRUE, 0 },
        { 0xffffffffUL, TRUE, TRUE, 0 }
    };
    BOOLEAN (NTAPI *beep)(ULONG) = (BOOLEAN (NTAPI *)(ULONG))address;
    unsigned i;

    CHECK(beep != NULL);
    if (!beep)
        return;
    beepActive = TRUE;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        beepReadCount = beepWriteCount = beepRestoreCount = 0;
        CHECK(beep(cases[i].Frequency) == cases[i].Result);
        CHECK(beepRestoreCount == 1 && !beepMasked);
        CHECK(beepReadCount == (cases[i].ProgramsTimer ? 2u : 1u));
        CHECK(beepWriteCount == (cases[i].ProgramsTimer ? 5u : 1u));
        CHECK(beepWrites[0].Port == 0x61 && beepWrites[0].Value == 0x54);
        if (cases[i].ProgramsTimer) {
            CHECK(beepWrites[1].Port == 0x43 && beepWrites[1].Value == 0xb6);
            CHECK(beepWrites[2].Port == 0x42 && beepWrites[2].Value == (UCHAR)cases[i].Divisor);
            CHECK(beepWrites[3].Port == 0x42 && beepWrites[3].Value == (UCHAR)(cases[i].Divisor >> 8));
            CHECK(beepWrites[4].Port == 0x61 && beepWrites[4].Value == 0x83);
        }
    }
    beepActive = FALSE;
}

