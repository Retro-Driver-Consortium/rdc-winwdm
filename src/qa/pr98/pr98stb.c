/* PR98STB.SYS and PR98ANC.SYS (PR98_ANCHOR), the stub probes of reading R1
 * (design record 0113, sections 3.2, 3.3 and 7). Test code only.
 *
 * Each is the WDM driver (NTMPDriver, DevLoader *NTKERN) of one probe node:
 * PR98STB.SYS of a PCI function in a class of its own, as a hosted node is
 * bound; PR98ANC.SYS of a root node in the System class, as the anchor node
 * is. At DriverEntry each logs, to the debug console:
 *  - the entry count and PR98.VXD's phase and clock (found with Get_DDB), so
 *    that the trace shows whether the entry came before the VxD's
 *    Device_Init had finished;
 *  - the RegistryPath it was given.
 * Its first entry of each start fails with STATUS_DEVICE_NOT_READY (the VxD
 * arms this), so that the VxD's Init_Complete retry is exercised; a later
 * entry succeeds and serves the node as a pass-through function driver.
 * PR98STB.SYS's entries also bind PR98IMG.SYS with pebind.c against
 * PR98LIB.SYS and call its entry: on the failing entry once failing before
 * and once after a wrapper is registered, each unwound by Withdraw and
 * Release; on the later entry succeeding.
 * Every PnP and power IRP the driver sees is logged (minor and state).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include "../../kernel/pebind.h"
#define PR98_TRACE_BODY
#include "pr98.h"

#ifdef PR98_ANCHOR
#define TAG "ANC"
#define FAIL_BIT 2UL
#else
#define TAG "STB"
#define FAIL_BIT 1UL
#endif

#include "pr98vmm.h"

typedef void (NTAPI *DRV_FN)(PVOID);
typedef ULONG (NTAPI *ULONG_FN)(void);
typedef void (NTAPI *MODE_FN)(ULONG);
typedef NTSTATUS (NTAPI *ENTRY_FN)(PDRIVER_OBJECT, PUNICODE_STRING);

typedef struct {
    PDEVICE_OBJECT Lower;
} EXTENSION;

static PR98_STATE *vxd;

static void logUnicode(const char *label, PUNICODE_STRING s)
{
    char text[200];
    USHORT i, n = s ? s->Length / sizeof(WCHAR) : 0;
    if (n > sizeof(text) - 1) n = sizeof(text) - 1;
    for (i = 0; i < n; ++i) text[i] = s->Buffer[i] < 0x80 ? (char)s->Buffer[i] : '?';
    text[n] = 0;
    pr98Text(TAG, label, text);
}

/* --------------------------------------------------------------- the image */
#ifndef PR98_ANCHOR
static PUCHAR readImage(ULONG *size)
{
    static const WCHAR *const paths[] = {
        L"\\SystemRoot\\SYSTEM\\PR98\\PR98IMG.SYS",
        L"\\DosDevices\\C:\\WINDOWS\\SYSTEM\\PR98\\PR98IMG.SYS",
    };
    ULONG p;
    for (p = 0; p < sizeof(paths) / sizeof(paths[0]); ++p) {
        UNICODE_STRING name;
        OBJECT_ATTRIBUTES attributes;
        IO_STATUS_BLOCK io;
        HANDLE file;
        PUCHAR buffer;
        NTSTATUS status;
        RtlInitUnicodeString(&name, paths[p]);
        InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
        status = ZwCreateFile(&file, GENERIC_READ | SYNCHRONIZE, &attributes, &io, NULL, FILE_ATTRIBUTE_NORMAL,
                              FILE_SHARE_READ, FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT, NULL, 0);
        logUnicode("image open", &name);
        pr98Line(TAG, "  ZwCreateFile", (ULONG)status);
        if (!NT_SUCCESS(status)) continue;
        buffer = ExAllocatePool(NonPagedPool, 0x10000);
        if (!buffer) {
            ZwClose(file);
            return NULL;
        }
        status = ZwReadFile(file, NULL, NULL, NULL, &io, buffer, 0x10000, NULL, NULL);
        ZwClose(file);
        pr98Line(TAG, "  ZwReadFile", (ULONG)status);
        pr98Line(TAG, "  bytes", (ULONG)io.Information);
        if (!NT_SUCCESS(status)) {
            ExFreePool(buffer);
            continue;
        }
        *size = (ULONG)io.Information;
        return buffer;
    }
    return NULL;
}

/* Binds PR98IMG.SYS and runs its entry once per mode; a failed entry is
 * unwound by Withdraw and Release, as section 3.3's stub does. */
static int imageWait;

static void imageTest(PDRIVER_OBJECT driver, PUNICODE_STRING path, const ULONG *modes, ULONG count)
{
    ULONG lib = moduleHandle("PR98LIB.SYS"), size = 0, imageSize, i;
    DRV_FN attach, withdraw, release;
    ULONG_FN wrappers;
    MODE_FN setMode;
    WKPB_ENTRY entries[2];
    WKPB_RESOLVER resolver;
    WKPB_RESULT result;
    PUCHAR file, image;
    int rc;
    pr98Line(TAG, "PR98LIB.SYS handle", lib);
    if (!lib) return;
    attach = (DRV_FN)procAddress(lib, "Pr98Attach");
    withdraw = (DRV_FN)procAddress(lib, "Pr98Withdraw");
    release = (DRV_FN)procAddress(lib, "Pr98Release");
    wrappers = (ULONG_FN)procAddress(lib, "Pr98Wrappers");
    setMode = (MODE_FN)procAddress(lib, "Pr98SetMode");
    entries[0].Name = "NdisInitializeWrapper";
    entries[0].Address = procAddress(lib, "Pr98InitializeWrapper");
    entries[1].Name = "Pr98Mode";
    entries[1].Address = procAddress(lib, "Pr98Mode");
    if (!attach || !withdraw || !release || !wrappers || !setMode || !entries[0].Address || !entries[1].Address) {
        pr98Put("PR98 " TAG " library export missing\r\n");
        return;
    }
    if (vxd && vxd->ImageSize) {
        /* The bytes PR98.VXD read at Device_Init: no file I/O in DriverEntry. */
        size = vxd->ImageSize;
        file = ExAllocatePool(NonPagedPool, size);
        if (file) RtlCopyMemory(file, vxd->Image, size);
        pr98Line(TAG, "image bytes from the VxD", size);
    } else {
        /* Before PR98.VXD's Init_Complete read: ZwCreateFile from a boot-time
         * DriverEntry did not return on 98 SE or Me, so only a late entry reads. */
        if (vxd && vxd->Phase < PR98_PHASE_INIT_COMPLETE) {
            pr98Put("PR98 " TAG " image bytes not ready\r\n");
            imageWait = 1;
            return;
        }
        file = readImage(&size);
    }
    if (!file) return;
    imageSize = WkPbImageSize(file, size);
    image = imageSize ? ExAllocatePool(NonPagedPool, imageSize) : NULL;
    if (!image) {
        ExFreePool(file);
        return;
    }
    resolver.Module = "ndis.sys";
    resolver.Table = entries;
    resolver.Count = 2;
    resolver.Callback = NULL;
    resolver.Context = NULL;
    rc = WkPbBind(file, size, image, imageSize, (WKPB_ADDR)image, &resolver, 1, &result);
    ExFreePool(file);
    pr98Line(TAG, "pebind status", (ULONG)rc);
    if (rc != WKPB_OK) {
        pr98Text(TAG, "  unresolved", result.Name);
        ExFreePool(image);
        return;
    }
    for (i = 0; i < count; ++i) {
        NTSTATUS status;
        setMode(modes[i]);
        attach(driver);
        status = ((ENTRY_FN)(image + result.EntryRva))(driver, path);
        pr98Line(TAG, "image mode", modes[i]);
        pr98Line(TAG, "  entry status", (ULONG)status);
        pr98Line(TAG, "  wrappers after entry", wrappers());
        if (!NT_SUCCESS(status)) {
            withdraw(driver);
            release(driver);
            pr98Line(TAG, "  wrappers after unwind", wrappers());
        } else {
            return;                     /* a running image stays bound */
        }
    }
    ExFreePool(image);
}
#endif

/* ---------------------------------------------------- the node's driver */
static NTSTATUS NTAPI addDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo)
{
    PDEVICE_OBJECT fdo;
    NTSTATUS status = IoCreateDevice(driver, sizeof(EXTENSION), NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &fdo);
    pr98Line(TAG, "AddDevice pdo", (ULONG)pdo);
    if (!NT_SUCCESS(status)) return status;
    ((EXTENSION *)fdo->DeviceExtension)->Lower = IoAttachDeviceToDeviceStack(fdo, pdo);
    fdo->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI dispatchPnp(PDEVICE_OBJECT fdo, PIRP irp)
{
    EXTENSION *x = fdo->DeviceExtension;
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    UCHAR minor = s->MinorFunction;
    NTSTATUS status;
    pr98Line(TAG, "pnp minor", minor);
    if (vxd) pr98Line(TAG, "  ms", vxd->Now());
    IoSkipCurrentIrpStackLocation(irp);
    status = IoCallDriver(x->Lower, irp);
    if (minor == IRP_MN_REMOVE_DEVICE) {
        IoDetachDevice(x->Lower);
        IoDeleteDevice(fdo);
    }
    return status;
}

static NTSTATUS NTAPI dispatchPower(PDEVICE_OBJECT fdo, PIRP irp)
{
    EXTENSION *x = fdo->DeviceExtension;
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    pr98Line(TAG, "power minor", s->MinorFunction);
    pr98Line(TAG, "  type", (ULONG)s->Parameters.Power.Type);
    pr98Line(TAG, "  state", (ULONG)s->Parameters.Power.State.DeviceState);
    PoStartNextPowerIrp(irp);
    IoSkipCurrentIrpStackLocation(irp);
    return PoCallDriver(x->Lower, irp);
}

static NTSTATUS NTAPI dispatchOther(PDEVICE_OBJECT fdo, PIRP irp)
{
    EXTENSION *x = fdo->DeviceExtension;
    IoSkipCurrentIrpStackLocation(irp);
    return IoCallDriver(x->Lower, irp);
}

static VOID NTAPI unload(PDRIVER_OBJECT driver)
{
    (void)driver;
    pr98Put("PR98 " TAG " unload\r\n");
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    ULONG i, entry = 0, failing = 0;
    vxd = findVxd();
    if (vxd) {
        entry = ++vxd->StubEntries;
        if (vxd->FailOnce & FAIL_BIT) {
            vxd->FailOnce &= ~FAIL_BIT;
            failing = 1;
        }
        pr98Line(TAG, "DriverEntry, VxD phase", vxd->Phase);
        pr98Line(TAG, "  ms", vxd->Now());
        pr98Line(TAG, "  stub entries", entry);
        pr98Line(TAG, "  VxD table names", vxd->TableNames);
        if (vxd->Phase < PR98_PHASE_DEVICE_DONE) pr98Put("PR98 " TAG "   entered before Device_Init finished\r\n");
    } else {
        pr98Put("PR98 " TAG " DriverEntry, PR98.VXD not found\r\n");
    }
    logUnicode("  RegistryPath", path);
#ifndef PR98_ANCHOR
    {
        static const ULONG failModes[] = { 1, 2 };
        static const ULONG runModes[] = { 3 };
        if (failing) imageTest(driver, path, failModes, 2);
        else imageTest(driver, path, runModes, 1);
    }
#endif
#ifndef PR98_ANCHOR
    if (imageWait) {
        if (failing && vxd) vxd->FailOnce |= FAIL_BIT;   /* the failure cases run on the next entry */
        pr98Put("PR98 " TAG " failing this entry until the image bytes are read\r\n");
        return STATUS_DEVICE_NOT_READY;
    }
#endif
    if (failing) {
        pr98Put("PR98 " TAG " failing this entry with STATUS_DEVICE_NOT_READY\r\n");
        return STATUS_DEVICE_NOT_READY;
    }
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) driver->MajorFunction[i] = dispatchOther;
    driver->MajorFunction[IRP_MJ_PNP] = dispatchPnp;
    driver->MajorFunction[IRP_MJ_POWER] = dispatchPower;
    driver->DriverExtension->AddDevice = addDevice;
    driver->DriverUnload = unload;
    pr98Put("PR98 " TAG " DriverEntry succeeded\r\n");
    return STATUS_SUCCESS;
}
