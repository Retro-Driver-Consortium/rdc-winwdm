/* The image binder shared by the NDIS 5.1 layer's loader stub on Windows
 * 2000 (design record 0044, section 3.5) and the WDM 1.20 stub of design
 * record 0039. The build selects x86 PE32 by default and x64 PE32+ with
 * WK_PE64 (design record 0088, section 4.1). The binder maps the file into
 * a buffer, relocates it, and binds its imports by an ordered list of
 * resolvers. The NDIS 6.20 loader (design record 0089) also lists an
 * image's imports from one module before binding and finds a named export
 * in a module the system has already mapped.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_PEBIND_H
#define WINWDM_PEBIND_H

#ifdef WK_PE64
typedef unsigned long long WKPB_ADDR;
#else
typedef unsigned long WKPB_ADDR;
#endif

/* The results of a bind; the first fault found is the one reported. */
enum {
    WKPB_OK = 0,
    WKPB_BAD_HEADERS,       /* wrong PE format or headers past the file */
    WKPB_BAD_SECTION,       /* a section past the file or past the image */
    WKPB_BAD_DIRECTORY,     /* the import, relocation or exception directory outside the image or malformed */
    WKPB_BAD_RELOCATION,    /* an invalid relocation type, block or site */
    WKPB_BAD_IMPORT,        /* an import descriptor, name or thunk outside the image */
    WKPB_UNRESOLVED,        /* an import no resolver answered: Module and Name say which */
    WKPB_SMALL,             /* the destination is smaller than the image */
    WKPB_HANDLERS           /* PE32+ only: an unwind entry names an exception or termination
                             * handler, which the kernel cannot find for an image in pool */
};

/* One resolver: given an imported module (as the image names it) and a
 * name (Name non-0) or an ordinal (Name 0), the address, or 0 for none.
 * Table resolvers answer a module whose name matches Module without case;
 * a callback may answer any. */
typedef struct WKPB_ENTRY {
    const char *Name;
    void *Address;
} WKPB_ENTRY;

typedef struct WKPB_RESOLVER {
    const char *Module;                 /* the module a table answers; 0 for a callback of any module */
    const WKPB_ENTRY *Table;            /* sorted or not; searched whole */
    unsigned long Count;
    void *(*Callback)(void *context, const char *module, const char *name, unsigned ordinal);
    void *Context;
} WKPB_RESOLVER;

typedef struct WKPB_RESULT {
    int Status;
    char Module[64];                    /* the module and name of WKPB_UNRESOLVED, cut to fit */
    char Name[128];
    unsigned Ordinal;
    unsigned long EntryRva;             /* the image's entry point, relative to its base */
    unsigned long ImageSize;
} WKPB_RESULT;

/* The image size from the headers, or 0 for invalid headers or the wrong PE format. */
unsigned long WkPbImageSize(const unsigned char *file, unsigned long fileSize);
unsigned long WkPbImageSizeForMachine(const unsigned char *file, unsigned long fileSize,
                                      unsigned long machine);

/* Maps file into image (imageSize bytes, the rest zeroed), relocates it to
 * the address imageBase (normally image itself, as the stub runs it there),
 * and binds every import by the resolvers in order, the first answer taken. */
int WkPbBind(const unsigned char *file, unsigned long fileSize,
             unsigned char *image, unsigned long imageSize, WKPB_ADDR imageBase,
             const WKPB_RESOLVER *resolvers, unsigned count, WKPB_RESULT *result);

/* Additional PE32 checks for an owned, verified KMDF file. The mapped
 * executable check also applies to a private export before it is called. */
#ifndef WK_PE64
int WkPbColdHeaders(const unsigned char *file, unsigned long length,
                    unsigned long imageSize, unsigned long entryRva);
int WkPbColdExports(const unsigned char *base, unsigned long size);
int WkPbExecutableRva(const unsigned char *base, unsigned long size, unsigned long rva);
#endif

/* WkPbBind with flags. WKPB_SYSTEM_UNWIND (PE32+ only): the bound image will
 * run inside a module the system loaded, whose exception directory the
 * system's own function table names (design record 0121), so an unwind entry
 * with a handler is not refused here. The caller checks the table on the
 * module the system loaded, after the copy (WkN6CarrierCheckCode). */
#define WKPB_SYSTEM_UNWIND 0x1
int WkPbBindEx(const unsigned char *file, unsigned long fileSize,
               unsigned char *image, unsigned long imageSize, WKPB_ADDR imageBase,
               const WKPB_RESOLVER *resolvers, unsigned count, unsigned flags, WKPB_RESULT *result);

/* Lists one module's imports in file order, case-insensitive by module.
 * Names point into file. Ordinals occupy NULL slots and count toward cap.
 * Pass names == NULL for sizing. On WKPB_SMALL, count is the required cap.
 * On other errors, ignore any partial output. */
int WkPbImportNames(const unsigned char *file, unsigned long size, const char *module,
                    const char **names, unsigned cap, unsigned *count);

/* Read all import names from the original file. A NULL name denotes an
 * ordinal. The visitor may reject an import by returning zero. Delay imports
 * are rejected because the regular binder does not mediate their resolution. */
typedef int (*WKPB_IMPORT_VISITOR)(void *, const char *, const char *);
int WkPbVisitImports(const unsigned char *file, unsigned long size,
                     WKPB_IMPORT_VISITOR visit, void *context);

/* Finds a named, non-forwarded export in a mapped image of the build's PE format. */
const unsigned char *WkPbFindExportMapped(const unsigned char *base, unsigned long size, const char *name);

/* WkPbBind with a call on the relocated image before the first import is resolved. */
int WkPbBindPrepared(const unsigned char *file, unsigned long fileSize,
                     unsigned char *image, unsigned long imageSize, WKPB_ADDR imageBase,
                     const WKPB_RESOLVER *resolvers, unsigned count, WKPB_RESULT *result,
                     void (*prepare)(void *, const unsigned char *, unsigned long), void *context);

/* WkPbBindPrepared with WkPbBindEx's flags (design record 0127, section 4.1). */
int WkPbBindPreparedEx(const unsigned char *file, unsigned long fileSize,
                       unsigned char *image, unsigned long imageSize, WKPB_ADDR imageBase,
                       const WKPB_RESOLVER *resolvers, unsigned count, unsigned flags, WKPB_RESULT *result,
                       void (*prepare)(void *, const unsigned char *, unsigned long), void *context);

#endif
