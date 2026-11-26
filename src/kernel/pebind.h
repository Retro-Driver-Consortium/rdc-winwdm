/* The image binder shared by the NDIS 5.1 layer's loader stub on Windows
 * 2000 (design record 0044, section 3.5) and the WDM 1.20 stub of design
 * record 0039: a PE32 x86 image's file bytes checked, mapped into a buffer
 * of its image size, relocated to that buffer's address, and its imports
 * bound by an ordered list of resolvers. Pure C over the caller's buffers,
 * with no kernel call, so that the build host's test (qa/pebind_test.c)
 * reads the code the stubs run. No export directory is read.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_PEBIND_H
#define WINWDM_PEBIND_H

/* The results of a bind; the first fault found is the one reported. */
enum {
    WKPB_OK = 0,
    WKPB_BAD_HEADERS,       /* not an x86 PE32 image, or headers past the file */
    WKPB_BAD_SECTION,       /* a section past the file or past the image */
    WKPB_BAD_DIRECTORY,     /* the import or relocation directory outside the image */
    WKPB_BAD_RELOCATION,    /* a relocation of a type other than HIGHLOW or ABSOLUTE, or a site outside the image */
    WKPB_BAD_IMPORT,        /* an import descriptor, name or thunk outside the image */
    WKPB_UNRESOLVED,        /* an import no resolver answered: Module and Name say which */
    WKPB_SMALL              /* the destination is smaller than the image */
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

/* The image size an image's headers give, or 0 where they are not an x86 PE32 image. */
unsigned long WkPbImageSize(const unsigned char *file, unsigned long fileSize);

/* Maps file into image (imageSize bytes, the rest zeroed), relocates it to
 * the address imageBase (normally image itself, as the stub runs it there),
 * and binds every import by the resolvers in order, the first answer taken. */
int WkPbBind(const unsigned char *file, unsigned long fileSize,
             unsigned char *image, unsigned long imageSize, unsigned long imageBase,
             const WKPB_RESOLVER *resolvers, unsigned count, WKPB_RESULT *result);

#endif
