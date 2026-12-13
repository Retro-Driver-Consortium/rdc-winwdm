/* WKW120.VXD: the static VxD that registers WKW120.SYS's WDM 1.20 names
 * beside the system's own WDM on Windows 98 first edition, 98 Second
 * Edition and Millennium Edition (design records 0039, sections 3.5 and
 * 3.6, and 0041, sections 6 and 7). The supplement's private export
 * WkW120SetRegistered (design record 0042, section 4.9) is called once all
 * of its tables are registered.
 *
 * The table list (WKW120_ENTRY) and its names are generated from
 * docs/testing/wdm-120-surface/native.csv by src/installer/wkw120list.py;
 * nothing else may change them. The core, WkW120VxdRun, is written over a
 * WKW120_LOADER of the VXD's own, so that the host test of src/qa can stand
 * a fake loader in its place (0039, section 8; 0041, section 10).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKW120_VXD_H
#define WINWDM_WKW120_VXD_H

#include "wkw120thread_platform.h"

/* One name of an entry's list. Detect is the number of its detector image,
 * WKDnnnnn.SYS (1-based, across every entry, 0041, section 6), or 0 for the
 * level name and the default replacement, which have no detector. Flags
 * is the bits below. Requires
 * is the index, within the same entry's Names, of a name that must be
 * detected absent for this one to be registered, or -1: the one split name,
 * IoReleaseRemoveLockAndWaitEx, whose default binding requires the absence
 * of IoAcquireRemoveLockEx (0041, section 7). */
#define WKW120_FLAG_HELD   1u    /* a name of question 502: detected, never
                                  * registered while its reading is owed */
#define WKW120_FLAG_OPTION 2u    /* detected and registered only with the
                                  * WDM 1.20 option (0042, section 4.3) */
#define WKW120_FLAG_LEVEL  4u    /* IoIsWdmVersionAvailable: internal tier marker,
                                  * withheld from the 98-family loader
                                  * (0042, sections 4.2 and 4.6) */
#define WKW120_FLAG_XP_EXTRA 8u /* outside the 466-name level gate (0063, section 4) */
#define WKW120_FLAG_CX8 16u  /* requires the CMPXCHG8B instruction */
#define WKW120_FLAG_REPLACE 131072u  /* standalone default replacement (0042, section 4.2) */
#define WKW120_FLAG_RANGE 32u /* range-list routines share one provider */
#define WKW120_FLAG_PLATFORM 64u /* requires a verified platform binding */
#define WKW120_FLAG_REPLACE_NATIVE 128u /* supply even if the detector binds */
#define WKW120_FLAG_NATIVE_WRAPPER 256u /* supply only if the detector binds */
#define WKW120_FLAG_SCOPED 512u /* direct or per-image binding only */
#define WKW120_FLAG_600 1024u  /* detected and registered only with option 2 */
#define WKW120_FLAG_REMOVE_LOCK 2048u  /* one family with either option (0083, 4.3) */
#define WKW120_FLAG_WORK_QUEUE 4096u  /* capture native queue or free before overriding */
#define WKW120_FLAG_WORK_EXTENDED 8192u /* requires a compatible legacy work-item family */
#define WKW120_FLAG_WORK_ALLOC 16384u /* replace allocation with the matching queue layout */
#define WKW120_FLAG_DEVICE_EJECT 32768u /* requires synchronous CONFIGMG ejection */
#define WKW120_FLAG_REFUSED 65536u /* outside completeness when HELD or when the PLATFORM check fails */
#define WKW120_BIND_DEVICE_EJECT "WkW120BindDeviceEject"
typedef struct {
    unsigned (WK_CDECL *AllocatePage)(unsigned first, unsigned last, unsigned *frame, unsigned *linear);
    void (WK_CDECL *FreePage)(unsigned handle);
    void (WKW120_STDCALL *EnterCritical)(void);
    void (WKW120_STDCALL *LeaveCritical)(void);
    void (WKW120_STDCALL *LockPower)(void);
    void (WKW120_STDCALL *UnlockPower)(unsigned processPending);
    void (WKW120_STDCALL *UpdatePower)(unsigned flags, unsigned previous);
} WKW120_PLATFORM98;

#define WKW120_GET98_ANCHOR "WkW120Get98Anchor"
#define WKW120_GET98_IRQL_TARGET "WkW120Get98IrqlTarget"
#define WKW120_SET98_PLATFORM "WkW120Set98Platform"
#define WKW120_CAN_SUPPLY98 "WkW120CanSupply98"
typedef const unsigned char *(WKW120_STDCALL *WKW120_GET98_ANCHOR_FN)(void);
typedef const unsigned char *(WKW120_STDCALL *WKW120_GET98_IRQL_TARGET_FN)(unsigned selector);
typedef void (WKW120_STDCALL *WKW120_SET98_PLATFORM_FN)(const WKW120_PLATFORM98 *platform);
typedef unsigned (WKW120_STDCALL *WKW120_CAN_SUPPLY98_FN)(const char *name);

#define WKW120_FLAG_CONTROLLER 262144u /* register the controller names as a family */
#define WKW120_FLAG_SE_LATER 524288u /* requires the SE/Me native remove-lock detector */
#define WKW120_FLAG_FE_OPTION 1048576u /* only First Edition needs the option */
#define WKW120_FLAG_THREAD_GROUP 2097152u /* one override table (0137) */

typedef struct {
    const char *Name;
    unsigned short Detect;
    unsigned long Flags;
    short Requires;
} WKW120_NAME;

/* One entry of the table list (0039, section 3.5): the module the names are
 * registered under, the library they come from, the library's initializer
 * and the names themselves in ascending order. */
typedef struct {
    const char *Module;
    const char *Library;
    const char *Initialize;
    const WKW120_NAME *Names;
    unsigned short Count;
} WKW120_ENTRY;

/* The generated table list and its number of entries. */
extern const WKW120_ENTRY WkW120Entries[];
extern const unsigned short WkW120EntryCount;

/* The private export the VxD calls once its tables are in (0042, section
 * 4.9), in no list and never registered. */
/* Private WKN51 resolver operations; argument and result are opaque to
 * the shared library. The VxD owns the PE-loader handle. */
enum {
    WK51_NATIVE_DIRECTORY, WK51_NATIVE_OPEN, WK51_NATIVE_FIND, WK51_NATIVE_CLOSE,
    WK51_POWER_ADD, WK51_POWER_REMOVE, WK51_IMAGE_START, WK51_IMAGE_END,
    /* Argument: candidate address. Result: bytes from it to the end of
     * its loaded section on this lease, encoded as a pointer-sized count. */
    WK51_IMAGE_SECTION_BYTES,
    WK51_NATIVE_SAFE_QUERY,
    /* Result: the NdisMaxLevel text of SYSTEM.INI's [WINWDM] section, or NULL
     * (record 0119, section 4.8). */
    WK51_NDIS_LEVEL,
    /* Argument: a physical device object. Result: its devnode (NTKERN), or
     * NULL. */
    WK51_PDO_DEVNODE,
    /* Argument: the image's removal listener, a WKW120_STDCALL function of
     * (devnode, CONFIG_ function, subfunction), or NULL. Result: nonzero
     * when the qualified devnode encoded in the third argument has a
     * captured handler (record 0119, section 4.7). */
    WK51_REMOVAL_LISTEN,
    /* Qualify a routed PDO for CONFIGMG registration, returning its devnode.
     * REMOVE takes that devnode and withdraws the qualification. */
    WK51_ROUTE_DEVNODE_ADD, WK51_ROUTE_DEVNODE_REMOVE,
    /* SE registration lifetime: 1 before INIT_COMPLETE, 2 after, 0 elsewhere.
     * SE_ROUTE_DEVNODE_ADD takes a WKW120_STDCALL listener of the same
     * arguments that returns nonzero to request the dynamic REMOVE result. */
    WK51_SE_REGISTRATION, WK51_SE_ROUTE_DEVNODE_ADD,
    /* Optional WKW120 service for the synchronous WKN6R vendor entry. */
    WK51_KMDF_ADOPTED_ENTRY_OBSOLETE,
    WK51_KMDF_ADOPTED_ENTRY_V1,
    /* The argument is a WK_DIAG_PUBLICATION, borrowed for this call. */
    WK51_DIAG_REGISTER, WK51_DIAG_UPDATE, WK51_DIAG_WITHDRAW,
    /* Argument: const WKW120_ROUTE_THREAD_TABLE_V1 **. Result: a
     * WKW120_ROUTE_THREAD_RESULT encoded as a pointer. */
    WK51_ROUTE_THREAD_TABLE_V1 = 22,
    /* No argument. Resolves the stdcall Stopping(owner, event **) entry.
     * Bind requires both operations. Keep the entry through vendor rundown. */
    WK51_ROUTE_THREAD_STOPPING_V1 = 23,
    /* A named NDIS import confirmed absent on the Second Edition route. */
    WK51_SE_NDIS_ABSENT = 24
};
#define WK51_BIND_DIAG "WkN51BindDiag"
/* Private listener notification after dynamic CONFIG_REMOVE: the third
 * argument is the delegate's CONFIGRET. */
#define WK51_CONFIG_REMOVE_RESULT 0x100UL
void WK_CDECL WkN51RegistrationControl(unsigned message);
typedef struct WK51_POWER_LISTENER {
    struct WK51_POWER_LISTENER *Next;
    void (WKW120_STDCALL *Notify)(unsigned);
} WK51_POWER_LISTENER;

#define WKW120_SET_REGISTERED "WkW120SetRegistered"
#define WKW120_SET_REGISTERED_LEVEL "WkW120SetRegisteredLevel"
/* The option the VxD gives the supplement before its initializer (0042,
 * section 4.1): WKW120.SYS must export it, another library may. */
#define WKW120_SET_OPTIONS "WkW120SetOptions"
/* The supplement, whose entries must have WkW120SetRegistered. */
#define WKW120_SUPPLEMENT "WKW120.SYS"

/* A name the VxD registered, as WkW120SetRegistered takes it. */
typedef struct {
    const char *Module;
    const char *Name;
    void *Address;
} WKW120_REGISTERED;

/* The supplement's initializer and its SetRegistered (0042, section 4.9):
 * neither is in any list, each resolved from the library by name. */
typedef long (WKW120_STDCALL *WKW120_INITIALIZER)(void);
typedef void (WKW120_STDCALL *WKW120_SET_REGISTERED_FN)(const WKW120_REGISTERED *names, unsigned long count);
typedef void (WKW120_STDCALL *WKW120_SET_REGISTERED_LEVEL_FN)(const WKW120_REGISTERED *,
    unsigned long count, unsigned long level);
typedef void (WKW120_STDCALL *WKW120_SET_OPTIONS_FN)(unsigned long options);

/* The platform services the core asks for. Every answer is as VXDLDR's
 * (device 27h) and the VMM's cdecl services give it: 0 is success for the
 * loads, the tables and the frees, a load of a detector answers 0 when its
 * image was refused with PELDR_ERR_IMAGE_UNDEFINEDIMPORT (the name absent)
 * and 1 when it bound (the name present), Resolve answers the address or 0,
 * Allocate answers locked zeroed memory or NULL, Detect answers -1 when it
 * cannot tell (the detector not found or not loaded for another reason), a
 * name then neither registered nor counted as kept. ReadOption answers 0,
 * 1 (WDM 1.20) or 2 (WDM 6.00) after the recovery mark is checked. */
typedef struct {
    void *Ctx;
    void *(WK_CDECL *Allocate)(void *ctx, unsigned long bytes);
    void (WK_CDECL *Free)(void *ctx, void *address);
    long (WK_CDECL *Load)(void *ctx, const char *file, unsigned long *module);
    void *(WK_CDECL *Resolve)(void *ctx, unsigned long module, const char *name);
    long (WK_CDECL *Detect)(void *ctx, unsigned short number);
    long (WK_CDECL *AddTable)(void *ctx, unsigned long *table, const char *module,
        unsigned long functions, unsigned long names, unsigned long ordinalBase,
        const char **nameList, const unsigned short *ordinals, void **addresses);
    long (WK_CDECL *RemoveTable)(void *ctx, unsigned long table);
    long (WK_CDECL *FreeLibrary)(void *ctx, unsigned long module);
    void (WK_CDECL *Log)(void *ctx, const char *text);
    long (WK_CDECL *ReadOption)(void *ctx);
    void *(WK_CDECL *NativeAddress)(unsigned short detector);
    /* Optional. Called once, at entry to the replacement phase: when the
     * run reaches the first standalone replacement row, before that row's
     * library, state or level is checked. It is called even if every
     * replacement row is then skipped (library not loaded, failed or
     * inactive at this level, no detections), and not at all when the
     * list has no replacement row. */
    void (WK_CDECL *BeginReplacements)(void *ctx);
    /* Primary boot only. This hook or a thread row requires a complete
     * active thread table for the raised level. Success makes the wrappers
     * callable and pins the SYS callback; keep the module resident. */
    int (WK_CDECL *PrepareThreadGroup)(void *ctx, unsigned long module,
        WKW120_THREAD_STATE_FN *activate, WKW120_THREAD_STATE_FN *ready);
} WKW120_LOADER;

/* Return the initialized supplement handle after its tables are published.
 * Device_Init still succeeds in every case (0039, section 3.5). */
/* Writes the supplement's MmBadPointer cell once a page is reserved. */
int WkW120PublishBadPointer(void **cell);
unsigned long WK_CDECL WkW120VxdRun(const WKW120_LOADER *loader, const WKW120_ENTRY *entries, unsigned short count);

#define WKW120_KMDF_OPTION 4
#define WKW120_KMDF_REGISTERED 0xffffffffUL
#define WKW120_KMDF_SERVICE "System\\CurrentControlSet\\Services\\Wdf01000"
#define WKW120_KMDF_OWN_SERVICE "System\\CurrentControlSet\\Services\\WkWdf01000"
/* The bridge's Level carries an offer and acknowledgment during connection.
 * Older SYS images leave the offer intact and cannot start the own pair. */
#define WKW120_KMDF_OWN_OFFER 0x80000000UL
#define WKW120_KMDF_OWN_ACCEPTED 0x40000000UL
/* Use distinct offer and export identifiers for this entry ABI. Old peers
 * keep the original bridge prefix and cannot accept the cold extensions. */
#define WKW120_KMDF_ENTRY_OFFER 0x10000000UL
#define WKW120_KMDF_ENTRY_ACCEPTED 0x08000000UL
#define WKW120_KMDF_ADOPTED_ENTRY "WkW120KmdfAdoptedEntryV1"
typedef long (WKW120_STDCALL *WKW120_KMDF_VENDOR_ENTRY)(void *entry, void *driver, void *path);
typedef struct {
    WKW120_KMDF_VENDOR_ENTRY Invoke;
    void *Entry;
} WKW120_KMDF_VENDOR;
typedef long (WKW120_STDCALL *WKW120_KMDF_ADOPTED_CALL)(
    void *stub, const WKW120_KMDF_VENDOR *vendor, void *driver, void *path);
#define WKW120_KMDF_START_FRAMEWORK 1
#define WKW120_KMDF_START_OWN 2
#define WKW120_KMDF_REJECT_SERVICE 2
#define WKW120_KMDF_REGISTRY "\\Registry\\Machine\\"
#define WKW120_KMDF_PATH 260
#define WKW120_KMDF_MAX_NAMES 32
#define WKW120_KMDF_UNSUPPORTED ((long)(int)0xc00000bbUL)
#define WKW120_KMDF_NOT_FOUND ((long)(int)0xc0000034UL)
#define WKW120_KMDF_CANNOT_UNLOAD ((long)(int)0xc0000010UL) /* STATUS_INVALID_DEVICE_REQUEST */
#define WKW120_KMDF_ALREADY_LOADED ((long)(int)0xc000010eUL) /* STATUS_IMAGE_ALREADY_LOADED */
#define WKW120_KMDF_BAD_IMAGE ((long)(int)0xc000007bUL)
#define WKW120_KMDF_NOT_READY ((long)(int)0xc00000a3UL) /* STATUS_DEVICE_NOT_READY */

typedef struct {
    unsigned long EntryRva;
    unsigned long Size;
} WKW120_KMDF_IMAGE;

typedef long (WK_CDECL *WKW120_KMDF_SERVICE_FN)(int unload);
/* Count and flags are the driver object's pointer count and flags on entering
 * DriverEntry (entering == 1) and after it returns (entering == 0).
 * With entering == 2, log the unsupported eject request. The other arguments are unused.
 * This is a private callback between WKW120.SYS and WKW120.VXD. Build and install both images
 * together. Older callbacks interpret event 2 as DriverEntry start, and older SYS images do not
 * supply a valid entry snapshot. */
typedef void (WK_CDECL *WKW120_KMDF_ENTRY_TRACE)(int framework, int entering, long status,
                                               unsigned long count, unsigned long flags);
#ifdef _MSC_VER
typedef long WK_KMDF_HOST_STATUS;
#else
typedef int WK_KMDF_HOST_STATUS;
#endif
struct _UNICODE_STRING;
typedef WK_KMDF_HOST_STATUS (WKW120_STDCALL *WKW120_KMDF_HOST_LOAD)(
    struct _UNICODE_STRING *service, void **token);
struct WK_COLD_IO;
struct WK_COLD_BUILD;
typedef struct {
    void *(WKW120_STDCALL *Lookup)(const char *name);
    int (WKW120_STDCALL *AtPassive)(void);
    long (WKW120_STDCALL *Start)(void *entry, const WKW120_KMDF_IMAGE *image,
                               int framework, void **driver, WKW120_KMDF_ENTRY_TRACE trace);
    long (WKW120_STDCALL *Stop)(void *driver);
    void *(WKW120_STDCALL *CurrentThread)(void);
    void (WKW120_STDCALL *Yield)(void);
    long (WKW120_STDCALL *InstallHost)(void *query, WKW120_KMDF_HOST_LOAD load);
    long (WKW120_STDCALL *CheckHost)(void *query, void *token, WKW120_KMDF_HOST_LOAD load);
    void *(WK_CDECL *ColdAllocate)(void *context, unsigned long bytes);
    void (WK_CDECL *ColdFree)(void *context, void *allocation);
} WKW120_KMDF_API;
/* Private request passed through WkW120SetRegisteredLevel with the reserved
 * count above. The VxD owns it, including the published lookup arrays. */
typedef struct {
    WKW120_KMDF_SERVICE_FN Service;
    unsigned long Level;
    const char **Names;
    void **Addresses;
    volatile long Count;
    const WKW120_KMDF_API *Api;
    void *NativeRemoveLockRelease;
    long (WK_CDECL *QueryModules)(void *buffer, unsigned long size, unsigned long *returned);
    void (WK_CDECL *QueryValueTrace)(long native, unsigned long length, long answered);
    WKW120_KMDF_ADOPTED_CALL AdoptedEntry;
} WKW120_KMDF_BRIDGE;

typedef struct {
    const WKW120_LOADER *Loader;
    void *(WK_CDECL *Entry)(unsigned long module);
    int (WK_CDECL *ImagePath)(char *path);
    long (WK_CDECL *ValidateImage)(int framework, const char *path, const void *entry,
        WKW120_KMDF_IMAGE *image);
    void *(WK_CDECL *NativeRemoveLockRelease)(void);
    long (WK_CDECL *LoadOwn)(int framework, const char *path, unsigned long *module);
    /* ColdContext answers zero only for a proven synchronous native read,
     * USE_PELDR for the existing route, or the native failure status. */
    long (WK_CDECL *ColdContext)(void *driver, void **proof);
    WKW120_KMDF_ADOPTED_CALL AdoptedEntry;
    const struct WK_COLD_IO *ColdIo;
} WKW120_KMDF_LOADER;

extern const WKW120_NAME WkW120KmdfNames[];
extern const unsigned short WkW120KmdfNameCount;
/* Suffix holds the decimal result with its leading space, or is empty. */
typedef void (WK_CDECL *WKW120_LOG_PATH)(const char *prefix, const char *path, const char *suffix);
int WK_CDECL WkW120KmdfPrepare(const WKW120_KMDF_LOADER *loader, const char *folder,
    const char *kit);
int WK_CDECL WkW120KmdfPrepareWithLogPath(const WKW120_KMDF_LOADER *loader, const char *folder,
    const char *kit, WKW120_LOG_PATH logPath);
int WK_CDECL WkW120KmdfPrepareOwn(const WKW120_KMDF_LOADER *loader, const char *folder,
    WKW120_LOG_PATH logPath);
void WK_CDECL WkW120KmdfSetColdBuild(const struct WK_COLD_BUILD *build, const char *folder,
    long selectionStatus);
void WK_CDECL WkW120KmdfPublish(unsigned long supplement, unsigned long level,
    const WKW120_NAME *names, unsigned short count);
void WK_CDECL WkW120KmdfExit(void);

/* Removes the separate table that holds only the four reserved-mapping
 * names of a supplement module that no longer qualifies (canSupply answers
 * for them). Every load of the supplement calls it, the bridge's reload
 * included; a failed removal keeps the handle for the next call. */
void WK_CDECL WkW120VxdWithdrawReservations(const WKW120_LOADER *loader, unsigned long module,
    WKW120_CAN_SUPPLY98_FN canSupply);

#ifdef WK_N51_VXD
void WK_CDECL WkN51ProbeTrace(unsigned message, unsigned *count);
void WK_CDECL WkN51ProbeControl(unsigned message);
void WK_CDECL WkN51ProbeObserve(unsigned frame);
void WK_CDECL WkN51ProbeComplete(unsigned frame, long status);
unsigned WK_CDECL WkN51FullLookupBase(void);
int WK_CDECL WkN51FullLookupHas(const char *name);
void WK_CDECL WkN51FullLookupReport(unsigned count);
#endif

#endif
