/* The translated unwind table of a carrier on XP x64 and Server 2003 x64
 * (design record 0127, section 4.2): a vendor image's exception directory
 * read through its section table and written again with every unwind record
 * in version 1, the form the NT 5.2 unwinder reads, no vendor byte changed.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKUNWV1_H
#define WINWDM_WKUNWV1_H

enum {
    WKUNW_OK = 0,
    WKUNW_BAD_IMAGE,        /* not a PE32+ AMD64 file, or headers past the file */
    WKUNW_RANGE,            /* the table, a record, its codes or handler data outside the file's sections */
    WKUNW_VERSION,          /* a record of a version other than 1 or 2, or with flags version 1 does not define */
    WKUNW_CODES,            /* an epilog code after another code, code 7, an undefined code or operands past the count */
    WKUNW_EPILOG,           /* a version 2 epilog the NT 5.2 scan does not take, or whose pops are not the pushes */
    WKUNW_TABLE,            /* entries out of order, overlapping or empty, or a chain to a record no entry names */
    WKUNW_SIZE,             /* the translated table above WKUNW_TABLE_MAX */
    WKUNW_SMALL,            /* the work or output buffer smaller than the plan's */
    WKUNW_MISMATCH          /* the plan is not this file's */
};

/* The largest translated table: it bounds the pool the stub allocates for it. */
#define WKUNW_TABLE_MAX 0x1000000UL
/* The most handler data copied for one record. */
#define WKUNW_DATA_MAX 0x10000UL

typedef struct {
    unsigned long ImageSize;            /* the vendor's SizeOfImage */
    unsigned long VendorRva, VendorSize;/* the vendor's exception directory */
    unsigned long Entries;              /* RUNTIME_FUNCTION entries */
    int Translate;                      /* any record of version 2: the table is translated */
    unsigned long WorkSize;             /* bytes of the work buffer WkUnwPlan and WkUnwBuild take */
    unsigned long OutSize;              /* bytes of the translated table: entries, then records */
    unsigned long DirectorySize;        /* what the carrier's exception directory names: Entries * 12 */
} WKUNW_PLAN;

/* Reads the vendor's exception directory: Entries, Translate and WorkSize. */
int WkUnwCount(const unsigned char *file, unsigned long size, WKUNW_PLAN *plan);

/* Checks every record and every version 2 epilog against the model of the NT 5.2 scan and
 * gives OutSize. work (plan->WorkSize bytes) keeps what WkUnwBuild needs; it is not to be
 * changed between the two calls. */
int WkUnwPlan(const unsigned char *file, unsigned long size, WKUNW_PLAN *plan, unsigned char *work);

/* Writes the translated table for an image whose table starts at tableRva: plan->Entries
 * RUNTIME_FUNCTION entries in the vendor's order, then each distinct record once. */
int WkUnwBuild(const unsigned char *file, unsigned long size, const WKUNW_PLAN *plan, const unsigned char *work,
               unsigned long tableRva, unsigned char *out, unsigned long outSize);

#endif
