/* Host test of route C's x64 carrier (design record 0121): the carrier image
 * built from PE32+ vendor fixtures, and the loader's carrier path over fakes
 * of the registry, the file system, the system loader, the module list and
 * the system's function table.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wkn6load_host.h"

#define WKN6_TEST
#include "../ndis/wkn6wdf.c"
#include "../ndis/wkn6load.c"

/* WKN6.SYS's own routines for Windows 7's four usbd.sys names (ndis/wkn6usbd.c, held to Windows 7's answers by
 * qa/usbd_w7_test.c): here a token for each name. */
static int ownValidate, ownGetValue, ownPdoParameter, ownBusTime;
PVOID WkN6UsbdOwn(const char *name)
{
    if (!name) return NULL;
    if (!strcmp(name, "USBD_ValidateConfigurationDescriptor")) return &ownValidate;
    if (!strcmp(name, "USBD_GetRegistryKeyValue")) return &ownGetValue;
    if (!strcmp(name, "USBD_GetPdoRegistryParameter")) return &ownPdoParameter;
    if (!strcmp(name, "USBD_QueryBusTime")) return &ownBusTime;
    return NULL;
}

static unsigned checks, failures;
#define CHECK(x) do { ++checks; if (!(x)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)

#define VENDOR_BYTES 0xE00
#define VENDOR_IMAGE 0x6000
#define LAYER_REGISTER_NAME "NdisMRegisterMiniportDriver"

static void w16(unsigned char *p, unsigned v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); }
static void w32(unsigned char *p, unsigned long v) { w16(p, (unsigned)(v & 0xFFFF)); w16(p + 2, (unsigned)(v >> 16)); }
static void w64(unsigned char *p, uint64_t v) { w32(p, (unsigned long)v); w32(p + 4, (unsigned long)(v >> 32)); }
static unsigned long r32(const unsigned char *p) { return p[0] | (unsigned long)p[1] << 8 | (unsigned long)p[2] << 16 | (unsigned long)p[3] << 24; }
static unsigned r16(const unsigned char *p) { return p[0] | (unsigned)p[1] << 8; }
static uint64_t r64(const unsigned char *p) { return r32(p) | (uint64_t)r32(p + 4) << 32; }

/* ---- the vendor fixture: a PE32+ driver with imports, a relocation, unwind data with a handler ---- */

static unsigned char vendorFile[VENDOR_BYTES];

static void vendorSection(unsigned index, const char *name, unsigned long va, unsigned long raw, unsigned long ptr,
                          unsigned long flags)
{
    unsigned char *sec = vendorFile + 0x58 + 0xF0 + 40 * index;
    memcpy(sec, name, strlen(name));
    w32(sec + 8, 0x200);
    w32(sec + 12, va);
    w32(sec + 16, raw);
    w32(sec + 20, ptr);
    w32(sec + 36, flags);
}

/* Sections: .text 0x1000, .rdata 0x2000 (imports), .pdata 0x3000, INIT 0x4000, .reloc 0x5000. */
static void makeVendor(const char *ndisName)
{
    unsigned char *opt = vendorFile + 0x58, *rdata = vendorFile + 0x600, *pdata = vendorFile + 0x800;
    unsigned char *reloc = vendorFile + 0xC00, *text = vendorFile + 0x400;

    memset(vendorFile, 0, sizeof(vendorFile));
    vendorFile[0] = 'M'; vendorFile[1] = 'Z';
    w32(vendorFile + 0x3C, 0x40);
    w32(vendorFile + 0x40, 0x4550);
    w16(vendorFile + 0x44, 0x8664);
    w16(vendorFile + 0x46, 5);
    w32(vendorFile + 0x48, 0x5EED5EED);                 /* time stamp */
    w16(vendorFile + 0x54, 0xF0);
    w16(vendorFile + 0x56, 0x22);
    w16(opt, 0x20B);
    w32(opt + 16, 0x1000);                              /* entry */
    w64(opt + 24, 0x10000);                             /* preferred base */
    w32(opt + 32, 0x1000);
    w32(opt + 36, 0x200);
    w32(opt + 56, VENDOR_IMAGE);
    w32(opt + 60, 0x400);
    w32(opt + 64, 0xC0FFEE);                            /* checksum */
    w32(opt + 108, 16);
    w32(opt + 112 + 8, 0x2000); w32(opt + 112 + 12, 60);        /* imports */
    w32(opt + 112 + 24, 0x3000); w32(opt + 112 + 28, 12);       /* exceptions */
    w32(opt + 112 + 40, 0x5000); w32(opt + 112 + 44, 12);       /* relocations */
    vendorSection(0, ".text", 0x1000, 0x200, 0x400, 0x60000020);
    vendorSection(1, ".rdata", 0x2000, 0x200, 0x600, 0x40000040);
    vendorSection(2, ".pdata", 0x3000, 0x200, 0x800, 0x40000040);
    vendorSection(3, "INIT", 0x4000, 0x200, 0xA00, 0xE2000020);
    vendorSection(4, ".reloc", 0x5000, 0x200, 0xC00, 0x42000040);
    w64(text + 0x100, 0x10000 + 0x1080);                /* a pointer the relocation moves */
    /* imports: NDIS.SYS (lookup 0x2080, IAT 0x2060), ntoskrnl.exe (lookup 0x2090, IAT 0x2070) */
    w32(rdata, 0x2080); w32(rdata + 12, 0x20C0); w32(rdata + 16, 0x2060);
    w32(rdata + 20, 0x2090); w32(rdata + 32, 0x20D0); w32(rdata + 36, 0x2070);
    w64(rdata + 0x80, 0x2100);
    w64(rdata + 0x90, 0x2150);
    strcpy((char *)rdata + 0xC0, "NDIS.SYS");
    strcpy((char *)rdata + 0xD0, "ntoskrnl.exe");
    strcpy((char *)rdata + 0x102, ndisName);
    strcpy((char *)rdata + 0x152, "KernelTest");
    /* one RUNTIME_FUNCTION, its UNWIND_INFO with an exception handler (UNW_FLAG_EHANDLER) */
    w32(pdata, 0x1000); w32(pdata + 4, 0x1040); w32(pdata + 8, 0x3010);
    pdata[0x10] = 0x01 | 1 << 3;
    w32(pdata + 0x14, 0x1050);                          /* handler RVA, no unwind codes */
    w32(reloc, 0x1000); w32(reloc + 4, 12); w16(reloc + 8, 0xA100);
    vendorFile[0xA00] = 0xCC;                           /* INIT bytes */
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

    makeVendor(LAYER_REGISTER_NAME);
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
    makeVendor(LAYER_REGISTER_NAME);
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
    makeVendor(LAYER_REGISTER_NAME);
    w32(vendorFile + 0x58 + 0xF0 + 40 + 12, 0x1000);            /* .rdata at .text's RVA: out of order */
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_LAYOUT);
    makeVendor(LAYER_REGISTER_NAME);
    w32(vendorFile + 0x58 + 0xF0 + 40 + 12, 0x2100);            /* unaligned */
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_LAYOUT);
    makeVendor(LAYER_REGISTER_NAME);
    w32(vendorFile + 0x58 + 0xF0 + 160 + 8, 0x1001);            /* .reloc past the image */
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_LAYOUT);
    makeVendor(LAYER_REGISTER_NAME);
    w32(vendorFile + 0x58 + 32, 0x200);
    w32(vendorFile + 0x58 + 0xF0 + 12, 0x200);                  /* the first section under the carrier's headers */
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_LAYOUT);
    makeVendor(LAYER_REGISTER_NAME);
    w32(vendorFile + 0x58 + 112 + 24, VENDOR_IMAGE - 8);         /* the exception directory past the image */
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_LAYOUT);
    makeVendor(LAYER_REGISTER_NAME);
    w32(vendorFile + 0x58 + 112 + 24, 0x200);                   /* the exception directory in the headers, below the copy */
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_LAYOUT);
    makeVendor(LAYER_REGISTER_NAME);
    w32(vendorFile + 0x58 + 56, 0x7FFFF000);                    /* the largest image whose carrier still fits 2 GB */
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_OK && plan.ImageSize == 0x80000000UL);
    w32(vendorFile + 0x58 + 56, 0x80000000UL);                  /* its trailer would pass 2 GB */
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_LAYOUT);
    makeVendor(LAYER_REGISTER_NAME);
    w32(vendorFile + 0x58 + 32, 0x200);                         /* sub-page: the file is as large as the image */
    w32(vendorFile + 0x148 + 12, 0x400);
    w32(vendorFile + 0x58 + 56, WKN6C_FILE_MAX - 0x200);
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_OK && plan.FileSize == WKN6C_FILE_MAX);
    w32(vendorFile + 0x58 + 56, WKN6C_FILE_MAX);                /* a file the loader could not read back as its own */
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_LAYOUT);
    makeVendor(LAYER_REGISTER_NAME);
    w16(vendorFile + 0x46, 96);                                 /* more sections than the carrier takes */
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_BAD_IMAGE);   /* the table runs past the file */
    makeVendor(LAYER_REGISTER_NAME);
    w32(vendorFile + 0x58 + 32, 0x1800);                        /* not a power of two */
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_LAYOUT);
    makeVendor(LAYER_REGISTER_NAME);
    w16(vendorFile + 0x46, 0);                                  /* no section */
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_LAYOUT);
    makeVendor(LAYER_REGISTER_NAME);
    w16(vendorFile + 0x58, 0x10B);                              /* PE32 */
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_BAD_IMAGE);
    makeVendor(LAYER_REGISTER_NAME);
    w16(vendorFile + 0x44, 0x14C);                              /* x86 machine */
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_BAD_IMAGE);
    makeVendor(LAYER_REGISTER_NAME);
    CHECK(WkN6CarrierPlan(vendorFile, 0x100, &plan) == WKN6C_BAD_IMAGE);       /* a valid image cut short */
    makeVendor(LAYER_REGISTER_NAME);
    CHECK(WkN6CarrierPlan(vendorFile, sizeof(vendorFile), &plan) == WKN6C_OK);
    w32(vendorFile + 0x58 + 56, VENDOR_IMAGE + 0x1000);         /* a plan of another file */
    CHECK(WkN6CarrierWrite(vendorFile, sizeof(vendorFile), &plan, out, sizeof(out)) == WKN6C_MISMATCH);
    makeVendor(LAYER_REGISTER_NAME);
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

    makeVendor(LAYER_REGISTER_NAME);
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
    m[0x3010] = 0x02;                                   /* an unknown version */
    CHECK(WkN6CarrierCheckCode(m, plan.ImageSize, m, &plan, 0x1000) == WKN6C_CODE);
    free(m);

    /* Two entries: sorted, overlapping, out of order (the information moved past the table). */
    makeVendor(LAYER_REGISTER_NAME);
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
    makeVendor(LAYER_REGISTER_NAME);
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
    makeVendor(LAYER_REGISTER_NAME);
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

    makeVendor(LAYER_REGISTER_NAME);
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
    makeVendor(LAYER_REGISTER_NAME);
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

/* ---- the loader's carrier path over fakes ---- */

static DRIVER_OBJECT driver, carrierDriver;
static DRIVER_EXTENSION extension;
static DEVICE_OBJECT device;
static UNICODE_STRING registryPath;
static int serviceKey, parametersKey, vendorHandle, carrierHandle, createdKey, openedKey;
static int layerFunction, kernelFunction;
static unsigned allocations, handles, loads, unloads, keyDeletes, fileDeletes, lookups;
static int deferStop, loadFails, unloadFails, sizeSkew, lookupFails, keyValues, loadNoMap, queryFails;
/* The fake registry's carrier key and the fake file system's carrier file. keyForeign: another
 * driver's key (its own ImagePath, no mark); keyPathOnly: a key with the carrier's ImagePath and
 * no mark. */
static int keyExists, keyForeign, keyHasPath, keyMarked, keyPathOnly, fileForeign, writeFails, setValueFails;
/* The fake object manager: the carrier's driver object is named while loaded; references and
 * another holder keep its image mapped after an unload. loadLeaves: a load that fails with the
 * image loaded. */
static int carrierNamed, otherHolds, loadLeaves, loadAlters, keyObjectName, lookupFailsAfterLoad, foreignAfterLoad;
static int keyTypeFs, objectSwapped, keyOtherService, keyNoService;
static DRIVER_OBJECT otherObject;                       /* another object under the name (objectSwapped) */
static unsigned otherReferences, writeThroughOpens;
static unsigned char foreignImage[0x7000];
static unsigned carrierReferences;
static NTSTATUS vendorStatus;
static unsigned char nativeImage[0x2000], nativeWdfImage[0x2000];
static unsigned moduleQueries, nativeWdfListed;
static unsigned wdfChoices, wdfResolved, wdfCalls;
static int wdfPair, nativeWdfPresent, wdfVendor;
static NTSTATUS wdfChoiceStatus;
static int wdfInfo, wdfGlobals, wdfClass;
#define WDF_IAT_RVA 0x2160

typedef NTSTATUS (NTAPI *TEST_WDF_BIND)(PDRIVER_OBJECT, PUNICODE_STRING, PVOID, PVOID *);
typedef NTSTATUS (NTAPI *TEST_WDF_UNBIND)(PUNICODE_STRING, PVOID, PVOID);
typedef NTSTATUS (NTAPI *TEST_WDF_BIND_CLASS)(PVOID, PVOID, PVOID);
typedef VOID (NTAPI *TEST_WDF_UNBIND_CLASS)(PVOID, PVOID, PVOID);

static const char *const wdfImports[] = {
    "WdfVersionBind", "WdfVersionUnbind", "WdfVersionBindClass", "WdfVersionUnbindClass"
};
static unsigned char *carrierFileBytes, *mappedCarrier;
static unsigned long carrierFileSize, mappedSize, tableRva, tableSize;
static char events[40], console[2048], debugLog[1024];
static unsigned eventCount, consoleLength;
static size_t debugLength;
static unsigned driverReferences;
static const WCHAR *keyName = L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\Vendor_wkc";
static const WCHAR *carrierName = L"\\SystemRoot\\System32\\Drivers\\Vendor_wkc.sys";
static const WCHAR *objectName = L"\\Driver\\Vendor_wkc";

static void event(char name)
{
    assert(eventCount + 1 < sizeof(events));
    events[eventCount++] = name;
    events[eventCount] = 0;
}

static void writeDebugPort(PUCHAR port, UCHAR byte)
{
    assert((ULONG_PTR)port == 0xe9 && consoleLength + 1 < sizeof(console));
    console[consoleLength++] = (char)byte;
    console[consoleLength] = 0;
}

static unsigned long wideBytes(const WCHAR *text)
{
    unsigned long n = 0;
    while (text[n]) ++n;
    return n * sizeof(WCHAR);
}

static int sameText(PUNICODE_STRING name, const WCHAR *expected)
{
    unsigned i;
    for (i = 0; expected[i]; ++i)
        if (i >= name->Length / sizeof(WCHAR) || name->Buffer[i] != expected[i]) return 0;
    return name->Length == i * sizeof(WCHAR);
}

static void dropCarrier(void);

/* The image goes with its driver object: once unnamed and no reference or holder remains. */
static void settle(void)
{
    if (mappedCarrier && !carrierNamed && !carrierReferences && !otherHolds) dropCarrier();
}

LONG ObfReferenceObject(PVOID object) { assert(object == &driver); return (LONG)++driverReferences; }
LONG ObfDereferenceObject(PVOID object)
{
    if (object == &otherObject) {
        assert(otherReferences);
        return (LONG)--otherReferences;
    }
    if (object == &carrierDriver) {
        assert(carrierReferences);
        --carrierReferences;
        settle();
        return (LONG)carrierReferences;
    }
    assert(object == &driver && driverReferences);
    return (LONG)--driverReferences;
}

static NTSTATUS referenceDriver(PUNICODE_STRING name, PDRIVER_OBJECT *object)
{
    CHECK(sameText(name, objectName));
    if (queryFails || (lookupFailsAfterLoad && loads)) return STATUS_UNSUCCESSFUL;
    if (!mappedCarrier || !carrierNamed) return STATUS_OBJECT_NAME_NOT_FOUND;
    if (objectSwapped) {
        otherObject.DriverStart = mappedCarrier;
        otherObject.DriverSize = mappedSize;
        ++otherReferences;
        *object = &otherObject;
        return STATUS_SUCCESS;
    }
    carrierDriver.DriverStart = foreignAfterLoad && loads ? foreignImage : mappedCarrier;
    carrierDriver.DriverSize = mappedSize + (sizeSkew ? 0x1000 : 0);
    ++carrierReferences;
    *object = &carrierDriver;
    return STATUS_SUCCESS;
}

VOID RtlInitUnicodeString(PUNICODE_STRING name, PCWSTR text)
{
    unsigned i = 0;
    while (text[i]) ++i;
    name->Buffer = (PWSTR)text;
    name->Length = i * sizeof(WCHAR);
    name->MaximumLength = name->Length + sizeof(WCHAR);
}

VOID RtlInitAnsiString(PANSI_STRING name, PCSZ text)
{
    name->Buffer = (char *)text;
    name->Length = strlen(text);
    name->MaximumLength = name->Length + 1;
}

NTSTATUS RtlAnsiStringToUnicodeString(PUNICODE_STRING d, PANSI_STRING s, BOOLEAN allocate)
{
    unsigned i;
    assert(allocate);
    d->Buffer = malloc(s->MaximumLength * sizeof(WCHAR));
    assert(d->Buffer);
    for (i = 0; i < s->MaximumLength; ++i) d->Buffer[i] = (UCHAR)s->Buffer[i];
    RtlInitUnicodeString(d, d->Buffer);
    return STATUS_SUCCESS;
}

VOID RtlFreeUnicodeString(PUNICODE_STRING name) { free(name->Buffer); }

PVOID MmGetSystemRoutineAddress(PUNICODE_STRING name)
{
    return sameText(name, L"KernelTest") ? &kernelFunction : NULL;
}

PVOID ExAllocatePoolWithTag(POOL_TYPE pool, SIZE_T bytes, ULONG tag)
{
    PVOID p = malloc(bytes);
    assert(p && tag == LOAD_TAG);
    CHECK(pool == PagedPool);           /* the carrier path keeps no vendor image in pool */
    ++allocations;
    return p;
}

VOID ExFreePool(PVOID p)
{
    assert(allocations && p);
    --allocations;
    free(p);
}

NTSTATUS IoCreateDevice(PDRIVER_OBJECT object, ULONG ext, PUNICODE_STRING name, ULONG type,
    ULONG characteristics, BOOLEAN exclusive, PDEVICE_OBJECT *result)
{
    (void)ext; (void)name; (void)type; (void)characteristics; (void)exclusive;
    assert(object == &driver);
    device.Flags = DO_DEVICE_INITIALIZING;
    *result = &device;
    event('D');
    return STATUS_SUCCESS;
}

VOID IoDeleteDevice(PDEVICE_OBJECT d)
{
    assert(d == &device && !device.Deleted);
    device.Deleted = 1;
    event('X');
}

/* The Enum subkey the system gives a driver it loads (keyEnum), and its handle. */
static int keyEnum, enumKey, enumDeletes;

NTSTATUS ZwOpenKey(PHANDLE key, ACCESS_MASK access, POBJECT_ATTRIBUTES attrs)
{
    if (access == DELETE) {
        CHECK(attrs->RootDirectory == &openedKey && sameText(attrs->ObjectName, L"Enum"));
        if (!keyEnum) return STATUS_OBJECT_NAME_NOT_FOUND;
        *key = &enumKey;
    } else if (access == (DELETE | KEY_QUERY_VALUE)) {
        CHECK(sameText(attrs->ObjectName, keyName));
        if (!keyExists) return STATUS_OBJECT_NAME_NOT_FOUND;
        *key = &openedKey;
    } else if (!attrs->RootDirectory) {
        CHECK(attrs->ObjectName == &registryPath);
        *key = &serviceKey;
    } else {
        *key = &parametersKey;
    }
    ++handles;
    return STATUS_SUCCESS;
}

static void copyWide(PKEY_VALUE_PARTIAL_INFORMATION value, const WCHAR *text, ULONG length, PULONG returned)
{
    value->Type = REG_SZ;
    value->DataLength = wideBytes(text) + sizeof(WCHAR);
    *returned = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + value->DataLength;
    assert(*returned <= length);
    memcpy(value->Data, text, value->DataLength);
}

NTSTATUS ZwQueryValueKey(HANDLE key, PUNICODE_STRING name, KEY_VALUE_INFORMATION_CLASS kind,
    PVOID buffer, ULONG length, PULONG returned)
{
    PKEY_VALUE_PARTIAL_INFORMATION value = buffer;
    (void)kind;
    if (key == &parametersKey) {
        copyWide(value, L"vendor.sys", length, returned);
        return STATUS_SUCCESS;
    }
    CHECK(key == &createdKey || key == &openedKey);
    if (sameText(name, L"Type")) {
        if (!keyMarked && !keyHasPath) return STATUS_OBJECT_NAME_NOT_FOUND;
        value->Type = REG_DWORD;
        value->DataLength = 4;
        *returned = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + 4;
        assert(*returned <= length);
        w32(value->Data, keyTypeFs ? 2 : 1);
        return STATUS_SUCCESS;
    }
    if (sameText(name, L"ObjectName")) {
        if (!keyObjectName) return STATUS_OBJECT_NAME_NOT_FOUND;
        copyWide(value, L"\\Driver\\Other", length, returned);
        return STATUS_SUCCESS;
    }
    if (sameText(name, L"WkN6Carrier")) {
        if (!keyMarked || keyForeign || keyPathOnly) return STATUS_OBJECT_NAME_NOT_FOUND;
        value->Type = REG_DWORD;
        value->DataLength = 4;
        *returned = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + 4;
        assert(*returned <= length);
        memcpy(value->Data, "CAR1", 4);
        return STATUS_SUCCESS;
    }
    if (sameText(name, L"WkCarService")) {
        /* The service a marked key serves: the route's own, the last part of its registry path. */
        const WCHAR *own = registryPath.Buffer + registryPath.Length / sizeof(WCHAR);
        static WCHAR text[300];
        unsigned n = 0;
        if (!keyMarked || keyForeign || keyPathOnly || keyNoService) return STATUS_OBJECT_NAME_NOT_FOUND;
        while (own > registryPath.Buffer && own[-1] != '\\') --own;
        while (own + n < registryPath.Buffer + registryPath.Length / sizeof(WCHAR) && n + 1 < 300) {
            text[n] = own[n];
            ++n;
        }
        text[n] = 0;
        copyWide(value, keyOtherService ? L"Other Service" : text, length, returned);
        value->Type = REG_SZ;
        return STATUS_SUCCESS;
    }
    CHECK(sameText(name, L"ImagePath"));
    if (!keyHasPath && !keyForeign && !keyPathOnly) return STATUS_OBJECT_NAME_NOT_FOUND;
    copyWide(value, keyForeign ? L"\\SystemRoot\\System32\\Drivers\\other.sys" : carrierName, length, returned);
    value->Type = REG_EXPAND_SZ;
    return STATUS_SUCCESS;
}

NTSTATUS ZwCreateKey(PHANDLE key, ACCESS_MASK access, POBJECT_ATTRIBUTES attrs, ULONG index, PUNICODE_STRING cls,
    ULONG options, PULONG disposition)
{
    CHECK(access == KEY_ALL_ACCESS && !index && !cls && options == REG_OPTION_VOLATILE);
    CHECK(attrs->Attributes == (OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE) && sameText(attrs->ObjectName, keyName));
    *key = &createdKey;
    *disposition = keyExists ? REG_OPENED_EXISTING_KEY : REG_CREATED_NEW_KEY;
    keyExists = 1;
    keyValues = 0;
    ++handles;
    return STATUS_SUCCESS;
}

NTSTATUS ZwSetValueKey(HANDLE key, PUNICODE_STRING name, ULONG index, ULONG type, PVOID data, ULONG size)
{
    CHECK(key == &createdKey && !index && !keyForeign && !keyPathOnly);
    CHECK(keyMarked || sameText(name, L"WkN6Carrier"));    /* the mark of the carrier's key is written first */
    if (setValueFails && keyValues == setValueFails) return STATUS_UNSUCCESSFUL;
    if (sameText(name, L"WkN6Carrier")) {
        CHECK(type == REG_DWORD && size == 4 && !memcmp(data, "CAR1", 4));
        keyMarked = 1;
    } else if (sameText(name, L"ImagePath")) {
        UNICODE_STRING path;
        CHECK(type == REG_EXPAND_SZ && size == wideBytes(carrierName) + sizeof(WCHAR));
        path.Buffer = data; path.Length = (USHORT)(size - sizeof(WCHAR));
        CHECK(sameText(&path, carrierName) && ((WCHAR *)data)[size / sizeof(WCHAR) - 1] == 0);
        keyHasPath = 1;
    } else if (sameText(name, L"WkCarService")) {
        const WCHAR *last = registryPath.Buffer + registryPath.Length / sizeof(WCHAR), *own = last;
        UNICODE_STRING service;
        CHECK(!keyOtherService && !keyNoService);       /* never written over a key not this service's */
        while (own > registryPath.Buffer && own[-1] != '\\') --own;
        CHECK(type == REG_SZ && size == (unsigned long)(last - own) * sizeof(WCHAR) + sizeof(WCHAR));
        service.Buffer = data; service.Length = (USHORT)(size - sizeof(WCHAR));
        CHECK(service.Length == (USHORT)((last - own) * sizeof(WCHAR)) && !memcmp(data, own, service.Length));
    } else {
        unsigned long expected = sameText(name, L"Type") ? 1 : sameText(name, L"Start") ? 3 :
            sameText(name, L"ErrorControl") ? 1 : 0xDEAD;
        CHECK(type == REG_DWORD && size == 4 && r32(data) == expected);
    }
    ++keyValues;
    return STATUS_SUCCESS;
}

NTSTATUS ZwDeleteKey(HANDLE key)
{
    if (key == &enumKey) {
        keyEnum = 0;
        ++enumDeletes;
        return STATUS_SUCCESS;
    }
    if (keyEnum) return STATUS_CANNOT_DELETE;           /* a key with a subkey */
    CHECK((key == &openedKey || key == &createdKey) && keyExists && keyMarked && !keyForeign && !keyPathOnly);
    keyExists = keyHasPath = keyMarked = 0;
    ++keyDeletes;
    return STATUS_SUCCESS;
}

static void putFile(const unsigned char *bytes, unsigned long size)
{
    free(carrierFileBytes);
    carrierFileBytes = malloc(size ? size : 1);
    assert(carrierFileBytes);
    if (size) memcpy(carrierFileBytes, bytes, size);
    carrierFileSize = size;
}

NTSTATUS ZwCreateFile(PHANDLE file, ACCESS_MASK access, POBJECT_ATTRIBUTES attrs, PIO_STATUS_BLOCK io,
    PLARGE_INTEGER allocation, ULONG attributes, ULONG share, ULONG disposition, ULONG options, PVOID ea, ULONG eaLength)
{
    (void)io; (void)allocation; (void)attributes; (void)ea; (void)eaLength; (void)share;
    if (access == (GENERIC_READ | SYNCHRONIZE)) {
        CHECK(options == (FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE));
        CHECK(sameText(attrs->ObjectName, L"\\SystemRoot\\System32\\Drivers\\vendor.sys"));
        *file = &vendorHandle;
    } else if (access == (GENERIC_WRITE | DELETE | SYNCHRONIZE)) {
        /* made new: the only open that may make the file */
        CHECK(sameText(attrs->ObjectName, carrierName) && disposition == FILE_CREATE);
        CHECK(options == (FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE | FILE_WRITE_THROUGH));
        ++writeThroughOpens;
        if (carrierFileBytes) return STATUS_OBJECT_NAME_COLLISION;
        putFile(NULL, 0);
        fileForeign = 0;
        *file = &carrierHandle;
    } else {
        /* an existing file opened to be checked, then written over or deleted through the same handle */
        CHECK(sameText(attrs->ObjectName, carrierName) && disposition == FILE_OPEN);
        CHECK(options == (FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE | FILE_WRITE_THROUGH));
        ++writeThroughOpens;
        CHECK(access == (GENERIC_READ | GENERIC_WRITE | DELETE | SYNCHRONIZE) || access == (GENERIC_READ | DELETE | SYNCHRONIZE));
        if (!carrierFileBytes) return STATUS_OBJECT_NAME_NOT_FOUND;
        *file = &carrierHandle;
    }
    ++handles;
    return STATUS_SUCCESS;
}

NTSTATUS ZwQueryInformationFile(HANDLE file, PIO_STATUS_BLOCK io, PVOID info, ULONG length, FILE_INFORMATION_CLASS kind)
{
    (void)io; (void)length; (void)kind;
    assert(file == &vendorHandle || file == &carrierHandle);
    ((FILE_STANDARD_INFORMATION *)info)->EndOfFile.QuadPart = file == &vendorHandle ? sizeof(vendorFile) : carrierFileSize;
    return STATUS_SUCCESS;
}

NTSTATUS ZwReadFile(HANDLE file, HANDLE eventHandle, PIO_APC_ROUTINE apc, PVOID context, PIO_STATUS_BLOCK io,
    PVOID buffer, ULONG bytes, PLARGE_INTEGER offset, PULONG key)
{
    (void)eventHandle; (void)apc; (void)context; (void)key;
    if (file == &carrierHandle) {
        assert(bytes == carrierFileSize && offset && !offset->QuadPart);
        memcpy(buffer, carrierFileBytes, bytes);
    } else {
        assert(file == &vendorHandle && bytes == sizeof(vendorFile));
        memcpy(buffer, vendorFile, bytes);
    }
    io->Information = bytes;
    return STATUS_SUCCESS;
}

NTSTATUS ZwWriteFile(HANDLE file, HANDLE eventHandle, PIO_APC_ROUTINE apc, PVOID context, PIO_STATUS_BLOCK io,
    PVOID buffer, ULONG bytes, PLARGE_INTEGER offset, PULONG key)
{
    CHECK(file == &carrierHandle && !eventHandle && !apc && !context && offset && !offset->QuadPart && !key && !fileForeign);
    if (writeFails) {
        /* half written */
        putFile(buffer, bytes / 2);
        io->Information = bytes / 2;
        return STATUS_SUCCESS;
    }
    if (bytes >= carrierFileSize) putFile(buffer, bytes);
    else memcpy(carrierFileBytes, buffer, bytes);       /* a write over a longer file keeps its tail */
    io->Information = bytes;
    return STATUS_SUCCESS;
}

NTSTATUS ZwSetInformationFile(HANDLE file, PIO_STATUS_BLOCK io, PVOID info, ULONG length, FILE_INFORMATION_CLASS kind)
{
    (void)io;
    CHECK(file == &carrierHandle && !fileForeign);
    if (kind == FileEndOfFileInformation) {
        CHECK(length == sizeof(FILE_END_OF_FILE_INFORMATION));
        carrierFileSize = (unsigned long)((FILE_END_OF_FILE_INFORMATION *)info)->EndOfFile.QuadPart;
        return STATUS_SUCCESS;
    }
    CHECK(length == sizeof(FILE_DISPOSITION_INFORMATION) && kind == FileDispositionInformation);
    CHECK(((FILE_DISPOSITION_INFORMATION *)info)->DeleteFile);
    if (mappedCarrier) return STATUS_CANNOT_DELETE;     /* the image is still mapped */
    free(carrierFileBytes);
    carrierFileBytes = NULL;
    carrierFileSize = 0;
    ++fileDeletes;
    return STATUS_SUCCESS;
}

NTSTATUS ZwClose(HANDLE h)
{
    assert(handles);
    (void)h;
    --handles;
    return STATUS_SUCCESS;
}

static void dropCarrier(void)
{
    free(mappedCarrier);
    mappedCarrier = NULL;
    mappedSize = tableRva = tableSize = 0;
    carrierNamed = 0;
}

/* The system loader, as far as the carrier needs it: maps the file written
 * last, runs the entry's effect (it reads only its own bytes here), records
 * the exception directory for the function table, lists the module. */
NTSTATUS ZwLoadDriver(PUNICODE_STRING key)
{
    static const unsigned char entry[15] = { 0x48, 0x8D, 0x05, 0x07, 0, 0, 0, 0x48, 0x89, 0x41, 0x68, 0x33, 0xC0, 0xC3, 0xC3 };
    const unsigned char *opt;
    unsigned long sections, i, rva;
    CHECK(sameText(key, keyName) && keyValues == 6 && carrierFileBytes && keyHasPath && keyMarked);
    ++loads;
    if (loadFails) return STATUS_UNSUCCESSFUL;
    if (loadNoMap) return STATUS_SUCCESS;           /* as Microsoft documents for a safe-mode start */
    if (mappedCarrier) return STATUS_IMAGE_ALREADY_LOADED;
    opt = carrierFileBytes + 0x58;
    mappedSize = r32(opt + 56);
    mappedCarrier = calloc(1, mappedSize);
    assert(mappedCarrier);
    memcpy(mappedCarrier, carrierFileBytes, r32(opt + 60));
    sections = r16(carrierFileBytes + 0x46);
    for (i = 0; i < sections; ++i) {
        const unsigned char *sec = carrierFileBytes + 0x148 + 40 * i;
        CHECK(memcmp(sec, "INIT", 4) && !(r32(sec + 36) & 0x02000000UL));
        if (r32(sec + 16)) memcpy(mappedCarrier + r32(sec + 12), carrierFileBytes + r32(sec + 20), r32(sec + 16));
    }
    rva = r32(opt + 16);
    CHECK(!memcmp(mappedCarrier + rva, entry, sizeof(entry)));
    carrierDriver.DriverUnload = (PDRIVER_UNLOAD)(void *)(mappedCarrier + rva + 14);
    tableRva = r32(opt + 112 + 24);
    tableSize = r32(opt + 112 + 28);
    carrierNamed = 1;
    keyEnum = 1;
    if (loadAlters) mappedCarrier[rva + 0x20 + 24] ^= 1;   /* a carrier, of another plan than the one written */
    return loadLeaves ? STATUS_IMAGE_ALREADY_LOADED : STATUS_SUCCESS;
}

NTSTATUS ZwUnloadDriver(PUNICODE_STRING key)
{
    CHECK(sameText(key, keyName));
    ++unloads;
    CHECK(carrierReferences == 1);                      /* the verified carrier is held through its unload */
    if (unloadFails || !mappedCarrier || !carrierNamed) return STATUS_UNSUCCESSFUL;
    CHECK(carrierDriver.DriverUnload != NULL);
    carrierNamed = 0;                                   /* the object loses its name; the image goes with the last reference */
    settle();
    return STATUS_SUCCESS;
}

/* The copy writes only inside the carrier's sections (record 0121): every byte from the
 * first section to the vendor's image size lies in one of them. */
static void checkCopyCovered(void)
{
    unsigned long sections = r16(mappedCarrier + 0x46), i, covered = r32(mappedCarrier + 0x148 + 12);
    for (i = 0; i + 1 < sections; ++i) {
        const unsigned char *sec = mappedCarrier + 0x148 + 40 * i;
        CHECK(r32(sec + 12) == covered);
        covered += r32(sec + 8);
    }
    CHECK(covered == VENDOR_IMAGE);
}

static PVOID lookupFunction(ULONG64 pc, PULONG64 base)
{
    ULONG64 start = (ULONG64)(ULONG_PTR)mappedCarrier;
    unsigned long at;
    ++lookups;
    if (lookupFails || !mappedCarrier || pc < start || pc >= start + mappedSize) return NULL;
    for (at = tableRva; at + 12 <= tableRva + tableSize; at += 12)
        if (pc - start >= r32(mappedCarrier + at) && pc - start < r32(mappedCarrier + at + 4)) {
            *base = start;
            return mappedCarrier + at;
        }
    return NULL;
}

NTSTATUS ZwQuerySystemInformation(ULONG kind, PVOID buffer, ULONG length, PULONG returned)
{
    LOAD_MODULES *list = buffer;
    unsigned count = (mappedCarrier ? 2 : 1) + nativeWdfPresent;
    ++moduleQueries;
    assert(kind == LoadModuleInformation && returned);
    /* As Windows 2000 answers (issue 0009): no size for a buffer that cannot hold the count. */
    if (!buffer || length < sizeof(ULONG)) return STATUS_INFO_LENGTH_MISMATCH;
    *returned = sizeof(LOAD_MODULES) + count * sizeof(LOAD_MODULE);
    if (length < *returned) return STATUS_INFO_LENGTH_MISMATCH;
    memset(list, 0, *returned);
    list->Count = count;
    list->Modules[0].ImageBase = nativeImage;
    list->Modules[0].ImageSize = sizeof(nativeImage);
    strcpy(list->Modules[0].FullPathName, "\\SystemRoot\\system32\\drivers\\NDIS.SYS");
    list->Modules[0].OffsetToFileName = sizeof("\\SystemRoot\\system32\\drivers\\") - 1;
    if (mappedCarrier) {
        list->Modules[1].ImageBase = mappedCarrier;
        list->Modules[1].ImageSize = mappedSize;
        strcpy(list->Modules[1].FullPathName, "\\SystemRoot\\System32\\Drivers\\VENDOR_WKC.SYS");
        list->Modules[1].OffsetToFileName = sizeof("\\SystemRoot\\System32\\Drivers\\") - 1;
    }
    if (nativeWdfPresent) {
        LOAD_MODULE *module = &list->Modules[count - 1];
        module->ImageBase = nativeWdfImage;
        module->ImageSize = sizeof(nativeWdfImage);
        strcpy(module->FullPathName, "\\SystemRoot\\System32\\Drivers\\WDFLDR.SYS");
        module->OffsetToFileName = sizeof("\\SystemRoot\\System32\\Drivers\\") - 1;
        ++nativeWdfListed;
    }
    return STATUS_SUCCESS;
}

ULONG DbgPrint(const char *format, ...)
{
    va_list args;
    int length;
    va_start(args, format);
    length = vsnprintf(debugLog + debugLength, sizeof(debugLog) - debugLength, format, args);
    va_end(args);
    assert(length >= 0 && (size_t)length < sizeof(debugLog) - debugLength);
    debugLength += (size_t)length;
    return 0;
}

static NTSTATUS NTAPI ownerBind(PDRIVER_OBJECT object, PUNICODE_STRING path, PVOID info, PVOID *globals)
{
    CHECK(wdfCalls++ == 0 && object == &driver && path == &registryPath && info == &wdfInfo);
    *globals = &wdfGlobals;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI ownerUnbind(PUNICODE_STRING path, PVOID info, PVOID globals)
{
    CHECK(wdfCalls++ == 3 && path == &registryPath && info == &wdfInfo && globals == &wdfGlobals);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI ownerBindClass(PVOID info, PVOID globals, PVOID classInfo)
{
    CHECK(wdfCalls++ == 1 && info == &wdfInfo && globals == &wdfGlobals && classInfo == &wdfClass);
    return STATUS_SUCCESS;
}

static VOID NTAPI ownerUnbindClass(PVOID info, PVOID globals, PVOID classInfo)
{
    CHECK(wdfCalls++ == 2 && info == &wdfInfo && globals == &wdfGlobals && classInfo == &wdfClass);
}

static const PVOID wdfAddresses[] = {
    (PVOID)ownerBind, (PVOID)ownerUnbind, (PVOID)ownerBindClass, (PVOID)ownerUnbindClass
};

static NTSTATUS NTAPI ownerResolve(PCSTR name, PVOID *address)
{
    unsigned i;
    for (i = 0; i < sizeof(wdfImports) / sizeof(wdfImports[0]); ++i) {
        if (!strcmp(name, wdfImports[i])) {
            wdfResolved |= 1u << i;
            *address = wdfAddresses[i];
            return STATUS_SUCCESS;
        }
    }
    return STATUS_NOT_SUPPORTED;
}

NTSTATUS WkWdfChoosePair(int *pair, WK_WDFH_V1 *owner)
{
    ++wdfChoices;
    *pair = wdfPair;
    /* A failed election can already have filled the owner table. */
    owner->ResolveWdfLdrExport = ownerResolve;
    return wdfChoiceStatus;
}

static PVOID wdfTarget(unsigned i)
{
    PVOID target = (PVOID)(ULONG_PTR)r64(mappedCarrier + WDF_IAT_RVA + 8 * i);
#ifdef WKN6_TRACE
    CHECK(target != wdfAddresses[i]);
#else
    CHECK(target == wdfAddresses[i]);
#endif
    return target;
}

WKN6_STATUS WkN6SysStart(PDEVICE_OBJECT d) { assert(d == &device); event('S'); return WKN6_STATUS_SUCCESS; }
VOID WkN6SysReadSetup(void) { event('R'); }
int WkN6SysStop(void) { event('T'); return !deferStop; }
/* The loader's own entries for a withdrawal after the system's unload (record 0089, section 3a). */
VOID WkN6SysSetRetiredEntries(PDRIVER_DISPATCH const *dispatch, PDRIVER_ADD_DEVICE addDevice)
{
    CHECK((dispatch != NULL) == (addDevice != NULL));
}

int WkN6SysSelectResolver(const char *const *names, unsigned count, const WKPB_RESOLVER *native,
    WKPB_RESOLVER *resolver)
{
    static const WKPB_ENTRY layerTable[] = {{ LAYER_REGISTER_NAME, &layerFunction }};
    (void)native;
    event('P');
    if (count != 1 || strcmp(names[0], LAYER_REGISTER_NAME)) return 0;
    resolver->Module = "ndis.sys";
    resolver->Table = layerTable;
    resolver->Count = 1;
    resolver->Callback = NULL;
    resolver->Context = NULL;
    return 1;
}

static VOID vendorUnload(PDRIVER_OBJECT object)
{
    CHECK(object == &driver && mappedCarrier && image == mappedCarrier);
    if (wdfVendor && wdfCalls == 2) {
        TEST_WDF_UNBIND_CLASS unbindClass = (TEST_WDF_UNBIND_CLASS)wdfTarget(3);
        TEST_WDF_UNBIND unbind = (TEST_WDF_UNBIND)wdfTarget(1);
        unbindClass(&wdfInfo, &wdfGlobals, &wdfClass);
        CHECK(unbind(&registryPath, &wdfInfo, &wdfGlobals) == STATUS_SUCCESS);
    }
    event('V');
}

VOID WkN6SysDriverEntryComplete(PDRIVER_OBJECT object, NTSTATUS status)
{
    CHECK(object == &driver && status == vendorStatus);
    event('C');
}

static NTSTATUS callVendor(PUCHAR entry, PDRIVER_OBJECT object, PUNICODE_STRING path)
{
    CHECK(entry == mappedCarrier + 0x1000 && image == mappedCarrier && object == &driver && path == &registryPath);
    CHECK(allocations == 0 && !handles);                                        /* the pool copy is gone */
    CHECK(r64(mappedCarrier + 0x2060) == (uint64_t)(ULONG_PTR)
        (nativeWdfPresent ? (PVOID)(nativeImage + 0x1400) : (PVOID)&layerFunction));
    if (wdfVendor) {
        TEST_WDF_BIND bind = (TEST_WDF_BIND)wdfTarget(0);
        TEST_WDF_BIND_CLASS bindClass = (TEST_WDF_BIND_CLASS)wdfTarget(2);
        PVOID globals = NULL;
        CHECK(bind(&driver, path, &wdfInfo, &globals) == STATUS_SUCCESS && globals == &wdfGlobals);
        CHECK(bindClass(&wdfInfo, globals, &wdfClass) == STATUS_SUCCESS);
    }
    CHECK(r64(mappedCarrier + 0x2070) == (uint64_t)(ULONG_PTR)&kernelFunction);
    CHECK(r64(mappedCarrier + 0x1100) == (uint64_t)(ULONG_PTR)mappedCarrier + 0x1080);   /* relocated to the carrier */
    CHECK(r32(mappedCarrier + 0x3000) == 0x1000 && mappedCarrier[0x3010] == (0x01 | 1 << 3));   /* .pdata in place */
    CHECK(mappedCarrier[0x4000] == 0xCC && !memcmp(mappedCarrier + 0x6020, "WKN6CAR1", 8));
    event('E');
    object->DriverUnload = vendorUnload;
    return vendorStatus;
}

static void reset(void)
{
    CHECK(!allocations && !handles && !driverReferences && !carrierReferences && !otherReferences);
    memset(&driver, 0, sizeof(driver));
    memset(&extension, 0, sizeof(extension));
    memset(&device, 0, sizeof(device));
    driver.DriverExtension = &extension;
    RtlInitUnicodeString(&registryPath, L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\Vendor");
    memset(nativeImage, 0, sizeof(nativeImage));
    moduleQueries = nativeWdfListed = wdfChoices = wdfResolved = wdfCalls = 0;
    nativeWdfPresent = wdfVendor = 0;
    wdfPair = WK_WDF_OWN;
    wdfChoiceStatus = STATUS_SUCCESS;
    makeVendor(LAYER_REGISTER_NAME);
    deferStop = loadFails = unloadFails = sizeSkew = lookupFails = loadNoMap = queryFails = 0;
    keyForeign = keyPathOnly = fileForeign = writeFails = setValueFails = otherHolds = loadLeaves = 0;
    loadAlters = keyObjectName = lookupFailsAfterLoad = foreignAfterLoad = keyTypeFs = objectSwapped = 0;
    keyOtherService = keyNoService = 0;
    vendorStatus = STATUS_SUCCESS;
    loads = unloads = keyDeletes = fileDeletes = lookups = writeThroughOpens = 0;
    eventCount = 0; events[0] = 0;
    consoleLength = 0; console[0] = 0;
    debugLength = 0; debugLog[0] = 0;
}

static int said(const char *line) { return strstr(console, line) != NULL; }

/* On a failed case, what the loader said and did. */
static void show(unsigned before)
{
    if (failures != before) printf("events %s\nconsole:\n%s\ndebug:\n%s\n", events, console, debugLog);
}

static void cleanLoad(void)
{
    unsigned before = failures;
    reset();
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS);
    show(before);
    CHECK(!strcmp(events, "DSRPREC") && driver.DriverUnload == unload && loads == 1 && lookups == 1);
    CHECK(!wdfChoices && !wdfResolved);
    CHECK(said("WKN6: carrier plan status=00000000 image=00007000\n"));
    CHECK(said("WKN6: carrier load status=00000000\nWKN6: carrier unwind lookup ok\n"));
    CHECK(carrierFileSize == 0x600 && mappedCarrier && carrierBase == mappedCarrier && image == mappedCarrier);
    CHECK(carrierReferences == 1 && keyMarked);         /* held while this start uses it */
    CHECK(writeThroughOpens >= 1);                      /* the carrier reaches the disk before the vendor runs */
    checkCopyCovered();
    driver.DriverUnload(&driver);
    CHECK(!strcmp(events, "DSRPRECVTX") && unloads == 1 && keyDeletes == 1 && fileDeletes == 1 && !carrierReferences);
    CHECK(!mappedCarrier && !carrierBase && !image && said("WKN6: carrier unload status=00000000\n"));
    CHECK(!allocations && !handles && device.Deleted && !driver.DriverUnload);
    CHECK(!keyEnum && enumDeletes == 1 && !said("carrier key kept"));     /* the system's Enum subkey first */
}

static void appendText(WCHAR *to, unsigned *n, const WCHAR *from)
{
    while (*from) to[(*n)++] = *from++;
    to[*n] = 0;
}

/* Test the AMD64 MT7612U driver's eight CNG imports in the actual carrier IAT. */
static const char *const cngImports[] = {
    "BCryptCloseAlgorithmProvider", "BCryptCreateHash", "BCryptDecrypt", "BCryptFinishHash",
    "BCryptGenerateSymmetricKey", "BCryptGetProperty", "BCryptHashData", "BCryptOpenAlgorithmProvider"
};
#define CNG_IMPORT_COUNT (sizeof(cngImports) / sizeof(cngImports[0]))
#define CNG_IAT_RVA 0x2160

PVOID WkCngTestAllocate(ULONG bytes) { return malloc(bytes); }
VOID WkCngTestFree(PVOID block) { free(block); }

static void addCngImports(int withMissing)
{
    unsigned char *rdata = vendorFile + 0x600;
    unsigned offset = 0x110, i;

    w32(vendorFile + 0x58 + 112 + 12, 80);
    w32(rdata + 40, 0x21B0); w32(rdata + 52, 0x20E0); w32(rdata + 56, CNG_IAT_RVA);
    strcpy((char *)rdata + 0xE0, "CNG.SYS");
    for (i = 0; i < CNG_IMPORT_COUNT + (unsigned)withMissing; ++i) {
        const char *name = i < CNG_IMPORT_COUNT ? cngImports[i] : "BCryptUnsupported";
        /* Use the spare bytes in .text for the hint/name rows. */
        w64(rdata + 0x1B0 + 8 * i, 0x1000 + offset);
        CHECK(offset + 2 + strlen(name) + 1 <= 0x200);
        strcpy((char *)vendorFile + 0x400 + offset + 2, name);
        offset += (unsigned)strlen(name) + 3;
    }
}

static void cngBinds(void)
{
    unsigned i;
    unsigned long j;

    reset();
    addCngImports(0);
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS);
    CHECK(mappedCarrier && lookups == 1 && said("WKN6: carrier unwind lookup ok"));
    if (mappedCarrier) {
        for (i = 0; i < CNG_IMPORT_COUNT; ++i) {
            for (j = 0; j < WkCngExportCount; ++j)
                if (!strcmp(cngImports[i], WkCngExports[j].Name)) break;
            CHECK(j < WkCngExportCount);
            if (j < WkCngExportCount)
                CHECK(r64(mappedCarrier + CNG_IAT_RVA + 8 * i) == (ULONG_PTR)WkCngExports[j].Address);
        }
    }
    if (driver.DriverUnload) driver.DriverUnload(&driver);
    CHECK(!mappedCarrier && unloads == 1 && !allocations && !handles);

    reset();
    addCngImports(1);
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(said("WKN6: bind refused module=CNG.SYS name=BCryptUnsupported") && !lookups);
    CHECK(!strcmp(events, "DSRPTX") && unloads == 1 && !mappedCarrier && !driver.DriverUnload);
    CHECK(!allocations && !handles && keyDeletes == 1 && fileDeletes == 1);
}

static void addWdfImports(void)
{
    unsigned char *rdata = vendorFile + 0x600;
    unsigned offset = 0x110, i;

    w32(vendorFile + 0x58 + 112 + 12, 80);
    w32(rdata + 40, 0x21B0); w32(rdata + 52, 0x20E0); w32(rdata + 56, WDF_IAT_RVA);
    strcpy((char *)rdata + 0xE0, "wdfldr.sys");
    for (i = 0; i < sizeof(wdfImports) / sizeof(wdfImports[0]); ++i) {
        w64(rdata + 0x1B0 + 8 * i, 0x1000 + offset);
        strcpy((char *)vendorFile + 0x400 + offset + 2, wdfImports[i]);
        offset += (unsigned)strlen(wdfImports[i]) + 3;
    }
    wdfVendor = 1;
}

static void makeNativeExport(unsigned char *module, const char *name)
{
    unsigned char *opt = module + 0x58, *exports = module + 0x1000;

    memset(module, 0, sizeof(nativeImage));
    memcpy(module, vendorFile, 0x400);
    w32(opt + 56, sizeof(nativeImage));
    w32(opt + 112, 0x1000); w32(opt + 116, 0x100);
    w32(exports + 20, 1); w32(exports + 24, 1);
    w32(exports + 28, 0x1030); w32(exports + 32, 0x1040); w32(exports + 36, 0x1050);
    w32(exports + 0x30, 0x1400); w32(exports + 0x40, 0x1060);
    strcpy((char *)exports + 0x60, name);
}

static void ownWdfBinds(void)
{
    unsigned i;
    for (i = 0; i < 2; ++i) {
        reset();
        if (i) {
            /* An ordinary NDIS import forces enumeration with native WDF present. */
            nativeWdfPresent = 1;
            makeVendor("NdisNativeTest");
            makeNativeExport(nativeImage, "NdisNativeTest");
            makeNativeExport(nativeWdfImage, "WdfVersionBind");
        }
        addWdfImports();
        CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS);
        CHECK(wdfChoices == 1 && wdfResolved == 0xF && wdfCalls == 2);
        CHECK(i ? moduleQueries && nativeWdfListed == 1 : !moduleQueries);
        if (driver.DriverUnload) driver.DriverUnload(&driver);
        CHECK(wdfCalls == 4);
#ifdef WKN6_TRACE
        CHECK(said("WKN6T: call WdfVersionBind\nWKN6T: ret WdfVersionBind status=00000000\n"));
        CHECK(said("WKN6T: call WdfVersionBindClass\nWKN6T: ret WdfVersionBindClass status=00000000\n"));
        CHECK(said("WKN6T: call WdfVersionUnbindClass\n"));
        CHECK(said("WKN6T: call WdfVersionUnbind\nWKN6T: ret WdfVersionUnbind status=00000000\n"));
#endif
        CHECK(!mappedCarrier && unloads == 1 && !allocations && !handles && !carrierReferences);
    }
}

static void ownWdfRefusals(void)
{
    static const struct {
        int Pair;
        NTSTATUS Status;
        const char *Trace;
    } cases[] = {
        { WK_WDF_MICROSOFT, STATUS_SUCCESS, "Microsoft boot pair" },
        { WK_WDF_OFF, STATUS_DEVICE_NOT_READY, "boot route off" },
        { WK_WDF_OWN, STATUS_UNSUCCESSFUL, "owner election status=c0000001" },
        { WK_WDF_INVALID, STATUS_IO_TIMEOUT, "boot capture status=c00000b5" }
    };
    unsigned i;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        reset();
        addWdfImports();
        wdfPair = cases[i].Pair;
        wdfChoiceStatus = cases[i].Status;
        CHECK(DriverEntry(&driver, &registryPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
        CHECK(said(cases[i].Trace) && said("WKN6: bind refused module=wdfldr.sys name=WdfVersionBind"));
        CHECK(wdfChoices == 1 && !wdfResolved && !wdfCalls && !moduleQueries);
        CHECK(!strchr(events, 'E') && !driver.DriverUnload && device.Deleted);
        CHECK(!mappedCarrier && unloads == 1 && keyDeletes == 1 && fileDeletes == 1);
        CHECK(!allocations && !handles && !driverReferences && !carrierReferences);
        if (driver.DriverUnload) driver.DriverUnload(&driver);
    }
}

/* A start and stop of the service named service, its carrier expected under carrier: the key beside
 * the service's, the file in System32\\Drivers and the driver object all carry that name. */
static void hashedName(const WCHAR *service, const WCHAR *carrier)
{
    static WCHAR path[200], key[200], file[200], object[120];
    static const WCHAR services[] = L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\";
    const WCHAR *saved[3];
    unsigned before = failures, n;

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
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS);
    CHECK(!said("carrier refused") && loads == 1 && carrierReferences == 1 && keyMarked && carrierFileBytes);
    if (driver.DriverUnload) driver.DriverUnload(&driver);
    CHECK(unloads == 1 && keyDeletes == 1 && fileDeletes == 1 && !mappedCarrier && !carrierReferences);
    show(before);
    keyName = saved[0]; carrierName = saved[1]; objectName = saved[2];
}

static void reuseAndStale(void)
{
    /* An unload that fails leaves the carrier listed; the next start reuses it. */
    reset();
    unloadFails = 1;
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS);
    driver.DriverUnload(&driver);
    CHECK(mappedCarrier && unloads == 1 && said("WKN6: carrier unload status=c0000001\n"));
    CHECK(!keyDeletes && !fileDeletes);                 /* kept for the next start and a later unload */
    reset();
    memset(mappedCarrier + 0x1000, 0xEE, 0x4000);       /* the earlier image's bytes are all replaced */
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS);
    CHECK(said("WKN6: carrier reused\n") && !loads && !strcmp(events, "DSRPREC") && carrierReferences == 1);
    CHECK(mappedCarrier[0x1FFF] == 0 && mappedCarrier[0x2FFF] == 0);
    driver.DriverUnload(&driver);
    CHECK(!mappedCarrier && unloads == 1 && keyDeletes == 1 && fileDeletes == 1);

    /* A carrier of another vendor build is unloaded and replaced. */
    reset();
    unloadFails = 1;
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS);
    driver.DriverUnload(&driver);
    reset();
    w32(vendorFile + 0x48, 0x12345678);
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS);
    CHECK(said("WKN6: carrier stale\n") && unloads == 1 && loads == 1 && said("WKN6: carrier unwind lookup ok\n"));
    CHECK(!memcmp(mappedCarrier + 0x6020 + 24, "\x78\x56\x34\x12", 4));
    driver.DriverUnload(&driver);
    CHECK(!mappedCarrier);
}

static void refusals(void)
{
    /* The system loader refuses the carrier. */
    reset();
    loadFails = 1;
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_UNSUCCESSFUL);
    CHECK(!strcmp(events, "DSRPTX") && said("WKN6: carrier load status=c0000001\n") && !unloads && !mappedCarrier);
    CHECK(keyDeletes == 1 && fileDeletes == 1 && !driver.DriverUnload);   /* nothing left behind */

    /* The driver object's image is a carrier, not the one planned: unloaded, key and file gone. */
    reset();
    loadAlters = 1;
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(said("WKN6: carrier mismatch\n") && unloads == 1 && !mappedCarrier && !strcmp(events, "DSRPTX"));
    CHECK(keyDeletes == 1 && fileDeletes == 1 && !driver.DriverUnload && !carrierReferences);

    /* The driver object's image is not known to be a carrier (its size is not the image's): nothing
     * unloaded or removed. */
    reset();
    sizeSkew = 1;
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(said("WKN6: carrier mismatch\n") && said("WKN6: carrier kept status=00000000\n") && !unloads);
    CHECK(mappedCarrier && !keyDeletes && !fileDeletes && !carrierReferences && !strcmp(events, "DSRPTX"));
    dropCarrier();
    keyExists = keyHasPath = keyMarked = 0;
    free(carrierFileBytes);
    carrierFileBytes = NULL;

    /* The system's function table does not answer the vendor's entry. */
    reset();
    lookupFails = 1;
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(said("WKN6: carrier unwind lookup failed\n") && unloads == 1 && !mappedCarrier && !strcmp(events, "DSRPTX"));
    CHECK(strstr(debugLog, "WKN6: carrier unwind lookup failed\n") != NULL);
    CHECK(keyDeletes == 1 && fileDeletes == 1 && !driver.DriverUnload);

    /* A refused bind unloads the carrier. */
    reset();
    strcpy((char *)vendorFile + 0x600 + 0x152, "MissingKernelName");
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(said("WKN6: bind refused module=ntoskrnl.exe name=MissingKernelName") && unloads == 1 && !mappedCarrier);
    CHECK(!strcmp(events, "DSRPTX") && !allocations && keyDeletes == 1 && !driver.DriverUnload);

    /* A stale carrier that will not unload: nothing written over it, the start refused. */
    reset();
    unloadFails = 1;
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS);
    driver.DriverUnload(&driver);
    reset();
    unloadFails = 1;
    w32(vendorFile + 0x48, 0x12345678);
    free(carrierFileBytes);
    carrierFileBytes = NULL;
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(said("WKN6: carrier stale\n") && unloads == 1 && !loads && !carrierFileBytes && mappedCarrier);
    CHECK(said("WKN6: carrier kept status=00000000\n") && !carrierReferences);
    CHECK(!keyDeletes && !fileDeletes && !driver.DriverUnload && !strcmp(events, "DSRPTX"));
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
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(said("WKN6: carrier refused: service name\n") && !loads && !strcmp(events, "DSRPTX"));

    /* A layout the carrier cannot hold (the binder reads no alignment). */
    reset();
    w32(vendorFile + 0x58 + 32, 0x1800);
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(said("WKN6: carrier plan status=00000002") && !loads);

    /* A first section past the carrier's headers: refused in the plan with its own line. */
    reset();
    w32(vendorFile + 0x58 + 32, 0x200);
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(said("WKN6: carrier plan status=00000006") && !loads);
    CHECK(said("WKN6: carrier refused: the vendor's first section is past the carrier's headers\n"));

    /* A PE32 image never reaches the carrier. */
    reset();
    w16(vendorFile + 0x58, 0x10B);
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(!said("carrier") && !strcmp(events, "DSRTX"));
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
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_OBJECT_NAME_COLLISION);
    CHECK(said("WKN6: carrier refused: its file name holds another file\n") && !loads && !keyExists);
    CHECK(carrierFileBytes && carrierFileSize == sizeof(other) && !memcmp(carrierFileBytes, other, sizeof(other)));
    CHECK(!fileDeletes && !keyDeletes && !driver.DriverUnload && !strcmp(events, "DSRPTX"));
    free(carrierFileBytes);
    carrierFileBytes = NULL;
    fileForeign = 0;

    /* Another driver's key at the carrier's name: the carrier's own file goes, the key stays. */
    reset();
    keyExists = keyForeign = 1;
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_OBJECT_NAME_COLLISION);
    CHECK(said("WKN6: carrier refused: its service key belongs to another driver\n") && !loads);
    CHECK(keyExists && keyForeign && !keyDeletes && fileDeletes == 1 && !carrierFileBytes && !driver.DriverUnload);
    keyExists = keyForeign = 0;

    /* A carrier's key at the name that serves another service (two names of one carrier name): refused as
     * another driver's, its key kept. */
    reset();
    keyExists = keyMarked = keyHasPath = keyOtherService = 1;
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_OBJECT_NAME_COLLISION);
    CHECK(said("WKN6: carrier refused: its service key belongs to another driver\n") && !loads);
    CHECK(keyExists && keyOtherService && !keyDeletes && fileDeletes == 1 && !carrierFileBytes && !driver.DriverUnload);
    keyExists = keyMarked = keyHasPath = keyOtherService = 0;
    /* A marked key with no WkCarService (no service named): refused the same way. */
    reset();
    keyExists = keyMarked = keyHasPath = keyNoService = 1;
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_OBJECT_NAME_COLLISION);
    CHECK(said("WKN6: carrier refused: its service key belongs to another driver\n") && !loads);
    CHECK(keyExists && !keyDeletes && fileDeletes == 1 && !carrierFileBytes && !driver.DriverUnload);
    keyExists = keyMarked = keyHasPath = keyNoService = 0;

    /* The carrier's own file and key left by an earlier start (a reset of the system kept the file): taken. */
    reset();
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS);
    memcpy(kept, carrierFileBytes, sizeof(kept));
    unloadFails = 1;
    driver.DriverUnload(&driver);
    dropCarrier();                                      /* the system restarted: the module is gone, file and key are not */
    reset();
    CHECK(keyExists && keyHasPath && carrierFileBytes);
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS);
    CHECK(loads == 1 && !said("refused") && !memcmp(carrierFileBytes, kept, sizeof(kept)));
    driver.DriverUnload(&driver);
    CHECK(!mappedCarrier && !keyExists && !carrierFileBytes);

    /* A driver lookup that fails is not an absence: nothing is written. */
    reset();
    queryFails = 1;
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_UNSUCCESSFUL);
    CHECK(said("WKN6: carrier refused: driver lookup status=c0000001\n"));
    CHECK(!loads && !carrierFileBytes && !keyExists && !strcmp(events, "DSRPTX"));

    /* A load that reports success and lists nothing: the key and file go. */
    reset();
    loadNoMap = 1;
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(said("WKN6: carrier mismatch\n") && !unloads && !keyExists && !carrierFileBytes);
    CHECK(!driver.DriverUnload && !strcmp(events, "DSRPTX"));
    loadNoMap = 0;

    /* Another file at the carrier's name with another driver's key naming it (no mark): neither
     * is written over or deleted. */
    reset();
    putFile(other, sizeof(other));
    fileForeign = 1;
    keyExists = keyPathOnly = 1;
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_OBJECT_NAME_COLLISION);
    CHECK(said("WKN6: carrier refused: its file name holds another file\n") && !loads);
    CHECK(keyExists && carrierFileBytes && !keyDeletes && !fileDeletes && !strcmp(events, "DSRPTX"));
    /* The same key with the carrier's own file: the file goes, the key stays. */
    free(carrierFileBytes);
    carrierFileBytes = NULL;
    reset();
    keyPathOnly = 1;
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_OBJECT_NAME_COLLISION);
    CHECK(said("WKN6: carrier refused: its service key belongs to another driver\n"));
    CHECK(keyExists && !keyDeletes && fileDeletes == 1 && !carrierFileBytes);
    keyExists = keyPathOnly = 0;

    /* An empty file at the carrier's name (a write a crash cut short) and a zeroed one: not provably
     * the carrier's, never written over or deleted. */
    reset();
    putFile(other, 0);
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_OBJECT_NAME_COLLISION);
    CHECK(said("WKN6: carrier file size refused status=00000000\n") && carrierFileBytes && !carrierFileSize);
    CHECK(!fileDeletes && !loads);
    {
        unsigned char zeros[0x600];
        memset(zeros, 0, sizeof(zeros));
        reset();
        putFile(zeros, sizeof(zeros));
        CHECK(DriverEntry(&driver, &registryPath) == STATUS_OBJECT_NAME_COLLISION);
        CHECK(said("WKN6: carrier file is not a carrier\n") && carrierFileSize == sizeof(zeros));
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
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_OBJECT_NAME_COLLISION);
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
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_OBJECT_NAME_COLLISION);
    CHECK(said("WKN6: carrier refused: a driver of its name is not a carrier\n"));
    CHECK(!unloads && !loads && !keyDeletes && !fileDeletes && mappedCarrier && !carrierReferences);
    /* The same image with a key of the carrier's: still not unloaded. */
    reset();
    keyForeign = 0;
    keyMarked = keyHasPath = 1;
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_OBJECT_NAME_COLLISION && !unloads && !keyDeletes);
    dropCarrier();
    keyExists = keyMarked = keyHasPath = 0;

    /* A marked key with an ObjectName: the system would name its driver otherwise; not the carrier's. */
    reset();
    keyExists = keyMarked = keyHasPath = keyObjectName = 1;
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_OBJECT_NAME_COLLISION);
    CHECK(said("WKN6: carrier refused: its service key belongs to another driver\n") && !loads && !keyDeletes);
    keyExists = keyMarked = keyHasPath = 0;

    /* An ObjectName added to the key while the carrier runs: the stop unloads nothing and keeps all. */
    reset();
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS);
    keyObjectName = 1;
    driver.DriverUnload(&driver);
    CHECK(said("WKN6: carrier unload refused: its key is not the carrier's\n") && !unloads);
    CHECK(mappedCarrier && keyExists && carrierFileBytes && !keyDeletes && !fileDeletes && !carrierReferences);
    keyObjectName = 0;
    reset();
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS && said("WKN6: carrier reused\n"));
    driver.DriverUnload(&driver);
    CHECK(!mappedCarrier && !keyExists && !carrierFileBytes);

    /* The key's Type changed while the carrier runs (a file system driver is named elsewhere): the
     * stop unloads nothing. */
    reset();
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS);
    keyTypeFs = 1;
    driver.DriverUnload(&driver);
    CHECK(said("WKN6: carrier unload refused: its key is not the carrier's\n") && !unloads && mappedCarrier);
    keyTypeFs = 0;
    reset();
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS && said("WKN6: carrier reused\n"));
    driver.DriverUnload(&driver);
    CHECK(!mappedCarrier && !keyExists && !carrierFileBytes);

    /* Another object under the name at the stop: not the one held, nothing unloaded. */
    reset();
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS);
    objectSwapped = 1;
    driver.DriverUnload(&driver);
    CHECK(said("WKN6: carrier unload refused: its name is not the carrier held\n") && !unloads && mappedCarrier);
    CHECK(!otherReferences && !carrierReferences && keyExists && carrierFileBytes);
    objectSwapped = 0;
    reset();
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS && said("WKN6: carrier reused\n"));
    driver.DriverUnload(&driver);
    CHECK(!mappedCarrier && !keyExists && !carrierFileBytes);

    /* A carrier loaded under the name but with another driver's key: refused, not unloaded. */
    reset();
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS);
    unloadFails = 1;
    driver.DriverUnload(&driver);
    reset();
    keyMarked = 0;
    keyHasPath = 0;
    keyForeign = 1;
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_OBJECT_NAME_COLLISION);
    CHECK(said("WKN6: carrier refused: a driver of its name is not a carrier\n") && !unloads && mappedCarrier);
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
    CHECK(DriverEntry(&driver, &registryPath) == (NTSTATUS)STATUS_IMAGE_ALREADY_LOADED);
    CHECK(said("WKN6: carrier kept status=00000000\n") && !keyDeletes && !fileDeletes && keyExists && carrierFileBytes);
    CHECK(mappedCarrier && !carrierReferences);
    /* The next start finds it loaded and reuses it. */
    reset();
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS && said("WKN6: carrier reused\n") && !loads);
    driver.DriverUnload(&driver);
    CHECK(!mappedCarrier && keyDeletes == 1 && fileDeletes == 1);

    /* An unload that succeeds while another holder keeps the image mapped: the key goes, the
     * file the system still maps is kept, and the next start writes it over. */
    reset();
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS);
    otherHolds = 1;
    driver.DriverUnload(&driver);
    CHECK(unloads == 1 && mappedCarrier && !carrierNamed && keyDeletes == 1 && !fileDeletes && carrierFileBytes);
    CHECK(said("WKN6: carrier file kept status=c0000121\n"));
    otherHolds = 0;
    settle();
    CHECK(!mappedCarrier);
    reset();
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS && loads == 1 && !said("refused"));
    driver.DriverUnload(&driver);
    CHECK(!mappedCarrier && !keyExists && !carrierFileBytes);

    /* A driver lookup that fails after a load: what the name loaded is not known, so nothing is
     * unloaded and key and file are kept; the next start reuses the carrier. */
    reset();
    lookupFailsAfterLoad = 1;
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(said("WKN6: carrier mismatch\n") && said("WKN6: carrier kept status=c0000001\n") && !unloads);
    CHECK(!keyDeletes && !fileDeletes && mappedCarrier && !carrierReferences);
    reset();
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS && said("WKN6: carrier reused\n"));
    driver.DriverUnload(&driver);
    CHECK(!mappedCarrier && !keyExists && !carrierFileBytes);

    /* Another driver's image under the name after the load: not unloaded, nothing removed. */
    reset();
    foreignAfterLoad = 1;
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(said("WKN6: carrier mismatch\n") && !unloads && !keyDeletes && !fileDeletes && !carrierReferences);
    reset();
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS && said("WKN6: carrier reused\n"));
    driver.DriverUnload(&driver);
    CHECK(!mappedCarrier && !keyExists && !carrierFileBytes);
}

/* A failed write or key leaves nothing of the carrier behind; a refused unwind table unloads it. */
static void rollbacks(void)
{
    keyExists = keyHasPath = keyMarked = 0;
    free(carrierFileBytes);
    carrierFileBytes = NULL;
    dropCarrier();

    reset();
    writeFails = 1;
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(!carrierFileBytes && fileDeletes == 1 && !keyExists && !loads && !strcmp(events, "DSRPTX"));

    reset();
    setValueFails = 1;                                  /* ImagePath, after the mark */
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_UNSUCCESSFUL);
    CHECK(!keyExists && keyDeletes == 1 && !carrierFileBytes && fileDeletes == 1 && !loads);

    reset();
    setValueFails = 2;                                  /* the third value, after ImagePath */
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_UNSUCCESSFUL);
    CHECK(!keyExists && keyDeletes == 1 && !carrierFileBytes && fileDeletes == 1 && !loads);

    /* A key at the carrier's name with no ImagePath is no one the route knows: refused, kept. */
    reset();
    keyExists = 1;
    keyHasPath = 0;
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_OBJECT_NAME_COLLISION);
    CHECK(keyExists && !keyDeletes && !loads && !carrierFileBytes);
    keyExists = 0;

    /* An unwind table the code check refuses on the carrier: the vendor entry is not called, the
     * carrier goes again. */
    reset();
    w32(vendorFile + 0x800 + 0x14, 0x2050);             /* the handler in .rdata */
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(said("WKN6: carrier code check refused status=00000005\n") && !said("lookup"));
    CHECK(unloads == 1 && !mappedCarrier && !keyExists && !carrierFileBytes);
    CHECK(!strcmp(events, "DSRPTX") && !driver.DriverUnload);

    /* A refused table never reaches the carrier, even when the carrier will not unload. */
    reset();
    w32(vendorFile + 0x800 + 0x14, 0x2050);
    unloadFails = 1;
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(said("WKN6: carrier code check refused status=00000005\n") && mappedCarrier);
    CHECK(!r32(mappedCarrier + 0x3000) && !r32(mappedCarrier + 0x3004) && !mappedCarrier[0x4000] && !r64(mappedCarrier + 0x1100));   /* nothing copied */
    unloadFails = 0;
    dropCarrier();
    keyExists = keyHasPath = keyMarked = 0;
    free(carrierFileBytes);
    carrierFileBytes = NULL;

    /* A table the system does not answer is cleared again when the carrier will not unload. */
    reset();
    lookupFails = 1;
    unloadFails = 1;
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(said("WKN6: carrier unwind lookup failed\n") && mappedCarrier);
    CHECK(!r32(mappedCarrier + 0x3000) && !r32(mappedCarrier + 0x3008) && mappedCarrier[0x4000] == 0xCC);
    unloadFails = 0;
    dropCarrier();
    keyExists = keyHasPath = keyMarked = 0;
    free(carrierFileBytes);
    carrierFileBytes = NULL;

    /* A vendor entry that fails with a withdrawal pending keeps its table: its code may still run. */
    reset();
    deferStop = 1;
    vendorStatus = STATUS_UNSUCCESSFUL;
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS);
    CHECK(r32(mappedCarrier + 0x3000) == 0x1000);
    deferStop = 0;
    driver.DriverUnload(&driver);
    CHECK(!mappedCarrier);

    /* An entry in data: not called. */
    reset();
    w32(vendorFile + 0x58 + 16, 0x2000);
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(said("WKN6: carrier code check refused status=00000005\n") && !strcmp(events, "DSRPTX"));
    CHECK(unloads == 1 && !mappedCarrier && !keyExists && !carrierFileBytes);

    /* Code not marked executable. */
    reset();
    w32(vendorFile + 0x58 + 0xF0 + 36, 0x40000020);
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(said("WKN6: carrier code check refused status=00000005\n") && unloads == 1 && !mappedCarrier);
}

static void pendingWithdrawal(void)
{
    /* A withdrawal still pending keeps the carrier with the image; a later stop unloads it. */
    reset();
    deferStop = 1;
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS);
    driver.DriverUnload(&driver);
    CHECK(mappedCarrier && !unloads && said("WKN6: native withdrawal pending\n") && driverReferences == 1);
    deferStop = 0;
    driver.DriverUnload(&driver);
    CHECK(!mappedCarrier && unloads == 1 && !driverReferences && device.Deleted && !allocations);

    /* A failed vendor entry with the withdrawal pending: the carrier stays until the retry. */
    reset();
    deferStop = 1;
    vendorStatus = STATUS_UNSUCCESSFUL;
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS);
    CHECK(mappedCarrier && !unloads && said("WKN6: failed entry kept loaded until the native withdrawal completes\n"));
    CHECK(driver.DriverUnload == unload);
    deferStop = 0;
    driver.DriverUnload(&driver);
    CHECK(!mappedCarrier && unloads == 1);

    /* A failed vendor entry otherwise unloads the carrier at once. */
    reset();
    vendorStatus = STATUS_UNSUCCESSFUL;
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_UNSUCCESSFUL);
    CHECK(!mappedCarrier && unloads == 1 && !strcmp(events, "DSRPRECTX") && !driver.DriverUnload);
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
    *file = ExAllocatePoolWithTag(PagedPool, *bytes, LOAD_TAG);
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
    makeVendor(LAYER_REGISTER_NAME);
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
    cleanLoad();
    cngBinds();
    ownWdfBinds();
    ownWdfRefusals();
    reuseAndStale();
    refusals();
    ownership();
    identity();
    cleanups();
    rollbacks();
    pendingWithdrawal();
    ownPairRollback();
    free(carrierFileBytes);
    printf("wkn6carrier_test: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
