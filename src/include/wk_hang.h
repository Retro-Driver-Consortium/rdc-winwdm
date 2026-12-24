/* The file of the Windows 9x log that survives a hang (design record 0198,
 * section 3): its sizes and the forms of its sectors, shared by the two
 * VxDs, which write it, and KITCHK, which makes it.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WK_HANG_H
#define WK_HANG_H

#define WK_HANG_FILE_NAME    "WINWDM.HNG"
#define WK_HANG_SECTOR       512UL
#define WK_HANG_RUNS         9UL
#define WK_HANG_RUN_SECTORS  64UL
#define WK_HANG_SECTORS      (1UL + WK_HANG_RUNS * WK_HANG_RUN_SECTORS)
#define WK_HANG_FILE_BYTES   (WK_HANG_SECTORS * WK_HANG_SECTOR)

/* The identity: 16 upper case hexadecimal digits, in the first sector and
 * in the REG_SZ value HangLogId of the Diagnostics key. */
#define WK_HANG_ID_CHARS     16UL

/* A sector of a run, every number in upper case hexadecimal:
 *   WKHL Rrrrrrrrr Sssssssss Lllll Iiiiiiiiiiiiiiiii Ccccccccc CR LF
 * the run's number, the sector's number within the run, the bytes of text,
 * the file's identity and the CRC-32 of the whole sector taken with its own
 * eight digits as zeros. The text, spaces and CR LF fill the rest. Run 0 is
 * the blank form, one for all the sectors of a new file. */
#define WK_HANG_RUN_AT       6UL
#define WK_HANG_NUMBER_AT    16UL
#define WK_HANG_LENGTH_AT    26UL
#define WK_HANG_ID_AT        32UL
#define WK_HANG_CHECK_AT     50UL
#define WK_HANG_TEXT_AT      60UL
#define WK_HANG_TEXT_BYTES   (WK_HANG_SECTOR - WK_HANG_TEXT_AT - 2UL)

static void wkHangPutHex(unsigned char *out, unsigned long value, unsigned digits)
{
    while (digits) {
        unsigned nibble = (unsigned)(value & 15UL);
        out[--digits] = (unsigned char)(nibble < 10 ? '0' + nibble : 'A' + nibble - 10);
        value >>= 4;
    }
}

static int wkHangIdValid(const char *id)
{
    unsigned long i;
    for (i = 0; i < WK_HANG_ID_CHARS; ++i)
        if (!((id[i] >= '0' && id[i] <= '9') || (id[i] >= 'A' && id[i] <= 'F'))) return 0;
    return id[i] == 0;
}

/* CRC-32 (polynomial EDB88320h), four bits at a time, over the sector with
 * the eight digits at checkAt taken as zeros. */
static unsigned long wkHangCheck(const unsigned char *sector, unsigned long checkAt)
{
    static const unsigned long table[16] = {
        0x00000000UL, 0x1DB71064UL, 0x3B6E20C8UL, 0x26D930ACUL,
        0x76DC4190UL, 0x6B6B51F4UL, 0x4DB26158UL, 0x5005713CUL,
        0xEDB88320UL, 0xF00F9344UL, 0xD6D6A3E8UL, 0xCB61B38CUL,
        0x9B64C2B0UL, 0x86D3D2D4UL, 0xA00AE278UL, 0xBDBDF21CUL
    };
    unsigned long crc = 0xFFFFFFFFUL, i;
    for (i = 0; i < WK_HANG_SECTOR; ++i) {
        crc ^= i >= checkAt && i < checkAt + 8 ? (unsigned long)'0' : (unsigned long)sector[i];
        crc = (crc >> 4) ^ table[crc & 15UL];
        crc = (crc >> 4) ^ table[crc & 15UL];
    }
    return ~crc & 0xFFFFFFFFUL;
}

/* The end of a sector of either kind: spaces after used bytes, CR LF and
 * the check value. */
static void wkHangSeal(unsigned char *sector, unsigned long used, unsigned long checkAt)
{
    while (used < WK_HANG_SECTOR - 2) sector[used++] = ' ';
    sector[WK_HANG_SECTOR - 2] = '\r';
    sector[WK_HANG_SECTOR - 1] = '\n';
    wkHangPutHex(sector + checkAt, wkHangCheck(sector, checkAt), 8);
}

/* A sector of a run, whose length bytes of text are already in place. */
static void wkHangMakeSector(unsigned char *sector, const char *id, unsigned long run,
                             unsigned long number, unsigned long length)
{
    static const char form[] = "WKHL R00000000 S00000000 L0000 I0000000000000000 C00000000\r\n";
    unsigned long i;
    for (i = 0; i < WK_HANG_TEXT_AT; ++i) sector[i] = (unsigned char)form[i];
    wkHangPutHex(sector + WK_HANG_RUN_AT, run, 8);
    wkHangPutHex(sector + WK_HANG_NUMBER_AT, number, 8);
    wkHangPutHex(sector + WK_HANG_LENGTH_AT, length, 4);
    for (i = 0; i < WK_HANG_ID_CHARS; ++i) sector[WK_HANG_ID_AT + i] = (unsigned char)id[i];
    wkHangSeal(sector, WK_HANG_TEXT_AT + length, WK_HANG_CHECK_AT);
}

/* The first sector is the same for every file of one identity, so it is
 * checked by making it again and comparing. */
static void wkHangMakeFirst(unsigned char *sector, const char *id)
{
    static const char form[] =
        "WINWDM hang log 1\r\n"
        "I0000000000000000 C00000000\r\n"
        "The driver's log, written while Windows runs so that a hang leaves it here.\r\n"
        "Made by KITCHK /HANGLOG=1. An edited copy is not written to again.\r\n";
    unsigned long i;
    for (i = 0; form[i]; ++i) sector[i] = (unsigned char)form[i];
    {
        unsigned long used = i;
        for (i = 0; i < WK_HANG_ID_CHARS; ++i) sector[20 + i] = (unsigned char)id[i];
        wkHangSeal(sector, used, 38);
    }
}

static int wkHangSame(const unsigned char *a, const unsigned char *b)
{
    unsigned long i;
    for (i = 0; i < WK_HANG_SECTOR; ++i)
        if (a[i] != b[i]) return 0;
    return 1;
}

#endif
