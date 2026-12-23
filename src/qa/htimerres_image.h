/* A simulated kernel image for the checks of host/htimerres.h (design record
 * 0183, section 4.3), shared by htimerres_test.c and hnpxtimer_test.c. The
 * two services' code is filler of the row's length at the row's place; no
 * kernel's bytes are here. The row used is a copy with the
 * filler's checksums, taken by this file's own CRC-32.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef HTIMERRES_IMAGE_H
#define HTIMERRES_IMAGE_H

static unsigned long imgBase = WH_TIMERRES_BASE;
static unsigned char *img;
static unsigned long imgSize;
static unsigned long noExecFrom, noExecTo;
static unsigned long descriptor[4];
static WH_TIMERRES_ROW testRow;

#define CLOSE 0x1000
#define NTCLOSE 0x1100
#define HALSET 0x80401234ul
static unsigned long slotRoutine(int slot) { return HALSET + 0x100 * (unsigned long)slot; }

static int simulatedCode(unsigned long rva, unsigned long n)
{
    return rva < imgSize && n <= imgSize - rva && !(rva + n > noExecFrom && rva < noExecTo);
}

static void put(unsigned long rva, unsigned long v)
{
    img[rva] = (unsigned char)v; img[rva + 1] = (unsigned char)(v >> 8);
    img[rva + 2] = (unsigned char)(v >> 16); img[rva + 3] = (unsigned char)(v >> 24);
}

static void stub(unsigned long rva, unsigned long n, unsigned char pop)
{
    static const unsigned char tail[] = { 0x8d, 0x54, 0x24, 0x04, 0xcd, 0x2e, 0xc2 };
    img[rva] = 0xb8;
    put(rva + 1, n);
    memcpy(img + rva + 5, tail, sizeof(tail));
    img[rva + 12] = pop;
    img[rva + 13] = 0;
}

/* CRC-32 by a table of half bytes. */
static unsigned long codeSum(const WH_TIMERRES_CODE *code)
{
    static const unsigned int half[16] = {
        0x00000000, 0x1db71064, 0x3b6e20c8, 0x26d930ac, 0x76dc4190, 0x6b6b51f4, 0x4db26158, 0x5005713c,
        0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c, 0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c
    };
    unsigned int sum = 0xffffffffu;
    unsigned long i;
    for (i = 0; i < code->Length; ++i) {
        sum = sum >> 4 ^ half[(sum ^ img[code->Rva + i]) & 15];
        sum = sum >> 4 ^ half[(sum ^ (unsigned int)img[code->Rva + i] >> 4) & 15];
    }
    return sum ^ 0xffffffffu;
}

static void buildCode(WH_TIMERRES_CODE *code)
{
    unsigned long i;
    for (i = 0; i < code->Length; ++i) img[code->Rva + i] = (unsigned char)(i * 37 + (i >> 8) + 11);
    code->Sum = codeSum(code);
}

/* Fills img, already as large as the image, and testRow. */
static void buildImage(const WH_TIMERRES_ROW *row)
{
    unsigned long args, i;
    testRow = *row;
    imgSize = row->Size;
    memset(img, 0, imgSize);
    noExecFrom = noExecTo = 0;
    stub(CLOSE, row->CloseN, 4);
    stub(row->QueryStub, row->QueryN, 12);
    stub(row->SetStub, row->SetN, 12);
    for (i = 0; i < row->Entries; ++i) put(row->Table + 4 * i, imgBase + 0x1800);
    put(row->Table + 4 * row->CloseN, imgBase + NTCLOSE);
    put(row->Table + 4 * row->SetN, imgBase + row->Set.Rva);
    put(row->Table + 4 * row->QueryN, imgBase + row->Query.Rva);
    put(row->Table + 4 * row->Entries, row->Limit);
    args = row->Table + 4 * row->Entries + 4;
    img[args + row->SetN] = 12;
    img[args + row->QueryN] = 12;
    img[args + row->CloseN] = 4;
    for (i = 0; i < 3; ++i) put(row->Slots[i], slotRoutine((int)i));
    buildCode(&testRow.Set);
    buildCode(&testRow.Query);
    descriptor[0] = imgBase + row->Table;
    descriptor[1] = 0;
    descriptor[2] = row->Limit;
    descriptor[3] = imgBase + args;
}
#endif
