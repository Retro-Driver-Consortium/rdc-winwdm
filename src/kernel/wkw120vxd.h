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

#include "wkcc.h"

/* The supplement's private exports are stdcall (0041, section 7; 0042,
 * section 4.9). The form that spells stdcall on each compiler. */
#if defined(_MSC_VER)
#define WKW120_STDCALL __stdcall
#elif defined(__GNUC__) && defined(__i386__)
#define WKW120_STDCALL __attribute__((stdcall))
#else
#define WKW120_STDCALL
#endif

/* One name of an entry's list. Detect is the number of its detector image,
 * WKDnnnnn.SYS (1-based, across every entry, 0041, section 6), or 0 for the
 * one level name, which has no detector. Flags is the bits below. Requires
 * is the index, within the same entry's Names, of a name that must be
 * detected absent for this one to be registered, or -1: the one split name,
 * IoReleaseRemoveLockAndWaitEx, which is supplied on 98 first edition alone,
 * told apart by the detection of IoAcquireRemoveLockEx (0041, section 7). */
#define WKW120_FLAG_HELD   1u    /* a name of question 502: detected, never
                                  * registered while its reading is owed */
#define WKW120_FLAG_OPTION 2u    /* detected and registered only with the
                                  * WDM 1.20 option (0042, section 4.3) */
#define WKW120_FLAG_LEVEL  4u    /* IoIsWdmVersionAvailable: registered last,
                                  * only with the option and a complete set
                                  * (0042, sections 4.2 and 4.6) */
#define WKW120_FLAG_XP_EXTRA 8u /* outside the 466-name level gate (0063, section 4) */
#define WKW120_FLAG_CX8 16u  /* requires the CMPXCHG8B instruction */
typedef struct {
    const char *Name;
    unsigned short Detect;
    unsigned short Flags;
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
    WK51_POWER_ADD, WK51_POWER_REMOVE
};
typedef struct WK51_POWER_LISTENER {
    struct WK51_POWER_LISTENER *Next;
    void (WKW120_STDCALL *Notify)(unsigned);
} WK51_POWER_LISTENER;

#define WKW120_SET_REGISTERED "WkW120SetRegistered"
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
typedef void (WKW120_STDCALL *WKW120_SET_OPTIONS_FN)(unsigned long options);

/* The platform services the core asks for. Every answer is as VXDLDR's
 * (device 27h) and the VMM's cdecl services give it: 0 is success for the
 * loads, the tables and the frees, a load of a detector answers 0 when its
 * image was refused with PELDR_ERR_IMAGE_UNDEFINEDIMPORT (the name absent)
 * and 1 when it bound (the name present), Resolve answers the address or 0,
 * Allocate answers locked zeroed memory or NULL, Detect answers -1 when it
 * cannot tell (the detector not found or not loaded for another reason), a
 * name then neither registered nor counted as kept, ReadOption answers 1 when
 * the WDM 1.20 option is in force after the mark's rule (0042, sections 4.1
 * and 4.5) and 0 otherwise. */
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
} WKW120_LOADER;

/* Run the table list over the loader. Nothing is returned: the VxD's
 * Device_Init succeeds in every case, a failure only logged (0039, section
 * 3.5, "Rollback"). */
void WK_CDECL WkW120VxdRun(const WKW120_LOADER *loader, const WKW120_ENTRY *entries, unsigned short count);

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
