/* The Windows 95 backend's handshake with the NDIS host (record 0030,
 * section 3.4f): kernel/vxd_loader.c's ndisLookup, extracted as it is by
 * qa/vxd_ndis_report_test.py, over a fake library: once WKNDIS.SYS is
 * loaded, the host is told this backend reports deletions before the
 * question and report hooks are set, both hooks or neither, and once.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VOID void
#define NTAPI
#define WK_LIB_FOLDERS 3
#define DDB_REFERENCE_DATA 0x2C
#define CHECK(expr) do { if (!(expr)) { printf("line %d: %s\n", __LINE__, #expr); fflush(stdout); exit(1); } } while (0)

typedef void *PVOID;
typedef unsigned int ULONG, *PULONG;
typedef unsigned long ULONG_PTR;
typedef unsigned char UCHAR;
typedef unsigned short USHORT;
typedef uint64_t ULONGLONG;
#include "../include/wk_diag_table.h"
typedef struct DEVICE_OBJECT *PDEVICE_OBJECT;
typedef void (*WKN_QUERY_CONTROLLER_IRQS)(void *pdo, unsigned *connected);
typedef struct {
    void (*Note)(PVOID, const char *, const char *);
    PVOID Context;
    int CheckOpenError;
} LIBRARY_CONTEXT;
typedef struct { PVOID Base; ULONG Size; } WK_LIBRARY;

static UCHAR WkDescriptor[0x40];
static int libraries, libraryCalls;
static WK_LIBRARY wkndis = { &wkndis, 1 };
static int loadable = 1, withDeleting = 1;
static char steps[16];
static unsigned stepCount;
PVOID (NTAPI *WkNdisDeviceDeletingHook)(PDEVICE_OBJECT);
VOID (NTAPI *WkNdisDeviceDeletedHook)(PVOID);

static void step(char c)
{
    CHECK(stepCount + 1 < sizeof(steps));
    steps[stepCount++] = c;
    steps[stepCount] = 0;
}
static void noNote(PVOID context, const char *module, const char *name) { (void)context; (void)module; (void)name; }
static void libraryFolders(const char *name, const char *list[WK_LIB_FOLDERS + 1]) { (void)name; list[0] = NULL; }
static int WkSchedInThread(void) { return 1; }
static WK_LIBRARY *WkLibLoadFrom(int *list, const char *name, const char **folders, int flags, int thread,
    int *calls, LIBRARY_CONTEXT *c)
{
    (void)list; (void)folders; (void)flags; (void)thread; (void)calls;
    CHECK(!strcmp(name, "wkndis.sys") && c->Note == noNote);
    return loadable ? &wkndis : NULL;
}
static void WkPnpQueryControllerIrqs(void *pdo, unsigned *connected) { (void)pdo; (void)connected; }
static PVOID NTAPI hostDeleting(PDEVICE_OBJECT device) { (void)device; return NULL; }
static VOID NTAPI hostDeleted(PVOID token)
{
    /* The handshake: NULL, before either hook is the host's. */
    CHECK(!token && !WkNdisDeviceDeletingHook && !WkNdisDeviceDeletedHook);
    step('H');
}
static VOID NTAPI hostNodes(VOID) { step('N'); }
static VOID NTAPI WkGateNdisPublish(ULONG operation, WK_DIAG_TICKET *ticket,
    const WK_DIAG_ROW *row, ULONG refreshTick)
{
    (void)operation;
    (void)ticket;
    (void)row;
    (void)refreshTick;
}
static PVOID WkLibExport(PVOID base, ULONG size, const char *name, int ordinal, int byOrdinal, int *forwarded)
{
    (void)size; (void)ordinal; (void)byOrdinal;
    CHECK(base == wkndis.Base);
    *forwarded = 0;
    /* This fixture only supplies the deletion and node callbacks. */
    if (!strcmp(name, "WkNdisBindDiag")) return NULL;
    if (!strcmp(name, "WkNdisAnchor")) return &wkndis;
    if (!strcmp(name, "WkNdisDeviceDeleted")) return (PVOID)hostDeleted;
    if (!strcmp(name, "WkNdisDeviceDeleting")) return withDeleting ? (PVOID)hostDeleting : NULL;
    if (!strcmp(name, "WkNdisNodes")) return (PVOID)hostNodes;
    if (!strcmp(name, "NdisMSendComplete")) return (PVOID)&libraries;
    return NULL;
}

#include "vxd_ndis_report_under_test.h"

static void fresh(int deleting)
{
    memset(WkDescriptor, 0, sizeof(WkDescriptor));
    WkNdisDeviceDeletingHook = NULL;
    WkNdisDeviceDeletedHook = NULL;
    withDeleting = deleting;
    stepCount = 0;
    steps[0] = 0;
}

int main(void)
{
    /* No host loaded: nothing told, no hook. */
    fresh(1);
    loadable = 0;
    CHECK(!ndisLookup("NdisMSendComplete") && !stepCount && !WkNdisDeviceDeletedHook);
    loadable = 1;
    /* Loaded: told once, then both hooks; a later lookup tells nothing. */
    CHECK(ndisLookup("NdisMSendComplete") == (PVOID)&libraries);
    CHECK(!strcmp(steps, "HN") && *(PULONG)(WkDescriptor + DDB_REFERENCE_DATA));
    CHECK(WkNdisDeviceDeletingHook == hostDeleting && WkNdisDeviceDeletedHook == hostDeleted);
    CHECK(ndisLookup("NdisMSendComplete") == (PVOID)&libraries && !strcmp(steps, "HN"));
    /* A host without the question: not told, no hook (it records nothing,
     * and the route A layer does not bind over it). */
    fresh(0);
    CHECK(ndisLookup("NdisMSendComplete") == (PVOID)&libraries);
    CHECK(!strcmp(steps, "N") && !WkNdisDeviceDeletingHook && !WkNdisDeviceDeletedHook);
    puts("vxd_ndis_report_test: the Windows 95 backend's handshake with the NDIS host passed");
    return 0;
}
