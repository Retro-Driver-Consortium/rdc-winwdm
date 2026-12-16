/* Host test of the x64 carrier image and lifecycle (design record 0121).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkcarrier_host.h"
#include "../kernel/pebind.h"

#define TEST_MODULE "test.sys"
#define TEST_IMPORT "TestRoutine"
#define TEST_POOL_TAG 0x54524357UL

static void carrierText(const char *text)
{
    while (*text) writeDebugPort((PUCHAR)0xe9, (UCHAR)*text++);
}

static void carrierHex(const char *text, ULONG value)
{
    char hex[9];
    snprintf(hex, sizeof(hex), "%08x", (unsigned)value);
    carrierText(text);
    carrierText(hex);
}

#define WKCAR_PREFIX "carrier test: "
#define WKCAR_TEXT(text) carrierText(text)
#define WKCAR_HEX(text, value) carrierHex((text), (value))
#define WKCAR_TAG TEST_POOL_TAG
#define WKCAR_REFERENCE_DRIVER(name, object) referenceDriver((name), (object))
#define WKCAR_LOOKUP_FUNCTION(pc, base) lookupFunction((pc), (base))
#include "../kernel/wkcarload.c"

LONG ObfDereferenceObject(PVOID object)
{
    return dereferenceCarrier(object);
}

static WK_CARRIER carrier;

static void reset(void)
{
    CHECK(!carrier.Base && !carrier.Object);
    testPoolTag = TEST_POOL_TAG;
    resetCarrier();
    makeVendor(TEST_MODULE, TEST_IMPORT);
}

static NTSTATUS startCarrier(void)
{
    return WkCarLoad(&carrier, &registryPath, vendorFile, sizeof(vendorFile), 0, 0, 1);
}

static void stopCarrier(void)
{
    WkCarUnload(&carrier);
}

static void unwindLookup(void)
{
    static int testRoutine, kernelRoutine;
    static const WKPB_ENTRY testExports[] = {{ TEST_IMPORT, &testRoutine }};
    static const WKPB_ENTRY kernelExports[] = {{ "KernelTest", &kernelRoutine }};
    static const WKPB_RESOLVER resolvers[] = {
        { TEST_MODULE, testExports, 1, NULL, NULL },
        { "ntoskrnl.exe", kernelExports, 1, NULL, NULL }
    };
    unsigned char bound[VENDOR_IMAGE];
    WKPB_RESULT result;
    const WKN6_CARRIER *plan = &carrier.Plan;
    WKPB_ADDR base;

    reset();
    CHECK(startCarrier() == STATUS_SUCCESS);
    CHECK(carrier.Base == mappedCarrier && carrier.Object == &carrierDriver && carrierReferences == 1);
    CHECK(carrierFileSize == 0x600 && keyMarked && writeThroughOpens >= 1);
    base = (WKPB_ADDR)(ULONG_PTR)carrier.Base;
    CHECK(WkPbBindEx(vendorFile, sizeof(vendorFile), bound, sizeof(bound), base,
                    resolvers, 2, WKPB_SYSTEM_UNWIND, &result) == WKPB_OK);
    CHECK(WkN6CarrierCheckCode(carrier.Base, plan->ImageSize, bound, plan, result.EntryRva) == WKN6C_OK);
    memcpy(carrier.Base + plan->CopyStart, bound + plan->CopyStart, sizeof(bound) - plan->CopyStart);
    CHECK(r64(carrier.Base + 0x1100) == base + 0x1080);
    CHECK(r64(carrier.Base + 0x2060) == (ULONG_PTR)&testRoutine);
    CHECK(r64(carrier.Base + 0x2070) == (ULONG_PTR)&kernelRoutine);
    CHECK(WkCarUnwindFound(&carrier) && lookups == 1);
    CHECK(said("carrier unwind lookup ok\n"));
    lookupFails = 1;
    CHECK(!WkCarUnwindFound(&carrier) && lookups == 2);
    CHECK(said("carrier unwind lookup failed\n") && strstr(debugLog, "carrier unwind lookup failed\n"));
    CHECK(WkCarUnload(&carrier) == STATUS_SUCCESS);
    CHECK(!mappedCarrier && unloads == 1 && fileDeletes == 1 && keyDeletes == 1);
    CHECK(!allocations && !handles && !keyEnum && enumDeletes == 1);
}

/* ---- the carrier generator, on its own ---- */

static unsigned long referenceChecksum(const unsigned char *p, unsigned long size)
{
    uint64_t sum = 0;
    unsigned long i;
    for (i = 0; i < size; i += 2) {
        if (i == 0x58 + 64 || i == 0x58 + 66) continue;
        sum += i + 1 < size ? r16(p + i) : p[i];
        sum = (sum & 0xFFFF) + (sum >> 16);
    }
    sum = (sum & 0xFFFF) + (sum >> 16);
    return (unsigned long)(sum + size);
}

static void generator(void)
{
    static const unsigned char entry[15] = { 0x48, 0x8D, 0x05, 0x07, 0, 0, 0, 0x48, 0x89, 0x41, 0x68, 0x33, 0xC0, 0xC3, 0xC3 };
    WKN6_CARRIER plan, other;
    unsigned char out[0x8000], *mapped;
    const unsigned char *opt = out + 0x58, *sec;
    unsigned i;

    makeVendor(TEST_MODULE, TEST_IMPORT);
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_OK);
    CHECK(plan.VendorImageSize == VENDOR_IMAGE && plan.CopyStart == 0x1000 && !plan.FullRaw);
    CHECK(plan.HeaderSize == 0x400 && plan.TrailerRva == 0x6000 && plan.ImageSize == 0x7000 && plan.FileSize == 0x600);
    CHECK(plan.ExceptionRva == 0x3000 && plan.ExceptionSize == 12 && plan.TimeStamp == 0x5EED5EED && plan.CheckSum == 0xC0FFEE);
    CHECK(WkN6CarrierWrite(vendorFile, sizeof(vendorFile), &plan, out, plan.FileSize - 1) == WKN6C_SMALL);
    memset(out, 0xAA, sizeof(out));
    CHECK(WkN6CarrierWrite(vendorFile, sizeof(vendorFile), &plan, out, sizeof(out)) == WKN6C_OK);
    CHECK(out[0] == 'M' && out[1] == 'Z' && r32(out + 0x3C) == 0x40 && r32(out + 0x40) == 0x4550);
    CHECK(r16(out + 0x44) == 0x8664 && r16(out + 0x46) == 6 && r16(out + 0x54) == 0xF0 && r16(out + 0x56) == 0x22);
    CHECK(r16(opt) == 0x20B && r32(opt + 16) == 0x6000 && r64(opt + 24) == 0x10000);
    CHECK(r32(opt + 32) == 0x1000 && r32(opt + 36) == 0x200 && r32(opt + 56) == 0x7000 && r32(opt + 60) == 0x400);
    CHECK(r16(opt + 68) == 1 && r32(opt + 108) == 16);
    CHECK(r32(opt + 112) == 0 && r32(opt + 112 + 8) == 0);                       /* no exports, no imports */
    CHECK(r32(opt + 112 + 24) == 0x3000 && r32(opt + 112 + 28) == 12);         /* the vendor's exception directory */
    CHECK(r32(opt + 112 + 40) == 0x6010 && r32(opt + 112 + 44) == 12);
    CHECK(r32(opt + 64) == referenceChecksum(out, plan.FileSize));
    for (i = 0; i < 5; ++i) {
        sec = out + 0x148 + 40 * i;
        CHECK(r32(sec + 12) == 0x1000 * (i + 1) && r32(sec + 8) == 0x1000 && !r32(sec + 16) && !r32(sec + 20));   /* each reaches the next */
        CHECK((r32(sec + 36) & 0xC0000000UL) == 0xC0000000UL && !(r32(sec + 36) & 0x02000000UL));
    }
    CHECK(!memcmp(out + 0x148, ".text", 6) && !memcmp(out + 0x148 + 120, "WKINIT\0", 8));
    CHECK((r32(out + 0x148 + 120 + 36) & 0x20) != 0);                          /* INIT keeps its code flag */
    sec = out + 0x148 + 200;
    CHECK(!memcmp(sec, ".wktrail", 8) && r32(sec + 8) == 0x40 && r32(sec + 12) == 0x6000);
    CHECK(r32(sec + 16) == 0x200 && r32(sec + 20) == 0x400 && r32(sec + 36) == 0x60000020UL);
    CHECK(!memcmp(out + 0x400, entry, sizeof(entry)));
    CHECK(r32(out + 0x410) == 0x6000 && r32(out + 0x414) == 12 && !r32(out + 0x418));
    CHECK(!memcmp(out + 0x420, "WKN6CAR1", 8) && r32(out + 0x428) == VENDOR_IMAGE && r32(out + 0x42C) == 0x1000);
    CHECK(r32(out + 0x430) == 0x3000 && r32(out + 0x434) == 12 && r32(out + 0x438) == 0x5EED5EED && r32(out + 0x43C) == 0xC0FFEE);
    for (i = 0x148 + 40 * 6; i < 0x400; ++i) if (out[i]) break;
    CHECK(i == 0x400);                                                          /* no vendor byte in the carrier */

    /* A mapped carrier, as the system loader lays it. */
    mapped = calloc(1, plan.ImageSize);
    assert(mapped);
    memcpy(mapped, out, plan.HeaderSize);
    memcpy(mapped + 0x6000, out + 0x400, 0x40);
    CHECK(WkN6CarrierMatches(mapped, plan.ImageSize, &plan, out) == WKN6C_OK);
    CHECK(WkN6CarrierMatches(mapped, plan.ImageSize + 0x1000, &plan, out) == WKN6C_MISMATCH);
    CHECK(WkN6CarrierMatches(mapped, plan.TrailerRva, &plan, out) == WKN6C_MISMATCH);         /* a list that says the module is shorter */
    other = plan;
    other.TimeStamp ^= 1;
    CHECK(WkN6CarrierMatches(mapped, plan.ImageSize, &other, out) == WKN6C_MISMATCH);
    w32(mapped + 0x58 + 16, 0x6004);                    /* another entry point */
    CHECK(WkN6CarrierMatches(mapped, plan.ImageSize, &plan, out) == WKN6C_MISMATCH);
    w32(mapped + 0x58 + 16, 0x6000);
    w32(mapped + 0x58 + 60, 0x200);                     /* other headers */
    CHECK(WkN6CarrierMatches(mapped, plan.ImageSize, &plan, out) == WKN6C_MISMATCH);
    w32(mapped + 0x58 + 60, 0x400);
    CHECK(WkN6CarrierMatches(mapped, plan.ImageSize, &plan, out) == WKN6C_OK);
    w32(mapped + 0x58 + 108, 4);                        /* fewer directories: no exception directory registered */
    CHECK(WkN6CarrierMatches(mapped, plan.ImageSize, &plan, out) == WKN6C_MISMATCH);
    w32(mapped + 0x58 + 108, 16);
    w16(mapped + 0x54, 0xE0);                           /* another optional header size: another section table */
    CHECK(WkN6CarrierMatches(mapped, plan.ImageSize, &plan, out) == WKN6C_MISMATCH);
    w16(mapped + 0x54, 0xF0);
    CHECK(WkN6CarrierMatches(mapped, plan.ImageSize, &plan, out) == WKN6C_OK);
    mapped[0x148 + 40 + 39] &= 0x7F;                    /* a section of other rights, the same mark */
    CHECK(WkN6CarrierMatches(mapped, plan.ImageSize, &plan, NULL) == WKN6C_OK);
    CHECK(WkN6CarrierMatches(mapped, plan.ImageSize, &plan, out) == WKN6C_MISMATCH);
    mapped[0x148 + 40 + 39] |= 0x80;
    w32(mapped + 0x148 + 40 + 8, 0x800);                /* a section of other span */
    CHECK(WkN6CarrierMatches(mapped, plan.ImageSize, &plan, out) == WKN6C_MISMATCH);
    w32(mapped + 0x148 + 40 + 8, 0x1000);
    mapped[0x6001] ^= 1;                                /* trailer code */
    CHECK(WkN6CarrierMatches(mapped, plan.ImageSize, &plan, out) == WKN6C_MISMATCH);
    mapped[0x6001] ^= 1;
    CHECK(WkN6CarrierMatches(mapped, plan.ImageSize, &plan, out) == WKN6C_OK);
    CHECK(WkN6CarrierIsCarrier(out, plan.FileSize) == WKN6C_OK);
    CHECK(WkN6CarrierIsCarrier(vendorFile, sizeof(vendorFile)) == WKN6C_MISMATCH);
    CHECK(WkN6CarrierIsCarrier(out, 0x100) == WKN6C_MISMATCH);
    CHECK(WkN6CarrierIsMapped(mapped, plan.ImageSize) == WKN6C_OK);
    CHECK(WkN6CarrierIsMapped(mapped, plan.ImageSize + 0x1000) == WKN6C_MISMATCH);   /* not its SizeOfImage */
    CHECK(WkN6CarrierIsMapped(mapped, 0x100) == WKN6C_MISMATCH);
    mapped[0x148 + 200] = 'X';                          /* the last section is no trailer */
    CHECK(WkN6CarrierIsMapped(mapped, plan.ImageSize) == WKN6C_MISMATCH);
    mapped[0x148 + 200] = '.';
    w32(mapped + 0x148 + 200 + 36, 0x62000020);         /* a discardable last section: its bytes are not read */
    CHECK(WkN6CarrierIsMapped(mapped, plan.ImageSize) == WKN6C_MISMATCH);
    w32(mapped + 0x148 + 200 + 36, 0x60000020);
    w32(mapped + 0x148 + 200 + 8, 0x1000);              /* another extent */
    CHECK(WkN6CarrierIsMapped(mapped, plan.ImageSize) == WKN6C_MISMATCH);
    w32(mapped + 0x148 + 200 + 8, 0x40);
    CHECK(WkN6CarrierIsMapped(mapped, plan.ImageSize) == WKN6C_OK);
    w32(mapped + 0x148 + 200 + 36, 0x62000020);         /* the match reads no trailer byte of a discardable section */
    CHECK(WkN6CarrierMatches(mapped, plan.ImageSize, &plan, NULL) == WKN6C_MISMATCH);
    w32(mapped + 0x148 + 200 + 36, 0x60000020);
    CHECK(WkN6CarrierMatches(mapped, plan.ImageSize, &plan, NULL) == WKN6C_OK);
    CHECK(WkN6CarrierIsMapped(NULL, plan.ImageSize) == WKN6C_MISMATCH);
    mapped[0x6020] = 'X';
    CHECK(WkN6CarrierMatches(mapped, plan.ImageSize, &plan, out) == WKN6C_MISMATCH);
    CHECK(WkN6CarrierIsMapped(mapped, plan.ImageSize) == WKN6C_MISMATCH);
    memset(mapped, 0, plan.ImageSize);                  /* another driver's image */
    CHECK(WkN6CarrierIsMapped(mapped, plan.ImageSize) == WKN6C_MISMATCH);
    free(mapped);

    /* Sub-page alignment: every section's raw data present at its RVA; the first section right
     * after the headers. */
    makeVendor(TEST_MODULE, TEST_IMPORT);
    w32(vendorFile + 0x58 + 32, 0x200);
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_GAP);    /* .text at 0x1000: a hole */
    w32(vendorFile + 0x148 + 12, 0x400);
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_OK && plan.CopyStart == 0x400);
    CHECK(plan.FullRaw && plan.FileAlignment == 0x200 && plan.HeaderSize == 0x400 && plan.TrailerRva == 0x6000);
    CHECK(plan.ImageSize == 0x6200 && plan.FileSize == 0x6200);
    CHECK(WkN6CarrierWrite(vendorFile, sizeof(vendorFile), &plan, out, sizeof(out)) == WKN6C_OK);
    for (i = 0; i < 6; ++i) {
        sec = out + 0x148 + 40 * i;
        CHECK(r32(sec + 20) == r32(sec + 12) && r32(sec + 16) == (!i ? 0x1C00u : i < 5 ? 0x1000u : 0x200u));
    }
    CHECK(!memcmp(out + 0x6000, entry, sizeof(entry)) && r32(out + 0x58 + 64) == referenceChecksum(out, plan.FileSize));
    CHECK(r32(out + 0x58 + 32) == 0x200 && r32(out + 0x58 + 36) == 0x200);    /* below a page: file alignment = section alignment */
    CHECK(r32(out + 0x148 + 200 + 8) == 0x40);                                  /* the trailer's virtual size */
    CHECK(WkN6CarrierIsCarrier(out, plan.FileSize) == WKN6C_OK);
    w32(vendorFile + 0x58 + 56, 0x5E00);                /* a trailer that starts inside a 4 KB page */
    w32(vendorFile + 0x58 + 0xF0 + 160 + 8, 0x0E00);
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_OK && plan.TrailerRva == 0x5E00);
    CHECK(WkN6CarrierWrite(vendorFile, sizeof(vendorFile), &plan, out, sizeof(out)) == WKN6C_OK);
    CHECK(r32(out + 0x5E00 + 0x10) == 0x5000 && r32(out + 0x58 + 112 + 40) == 0x5E10);   /* the block names its page */
    for (i = 0x400; i < 0x5E00; ++i) if (out[i]) break;
    CHECK(i == 0x5E00);                                                         /* no vendor byte in the sections */

    /* Refusals. */
    makeVendor(TEST_MODULE, TEST_IMPORT);
    w32(vendorFile + 0x58 + 0xF0 + 40 + 12, 0x1000);            /* .rdata at .text's RVA: out of order */
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_LAYOUT);
    makeVendor(TEST_MODULE, TEST_IMPORT);
    w32(vendorFile + 0x58 + 0xF0 + 40 + 12, 0x2100);            /* unaligned */
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_LAYOUT);
    makeVendor(TEST_MODULE, TEST_IMPORT);
    w32(vendorFile + 0x58 + 0xF0 + 160 + 8, 0x1001);            /* .reloc past the image */
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_LAYOUT);
    makeVendor(TEST_MODULE, TEST_IMPORT);
    w32(vendorFile + 0x58 + 32, 0x200);
    w32(vendorFile + 0x58 + 0xF0 + 12, 0x200);                  /* the first section under the carrier's headers */
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_LAYOUT);
    makeVendor(TEST_MODULE, TEST_IMPORT);
    w32(vendorFile + 0x58 + 112 + 24, VENDOR_IMAGE - 8);         /* the exception directory past the image */
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_LAYOUT);
    makeVendor(TEST_MODULE, TEST_IMPORT);
    w32(vendorFile + 0x58 + 112 + 24, 0x200);                   /* the exception directory in the headers, below the copy */
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_LAYOUT);
    makeVendor(TEST_MODULE, TEST_IMPORT);
    w32(vendorFile + 0x58 + 56, 0x7FFFF000);                    /* the largest image whose carrier still fits 2 GB */
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_OK && plan.ImageSize == 0x80000000UL);
    w32(vendorFile + 0x58 + 56, 0x80000000UL);                  /* its trailer would pass 2 GB */
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_LAYOUT);
    makeVendor(TEST_MODULE, TEST_IMPORT);
    w32(vendorFile + 0x58 + 32, 0x200);                         /* sub-page: the file is as large as the image */
    w32(vendorFile + 0x148 + 12, 0x400);
    w32(vendorFile + 0x58 + 56, WKN6C_FILE_MAX - 0x200);
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_OK && plan.FileSize == WKN6C_FILE_MAX);
    w32(vendorFile + 0x58 + 56, WKN6C_FILE_MAX);                /* a file the loader could not read back as its own */
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_LAYOUT);
    makeVendor(TEST_MODULE, TEST_IMPORT);
    w16(vendorFile + 0x46, 96);                                 /* more sections than the carrier takes */
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_BAD_IMAGE);   /* the table runs past the file */
    makeVendor(TEST_MODULE, TEST_IMPORT);
    w32(vendorFile + 0x58 + 32, 0x1800);                        /* not a power of two */
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_LAYOUT);
    makeVendor(TEST_MODULE, TEST_IMPORT);
    w16(vendorFile + 0x46, 0);                                  /* no section */
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_LAYOUT);
    makeVendor(TEST_MODULE, TEST_IMPORT);
    w16(vendorFile + 0x58, 0x10B);                              /* PE32 */
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_BAD_IMAGE);
    makeVendor(TEST_MODULE, TEST_IMPORT);
    w16(vendorFile + 0x44, 0x14C);                              /* x86 machine */
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_BAD_IMAGE);
    makeVendor(TEST_MODULE, TEST_IMPORT);
    CHECK(WkN6CarrierPlan(vendorFile, 0x100, &plan) == WKN6C_BAD_IMAGE);       /* a valid image cut short */
    makeVendor(TEST_MODULE, TEST_IMPORT);
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_OK);
    w32(vendorFile + 0x58 + 56, VENDOR_IMAGE + 0x1000);         /* a plan of another file */
    CHECK(WkN6CarrierWrite(vendorFile, sizeof(vendorFile), &plan, out, sizeof(out)) == WKN6C_MISMATCH);
    makeVendor(TEST_MODULE, TEST_IMPORT);
    w32(vendorFile + 0x48, 0x1234);                             /* the same sizes, another time stamp */
    CHECK(WkN6CarrierWrite(vendorFile, sizeof(vendorFile), &plan, out, sizeof(out)) == WKN6C_MISMATCH);
}

/* A carrier of the vendor fixture as the system maps it, with the vendor image copied in. */
static unsigned char *mapWithVendor(WKN6_CARRIER *plan)
{
    static unsigned char out[0x8000];
    unsigned char *mapped;
    unsigned i;
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), plan) == WKN6C_OK);
    CHECK(WkN6CarrierWrite(vendorFile, sizeof(vendorFile), plan, out, sizeof(out)) == WKN6C_OK);
    mapped = calloc(1, plan->ImageSize);
    assert(mapped);
    memcpy(mapped, out, plan->HeaderSize);
    memcpy(mapped + plan->TrailerRva, out + plan->HeaderSize, 0x40);
    for (i = 0; i < 5; ++i) {
        const unsigned char *sec = vendorFile + 0x58 + 0xF0 + 40 * i;
        memcpy(mapped + r32(sec + 12), vendorFile + r32(sec + 20), r32(sec + 16));
    }
    return mapped;
}

/* WkN6CarrierCheckCode: the entry and unwind data where the system runs and finds them. */
static void codeCheck(void)
{
    WKN6_CARRIER plan;
    unsigned char *m;

    makeVendor(TEST_MODULE, TEST_IMPORT);
    m = mapWithVendor(&plan);
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_OK);
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize + 0x1000, m, &plan, 0x1000) == WKN6C_MISMATCH);
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x2000) == WKN6C_CODE);   /* entry in .rdata */
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x0FFF) == WKN6C_CODE);   /* entry below the copy */
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x6000) == WKN6C_CODE);   /* entry in the trailer */
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x4000) == WKN6C_OK);     /* WKINIT stays executable */
    w32(m + 0x148 + 36, r32(m + 0x148 + 36) & ~0x20000000UL);   /* .text code but not executable */
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_CODE);
    w32(m + 0x148 + 36, r32(m + 0x148 + 36) | 0x20000000UL);
    w32(m + 0x3014, 0x2050);                            /* handler in .rdata */
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_CODE);
    w32(m + 0x3014, 0x0800);                            /* handler in the carrier's headers */
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_CODE);
    w32(m + 0x3014, 0x1050);
    w32(m + 0x3008, 0x0200);                            /* unwind information in the headers, below the copy */
    m[0x200] = 0x01;
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_CODE);
    w32(m + 0x3008, 0x3011);                            /* unaligned unwind information */
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_CODE);
    w32(m + 0x3008, 0x3010);
    w32(m + 0x3004, 0x2040);                            /* a function reaching past .text */
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_CODE);
    w32(m + 0x3004, 0x1040);
    m[0x3010] = 0x01 | 5 << 3;                          /* a handler together with chained information */
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_CODE);
    m[0x3010] = 0x01 | 4 << 3;                          /* a chain back to its own entry */
    w32(m + 0x3014, 0x1000); w32(m + 0x3018, 0x1040); w32(m + 0x301C, 0x3010);
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_CODE);
    m[0x3010] = 0x01 | 2 << 3;                          /* a termination handler */
    w32(m + 0x3014, 0x1050);
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_OK);
    m[0x3010] = 0x01;                                   /* no handler: the codes alone */
    m[0x3012] = 2; m[0x3015] = 0x01; m[0x3017] = 0x00;  /* ALLOC_LARGE with its 16-bit operand */
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_OK);
    m[0x3012] = 1;                                      /* the operand outside the count */
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_CODE);
    m[0x3012] = 2; m[0x3015] = 0x21;                    /* ALLOC_LARGE operand info 2 */
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_CODE);
    m[0x3015] = 0x0B;                                   /* operation code 11 */
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_CODE);
    m[0x3015] = 0x06;                                   /* code 6: spare in the system's unwinder */
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_CODE);
    m[0x3015] = 0x07;                                   /* code 7: spare too */
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_CODE);
    m[0x3015] = 0x00; m[0x3017] = 0x00; m[0x3013] = 0x05;   /* a frame register named, never set */
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_CODE);
    m[0x3013] = 0;
    m[0x3015] = 0x03;                                   /* SET_FPREG with no frame register */
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_CODE);
    m[0x3013] = 0x05;                                   /* frame register rbp */
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_OK);
    m[0x3015] = 0x05; m[0x3012] = 2;                    /* SAVE_NONVOL_FAR needs three slots */
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_CODE);
    m[0x3013] = 0; m[0x3012] = 0;
    w32(m + 0x3014, 0x1050);                            /* the handler again */
    m[0x3010] = 0x01 | 1 << 3;
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_OK);
    {
        /* The bytes checked are the image's, the headers the carrier's. */
        unsigned char *other = malloc(plan.ImageSize);
        assert(other);
        memcpy(other, m, plan.ImageSize);
        w32(other + 0x3014, 0x2050);
        CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, other, &plan, 0x1000) == WKN6C_CODE);
        w32(other + 0x3014, 0x1050);
        w32(other + 0x148 + 36, 0x40000020);            /* the image's own headers are not read */
        CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, other, &plan, 0x1000) == WKN6C_OK);
        free(other);
    }
    m[0x3010] = 0x01 | 0x10 << 3;                       /* a flag bit version 1 does not define */
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_CODE);
    {
        static const unsigned char v1[] = { 1, 4, 1, 0, 4, 0x42, 0, 0 };
        static const unsigned char v2[] = { 2, 4, 3, 0, 1, 0x16, 0, 0x06, 4, 0x42, 0, 0 };
        static const unsigned char epilog[] = { 0x48, 0x83, 0xC4, 0x28, 0xC3 };

        m[0x1000] = 0x48; m[0x1001] = 0x83; m[0x1002] = 0xEC; m[0x1003] = 0x28;
        memset(m + 0x1004, 0x90, 0x37);
        memcpy(m + 0x103B, epilog, sizeof(epilog));
        memcpy(m + 0x3010, v1, sizeof(v1));
        CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_OK);
        CHECK(!memcmp(m + 0x3010, v1, sizeof(v1)));
        m[0x3010] = 3;
        CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_CODE);
        m[0x3010] = 2;                                  /* version 2 with only a version 1 operation */
        CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_CODE);
        memcpy(m + 0x3010, v2, sizeof(v2));              /* well-formed epilog metadata still refused */
        CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_CODE);
        CHECK(!memcmp(m + 0x3010, v2, sizeof(v2)));
    }
    free(m);

    /* Two entries: sorted, overlapping, out of order (the information moved past the table). */
    makeVendor(TEST_MODULE, TEST_IMPORT);
    w32(vendorFile + 0x58 + 112 + 28, 24);
    memset(vendorFile + 0x800 + 0x10, 0, 8);
    w32(vendorFile + 0x800 + 8, 0x3020);
    w32(vendorFile + 0x800 + 12, 0x1040); w32(vendorFile + 0x800 + 16, 0x1080); w32(vendorFile + 0x800 + 20, 0x3020);
    vendorFile[0x800 + 0x20] = 0x01 | 1 << 3;
    w32(vendorFile + 0x800 + 0x24, 0x1050);
    m = mapWithVendor(&plan);
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_OK);
    w32(m + 0x300C, 0x1020);
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_CODE);
    w32(m + 0x300C, 0x0F00); w32(m + 0x3010, 0x0F80);  /* the second before the first */
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_CODE);
    free(m);

    /* A chained record: names no frame register or its primary's, and need not set it. */
    makeVendor(TEST_MODULE, TEST_IMPORT);
    m = mapWithVendor(&plan);
    /* primary at 0x3010: frame rbp set by SET_FPREG, chained to the RUNTIME_FUNCTION at 0x3018,
     * whose information at 0x3030 names rbp too, with one PUSH_NONVOL */
    m[0x3010] = 0x01 | 4 << 3; m[0x3012] = 2; m[0x3013] = 0x05;
    m[0x3014] = 0; m[0x3015] = 0x03; m[0x3016] = 0; m[0x3017] = 0x00;
    w32(m + 0x3018, 0x1000); w32(m + 0x301C, 0x1040); w32(m + 0x3020, 0x3030);
    m[0x3030] = 0x01; m[0x3032] = 1; m[0x3033] = 0x05; m[0x3034] = 0; m[0x3035] = 0x00;
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_OK);
    m[0x3033] = 0x00;
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_OK);
    m[0x3033] = 0x03;                                   /* another frame register than the primary's */
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_CODE);
    m[0x3033] = 0x05; m[0x3035] = 0x07;                 /* a spare code in the chained record */
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_CODE);
    /* The entry's own record with UNW_FLAG_CHAININFO, naming rbp with no codes: the unwinder takes
     * its frame register without a scan, so no UWOP_SET_FPREG is needed. */
    m[0x3010] = 0x01 | 4 << 3; m[0x3012] = 0; m[0x3013] = 0x05;
    w32(m + 0x3014, 0x1000); w32(m + 0x3018, 0x1040); w32(m + 0x301C, 0x3030);
    m[0x3030] = 0x01; m[0x3032] = 1; m[0x3033] = 0x05; m[0x3034] = 0; m[0x3035] = 0x00;
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_OK);
    m[0x3010] = 0x01;                                   /* the same without CHAININFO: rbp named, never set */
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_CODE);
    free(m);

    /* No exception directory: only the entry is checked. */
    makeVendor(TEST_MODULE, TEST_IMPORT);
    w32(vendorFile + 0x58 + 112 + 24, 0); w32(vendorFile + 0x58 + 112 + 28, 0);
    m = mapWithVendor(&plan);
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_OK);
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x3000) == WKN6C_CODE);
    free(m);
}

/* The WKUNW section of record 0127, section 4.2: planned after the trailer, written with no raw
 * data, named by the exception directory, and checked from a pool table and then in the carrier. */
static void unwindSection(void)
{
    WKN6_CARRIER plan, other;
    static unsigned char out[0x10000];
    unsigned char *m, table[0x200];
    const unsigned char *opt = out + 0x58, *sec;
    unsigned i;

    makeVendor(TEST_MODULE, TEST_IMPORT);
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_OK && !plan.UnwRva && !plan.UnwSize);
    other = plan;
    CHECK(WkN6CarrierPlanUnwind(&other, 0x200, 13) == WKN6C_LAYOUT);           /* not whole entries */
    CHECK(WkN6CarrierPlanUnwind(&other, 0x200, 0) == WKN6C_LAYOUT);
    CHECK(WkN6CarrierPlanUnwind(&other, 0x18, 0x24) == WKN6C_LAYOUT);         /* entries past the section */
    CHECK(WkN6CarrierPlanUnwind(&other, WKN6C_UNWIND_MAX + 4, 12) == WKN6C_LAYOUT);
    other.CopyStart = 0x200;                                                   /* no room for one more header */
    CHECK(WkN6CarrierPlanUnwind(&other, 0x200, 12) == WKN6C_LAYOUT);
    CHECK(WkN6CarrierPlanUnwind(&plan, 0x200, 12) == WKN6C_OK);
    CHECK(WkN6CarrierPlanUnwind(&plan, 0x200, 12) == WKN6C_LAYOUT);           /* once */
    CHECK(plan.UnwRva == 0x7000 && plan.UnwSize == 0x200 && plan.ImageSize == 0x8000 && plan.FileSize == 0x600);
    CHECK(plan.ExceptionRva == 0x7000 && plan.ExceptionSize == 12 && plan.TrailerRva == 0x6000 && plan.HeaderSize == 0x400);
    CHECK(WkN6CarrierWrite(vendorFile, sizeof(vendorFile), &plan, out, sizeof(out)) == WKN6C_OK);
    CHECK(r16(out + 0x46) == 7 && r32(opt + 56) == 0x8000 && r32(opt + 16) == 0x6000);
    CHECK(r32(opt + 112 + 24) == 0x7000 && r32(opt + 112 + 28) == 12);
    sec = out + 0x148 + 40 * 6;
    CHECK(!memcmp(sec, "WKUNW\0\0\0", 8) && r32(sec + 8) == 0x200 && r32(sec + 12) == 0x7000);
    CHECK(!r32(sec + 16) && !r32(sec + 20) && r32(sec + 36) == WKN6C_UNWIND_RIGHTS);
    CHECK(!memcmp(out + 0x148 + 40 * 5, ".wktrail", 8));
    CHECK(r32(opt + 64) == referenceChecksum(out, plan.FileSize));
    CHECK(WkN6CarrierIsCarrier(out, plan.FileSize) == WKN6C_OK);
    other = plan;
    other.UnwSize = 0x1200;                                                    /* not the plan of its image size */
    CHECK(WkN6CarrierWrite(vendorFile, sizeof(vendorFile), &other, out + 0x8000, 0x8000) == WKN6C_MISMATCH);

    /* As the system maps it, with the vendor's bytes copied in. */
    m = calloc(1, plan.ImageSize);
    assert(m);
    memcpy(m, out, plan.HeaderSize);
    memcpy(m + plan.TrailerRva, out + plan.HeaderSize, 0x40);
    for (i = 0; i < 5; ++i) {
        const unsigned char *vs = vendorFile + 0x58 + 0xF0 + 40 * i;
        memcpy(m + r32(vs + 12), vendorFile + r32(vs + 20), r32(vs + 16));
    }
    CHECK(WkN6CarrierIsMapped(m, plan.ImageSize) == WKN6C_OK);
    CHECK(WkN6CarrierMatches(m, plan.ImageSize, &plan, out) == WKN6C_OK);
    {
        WKN6_CARRIER plain;
        CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plain) == WKN6C_OK);
        CHECK(WkN6CarrierMatches(m, plan.ImageSize, &plain, NULL) == WKN6C_MISMATCH);   /* a carrier of the other plan */
    }
    /* The table in pool: one entry for .text, its record (version 1, a handler) in the section. */
    memset(table, 0, sizeof(table));
    w32(table, 0x1000); w32(table + 4, 0x1040); w32(table + 8, 0x7010);
    table[0x10] = 0x01 | 1 << 3;
    w32(table + 0x14, 0x1050);
    CHECK(WkN6CarrierCheckCodeTable(m, plan.ImageSize, m, NULL, &plan, 0x1000) == WKN6C_MISMATCH);
    CHECK(WkN6CarrierCheckCodeTable(m, plan.ImageSize, m, table, &plan, 0x1000) == WKN6C_OK);
    /* The carrier's own section is still zero: its entry names no function. */
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_CODE);
    memcpy(m + 0x7000, table, sizeof(table));
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_OK);
    /* A record of the vendor's, in the copied range, may be named too. */
    w32(table + 8, 0x3010);
    CHECK(WkN6CarrierCheckCodeTable(m, plan.ImageSize, m, table, &plan, 0x1000) == WKN6C_OK);
    w32(table + 8, 0x7010);
    table[0x10] = 0x02 | 1 << 3;                                               /* version 2: refused */
    CHECK(WkN6CarrierCheckCodeTable(m, plan.ImageSize, m, table, &plan, 0x1000) == WKN6C_CODE);
    table[0x10] = 0x01 | 1 << 3;
    w32(table + 8, 0x71FC);                                                    /* a record whose codes run past the section */
    table[0x1FC] = 0x01; table[0x1FE] = 2;
    CHECK(WkN6CarrierCheckCodeTable(m, plan.ImageSize, m, table, &plan, 0x1000) == WKN6C_CODE);
    table[0x1FE] = 0;                                                          /* the same record with no codes fits */
    CHECK(WkN6CarrierCheckCodeTable(m, plan.ImageSize, m, table, &plan, 0x1000) == WKN6C_OK);
    table[0x1FC] = 0;
    w32(table + 8, 0x7200);                                                    /* a record at the section's end */
    CHECK(WkN6CarrierCheckCodeTable(m, plan.ImageSize, m, table, &plan, 0x1000) == WKN6C_CODE);
    w32(table + 8, 0x7010);
    w32(table + 0x14, 0x7100);                                                 /* a handler in the section */
    CHECK(WkN6CarrierCheckCodeTable(m, plan.ImageSize, m, table, &plan, 0x1000) == WKN6C_CODE);
    w32(table + 0x14, 0x1050);
    w32(table, 0x7020); w32(table + 4, 0x7030);                                /* a function in the section */
    CHECK(WkN6CarrierCheckCodeTable(m, plan.ImageSize, m, table, &plan, 0x1000) == WKN6C_CODE);
    w32(table, 0x1000); w32(table + 4, 0x1040);
    /* A chained entry in the section, naming a record in it. */
    table[0x10] = 0x01 | 4 << 3;
    w32(table + 0x14, 0x1000); w32(table + 0x18, 0x1040); w32(table + 0x1C, 0x7020);
    table[0x20] = 0x01;
    CHECK(WkN6CarrierCheckCodeTable(m, plan.ImageSize, m, table, &plan, 0x1000) == WKN6C_OK);
    w32(table + 0x1C, 0x7200);                                                 /* past the section */
    CHECK(WkN6CarrierCheckCodeTable(m, plan.ImageSize, m, table, &plan, 0x1000) == WKN6C_CODE);
    /* The trailer found before a WKUNW section only with the section's own rights. */
    w32(m + 0x148 + 40 * 6 + 36, 0xE0000020);
    CHECK(WkN6CarrierIsMapped(m, plan.ImageSize) == WKN6C_MISMATCH);
    free(m);

    /* Below a page the section's bytes are in the file, zero, at its RVA. */
    makeVendor(TEST_MODULE, TEST_IMPORT);
    w32(vendorFile + 0x58 + 32, 0x200);
    w32(vendorFile + 0x148 + 12, 0x400);
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_OK && plan.FullRaw);
    CHECK(WkN6CarrierPlanUnwind(&plan, 0x210, 12) == WKN6C_OK);
    CHECK(plan.UnwRva == 0x6200 && plan.ImageSize == 0x6600 && plan.FileSize == 0x6600);
    memset(out, 0xAA, sizeof(out));
    CHECK(WkN6CarrierWrite(vendorFile, sizeof(vendorFile), &plan, out, sizeof(out)) == WKN6C_OK);
    sec = out + 0x148 + 40 * 6;
    CHECK(r32(sec + 12) == 0x6200 && r32(sec + 16) == 0x400 && r32(sec + 20) == 0x6200);
    for (i = 0x6200; i < 0x6600; ++i) if (out[i]) break;
    CHECK(i == 0x6600);
    CHECK(WkN6CarrierIsCarrier(out, plan.FileSize) == WKN6C_OK);
}

static void appendText(WCHAR *to, unsigned *n, const WCHAR *from)
{
    while (*from) to[(*n)++] = *from++;
    to[*n] = 0;
}

/* A start and stop of the service named service, its carrier expected under carrier: the key beside
 * the service's, the file in System32\\Drivers and the driver object all carry that name. */
static void hashedName(const WCHAR *service, const WCHAR *carrier)
{
    static WCHAR path[200], key[200], file[200], object[120];
    static const WCHAR services[] = L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\";
    const WCHAR *saved[3];
    unsigned n;

    saved[0] = keyName; saved[1] = carrierName; saved[2] = objectName;
    n = 0; appendText(path, &n, services); appendText(path, &n, service);
    n = 0; appendText(key, &n, services); appendText(key, &n, carrier); appendText(key, &n, L"_wkc");
    n = 0; appendText(file, &n, L"\\SystemRoot\\System32\\Drivers\\"); appendText(file, &n, carrier);
    appendText(file, &n, L"_wkc.sys");
    n = 0; appendText(object, &n, L"\\Driver\\"); appendText(object, &n, carrier); appendText(object, &n, L"_wkc");
    keyName = key;
    carrierName = file;
    objectName = object;
    reset();
    RtlInitUnicodeString(&registryPath, path);
    CHECK(startCarrier() == STATUS_SUCCESS);
    CHECK(!said("carrier refused") && loads == 1 && carrierReferences == 1 && keyMarked && carrierFileBytes);
    stopCarrier();
    CHECK(unloads == 1 && keyDeletes == 1 && fileDeletes == 1 && !mappedCarrier && !carrierReferences);
    keyName = saved[0]; carrierName = saved[1]; objectName = saved[2];
}

static void reuseAndStale(void)
{
    /* An unload that fails leaves the carrier listed; the next start reuses it. */
    reset();
    unloadFails = 1;
    CHECK(startCarrier() == STATUS_SUCCESS);
    stopCarrier();
    CHECK(mappedCarrier && unloads == 1 && said("carrier test: carrier unload status=c0000001\n"));
    CHECK(!keyDeletes && !fileDeletes);                 /* kept for the next start and a later unload */
    reset();
    CHECK(startCarrier() == STATUS_SUCCESS);
    CHECK(said("carrier test: carrier reused\n") && !loads && carrierReferences == 1);
    stopCarrier();
    CHECK(!mappedCarrier && unloads == 1 && keyDeletes == 1 && fileDeletes == 1);

    /* A carrier of another vendor build is unloaded and replaced. */
    reset();
    unloadFails = 1;
    CHECK(startCarrier() == STATUS_SUCCESS);
    stopCarrier();
    reset();
    w32(vendorFile + 0x48, 0x12345678);
    CHECK(startCarrier() == STATUS_SUCCESS);
    CHECK(said("carrier test: carrier stale\n") && unloads == 1 && loads == 1);
    CHECK(!memcmp(mappedCarrier + 0x6020 + 24, "\x78\x56\x34\x12", 4));
    stopCarrier();
    CHECK(!mappedCarrier);
}

static void refusals(void)
{
    /* The system loader refuses the carrier. */
    reset();
    loadFails = 1;
    CHECK(startCarrier() == STATUS_UNSUCCESSFUL);
    CHECK(said("carrier test: carrier load status=c0000001\n") && !unloads && !mappedCarrier);
    CHECK(keyDeletes == 1 && fileDeletes == 1);   /* nothing left behind */

    /* The driver object's image is a carrier, not the one planned: unloaded, key and file gone. */
    reset();
    loadAlters = 1;
    CHECK(startCarrier() == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(said("carrier test: carrier mismatch\n") && unloads == 1 && !mappedCarrier);
    CHECK(keyDeletes == 1 && fileDeletes == 1 && !carrierReferences);

    /* The driver object's image is not known to be a carrier (its size is not the image's): nothing
     * unloaded or removed. */
    reset();
    sizeSkew = 1;
    CHECK(startCarrier() == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(said("carrier test: carrier mismatch\n") && said("carrier test: carrier kept status=00000000\n") && !unloads);
    CHECK(mappedCarrier && !keyDeletes && !fileDeletes && !carrierReferences);
    dropCarrier();
    keyExists = keyHasPath = keyMarked = 0;
    free(carrierFileBytes);
    carrierFileBytes = NULL;

    /* A stale carrier that will not unload: nothing written over it, the start refused. */
    reset();
    unloadFails = 1;
    CHECK(startCarrier() == STATUS_SUCCESS);
    stopCarrier();
    reset();
    unloadFails = 1;
    w32(vendorFile + 0x48, 0x12345678);
    free(carrierFileBytes);
    carrierFileBytes = NULL;
    CHECK(startCarrier() == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(said("carrier test: carrier stale\n") && unloads == 1 && !loads && !carrierFileBytes && mappedCarrier);
    CHECK(said("carrier test: carrier kept status=00000000\n") && !carrierReferences);
    CHECK(!keyDeletes && !fileDeletes);
    unloadFails = 0;
    dropCarrier();
    keyExists = keyHasPath = keyMarked = 0;

    /* A service name with a space, and ones of more than 64 characters: the carrier is named after
     * the name's first 40 characters, '_' for each other than [A-Za-z0-9_.-], '~' and the name's
     * 64-bit FNV-1a (the expected names computed apart from the code under test). */
    hashedName(L"Bad Name", L"Bad_Name~b0ae703ec94a222d");
    hashedName(L"{4D36E972-E325-11CE-BFC1-08002BE10318} Very Long Service Name Beyond Sixty-Four Characters",
               L"_4D36E972-E325-11CE-BFC1-08002BE10318__V~55fcaec7884df095");
    hashedName(L"AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA",
               L"AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA~0f69589e3840fee4");
    /* 64 characters of [A-Za-z0-9_.-]: the name itself. */
    hashedName(L"AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA",
               L"AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA");
    /* A registry path with no last part: refused, nothing written. */
    reset();
    RtlInitUnicodeString(&registryPath, L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\");
    CHECK(startCarrier() == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(said("carrier test: carrier refused: service name\n") && !loads);

    /* A layout the carrier cannot hold (the binder reads no alignment). */
    reset();
    w32(vendorFile + 0x58 + 32, 0x1800);
    CHECK(startCarrier() == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(said("carrier test: carrier plan status=00000002") && !loads);

    /* A first section past the carrier's headers: refused in the plan with its own line. */
    reset();
    w32(vendorFile + 0x58 + 32, 0x200);
    CHECK(startCarrier() == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(said("carrier test: carrier plan status=00000006") && !loads);
    CHECK(said("carrier test: carrier refused: the vendor's first section is past the carrier's headers\n"));
}

/* Names another driver holds are never written over or deleted (record 0121, section 3). */
static void ownership(void)
{
    static const unsigned char other[] = "MZ another driver's file";
    unsigned char kept[0x600];

    /* Another file at the carrier's name (no key or file of the carrier's left by the cases before). */
    keyExists = keyHasPath = keyMarked = 0;
    free(carrierFileBytes);
    carrierFileBytes = NULL;
    reset();
    putFile(other, sizeof(other));
    fileForeign = 1;
    CHECK(startCarrier() == STATUS_OBJECT_NAME_COLLISION);
    CHECK(said("carrier test: carrier refused: its file name holds another file\n") && !loads && !keyExists);
    CHECK(carrierFileBytes && carrierFileSize == sizeof(other) && !memcmp(carrierFileBytes, other, sizeof(other)));
    CHECK(!fileDeletes && !keyDeletes);
    free(carrierFileBytes);
    carrierFileBytes = NULL;
    fileForeign = 0;

    /* Another driver's key at the carrier's name: the carrier's own file goes, the key stays. */
    reset();
    keyExists = keyForeign = 1;
    CHECK(startCarrier() == STATUS_OBJECT_NAME_COLLISION);
    CHECK(said("carrier test: carrier refused: its service key belongs to another driver\n") && !loads);
    CHECK(keyExists && keyForeign && !keyDeletes && fileDeletes == 1 && !carrierFileBytes);
    keyExists = keyForeign = 0;

    /* A carrier's key at the name that serves another service (two names of one carrier name): refused as
     * another driver's, its key kept. */
    reset();
    keyExists = keyMarked = keyHasPath = keyOtherService = 1;
    CHECK(startCarrier() == STATUS_OBJECT_NAME_COLLISION);
    CHECK(said("carrier test: carrier refused: its service key belongs to another driver\n") && !loads);
    CHECK(keyExists && keyOtherService && !keyDeletes && fileDeletes == 1 && !carrierFileBytes);
    keyExists = keyMarked = keyHasPath = keyOtherService = 0;
    /* A marked key with no WkCarService (no service named): refused the same way. */
    reset();
    keyExists = keyMarked = keyHasPath = keyNoService = 1;
    CHECK(startCarrier() == STATUS_OBJECT_NAME_COLLISION);
    CHECK(said("carrier test: carrier refused: its service key belongs to another driver\n") && !loads);
    CHECK(keyExists && !keyDeletes && fileDeletes == 1 && !carrierFileBytes);
    keyExists = keyMarked = keyHasPath = keyNoService = 0;

    /* The carrier's own file and key left by an earlier start (a reset of the system kept the file): taken. */
    reset();
    CHECK(startCarrier() == STATUS_SUCCESS);
    memcpy(kept, carrierFileBytes, sizeof(kept));
    unloadFails = 1;
    stopCarrier();
    dropCarrier();                                      /* the system restarted: the module is gone, file and key are not */
    reset();
    CHECK(keyExists && keyHasPath && carrierFileBytes);
    CHECK(startCarrier() == STATUS_SUCCESS);
    CHECK(loads == 1 && !said("refused") && !memcmp(carrierFileBytes, kept, sizeof(kept)));
    stopCarrier();
    CHECK(!mappedCarrier && !keyExists && !carrierFileBytes);

    /* A driver lookup that fails is not an absence: nothing is written. */
    reset();
    queryFails = 1;
    CHECK(startCarrier() == STATUS_UNSUCCESSFUL);
    CHECK(said("carrier test: carrier refused: driver lookup status=c0000001\n"));
    CHECK(!loads && !carrierFileBytes && !keyExists);

    /* A load that reports success and lists nothing: the key and file go. */
    reset();
    loadNoMap = 1;
    CHECK(startCarrier() == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(said("carrier test: carrier mismatch\n") && !unloads && !keyExists && !carrierFileBytes);
    CHECK(!carrier.Base && !carrier.Object);
    loadNoMap = 0;

    /* Another file at the carrier's name with another driver's key naming it (no mark): neither
     * is written over or deleted. */
    reset();
    putFile(other, sizeof(other));
    fileForeign = 1;
    keyExists = keyPathOnly = 1;
    CHECK(startCarrier() == STATUS_OBJECT_NAME_COLLISION);
    CHECK(said("carrier test: carrier refused: its file name holds another file\n") && !loads);
    CHECK(keyExists && carrierFileBytes && !keyDeletes && !fileDeletes);
    /* The same key with the carrier's own file: the file goes, the key stays. */
    free(carrierFileBytes);
    carrierFileBytes = NULL;
    reset();
    keyPathOnly = 1;
    CHECK(startCarrier() == STATUS_OBJECT_NAME_COLLISION);
    CHECK(said("carrier test: carrier refused: its service key belongs to another driver\n"));
    CHECK(keyExists && !keyDeletes && fileDeletes == 1 && !carrierFileBytes);
    keyExists = keyPathOnly = 0;

    /* An empty file at the carrier's name (a write a crash cut short) and a zeroed one: not provably
     * the carrier's, never written over or deleted. */
    reset();
    putFile(other, 0);
    CHECK(startCarrier() == STATUS_OBJECT_NAME_COLLISION);
    CHECK(said("carrier test: carrier file size refused status=00000000\n") && carrierFileBytes && !carrierFileSize);
    CHECK(!fileDeletes && !loads);
    {
        unsigned char zeros[0x600];
        memset(zeros, 0, sizeof(zeros));
        reset();
        putFile(zeros, sizeof(zeros));
        CHECK(startCarrier() == STATUS_OBJECT_NAME_COLLISION);
        CHECK(said("carrier test: carrier file is not a carrier\n") && carrierFileSize == sizeof(zeros));
        CHECK(!fileDeletes && !loads);
    }
    free(carrierFileBytes);
    carrierFileBytes = NULL;
    carrierFileSize = 0;

    /* The carrier's own key left by an earlier start, another file at the name: the attempt took
     * neither, so neither goes. */
    reset();
    putFile(other, sizeof(other));
    fileForeign = 1;
    keyExists = keyMarked = keyHasPath = 1;
    CHECK(startCarrier() == STATUS_OBJECT_NAME_COLLISION);
    CHECK(keyExists && keyMarked && carrierFileBytes && !keyDeletes && !fileDeletes && !loads);
    free(carrierFileBytes);
    carrierFileBytes = NULL;
    fileForeign = 0;
    keyExists = keyMarked = keyHasPath = 0;
}

/* A loaded driver of the carrier's name is used or unloaded only if it is the carrier. */
static void identity(void)
{
    /* Another driver's image under the name, with another driver's key: never unloaded. */
    reset();
    mappedSize = 0x7000;
    mappedCarrier = calloc(1, mappedSize);
    assert(mappedCarrier);
    carrierNamed = 1;
    keyExists = keyForeign = 1;
    CHECK(startCarrier() == STATUS_OBJECT_NAME_COLLISION);
    CHECK(said("carrier test: carrier refused: a driver of its name is not a carrier\n"));
    CHECK(!unloads && !loads && !keyDeletes && !fileDeletes && mappedCarrier && !carrierReferences);
    /* The same image with a key of the carrier's: still not unloaded. */
    reset();
    keyForeign = 0;
    keyMarked = keyHasPath = 1;
    CHECK(startCarrier() == STATUS_OBJECT_NAME_COLLISION && !unloads && !keyDeletes);
    dropCarrier();
    keyExists = keyMarked = keyHasPath = 0;

    /* A marked key with an ObjectName: the system would name its driver otherwise; not the carrier's. */
    reset();
    keyExists = keyMarked = keyHasPath = keyObjectName = 1;
    CHECK(startCarrier() == STATUS_OBJECT_NAME_COLLISION);
    CHECK(said("carrier test: carrier refused: its service key belongs to another driver\n") && !loads && !keyDeletes);
    keyExists = keyMarked = keyHasPath = 0;

    /* An ObjectName added to the key while the carrier runs: the stop unloads nothing and keeps all. */
    reset();
    CHECK(startCarrier() == STATUS_SUCCESS);
    keyObjectName = 1;
    stopCarrier();
    CHECK(said("carrier test: carrier unload refused: its key is not the carrier's\n") && !unloads);
    CHECK(mappedCarrier && keyExists && carrierFileBytes && !keyDeletes && !fileDeletes && !carrierReferences);
    keyObjectName = 0;
    reset();
    CHECK(startCarrier() == STATUS_SUCCESS && said("carrier test: carrier reused\n"));
    stopCarrier();
    CHECK(!mappedCarrier && !keyExists && !carrierFileBytes);

    /* The key's Type changed while the carrier runs (a file system driver is named elsewhere): the
     * stop unloads nothing. */
    reset();
    CHECK(startCarrier() == STATUS_SUCCESS);
    keyTypeFs = 1;
    stopCarrier();
    CHECK(said("carrier test: carrier unload refused: its key is not the carrier's\n") && !unloads && mappedCarrier);
    keyTypeFs = 0;
    reset();
    CHECK(startCarrier() == STATUS_SUCCESS && said("carrier test: carrier reused\n"));
    stopCarrier();
    CHECK(!mappedCarrier && !keyExists && !carrierFileBytes);

    /* Another object under the name at the stop: not the one held, nothing unloaded. */
    reset();
    CHECK(startCarrier() == STATUS_SUCCESS);
    objectSwapped = 1;
    stopCarrier();
    CHECK(said("carrier test: carrier unload refused: its name is not the carrier held\n") && !unloads && mappedCarrier);
    CHECK(!otherReferences && !carrierReferences && keyExists && carrierFileBytes);
    objectSwapped = 0;
    reset();
    CHECK(startCarrier() == STATUS_SUCCESS && said("carrier test: carrier reused\n"));
    stopCarrier();
    CHECK(!mappedCarrier && !keyExists && !carrierFileBytes);

    /* A carrier loaded under the name but with another driver's key: refused, not unloaded. */
    reset();
    CHECK(startCarrier() == STATUS_SUCCESS);
    unloadFails = 1;
    stopCarrier();
    reset();
    keyMarked = 0;
    keyHasPath = 0;
    keyForeign = 1;
    CHECK(startCarrier() == STATUS_OBJECT_NAME_COLLISION);
    CHECK(said("carrier test: carrier refused: a driver of its name is not a carrier\n") && !unloads && mappedCarrier);
    dropCarrier();
    keyExists = keyForeign = 0;
    free(carrierFileBytes);
    carrierFileBytes = NULL;
}

/* The key and file go only once no driver of the carrier's name is found. */
static void cleanups(void)
{
    /* A load that fails with the image loaded (STATUS_IMAGE_ALREADY_LOADED): kept. */
    reset();
    loadLeaves = 1;
    CHECK(startCarrier() == (NTSTATUS)STATUS_IMAGE_ALREADY_LOADED);
    CHECK(said("carrier test: carrier kept status=00000000\n") && !keyDeletes && !fileDeletes && keyExists && carrierFileBytes);
    CHECK(mappedCarrier && !carrierReferences);
    /* The next start finds it loaded and reuses it. */
    reset();
    CHECK(startCarrier() == STATUS_SUCCESS && said("carrier test: carrier reused\n") && !loads);
    stopCarrier();
    CHECK(!mappedCarrier && keyDeletes == 1 && fileDeletes == 1);

    /* An unload that succeeds while another holder keeps the image mapped: the key goes, the
     * file the system still maps is kept, and the next start writes it over. */
    reset();
    CHECK(startCarrier() == STATUS_SUCCESS);
    otherHolds = 1;
    stopCarrier();
    CHECK(unloads == 1 && mappedCarrier && !carrierNamed && keyDeletes == 1 && !fileDeletes && carrierFileBytes);
    CHECK(said("carrier test: carrier file kept status=c0000121\n"));
    otherHolds = 0;
    settle();
    CHECK(!mappedCarrier);
    reset();
    CHECK(startCarrier() == STATUS_SUCCESS && loads == 1 && !said("refused"));
    stopCarrier();
    CHECK(!mappedCarrier && !keyExists && !carrierFileBytes);

    /* A driver lookup that fails after a load: what the name loaded is not known, so nothing is
     * unloaded and key and file are kept; the next start reuses the carrier. */
    reset();
    lookupFailsAfterLoad = 1;
    CHECK(startCarrier() == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(said("carrier test: carrier mismatch\n") && said("carrier test: carrier kept status=c0000001\n") && !unloads);
    CHECK(!keyDeletes && !fileDeletes && mappedCarrier && !carrierReferences);
    reset();
    CHECK(startCarrier() == STATUS_SUCCESS && said("carrier test: carrier reused\n"));
    stopCarrier();
    CHECK(!mappedCarrier && !keyExists && !carrierFileBytes);

    /* Another driver's image under the name after the load: not unloaded, nothing removed. */
    reset();
    foreignAfterLoad = 1;
    CHECK(startCarrier() == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(said("carrier test: carrier mismatch\n") && !unloads && !keyDeletes && !fileDeletes && !carrierReferences);
    reset();
    CHECK(startCarrier() == STATUS_SUCCESS && said("carrier test: carrier reused\n"));
    stopCarrier();
    CHECK(!mappedCarrier && !keyExists && !carrierFileBytes);
}

/* A failed file or key write rolls back what the attempt created. */
static void rollbacks(void)
{
    keyExists = keyHasPath = keyMarked = 0;
    free(carrierFileBytes);
    carrierFileBytes = NULL;
    dropCarrier();

    reset();
    writeFails = 1;
    CHECK(startCarrier() == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(!carrierFileBytes && fileDeletes == 1 && !keyExists && !loads);

    reset();
    setValueFails = 1;                                  /* ImagePath, after the mark */
    CHECK(startCarrier() == STATUS_UNSUCCESSFUL);
    CHECK(!keyExists && keyDeletes == 1 && !carrierFileBytes && fileDeletes == 1 && !loads);

    reset();
    setValueFails = 2;                                  /* the third value, after ImagePath */
    CHECK(startCarrier() == STATUS_UNSUCCESSFUL);
    CHECK(!keyExists && keyDeletes == 1 && !carrierFileBytes && fileDeletes == 1 && !loads);

    /* A key at the carrier's name with no ImagePath is no one the route knows: refused, kept. */
    reset();
    keyExists = 1;
    keyHasPath = 0;
    CHECK(startCarrier() == STATUS_OBJECT_NAME_COLLISION);
    CHECK(keyExists && !keyDeletes && !loads && !carrierFileBytes);
    keyExists = 0;
}

/* Model the two reads and the owner's loader entry through the same
 * transaction as WkWdfH. The loader carrier goes through the actual shared
 * load/unload code. The injected library bind failure happens before the
 * library needs a carrier of its own. */
typedef struct {
    UCHAR Expected[32];
    WK_CARRIER Carrier;
} WK_WDF_IMAGE;
static WK_WDF_IMAGE loader, library;
static WK_WDF_IMAGE *alteredImage;
static unsigned pairReads, pairEntries;
static int failLibraryBind;

static size_t RtlCompareMemory(const UCHAR *a, const UCHAR *b, size_t bytes)
{
    size_t i;
    for (i = 0; i < bytes && a[i] == b[i]; ++i) {}
    return i;
}

#include "../kmdf/wkwdfverify.h"

static NTSTATUS readPairImage(const WK_WDF_IMAGE *image, PUCHAR *file, PULONG bytes)
{
    NTSTATUS status;

    ++pairReads;
    CHECK(!loads && !mappedCarrier && !carrierFileBytes && !keyExists);
    *bytes = sizeof(vendorFile);
    *file = ExAllocatePoolWithTag(PagedPool, *bytes, TEST_POOL_TAG);
    memcpy(*file, vendorFile, *bytes);
    if (image == &library) (*file)[0x20] ^= 2;
    if (image == alteredImage) (*file)[0x20] ^= 1;
    status = verifyImageHash(*file, *bytes, image->Expected);
    if (!NT_SUCCESS(status)) {
        ExFreePool(*file);
        *file = NULL;
    }
    return status;
}

static NTSTATUS enterLoader(void);
static NTSTATUS mapImage(WK_WDF_IMAGE *image, NTSTATUS (*init)(void),
                         const UCHAR *file, ULONG bytes)
{
    NTSTATUS status;

    CHECK(image == &loader && pairReads == 2 && bytes == sizeof(vendorFile));
    status = WkCarLoad(&image->Carrier, &registryPath, file, bytes, 0, 0, 0);
    return NT_SUCCESS(status) ? init() : status;
}

static void releaseCarrier(WK_WDF_IMAGE *image)
{
    if (image->Carrier.Base) CHECK(WkCarUnload(&image->Carrier) == STATUS_SUCCESS);
}

#define readImage readPairImage
#include "../kmdf/wkwdfpair.h"
#undef readImage

static NTSTATUS enterLoader(void)
{
    ++pairEntries;
    CHECK(loads == 1 && mappedCarrier && carrierFileBytes && keyExists);
    CHECK(verifiedLibrary && verifiedLibraryBytes == sizeof(vendorFile));
    CHECK(verifyImageHash(verifiedLibrary, verifiedLibraryBytes, library.Expected) == STATUS_SUCCESS);
    return failLibraryBind ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}

static void ownPairRollback(void)
{
    static WCHAR path[] = L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\WkWdfLdr";
    const WCHAR *savedKey = keyName, *savedFile = carrierName, *savedObject = objectName;
    unsigned i;

    keyName = L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\WkWdfLdr_wkc";
    carrierName = L"\\SystemRoot\\System32\\Drivers\\WkWdfLdr_wkc.sys";
    objectName = L"\\Driver\\WkWdfLdr_wkc";
    reset();
    makeVendor(TEST_MODULE, TEST_IMPORT);
    WkSha256(vendorFile, sizeof(vendorFile), loader.Expected);
    vendorFile[0x20] ^= 2;
    WkSha256(vendorFile, sizeof(vendorFile), library.Expected);
    vendorFile[0x20] ^= 2;
    for (i = 0; i < 3; ++i) {
        reset();
        RtlInitUnicodeString(&registryPath, path);
        pairReads = pairEntries = 0;
        alteredImage = i == 0 ? &loader : i == 1 ? &library : NULL;
        failLibraryBind = i == 2;
        CHECK(mapPair() == (failLibraryBind ? STATUS_UNSUCCESSFUL : WK_WDF_BAD_HASH));
        CHECK(pairReads == (i == 0 ? 1U : 2U) && pairEntries == (unsigned)failLibraryBind);
        CHECK(loads == (unsigned)failLibraryBind && unloads == loads);
        CHECK(keyDeletes == loads && fileDeletes == loads);
        CHECK(!mappedCarrier && !carrierFileBytes && !keyExists && !carrierReferences);
        CHECK(!allocations && !handles && !verifiedLibrary);
    }
    /* A live carrier belonging to another attempt must keep its reference,
     * file and key when the transactional owner refuses the name. */
    reset();
    RtlInitUnicodeString(&registryPath, path);
    {
        WK_CARRIER held = { 0 }, refused = { 0 };
        CHECK(WkCarLoad(&held, &registryPath, vendorFile, sizeof(vendorFile), 0, 0, 0)
              == STATUS_SUCCESS);
        CHECK(WkCarLoad(&refused, &registryPath, vendorFile, sizeof(vendorFile), 0, 0, 0)
              == STATUS_OBJECT_NAME_COLLISION);
        CHECK(!refused.Base && !refused.Object && carrierReferences == 1);
        CHECK(loads == 1 && !unloads && !keyDeletes && !fileDeletes);
        CHECK(mappedCarrier && keyExists && carrierFileBytes);
        CHECK(WkCarUnload(&held) == STATUS_SUCCESS);
        CHECK(unloads == 1 && keyDeletes == 1 && fileDeletes == 1);
        CHECK(!mappedCarrier && !keyExists && !carrierFileBytes && !carrierReferences);
    }
    keyName = savedKey;
    carrierName = savedFile;
    objectName = savedObject;
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    generator();
    codeCheck();
    unwindSection();
    unwindLookup();
    reuseAndStale();
    refusals();
    ownership();
    identity();
    cleanups();
    rollbacks();
    ownPairRollback();
    free(carrierFileBytes);
    printf("wkcarrier_test: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
