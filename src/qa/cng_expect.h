/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * What the two build-host programs hold RDCCNG.SYS to beyond the checks
 * cng_contract.c judges on every system: the answers it only reports, since
 * Windows 7 gives others (docs/testing/cng-contract.md, section 4), and the
 * SHA-1 length at its boundaries. Include <stdio.h>, <string.h> and
 * wkcngalg.h first.
 */
#ifndef WK_QA_CNG_EXPECT_H
#define WK_QA_CNG_EXPECT_H

static const char *const cngValues[] = {
    "value status of a key object one byte short c0000023",
    "value size after bad padding, 32 bytes ending in 51 aaaaaaaa",
    "value output bytes changed by it 00000010",
    "value bad padding, IV given 00000000",
    "value bad padding, no IV 00000000",
    "value bad padding, one block 00000000",
    "value output too short for the plaintext 00000000",
    "value output too short for all but the last block 00000004",
    "value size after padding of 00, 16 bytes aaaaaaaa",
    "value size after padding of 05 04 04 04, 16 bytes aaaaaaaa",
};
static unsigned cngValuesSeen;

/* Each reported line but the object lengths, in order. */
static int cngValueWrong(const char *line)
{
    if (strncmp(line, "value ", 6) || strstr(line, "ObjectLength")) return 0;
    if (cngValuesSeen < sizeof(cngValues) / sizeof(cngValues[0]) && !strcmp(line, cngValues[cngValuesSeen])) {
        ++cngValuesSeen;
        return 0;
    }
    printf("FAIL reported: %s\n", line);
    return 1;
}

static int cngValuesMissing(void)
{
    if (cngValuesSeen == sizeof(cngValues) / sizeof(cngValues[0])) return 0;
    printf("FAIL %u reported lines of %u\n", cngValuesSeen, (unsigned)(sizeof(cngValues) / sizeof(cngValues[0])));
    return 1;
}

/* One block and "abc" after before bytes (whole blocks, from the initial
 * state): the count, and the digest against the padding block made here. */
static int cngLengthWrong(unsigned long before, unsigned long low, unsigned long high)
{
    WK_SHA1 sha, byHand;
    unsigned char data[67], pad[61], digest[20];
    unsigned long bitsHigh = (high << 3 | low >> 29) & 0xffffffffUL, bitsLow = (low << 3) & 0xffffffffUL;
    int i, wrong;
    memset(data, 0x5a, sizeof(data));
    WkSha1Init(&sha);
    sha.LengthLow = before;
    WkSha1Update(&sha, data, sizeof(data));
    wrong = sha.LengthLow != low || sha.LengthHigh != high;
    byHand = sha;
    memset(pad, 0, sizeof(pad));
    pad[0] = 0x80;
    for (i = 0; i < 4; ++i) {
        pad[53 + i] = (unsigned char)(bitsHigh >> (24 - 8 * i));
        pad[57 + i] = (unsigned char)(bitsLow >> (24 - 8 * i));
    }
    WkSha1Update(&byHand, pad, sizeof(pad));
    WkSha1Final(&sha, digest);
    for (i = 0; i < 20; ++i) wrong |= digest[i] != (unsigned char)(byHand.H[i / 4] >> (24 - 8 * (i % 4)));
    if (wrong) printf("FAIL SHA-1 length after %lx bytes\n", before);
    return wrong;
}

/* Below, across and above 512 MiB, where the bit count leaves 32 bits, and
 * across 4 GiB, where the byte count does. */
static int cngLengthsWrong(void)
{
    return cngLengthWrong(0UL, 0x43UL, 0UL) + cngLengthWrong(0x1fffff80UL, 0x1fffffc3UL, 0UL) +
           cngLengthWrong(0x1fffffc0UL, 0x20000003UL, 0UL) + cngLengthWrong(0xffffffc0UL, 3UL, 1UL);
}

#endif
