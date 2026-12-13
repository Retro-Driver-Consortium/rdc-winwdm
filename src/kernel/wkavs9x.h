/* VXDLDR resolver between WKW120.VXD and the native WDM devnode probe.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_AVS9X_H
#define WK_AVS9X_H

#include "wkcc.h"

#define WK_AVS_9X_MODULE "wkavs9x.sys"
#define WK_AVS_9X_LEASES 128
/* The lease array belongs to the stub; older stubs supply fewer slots. */
#define WK_AVS_9X_ABI_V1 1
#define WK_AVS_9X_ABI_V2 2
/* 3: LockUser and UnlockUser added (record 0050, section 4). */
#define WK_AVS_9X_ABI_V3 3
/* 4 joins version 3 of the user lock (record 0050, section 4) and version 3
 * of the 98 first edition's image read (record 0109, section 6). */
#define WK_AVS_9X_ABI 4
#define WK_AVS_9X_CONFIG_DIRECTORY_MAX 224
/* The longest image name ReadDriverImage takes, in bytes without the NUL. */
#define WK_AVS_9X_IMAGE_NAME_MAX 255
/* ReadDriverImage's own refusals; a positive answer is IFSMgr's error code. */
#define WK_AVS_9X_READ_REFUSED (-1L)
#define WK_AVS_9X_READ_CHANGED (-2L)
/* IFSMgr does not answer yet: refused with no file call. */
#define WK_AVS_9X_READ_NOT_READY (-3L)

typedef struct {
    /* 1 bound, 0 absent, -1 indeterminate. Leases start at zero and belong
     * to the adopted service through its own unload. */
    int (WK_CDECL *Resolve)(const char *module, const char *name, unsigned long *leases, void **out);
    void (WK_CDECL *Release)(unsigned long *leases);
    void *(WK_CDECL *PrivateKs)(const char *name);
    void (WK_CDECL *Log)(const char *line);
} WK_AVS_9X_API_V1;

typedef struct {
    WK_AVS_9X_API_V1 V1;
    /* The init-time config directory as VMM's bytes; the stub converts them with the ANSI code page. */
    const char *(WK_CDECL *WindowsDirectory)(void);
} WK_AVS_9X_API_V2;

/* Interface version 3 of the user lock. No WKW120.VXD answers it: the
 * current table is version 4, which begins with these members. */
typedef struct {
    int (WK_CDECL *Resolve)(const char *module, const char *name, unsigned long *leases, void **out);
    void (WK_CDECL *Release)(unsigned long *leases);
    void *(WK_CDECL *PrivateKs)(const char *name);
    void (WK_CDECL *Log)(const char *line);
    void *(WK_CDECL *LockUser)(void *address, unsigned long bytes, int write);
    void (WK_CDECL *UnlockUser)(void *alias, unsigned long bytes);
} WK_AVS_9X_API_V3;

/* Interface version 4. The first four members are those of every earlier
 * version (WK_AVS_9X_API_V1), so any table can log a refusal. The 98 first
 * edition's image read (record 0109, section 6): that system's ZwCreateFile
 * cannot open the image, so the stub asks the VxD, which reads it by IFSMgr
 * ring-0 file I/O as VXDLDR loads the supplement. */
typedef struct {
    /* 1 bound, 0 absent, -1 indeterminate. Leases start at zero and belong
     * to the adopted service through its own unload. */
    int (WK_CDECL *Resolve)(const char *module, const char *name, unsigned long *leases, void **out);
    void (WK_CDECL *Release)(unsigned long *leases);
    void *(WK_CDECL *PrivateKs)(const char *name);
    void (WK_CDECL *Log)(const char *line);
    /* A user range locked in the requesting thread under a global alias
     * (_LinPageLock with PAGEMAPGLOBAL), each page checked present, user
     * and, when write is nonzero, writable: the alias of address, or 0 with
     * nothing locked. UnlockUser takes that alias and the same byte count
     * and may run in any context. */
    void *(WK_CDECL *LockUser)(void *address, unsigned long bytes, int write);
    void (WK_CDECL *UnlockUser)(void *alias, unsigned long bytes);
    /* The init-time config directory as VMM's bytes; the stub converts them with the ANSI code page. */
    const char *(WK_CDECL *WindowsDirectory)(void);
    /* 0 under any VMM other than 4.10. Under 4.10: 1 when the registry's
     * VersionNumber is 4.10.1998 (98 first edition), 0 for 4.10.2222 (SE),
     * -1 for any other value or none (the build may be FE). The stub reads
     * the image through ReadDriverImage unless 0. */
    int (WK_CDECL *FirstEdition)(void);
    /* Reads <Windows folder>\SYSTEM32\DRIVERS\<name>, name a filename of
     * the system's ANSI code page without a separator. With buffer NULL,
     * *size receives the file's size; otherwise capacity must be that size
     * and the whole file is read into buffer. 0 on success, else
     * WK_AVS_9X_READ_REFUSED, WK_AVS_9X_READ_CHANGED (the size is not
     * capacity, or the read came back short), WK_AVS_9X_READ_NOT_READY
     * (IFSMgr does not answer yet) or IFSMgr's error code, a failed close
     * included when nothing failed before it. */
    long (WK_CDECL *ReadDriverImage)(const char *name, void *buffer, unsigned long capacity,
                                     unsigned long *size);
} WK_AVS_9X_API;

/* The private entry of WKW120.SYS (WkW120AvsAddress) through which the
 * bridge hands the supplement this table before its initialization. */
#define WK_AVS_9X_SET_API "WkAvsSet9xApi"

/* PrivateKs lookups, independent of the bridge table's version. The caller
 * owns successful bytes and supplies its allocator. DOS is available in both
 * builds, and ImageProbe is the qualification-only late IFSMgr route. */
#define WK_AVS_9X_IMAGE_DOS "WkAvsImageDos"
#define WK_AVS_9X_IMAGE_PROBE "WkAvsImageProbe"
#define WK_AVS_9X_KERNEL32_INITED 0x50000000UL /* SYSSTATE_KERNEL32INITED, VMM.H */
typedef void *(WK_CDECL *WK_AVS_IMAGE_ALLOC)(unsigned long);
typedef void (WK_CDECL *WK_AVS_IMAGE_FREE)(void *);
typedef struct {
    unsigned long (WK_CDECL *InitState)(void);
    void *(WK_CDECL *Read)(const char *leaf, WK_AVS_IMAGE_ALLOC allocate,
                           WK_AVS_IMAGE_FREE release, unsigned long *size);
} WK_AVS_IMAGE_PROBE;

#endif
