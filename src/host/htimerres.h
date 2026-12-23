/* ExSetTimerResolution on NT 3.5, 3.51 and 4.0 through the kernel's own
 * NtSetTimerResolution and NtQueryTimerResolution (design record 0183,
 * section 4). Pure: the image and the kernel's services are reached through
 * the operations below, so the host test runs this text.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_TIMERRES_H
#define WH_TIMERRES_H

#define WH_TIMERRES_NOT_SET (-0x3ffffdbbL)  /* STATUS_TIMER_RESOLUTION_NOT_SET, 0xC0000245 */

/* The six kernels carry no relocations and are linked here, so every byte
 * of their code is the same in memory as in the file, addresses included. */
#define WH_TIMERRES_BASE 0x80100000ul

/* A service's code: its place, its length and its CRC-32. */
typedef struct { unsigned long Rva, Length, Sum; } WH_TIMERRES_CODE;

/* Record 0183, sections 4.1 and 4.3: each kernel's service table, its
 * entries, the number it compares with, the two services' numbers, ZwClose's
 * number, the RVAs of the kernel's own unexported Zw stubs, the two
 * services' code, and the RVAs of the import slots that code calls through:
 * HalSetTimeIncrement, ExAcquireFastMutex and ExReleaseFastMutex. */
typedef struct {
    unsigned long Stamp, Size, Checksum;
    unsigned long Table, Entries, Limit;
    unsigned char QueryN, SetN, CloseN, Descriptor;
    unsigned long QueryStub, SetStub;
    WH_TIMERRES_CODE Query, Set;
    unsigned long Slots[3];
} WH_TIMERRES_ROW;

static const WH_TIMERRES_ROW *WhTimerResRow(unsigned long stamp, unsigned long size, unsigned long checksum)
{
    static const WH_TIMERRES_ROW rows[] = {
        { 0x2e6a07f7, 0x000be000, 0x000bcfce, 0x9dce8, 187, 0xba, 0x72, 0xa2, 0x0c, 0, 0x2ad20, 0x2b004,
          { 0x5ee90, 0xf7, 0x57e6dd39 }, { 0x52db0, 0x1a2, 0x04689c1e }, { 0xa1124, 0xa1128, 0xa1120 } },
        { 0x2e6a0826, 0x000bf000, 0x000bc81d, 0x9f6c4, 187, 0xba, 0x72, 0xa2, 0x0c, 0, 0x2cd1c, 0x2d000,
          { 0x5fece, 0xf7, 0x1e1be52d }, { 0x55cd4, 0x1a2, 0x4451ee42 }, { 0xa212c, 0xa2130, 0xa2128 } },
        { 0x2fc653bc, 0x000bbb80, 0x000cec3e, 0x40898, 196, 196, 0x77, 0xaa, 0x0e, 1, 0x1b870, 0x1bb84,
          { 0x4a562, 0xf7, 0x44dbc463 }, { 0x4a65a, 0x19f, 0x66746cb4 }, { 0x35c, 0x360, 0x358 } },
        { 0x2fc653e6, 0x000be800, 0x000cb271, 0x43058, 196, 196, 0x77, 0xaa, 0x0e, 1, 0x1ceb4, 0x1d1c8,
          { 0x4cd22, 0xf7, 0xaa56762e }, { 0x4ce1a, 0x19f, 0xca22b79a }, { 0x35c, 0x360, 0x358 } },
        { 0x3255a915, 0x000d3fc0, 0x000d90d0, 0x47ab8, 210, 210, 0x7f, 0xb1, 0x0f, 1, 0x19884, 0x19b8c,
          { 0x56040, 0xd8, 0x081818a1 }, { 0x56118, 0x149, 0x3a039df3 }, { 0x40be8, 0x40bcc, 0x40bc8 } },
        { 0x3255a937, 0x000d80c0, 0x000e76ab, 0x4b408, 210, 210, 0x7f, 0xb1, 0x0f, 1, 0x1af00, 0x1b208,
          { 0x59bd8, 0xd8, 0xb066eb29 }, { 0x59cb0, 0x149, 0x81a8c470 }, { 0x43d68, 0x43d4c, 0x43d48 } }
    };
    unsigned int i;
    for (i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i)
        if (rows[i].Stamp == stamp && rows[i].Size == size && rows[i].Checksum == checksum) return &rows[i];
    return 0;
}

/* The kernel's image as it is in memory. Addresses are 32-bit VAs. */
typedef struct {
    void *Context;
    unsigned long Base, Size;
    /* The bytes at an RVA, or NULL when [rva, rva + bytes) is not inside the image. */
    const unsigned char *(*Bytes)(void *context, unsigned long rva, unsigned long bytes);
    /* Whether all of [rva, rva + bytes) is in one executable section. */
    int (*Executable)(void *context, unsigned long rva, unsigned long bytes);
    unsigned long CloseRva, NtCloseRva;                  /* exports */
    /* What the row's slots must hold: hal.dll's three routines. */
    unsigned long Routines[3];
    /* KeServiceDescriptorTable's first four fields where exported, else NULL. */
    const unsigned long *Descriptor;
} WH_TIMERRES_IMAGE;

static unsigned long whTimerWord(const unsigned char *p)
{
    return (unsigned long)p[0] | (unsigned long)p[1] << 8 | (unsigned long)p[2] << 16 | (unsigned long)p[3] << 24;
}

static int whTimerStub(const WH_TIMERRES_IMAGE *image, unsigned long rva, unsigned long n, unsigned char pop)
{
    static const unsigned char tail[] = { 0x8d, 0x54, 0x24, 0x04, 0xcd, 0x2e, 0xc2 };
    const unsigned char *p = image->Bytes(image->Context, rva, 14);
    unsigned int i;
    if (!p || !image->Executable(image->Context, rva, 14) || p[0] != 0xb8 || whTimerWord(p + 1) != n) return 0;
    for (i = 0; i < sizeof(tail); ++i) if (p[5 + i] != tail[i]) return 0;
    return p[12] == pop && p[13] == 0;
}

/* The address in an entry of the service table. */
static unsigned long whTimerEntry(const WH_TIMERRES_IMAGE *image, const WH_TIMERRES_ROW *row, unsigned long n)
{
    const unsigned char *p = image->Bytes(image->Context, row->Table + 4 * n, 4);
    return p ? whTimerWord(p) : 0;
}

/* Section 4.3, step 3: the code in memory is the code that was read. */
static int whTimerCode(const WH_TIMERRES_IMAGE *image, const WH_TIMERRES_CODE *code)
{
    const unsigned char *p = image->Bytes(image->Context, code->Rva, code->Length);
    unsigned long i, sum = 0xfffffffful;
    unsigned int bit;
    if (!p || !image->Executable(image->Context, code->Rva, code->Length)) return 0;
    for (i = 0; i < code->Length; ++i) {
        sum ^= p[i];
        for (bit = 0; bit < 8; ++bit) sum = sum & 1 ? sum >> 1 ^ 0xedb88320ul : sum >> 1;
    }
    return (sum ^ 0xfffffffful) == code->Sum;
}

/* Section 4.3, steps 2 and 3. The answer is the number of the first step
 * that failed, 0 if none. */
static unsigned int WhTimerResCheck(const WH_TIMERRES_ROW *row, const WH_TIMERRES_IMAGE *image)
{
    const unsigned char *p, *args;
    unsigned int i;
    if (!row || image->Base != WH_TIMERRES_BASE) return 1;
    if (!whTimerStub(image, image->CloseRva, row->CloseN, 4) || !whTimerStub(image, row->QueryStub, row->QueryN, 12) ||
        !whTimerStub(image, row->SetStub, row->SetN, 12)) return 2;
    if (image->Descriptor) {
        if (image->Descriptor[0] != image->Base + row->Table || image->Descriptor[2] != row->Limit ||
            image->Descriptor[3] != image->Base + row->Table + 4 * row->Entries + 4) return 3;
    } else if (!row->Descriptor) {
        p = image->Bytes(image->Context, row->Table + 4 * row->Entries, 4);
        if (!p || whTimerWord(p) != row->Limit) return 3;
    } else return 3;
    args = image->Bytes(image->Context, row->Table + 4 * row->Entries + 4, row->Entries);
    if (!args || args[row->QueryN] != 12 || args[row->SetN] != 12 || args[row->CloseN] != 4) return 3;
    if (whTimerEntry(image, row, row->CloseN) != image->Base + image->NtCloseRva ||
        whTimerEntry(image, row, row->SetN) != image->Base + row->Set.Rva ||
        whTimerEntry(image, row, row->QueryN) != image->Base + row->Query.Rva) return 3;
    if (!whTimerCode(image, &row->Set) || !whTimerCode(image, &row->Query)) return 3;
    for (i = 0; i < 3; ++i) {
        p = image->Bytes(image->Context, row->Slots[i], 4);
        if (!p || whTimerWord(p) != image->Routines[i]) return 3;
    }
    return 0;
}

typedef struct {
    void *Context;
    long (*Set)(void *context, unsigned long desired, int set, unsigned long *actual);
    long (*Query)(void *context, unsigned long *maximum, unsigned long *minimum, unsigned long *current);
} WH_TIMERRES_OPS;

typedef struct {
    unsigned long Count, Sent, Current, Maximum;
    int Held;
    volatile long Closed;
} WH_TIMERRES;

static int whTimerReleased(long status) { return status >= 0 || status == WH_TIMERRES_NOT_SET; }

/* Section 4.2: one step, under the host's event. */
static unsigned long WhTimerResStep(WH_TIMERRES *s, const WH_TIMERRES_OPS *ops, unsigned long desired, int set)
{
    unsigned long actual = 0, max = 0, min = 0, cur = 0;
    int answered = 0;
    if (set) {
        if (!s->Closed) {
            if (!s->Count && s->Held && whTimerReleased(ops->Set(ops->Context, s->Maximum, 0, &actual))) {
                s->Held = 0;
                answered = 1;
            }
            if (!s->Held) {
                if (ops->Set(ops->Context, desired, 1, &actual) >= 0) {
                    s->Held = 1;
                    s->Sent = desired;
                    s->Count = 1;
                }
                answered = 1;
            } else if (desired < s->Sent) {
                if (ops->Set(ops->Context, desired, 1, &actual) >= 0) {
                    s->Sent = desired;
                    ++s->Count;
                }
                answered = 1;
            } else ++s->Count;
        }
    } else if (s->Count || s->Held) {
        if (s->Count) --s->Count;
        /* Held clear with a count: the shutdown has released already. */
        if (!s->Count && s->Held) {
            if (whTimerReleased(ops->Set(ops->Context, s->Maximum, 0, &actual))) s->Held = 0;
            answered = 1;
        }
    }
    if (ops->Query(ops->Context, &max, &min, &cur) >= 0) s->Current = cur;
    else if (answered && actual) s->Current = actual;
    return s->Current;
}

/* Section 4.2, "Shutdown": after Closed is set, whatever Count is. */
static long WhTimerResShutdownStep(WH_TIMERRES *s, const WH_TIMERRES_OPS *ops)
{
    unsigned long actual;
    long status;
    if (!s->Held) return 0;
    status = ops->Set(ops->Context, s->Maximum, 0, &actual);
    if (whTimerReleased(status)) s->Held = 0;
    return s->Held ? status : 0;
}
#endif
