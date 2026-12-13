/* The carrier image of route C on x64 (design record 0121, section 3):
 * a PE32+ native image with a vendor image's layout and none of its bytes,
 * loaded by the system so that the system's function table covers the
 * vendor image placed inside it.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKN6CARRIER_H
#define WINWDM_WKN6CARRIER_H

enum {
    WKN6C_OK = 0,
    WKN6C_BAD_IMAGE,        /* not a PE32+ AMD64 image, or headers past the file */
    WKN6C_LAYOUT,           /* sections out of order, unaligned, past the image, or under the carrier's headers */
    WKN6C_SMALL,            /* the output buffer is smaller than the plan's file */
    WKN6C_MISMATCH,         /* a loaded module is not this plan's carrier */
    WKN6C_CODE,             /* the entry or unwind data is not where the system can run and find it */
    WKN6C_GAP               /* the vendor's first section starts past the carrier's aligned headers */
};

/* DRIVER_OBJECT.DriverUnload on x64 (WDK 7.1 wdm.h; the loader asserts it). */
#define WKN6C_UNLOAD_SLOT 0x68
#define WKN6C_TRAILER_SIZE 0x40
#define WKN6C_MARK_OFFSET 0x20
/* The largest carrier file: the plan refuses one above it, and the loader reads back no file above it. */
#define WKN6C_FILE_MAX 0x8000000UL

typedef struct {
    unsigned long VendorImageSize;      /* the vendor's SizeOfImage */
    unsigned long CopyStart;            /* the vendor's lowest section RVA: [CopyStart, VendorImageSize) is copied */
    unsigned long SectionAlignment, FileAlignment;
    unsigned long SectionCount;         /* the vendor's; the carrier has one more */
    unsigned long HeaderSize;           /* the carrier's SizeOfHeaders */
    unsigned long TrailerRva;
    unsigned long ImageSize, FileSize;  /* the carrier's */
    unsigned long ExceptionRva, ExceptionSize;
    unsigned long TimeStamp, CheckSum;  /* the vendor's, for the mark */
    int FullRaw;                        /* sub-page alignment: every section's raw data written */
    /* The translated unwind table's section after the trailer (record 0127, section 4.2), when
     * WkN6CarrierPlanUnwind gave one: ExceptionRva and ExceptionSize then name its start. */
    unsigned long UnwRva, UnwSize;
} WKN6_CARRIER;

/* The WKUNW section's name and rights: data, read and write, no raw data but below a page. */
#define WKN6C_UNWIND_NAME "WKUNW"
#define WKN6C_UNWIND_RIGHTS 0xC0000040UL
/* The largest WKUNW section (wkunwv1.h, WKUNW_TABLE_MAX). */
#define WKN6C_UNWIND_MAX 0x1000000UL

/* Reads the vendor file's headers into a plan. */
int WkN6CarrierPlan(const unsigned char *file, unsigned long fileSize, WKN6_CARRIER *plan);

/* Gives plan a WKUNW section of tableSize bytes after the trailer, whose first directorySize
 * bytes the carrier's exception directory names (record 0127, section 4.2). */
int WkN6CarrierPlanUnwind(WKN6_CARRIER *plan, unsigned long tableSize, unsigned long directorySize);

/* Writes the carrier file of plan (plan->FileSize bytes) into out. */
int WkN6CarrierWrite(const unsigned char *file, unsigned long fileSize, const WKN6_CARRIER *plan,
                     unsigned char *out, unsigned long outSize);

/* Whether a mapped module (base, size from its driver object) is plan's carrier; with
 * carrier (the file WkN6CarrierWrite made of plan), its section table and trailer too. */
int WkN6CarrierMatches(const unsigned char *base, unsigned long size, const WKN6_CARRIER *plan,
                       const unsigned char *carrier);

/* Whether a file (on disk) is a carrier of this project's: the trailer's code and mark. */
int WkN6CarrierIsCarrier(const unsigned char *file, unsigned long size);

/* Whether a mapped module (base, size from its driver object) is a carrier of this project's,
 * of any plan: the trailer's code and mark at the trailer section's address. */
int WkN6CarrierIsMapped(const unsigned char *base, unsigned long size);

/* Checks the vendor image as the system will run it inside plan's carrier (carrier, size: the
 * mapped carrier, whose own headers are read): image holds the bytes at their RVAs that are or
 * will be copied in, [CopyStart, VendorImageSize) (the bound pool image before the copy, the
 * carrier itself after it). The entry (entryRva) and every unwind entry, the unwind data and
 * each handler lie in that range, the code in sections marked IMAGE_SCN_MEM_EXECUTE; the table
 * is 4-byte aligned and sorted without overlap; each unwind record is version 1 with defined
 * flags and operation codes whose operands fit its count. With a WKUNW section the table, the
 * unwind records and the chained entries may lie in it too, read from the carrier. */
int WkN6CarrierCheckCode(const unsigned char *carrier, unsigned long size, const unsigned char *image,
                         const WKN6_CARRIER *plan, unsigned long entryRva);

/* WkN6CarrierCheckCode with the WKUNW section's bytes read from table (plan->UnwSize bytes, the
 * table built in pool before it is written into the carrier: record 0127, section 4.3). */
int WkN6CarrierCheckCodeTable(const unsigned char *carrier, unsigned long size, const unsigned char *image,
                              const unsigned char *table, const WKN6_CARRIER *plan, unsigned long entryRva);

#endif
