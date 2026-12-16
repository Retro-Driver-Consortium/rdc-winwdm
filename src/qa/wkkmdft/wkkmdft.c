/*
 * WKKMDFT: KMDF test client for rdc-winwdm's NT driver host.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * A non-PnP KMDF driver, built against KMDF 1.9 (WKKMDF9.SYS) and
 * KMDF 1.11 (WKKMDF11.SYS) from this one source.  The host runs it by
 * calling DriverEntry; it touches no hardware.  Built with -DWKK_PNP
 * (WKKMDP9.SYS and WKKMDP11.SYS) it is a PnP driver instead: its
 * EvtDriverDeviceAdd creates a function device object and runs the timer
 * and work item tests under it (a control device with an SDDL string needs
 * ZwSetSecurityObject, which NT 3.1 to 4.0 do not export).  Every line it
 * prints through DbgPrint starts with "KMDFT ".
 *
 * The x64 build (WKKMDF11.SYS for XP x64 and Server 2003 x64, design record
 * 0127, section 6) also walks the stack from a framework callback and, when
 * its Parameters value UnwindRaise is 1, raises an exception in a cleanup
 * callback and catches it around WdfObjectDelete, so that the system's
 * unwinder crosses the library's frames. It asks the system's unwinder at
 * library return addresses directly, the handlers and their data included,
 * and with its Parameters value UnloadHold 1 it queues a work item from its
 * unload callback that outlives the unload. Its lines also go to port 0xE9.
 */

#include <ntifs.h>
#include <wdf.h>
#if defined(_WIN64) && !defined(WKK_PNP)
#include <stdarg.h>
#define WKK_UNWIND 1
#endif

static int g_pass;
static int g_fail;
static KEVENT g_event;
static WDFDRIVER g_driver;
static WDFDEVICE g_device;

#ifndef WKK_KMDF_MINOR
#define WKK_KMDF_MINOR 9
#endif

#ifdef WKK_UNWIND
int __cdecl _vsnprintf(char *buffer, size_t count, const char *format, va_list args);

/* Each line to the debugger and to port 0xE9, where the reading's rig keeps it. */
static ULONG wkkPrint(const char *format, ...)
{
    char line[256];
    va_list args;
    int n, i;

    va_start(args, format);
    n = _vsnprintf(line, sizeof(line) - 1, format, args);
    va_end(args);
    if (n < 0 || n > (int)sizeof(line) - 1) n = (int)sizeof(line) - 1;
    line[n] = 0;
    for (i = 0; i < n; ++i) WRITE_PORT_UCHAR((PUCHAR)(ULONG_PTR)0xE9, (UCHAR)line[i]);
    return DbgPrint("%s", line);
}
#define DbgPrint wkkPrint
#endif

#if defined(WKK_PNP) && defined(WKK_E9_SUMMARY)
/* The x86 WDK declaration imports WRITE_PORT_UCHAR from the HAL.
 * Use the compiler's port instruction for the 9x test fixture. */
void __cdecl __outbyte(unsigned short port, unsigned char value);
#pragma intrinsic(__outbyte)
#undef WRITE_PORT_UCHAR
#define WRITE_PORT_UCHAR(port, value) __outbyte((USHORT)(ULONG_PTR)(port), (value))

static void write_e9_text(const char *text)
{
    while (*text)
        WRITE_PORT_UCHAR((PUCHAR)(ULONG_PTR)0xE9, (UCHAR)*text++);
}

static void write_e9_decimal(int value)
{
    char digits[10];
    char *digit = digits + sizeof(digits);
    unsigned int magnitude = (unsigned int)value;

    if (value < 0) {
        write_e9_text("-");
        magnitude = 0U - magnitude;
    }
    do {
        *--digit = (char)('0' + magnitude % 10);
        magnitude /= 10;
    } while (magnitude);
    while (digit != digits + sizeof(digits))
        WRITE_PORT_UCHAR((PUCHAR)(ULONG_PTR)0xE9, (UCHAR)*digit++);
}

static void write_e9_hex(ULONG value)
{
    static const char digits[] = "0123456789abcdef";
    int shift;

    for (shift = 28; shift >= 0; shift -= 4)
        WRITE_PORT_UCHAR((PUCHAR)(ULONG_PTR)0xE9,
            (UCHAR)digits[(value >> shift) & 0xf]);
}
#endif

static void report(const char *name, NTSTATUS st, int ok)
{
    if (ok)
        g_pass++;
    else
        g_fail++;
    DbgPrint("KMDFT %s %s %08lx\n", name, ok ? "PASS" : "FAIL", (ULONG)st);
#if defined(WKK_PNP) && defined(WKK_E9_SUMMARY)
    write_e9_text("KMDFT ");
    write_e9_text(name);
    write_e9_text(ok ? " PASS " : " FAIL ");
    write_e9_hex((ULONG)st);
    write_e9_text("\n");
#endif
}

#ifdef WKK_UNWIND
static ULONG walk(const char *tag);
#define WALK(tag) ((void)walk(tag))
#else
#define WALK(tag) ((void)0)
#endif

#ifdef WKK_UNWIND
/* With its Parameters value UnloadHold 1 (record 0127, section 6), the client queues a work item from
 * its unload callback whose routine is its own and runs for three seconds: the adopting stub's hold on
 * the client's image then outlives the unload, and the last release, on the system worker after the
 * routine returns, unloads the client's carrier. The item is queued against a device of the client's
 * own, made for it and deleted in the same callback; the item's reference keeps it until the item has
 * run. The routine calls nothing of the framework, which may be unloaded by then. */
static PDEVICE_OBJECT g_holdDevice;

static VOID holdRoutine(PDEVICE_OBJECT device, PVOID context)
{
    LARGE_INTEGER delay;
    UNREFERENCED_PARAMETER(device);
    DbgPrint("KMDFT hold item running after the unload\n");
    delay.QuadPart = -30000000LL;
    KeDelayExecutionThread(KernelMode, FALSE, &delay);
    DbgPrint("KMDFT hold item returns\n");
    IoFreeWorkItem((PIO_WORKITEM)context);
}

static void queueHold(void)
{
    PIO_WORKITEM item;
    if (!g_holdDevice) return;
    item = IoAllocateWorkItem(g_holdDevice);
    if (item) IoQueueWorkItem(item, holdRoutine, DelayedWorkQueue, item);
    DbgPrint("KMDFT hold item %s\n", item ? "queued" : "not allocated");
    IoDeleteDevice(g_holdDevice);
    g_holdDevice = NULL;
}
#endif

static VOID EvtUnload(WDFDRIVER driver)
{
    UNREFERENCED_PARAMETER(driver);
    DbgPrint("KMDFT UNLOAD\n");
#if defined(WKK_PNP) && defined(WKK_E9_SUMMARY)
    write_e9_text("KMDFT UNLOAD\n");
#endif
    WALK("unload");
#ifdef WKK_UNWIND
    queueHold();
#endif
}

static VOID EvtTimer(WDFTIMER timer)
{
    UNREFERENCED_PARAMETER(timer);
    WALK("timer");
    KeSetEvent(&g_event, 0, FALSE);
}

static VOID EvtWork(WDFWORKITEM item)
{
    UNREFERENCED_PARAMETER(item);
    WALK("work");
    KeSetEvent(&g_event, 0, FALSE);
}

#ifndef WKK_PNP
#define IOCTL_WKK_SECURITY CTL_CODE(FILE_DEVICE_UNKNOWN, 0x800, METHOD_BUFFERED, FILE_WRITE_ACCESS)

/* Every NT release of the scope exports KeGetPreviousMode and reads the thread's own field; ExGetPreviousMode
 * is exported by NT 4.0 only, and the host answers it from the process on NT 3.x (an attach to System
 * then reads as KernelMode). The reading wants the thread's field. */
#ifdef _WIN64
/* The x64 kernels export ExGetPreviousMode only; it reads the thread's own field there. */
#define KeGetPreviousMode ExGetPreviousMode
#else
NTKERNELAPI KPROCESSOR_MODE NTAPI KeGetPreviousMode(VOID);
#endif

typedef struct {
    WORK_QUEUE_ITEM Work;
    KEVENT Done;
    HANDLE Key;
    NTSTATUS Status;
} SECURITY_TEST;

/* The object whose DACL is set must carry a security descriptor: an unnamed
 * event has none on NT 4.0 and the call answers STATUS_NO_SECURITY_ON_OBJECT
 * (c00000d7, read in a guest). A volatile registry key always has one. A
 * system worker creates it, so the handle lives in the System process's
 * table and the measured call is the first Zw service the caller's thread
 * makes (NT 3.1 changed PreviousMode across an earlier Zw call). */
static VOID SecurityKeyWorker(PVOID context)
{
    SECURITY_TEST *test = context;
    OBJECT_ATTRIBUTES attr;
    UNICODE_STRING name;
    ULONG disposition;

    RtlInitUnicodeString(&name, L"\\Registry\\Machine\\Software\\WKKMDFTSEC");
    InitializeObjectAttributes(&attr, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    test->Status = ZwCreateKey(&test->Key, DELETE | WRITE_DAC, &attr, 0, NULL, REG_OPTION_VOLATILE,
        &disposition);
    KeSetEvent(&test->Done, IO_NO_INCREMENT, FALSE);
}

static NTSTATUS testSecurityOnCaller(void)
{
    SECURITY_TEST test;
    ACL acl;
    SECURITY_DESCRIPTOR descriptor;
    NTSTATUS st;
    KPROCESSOR_MODE before, after, m0, m1, m2;
    BOOLEAN attach;

    st = RtlCreateAcl(&acl, sizeof(acl), ACL_REVISION);
    if (!NT_SUCCESS(st)) return st;
    st = RtlCreateSecurityDescriptor(&descriptor, SECURITY_DESCRIPTOR_REVISION);
    if (!NT_SUCCESS(st)) return st;
    st = RtlSetDaclSecurityDescriptor(&descriptor, TRUE, &acl, FALSE);
    if (!NT_SUCCESS(st)) return st;

    m0 = KeGetPreviousMode();
    KeInitializeEvent(&test.Done, NotificationEvent, FALSE);
    ExInitializeWorkItem(&test.Work, SecurityKeyWorker, &test);
    ExQueueWorkItem(&test.Work, DelayedWorkQueue);
    KeWaitForSingleObject(&test.Done, Executive, KernelMode, FALSE, NULL);
    m1 = KeGetPreviousMode();
    if (!NT_SUCCESS(test.Status)) return test.Status;

    /* NT 3.x/4.0 have no OBJ_KERNEL_HANDLE: attach to the System process, still on the
     * originating thread, so another user thread cannot close or replace the handle during
     * the kernel-mode service. */
    attach = IoGetCurrentProcess() != PsInitialSystemProcess;
    if (attach) KeAttachProcess((PRKPROCESS)PsInitialSystemProcess);
    m2 = KeGetPreviousMode();
    before = m2;
    st = ZwSetSecurityObject(test.Key, DACL_SECURITY_INFORMATION, &descriptor);
    after = KeGetPreviousMode();
    ZwDeleteKey(test.Key);
    ZwClose(test.Key);
    if (attach) KeDetachProcess();
    DbgPrint("KMDFT security modes entry=%d wait=%d attach=%d detach=%d\n",
        (int)m0, (int)m1, (int)m2, (int)KeGetPreviousMode());
    DbgPrint("KMDFT security before=%d status=%08lx after=%d\n",
        (int)before, (ULONG)st, (int)after);
    return st;
}
#endif

static VOID EvtIoDeviceControl(WDFQUEUE queue, WDFREQUEST request,
    size_t outlen, size_t inlen, ULONG code)
{
    NTSTATUS st;

    UNREFERENCED_PARAMETER(queue);
    UNREFERENCED_PARAMETER(outlen);
    UNREFERENCED_PARAMETER(inlen);
#ifdef WKK_PNP
    UNREFERENCED_PARAMETER(code);
    st = STATUS_SUCCESS;
#else
    st = STATUS_INVALID_DEVICE_REQUEST;
    if (code == IOCTL_WKK_SECURITY && !outlen && !inlen) {
        /* A queued request can be delivered on a different thread. Such a
         * delivery cannot measure restoration on the initiating user thread. */
        if (KeGetCurrentIrql() != PASSIVE_LEVEL || KeGetPreviousMode() != UserMode ||
            WdfRequestWdmGetIrp(request)->Tail.Overlay.Thread != KeGetCurrentThread()) {
            DbgPrint("KMDFT security request did not run on its user thread\n");
            st = STATUS_INVALID_DEVICE_STATE;
        } else {
            st = testSecurityOnCaller();
        }
    }
#endif
    WdfRequestComplete(request, st);
}

static NTSTATUS wait_event(void)
{
    LARGE_INTEGER to;

    to.QuadPart = -20000000;      /* 2 s */
    return KeWaitForSingleObject(&g_event, Executive, KernelMode, FALSE, &to);
}

static void test_version(void)
{
    WDF_DRIVER_VERSION_AVAILABLE_PARAMS p;
    BOOLEAN a9, a11;

    WDF_DRIVER_VERSION_AVAILABLE_PARAMS_INIT(&p, 1, 9);
    a9 = WdfDriverIsVersionAvailable(g_driver, &p);
    WDF_DRIVER_VERSION_AVAILABLE_PARAMS_INIT(&p, 1, 11);
    a11 = WdfDriverIsVersionAvailable(g_driver, &p);
    DbgPrint("KMDFT version 1.9 available=%d 1.11 available=%d (built for 1.%d)\n",
        (int)a9, (int)a11, WKK_KMDF_MINOR);
#if defined(WKK_PNP) && defined(WKK_E9_SUMMARY)
    write_e9_text("KMDFT version 1.9 available=");
    write_e9_decimal((int)a9);
    write_e9_text(" 1.11 available=");
    write_e9_decimal((int)a11);
    write_e9_text(" (built for 1.");
    write_e9_decimal(WKK_KMDF_MINOR);
    write_e9_text(")\n");
#endif
    report("version", STATUS_SUCCESS,
        a9 != FALSE && (WKK_KMDF_MINOR < 11 || a11 != FALSE));   /* the runtime decides whether 1.11 is also available: the reading judges that */
}

static void test_memory(void)
{
    WDFMEMORY mem = NULL;
    PVOID buf = NULL;
    NTSTATUS st;

    st = WdfMemoryCreate(WDF_NO_OBJECT_ATTRIBUTES, NonPagedPool, 'tdfK', 64,
        &mem, &buf);
    if (NT_SUCCESS(st)) {
        RtlFillMemory(buf, 64, 0x5a);
        if (WdfMemoryGetBuffer(mem, NULL) != buf ||
            ((PUCHAR)buf)[63] != 0x5a)
            st = STATUS_UNSUCCESSFUL;
        WdfObjectDelete(mem);
    }
    report("memory", st, NT_SUCCESS(st));
}

static void test_spinlock(void)
{
    WDFSPINLOCK lock = NULL;
    NTSTATUS st = WdfSpinLockCreate(WDF_NO_OBJECT_ATTRIBUTES, &lock);

    if (NT_SUCCESS(st)) {
        WdfSpinLockAcquire(lock);
        WdfSpinLockRelease(lock);
        WdfObjectDelete(lock);
    }
    report("spinlock", st, NT_SUCCESS(st));
}

static void test_waitlock(void)
{
    WDFWAITLOCK lock = NULL;
    NTSTATUS st = WdfWaitLockCreate(WDF_NO_OBJECT_ATTRIBUTES, &lock);

    if (NT_SUCCESS(st)) {
        st = WdfWaitLockAcquire(lock, NULL);
        if (NT_SUCCESS(st))
            WdfWaitLockRelease(lock);
        WdfObjectDelete(lock);
    }
    report("waitlock", st, NT_SUCCESS(st));
}

static void test_collection(void)
{
    WDFCOLLECTION col = NULL;
    WDFMEMORY mem = NULL;
    NTSTATUS st;
    int ok = 0;

    st = WdfCollectionCreate(WDF_NO_OBJECT_ATTRIBUTES, &col);
    if (NT_SUCCESS(st))
        st = WdfMemoryCreate(WDF_NO_OBJECT_ATTRIBUTES, NonPagedPool, 'tdfK',
            16, &mem, NULL);
    if (NT_SUCCESS(st))
        st = WdfCollectionAdd(col, mem);
    if (NT_SUCCESS(st) && WdfCollectionGetCount(col) == 1) {
        WdfCollectionRemove(col, mem);
        ok = WdfCollectionGetCount(col) == 0;
    }
    if (mem != NULL)
        WdfObjectDelete(mem);
    if (col != NULL)
        WdfObjectDelete(col);
    report("collection", st, NT_SUCCESS(st) && ok);
}

static void test_string(void)
{
    static const WCHAR text[] = L"KMDFT";
    UNICODE_STRING lit, got;
    WDFSTRING str = NULL;
    NTSTATUS st;
    int ok = 0;

    RtlInitUnicodeString(&lit, text);
    st = WdfStringCreate(&lit, WDF_NO_OBJECT_ATTRIBUTES, &str);
    if (NT_SUCCESS(st)) {
        WdfStringGetUnicodeString(str, &got);
        ok = RtlEqualUnicodeString(&lit, &got, FALSE);
        WdfObjectDelete(str);
    }
    report("string", st, NT_SUCCESS(st) && ok);
}

static void test_timer(void)
{
    WDF_TIMER_CONFIG cfg;
    WDF_OBJECT_ATTRIBUTES attr;
    WDFTIMER timer = NULL;
    NTSTATUS st;

    WDF_TIMER_CONFIG_INIT(&cfg, EvtTimer);
    WDF_OBJECT_ATTRIBUTES_INIT(&attr);
    attr.ParentObject = g_device;
    KeClearEvent(&g_event);
    st = WdfTimerCreate(&cfg, &attr, &timer);
    if (NT_SUCCESS(st)) {
        WdfTimerStart(timer, WDF_REL_TIMEOUT_IN_MS(20));
        st = wait_event();
        if (st == STATUS_SUCCESS) {
            WdfTimerStop(timer, TRUE);
            WdfObjectDelete(timer);
        }
    }
    report("timer", st, st == STATUS_SUCCESS);
}

static void test_workitem(void)
{
    WDF_WORKITEM_CONFIG cfg;
    WDF_OBJECT_ATTRIBUTES attr;
    WDFWORKITEM item = NULL;
    NTSTATUS st;

    WDF_WORKITEM_CONFIG_INIT(&cfg, EvtWork);
    WDF_OBJECT_ATTRIBUTES_INIT(&attr);
    attr.ParentObject = g_device;
    KeClearEvent(&g_event);
    st = WdfWorkItemCreate(&cfg, &attr, &item);
    if (NT_SUCCESS(st)) {
        WdfWorkItemEnqueue(item);
        st = wait_event();
        if (st == STATUS_SUCCESS) {
            WdfWorkItemFlush(item);
            WdfObjectDelete(item);
        }
    }
    report("workitem", st, st == STATUS_SUCCESS);
}

static void test_registry(void)
{
    static const WCHAR name[] = L"TestValue";
    UNICODE_STRING us;
    WDFKEY key = NULL;
    ULONG value = 0;
    NTSTATUS st;

    st = WdfDriverOpenParametersRegistryKey(g_driver, KEY_READ,
        WDF_NO_OBJECT_ATTRIBUTES, &key);
    if (NT_SUCCESS(st)) {
        RtlInitUnicodeString(&us, name);
        st = WdfRegistryQueryULong(key, &us, &value);
        WdfRegistryClose(key);
        report("registry", st,
            NT_SUCCESS(st) || st == STATUS_OBJECT_NAME_NOT_FOUND);
        return;
    }
    report("registry", st, 0);
}

static void test_lookaside(void)
{
    WDFLOOKASIDE list = NULL;
    WDFMEMORY mem = NULL;
    NTSTATUS st;

    st = WdfLookasideListCreate(WDF_NO_OBJECT_ATTRIBUTES, 32, NonPagedPool,
        WDF_NO_OBJECT_ATTRIBUTES, 'tdfK', &list);
    if (NT_SUCCESS(st)) {
        st = WdfMemoryCreateFromLookaside(list, &mem);
        if (NT_SUCCESS(st))
            WdfObjectDelete(mem);
        WdfObjectDelete(list);
    }
    report("lookaside", st, NT_SUCCESS(st));
}

static void test_control_device(void)
{
    static const WCHAR sddl[] = L"D:P(A;;GA;;;SY)(A;;GA;;;BA)";
    static const WCHAR dev[] = L"\\Device\\WKKMDFT";
    static const WCHAR link[] = L"\\DosDevices\\WKKMDFT";
    UNICODE_STRING usddl, udev, ulink;
    PWDFDEVICE_INIT init;
    WDFDEVICE device = NULL;
    WDFQUEUE queue = NULL;
    WDF_IO_QUEUE_CONFIG qc;
#ifndef WKK_PNP
    WDF_OBJECT_ATTRIBUTES queueAttributes;
#endif
    NTSTATUS st;

    RtlInitUnicodeString(&usddl, sddl);
    RtlInitUnicodeString(&udev, dev);
    RtlInitUnicodeString(&ulink, link);
    init = WdfControlDeviceInitAllocate(g_driver, &usddl);
    if (init == NULL) {
        report("control-device", STATUS_INSUFFICIENT_RESOURCES, 0);
        return;
    }
    st = WdfDeviceInitAssignName(init, &udev);
    if (NT_SUCCESS(st))
        st = WdfDeviceCreate(&init, WDF_NO_OBJECT_ATTRIBUTES, &device);
    if (!NT_SUCCESS(st)) {
        if (init != NULL)
            WdfDeviceInitFree(init);
        report("control-device", st, 0);
        return;
    }
    st = WdfDeviceCreateSymbolicLink(device, &ulink);
    if (NT_SUCCESS(st)) {
        WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&qc,
            WdfIoQueueDispatchSequential);
        qc.EvtIoDeviceControl = EvtIoDeviceControl;
#ifdef WKK_PNP
        st = WdfIoQueueCreate(device, &qc, WDF_NO_OBJECT_ATTRIBUTES, &queue);
#else
        WDF_OBJECT_ATTRIBUTES_INIT(&queueAttributes);
        queueAttributes.ExecutionLevel = WdfExecutionLevelPassive;
        st = WdfIoQueueCreate(device, &qc, &queueAttributes, &queue);
#endif
    }
    if (NT_SUCCESS(st)) {
        WdfControlFinishInitializing(device);
        g_device = device;
    } else
        WdfObjectDelete(device);
    report("control-device", st, NT_SUCCESS(st));
}

#ifdef WKK_PNP
static NTSTATUS EvtDeviceAdd(WDFDRIVER driver, PWDFDEVICE_INIT init)
{
    WDFDEVICE device = NULL;
    NTSTATUS st;

    UNREFERENCED_PARAMETER(driver);
    st = WdfDeviceCreate(&init, WDF_NO_OBJECT_ATTRIBUTES, &device);
    report("pnp-device", st, NT_SUCCESS(st));
    if (NT_SUCCESS(st)) {
        g_device = device;
        test_timer();
        test_workitem();
    }
    DbgPrint("KMDFT PNP SUMMARY pass=%d fail=%d\n", g_pass, g_fail);
#if defined(WKK_PNP) && defined(WKK_E9_SUMMARY)
    write_e9_text("KMDFT PNP SUMMARY pass=");
    write_e9_decimal(g_pass);
    write_e9_text(" fail=");
    write_e9_decimal(g_fail);
    write_e9_text("\n");
#endif
    return st;
}
#endif

#ifdef WKK_UNWIND
/* Exported by the x64 kernels; declared in no kernel header of the kits. */
NTSYSAPI ULONG NTAPI RtlWalkFrameChain(PVOID *callers, ULONG count, ULONG flags);
NTSYSAPI NTSTATUS NTAPI ZwQuerySystemInformation(ULONG cls, PVOID information, ULONG length, PULONG returned);

/* SystemModuleInformation (11): the layout of RTL_PROCESS_MODULES in ReactOS's sdk/include/ndk/rtltypes.h. */
typedef struct {
    HANDLE Section;
    PVOID MappedBase, ImageBase;
    ULONG ImageSize, Flags;
    USHORT LoadOrderIndex, InitOrderIndex, LoadCount, OffsetToFileName;
    UCHAR FullPathName[256];
} WKK_MODULE;
typedef struct {
    ULONG Count;
    WKK_MODULE Modules[1];
} WKK_MODULES;

#define WKK_RAISE ((NTSTATUS)0xE0574B4BL)       /* a customer status: "WKK" */
#define WKK_FRAMES 32

static ULONG g_libraryFrames;
static int g_raised, g_caught;

static int sameNameNoCase(const UCHAR *a, const char *b)
{
    for (; *a && *b; ++a, ++b) {
        UCHAR x = *a, y = (UCHAR)*b;
        if (x >= 'A' && x <= 'Z') x = (UCHAR)(x + 32);
        if (y >= 'A' && y <= 'Z') y = (UCHAR)(y + 32);
        if (x != y) return 0;
    }
    return !*a && !*b;
}

/* The library's carrier, Wdf01000_wkc.sys (record 0127, section 4.1), and this client's image, read
 * once at PASSIVE_LEVEL: a walk in the timer's DPC may not ask the system. */
static ULONG_PTR g_libraryBase, g_ownBase;
static ULONG g_librarySize, g_ownSize;

static void findModules(void)
{
    ULONG length = 0x10000, m;
    WKK_MODULES *modules = NULL;
    NTSTATUS st;

    for (;;) {
        modules = ExAllocatePoolWithTag(PagedPool, length, 'kkwW');
        if (!modules) return;
        st = ZwQuerySystemInformation(11, modules, length, &length);
        if (NT_SUCCESS(st)) break;
        ExFreePoolWithTag(modules, 'kkwW');
        if (st != STATUS_INFO_LENGTH_MISMATCH || length > 0x400000) return;
    }
    for (m = 0; m < modules->Count; ++m) {
        const WKK_MODULE *k = &modules->Modules[m];
        if (k->OffsetToFileName < sizeof(k->FullPathName) &&
            sameNameNoCase(k->FullPathName + k->OffsetToFileName, "wdf01000_wkc.sys")) {
            g_libraryBase = (ULONG_PTR)k->ImageBase;
            g_librarySize = k->ImageSize;
        }
        if ((ULONG_PTR)findModules >= (ULONG_PTR)k->ImageBase &&
            (ULONG_PTR)findModules - (ULONG_PTR)k->ImageBase < k->ImageSize) {
            g_ownBase = (ULONG_PTR)k->ImageBase;
            g_ownSize = k->ImageSize;
        }
    }
    ExFreePoolWithTag(modules, 'kkwW');
    DbgPrint("KMDFT modules library=%p+%lx own=%p+%lx\n", (PVOID)g_libraryBase, g_librarySize,
        (PVOID)g_ownBase, g_ownSize);
}

/* The stack from here, each return address with its place: the library's carrier, this client, or
 * another module (its address only). */
static ULONG walk(const char *tag)
{
    PVOID callers[WKK_FRAMES];
    ULONG frames, i, library = 0;

    frames = RtlWalkFrameChain(callers, WKK_FRAMES, 0);
    for (i = 0; i < frames; ++i) {
        ULONG_PTR at = (ULONG_PTR)callers[i];
        if (g_librarySize && at - g_libraryBase < g_librarySize) {
            ++library;
            DbgPrint("KMDFT %s FRAME %lu %p Wdf01000_wkc.sys+%lx\n", tag, i, callers[i], (ULONG)(at - g_libraryBase));
        } else if (g_ownSize && at - g_ownBase < g_ownSize) {
            DbgPrint("KMDFT %s FRAME %lu %p client+%lx\n", tag, i, callers[i], (ULONG)(at - g_ownBase));
        } else {
            DbgPrint("KMDFT %s FRAME %lu %p\n", tag, i, callers[i]);
        }
    }
    DbgPrint("KMDFT %s FRAMES n=%lu library=%lu\n", tag, frames, library);
    return library;
}

/* The system's own unwinder asked directly at library return addresses that Microsoft's own table
 * would hang the NT 5.2 loop on (record 0127, section 6; the host model, wkunwv1_test --hang, names
 * them in Wdf01000.sys 1.11.9200.16384): each a call site whose return address lies below one of its
 * function's epilog codes. The bytes before each are checked to be that call, so another library build
 * is not probed. The unwind reads a zeroed stack of the client's. */
NTSYSAPI PVOID NTAPI RtlLookupFunctionEntry(ULONG64 controlPc, PULONG64 imageBase, PVOID historyTable);
NTSYSAPI PVOID NTAPI RtlVirtualUnwind(ULONG handlerType, ULONG64 imageBase, ULONG64 controlPc, PVOID functionEntry,
    PCONTEXT context, PVOID *handlerData, PULONG64 establisherFrame, PVOID contextPointers);

static const struct {
    ULONG Rva, Length;
    UCHAR Call[6];
} g_probes[] = {
    { 0x17f3e, 3, { 0xff, 0x50, 0x08 } },
    { 0x4a091, 6, { 0xff, 0x90, 0xb0, 0x00, 0x00, 0x00 } },
    { 0x6a8af, 3, { 0xff, 0x50, 0x28 } },
};
static CONTEXT g_probeContext;
static ULONG64 g_probeStack[1024];

static ULONG probeUnwind(void)
{
    ULONG i, done = 0, b;
    for (i = 0; i < sizeof(g_probes) / sizeof(g_probes[0]); ++i) {
        ULONG64 pc = g_libraryBase + g_probes[i].Rva, base = 0, frame = 0, stack;
        const UCHAR *call = (const UCHAR *)(ULONG_PTR)(pc - g_probes[i].Length);
        PVOID entry, handlerData = NULL;
        if (!g_librarySize || g_probes[i].Rva >= g_librarySize) break;
        for (b = 0; b < g_probes[i].Length && call[b] == g_probes[i].Call[b]; ++b) {}
        if (b != g_probes[i].Length) {
            DbgPrint("KMDFT probe rva=%lx not this library build\n", g_probes[i].Rva);
            continue;
        }
        entry = RtlLookupFunctionEntry(pc, &base, NULL);
        if (!entry || base != g_libraryBase) {
            DbgPrint("KMDFT probe rva=%lx no function entry\n", g_probes[i].Rva);
            continue;
        }
        RtlZeroMemory(&g_probeContext, sizeof(g_probeContext));
        RtlZeroMemory(g_probeStack, sizeof(g_probeStack));
        stack = (ULONG64)(ULONG_PTR)&g_probeStack[256];
        g_probeContext.Rip = pc;
        g_probeContext.Rsp = g_probeContext.Rbp = g_probeContext.Rbx = g_probeContext.Rsi = stack;
        g_probeContext.Rdi = g_probeContext.R12 = g_probeContext.R13 = g_probeContext.R14 = stack;
        g_probeContext.R15 = g_probeContext.R11 = g_probeContext.R10 = stack;
        DbgPrint("KMDFT probe rva=%lx function=%lx-%lx unwinding\n", g_probes[i].Rva,
            ((const ULONG *)entry)[0], ((const ULONG *)entry)[1]);
        RtlVirtualUnwind(0, base, pc, entry, &g_probeContext, &handlerData, &frame, NULL);
        DbgPrint("KMDFT probe rva=%lx returned rsp=+%lx\n", g_probes[i].Rva,
            (ULONG)(g_probeContext.Rsp - stack));
        ++done;
    }
    DbgPrint("KMDFT probe done=%lu\n", done);
    return done;
}

/* The translated handlers and their data (record 0127, section 4.2), read by the system's own
 * unwinder: at a return address inside a library function with an exception handler,
 * RtlVirtualUnwind(UNW_FLAG_EHANDLER) must answer the vendor's handler, and the handler data it
 * gives must be the copy in the translated record, byte for byte the vendor's. The vendor's record
 * stays at its RVA in the copied image; the translated one is the record the system's table names.
 * The three handlers of Wdf01000.sys 1.11.9200.16384: __GSHandlerCheck (the security cookie's
 * offset), __C_specific_handler (a scope table) and __GSHandlerCheck_SEH (a scope table, then the
 * cookie's offset). The bytes before each return address are checked to be its call. */
#ifndef UNW_FLAG_EHANDLER
#define UNW_FLAG_EHANDLER 1
#endif
enum { WKK_GS, WKK_C, WKK_GS_SEH };
static const struct {
    ULONG Rva, Record, Kind, Length;
    UCHAR Call[6];
} g_handlerProbes[] = {
    { 0x7e40, 0x9f0cc, WKK_GS, 6, { 0xff, 0x15, 0x40, 0x02, 0x09, 0x00 } },
    { 0x7a30f, 0xa60bc, WKK_C, 6, { 0xff, 0x15, 0x79, 0xe0, 0x01, 0x00 } },
    { 0xba0d2, 0xa90b4, WKK_GS_SEH, 2, { 0xff, 0xd0 } },
};

static ULONG rd32(const UCHAR *p)
{
    return (ULONG)p[0] | (ULONG)p[1] << 8 | (ULONG)p[2] << 16 | (ULONG)p[3] << 24;
}

/* The bytes of handler data the handler reads: its scope table (count, then 16 bytes each) and
 * its GS data (the cookie offset, 8 more bytes when its alignment flag, 4, is set). */
static ULONG handlerDataLength(ULONG kind, const UCHAR *data)
{
    ULONG n = 0, count;
    if (kind != WKK_GS) {
        count = rd32(data);
        if (count > 64) return 0;
        n = 4 + 16 * count;
    }
    if (kind != WKK_C) n += (rd32(data + n) & 4) ? 12 : 4;
    return n;
}

static ULONG probeHandlers(void)
{
    ULONG i, done = 0, b, n;
    for (i = 0; i < sizeof(g_handlerProbes) / sizeof(g_handlerProbes[0]); ++i) {
        ULONG64 pc = g_libraryBase + g_handlerProbes[i].Rva, base = 0, frame = 0, stack;
        const UCHAR *call = (const UCHAR *)(ULONG_PTR)(pc - g_handlerProbes[i].Length);
        const UCHAR *vendor = (const UCHAR *)(g_libraryBase + g_handlerProbes[i].Record), *ours, *vendorData;
        const ULONG *entry;
        PVOID handler, handlerData = NULL, expected;
        ULONG vendorHandler;

        /* The call before the return address, the record, its codes (at most 255 slots) and the most handler
         * data read (1 KB and 16) lie in the image. */
        if (!g_librarySize || g_handlerProbes[i].Rva < g_handlerProbes[i].Length ||
            g_handlerProbes[i].Rva >= g_librarySize || g_handlerProbes[i].Record >= g_librarySize ||
            g_librarySize - g_handlerProbes[i].Record < 0x700) break;
        for (b = 0; b < g_handlerProbes[i].Length && call[b] == g_handlerProbes[i].Call[b]; ++b) {}
        if (b != g_handlerProbes[i].Length || (vendor[0] & 7) != 2 || !((vendor[0] >> 3) & UNW_FLAG_EHANDLER)) {
            DbgPrint("KMDFT handler rva=%lx not this library build\n", g_handlerProbes[i].Rva);
            continue;
        }
        vendorHandler = rd32(vendor + 4 + 2 * ((vendor[2] + 1) & ~1U));
        vendorData = vendor + 8 + 2 * ((vendor[2] + 1) & ~1U);
        n = handlerDataLength(g_handlerProbes[i].Kind, vendorData);
        entry = (const ULONG *)RtlLookupFunctionEntry(pc, &base, NULL);
        if (!entry || base != g_libraryBase || !n) {
            DbgPrint("KMDFT handler rva=%lx no function entry\n", g_handlerProbes[i].Rva);
            continue;
        }
        /* The translated record's header inside the image before it is read, then its data. */
        if (entry[2] >= g_librarySize || g_librarySize - entry[2] < 4) {
            DbgPrint("KMDFT handler rva=%lx translated record past the image\n", g_handlerProbes[i].Rva);
            continue;
        }
        ours = (const UCHAR *)(ULONG_PTR)(base + entry[2]);
        expected = (PVOID)(ours + 8 + 2 * ((ours[2] + 1) & ~1U));
        if ((ULONG64)entry[2] + 8 + 2 * ((ours[2] + 1) & ~1U) + n > g_librarySize) {
            DbgPrint("KMDFT handler rva=%lx translated data past the image\n", g_handlerProbes[i].Rva);
            continue;
        }
        DbgPrint("KMDFT handler rva=%lx function=%lx-%lx vendor record=%lx v%u translated record=%lx v%u\n",
            g_handlerProbes[i].Rva, entry[0], entry[1], g_handlerProbes[i].Record, (ULONG)(vendor[0] & 7),
            entry[2], (ULONG)(ours[0] & 7));
        RtlZeroMemory(&g_probeContext, sizeof(g_probeContext));
        RtlZeroMemory(g_probeStack, sizeof(g_probeStack));
        stack = (ULONG64)(ULONG_PTR)&g_probeStack[256];
        g_probeContext.Rip = pc;
        g_probeContext.Rsp = g_probeContext.Rbp = g_probeContext.Rbx = g_probeContext.Rsi = stack;
        g_probeContext.Rdi = g_probeContext.R12 = g_probeContext.R13 = g_probeContext.R14 = stack;
        g_probeContext.R15 = g_probeContext.R11 = g_probeContext.R10 = stack;
        handler = RtlVirtualUnwind(UNW_FLAG_EHANDLER, base, pc, (PVOID)entry, &g_probeContext, &handlerData, &frame, NULL);
        DbgPrint("KMDFT handler rva=%lx routine=+%lx (vendor +%lx) data=+%lx (translated +%lx, vendor +%lx) bytes=%lu %s\n",
            g_handlerProbes[i].Rva, (ULONG)((ULONG_PTR)handler - g_libraryBase), vendorHandler,
            (ULONG)((ULONG_PTR)handlerData - g_libraryBase), (ULONG)((ULONG_PTR)expected - g_libraryBase),
            (ULONG)((ULONG_PTR)vendorData - g_libraryBase), n,
            handlerData == expected && RtlCompareMemory(handlerData, vendorData, n) == n ? "same" : "differ");
        /* The data is compared only where the system's answer is the translated record's, checked above. */
        if ((ours[0] & 7) == 1 && ours != vendor && handler == (PVOID)(g_libraryBase + vendorHandler) &&
            handlerData == expected && RtlCompareMemory(handlerData, vendorData, n) == n) ++done;
    }
    DbgPrint("KMDFT handler done=%lu\n", done);
    return done;
}

static VOID EvtCleanupWalk(WDFOBJECT object)
{
    UNREFERENCED_PARAMETER(object);
    g_libraryFrames = walk("walk");
}

/* Raised inside the library's call of the callback: the dispatch and the unwind cross its frames. */
static VOID EvtCleanupRaise(WDFOBJECT object)
{
    UNREFERENCED_PARAMETER(object);
    g_libraryFrames = walk("raise");
    g_raised = 1;
    ExRaiseStatus(WKK_RAISE);
}

static LONG raiseFilter(NTSTATUS code)
{
    DbgPrint("KMDFT raise filter client code=%08lx\n", (ULONG)code);
    return code == WKK_RAISE ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH;
}

static ULONG parameterValue(PCWSTR name)
{
    UNICODE_STRING us;
    WDFKEY key = NULL;
    ULONG value = 0;

    if (NT_SUCCESS(WdfDriverOpenParametersRegistryKey(g_driver, KEY_READ, WDF_NO_OBJECT_ATTRIBUTES, &key))) {
        RtlInitUnicodeString(&us, name);
        if (!NT_SUCCESS(WdfRegistryQueryULong(key, &us, &value))) value = 0;
        WdfRegistryClose(key);
    }
    return value;
}

static void test_unwind(void)
{
    WDF_OBJECT_ATTRIBUTES attributes;
    WDFOBJECT object = NULL;
    NTSTATUS st;

    WDF_OBJECT_ATTRIBUTES_INIT(&attributes);
    attributes.EvtCleanupCallback = EvtCleanupWalk;
    g_libraryFrames = 0;
    st = WdfObjectCreate(&attributes, &object);
    if (NT_SUCCESS(st)) WdfObjectDelete(object);
    report("unwind-walk", st, NT_SUCCESS(st) && g_libraryFrames > 0);
    report("unwind-probe", STATUS_SUCCESS, probeUnwind() == sizeof(g_probes) / sizeof(g_probes[0]));
    report("unwind-handler", STATUS_SUCCESS,
           probeHandlers() == sizeof(g_handlerProbes) / sizeof(g_handlerProbes[0]));
    if (parameterValue(L"UnwindRaise") != 1) {
        DbgPrint("KMDFT unwind-raise not asked\n");
        return;
    }
    /* The object is left as the unwind leaves it, half deleted: the client is not unloaded after this. */
    WDF_OBJECT_ATTRIBUTES_INIT(&attributes);
    attributes.EvtCleanupCallback = EvtCleanupRaise;
    g_libraryFrames = 0;
    st = WdfObjectCreate(&attributes, &object);
    if (NT_SUCCESS(st)) {
        __try {
            WdfObjectDelete(object);
            DbgPrint("KMDFT raise returned without an exception\n");
        } __except (raiseFilter(GetExceptionCode())) {
            g_caught = 1;
            DbgPrint("KMDFT raise caught by client handler code=%08lx\n", (ULONG)GetExceptionCode());
        }
    }
    report("unwind-raise", st, NT_SUCCESS(st) && g_raised && g_caught && g_libraryFrames > 0);
}
#endif

NTSTATUS DriverEntry(PDRIVER_OBJECT driver_object, PUNICODE_STRING reg_path)
{
    WDF_DRIVER_CONFIG config;
    NTSTATUS st;

    KeInitializeEvent(&g_event, NotificationEvent, FALSE);
#ifdef WKK_PNP
    WDF_DRIVER_CONFIG_INIT(&config, EvtDeviceAdd);
#else
    WDF_DRIVER_CONFIG_INIT(&config, NULL);
    config.DriverInitFlags |= WdfDriverInitNonPnpDriver;
#endif
    config.EvtDriverUnload = EvtUnload;
    st = WdfDriverCreate(driver_object, reg_path, WDF_NO_OBJECT_ATTRIBUTES,
        &config, &g_driver);
    DbgPrint("KMDFT WdfDriverCreate %08lx\n", (ULONG)st);
#if defined(WKK_PNP) && defined(WKK_E9_SUMMARY)
    write_e9_text("KMDFT WdfDriverCreate ");
    write_e9_hex((ULONG)st);
    write_e9_text("\n");
#endif
    if (!NT_SUCCESS(st))
        return st;

#ifdef WKK_UNWIND
    findModules();
#endif
    test_version();
    test_memory();
    test_spinlock();
    test_waitlock();
    test_collection();
    test_string();
    test_registry();
    test_lookaside();
    test_control_device();
#ifdef WKK_UNWIND
    test_unwind();
    if (parameterValue(L"UnloadHold") == 1) {
        st = IoCreateDevice(driver_object, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &g_holdDevice);
        if (NT_SUCCESS(st)) g_holdDevice->Flags &= ~DO_DEVICE_INITIALIZING;
        else g_holdDevice = NULL;
        report("unload-hold-device", st, NT_SUCCESS(st));
    }
#endif
#ifdef WKK_PNP
    /* timer and work item run under the function device, in EvtDeviceAdd */
    if (g_device != NULL) {
        WdfObjectDelete(g_device);
        g_device = NULL;
    }
#else
    if (g_device != NULL) {
        test_timer();
        test_workitem();
        /* Keep the named control device available for WKKUSR after startup. */
    } else {
        report("timer", STATUS_UNSUCCESSFUL, 0);
        report("workitem", STATUS_UNSUCCESSFUL, 0);
    }
#endif
    DbgPrint("KMDFT SUMMARY pass=%d fail=%d\n", g_pass, g_fail);
#if defined(WKK_PNP) && defined(WKK_E9_SUMMARY)
    write_e9_text("KMDFT SUMMARY pass=");
    write_e9_decimal(g_pass);
    write_e9_text(" fail=");
    write_e9_decimal(g_fail);
    write_e9_text("\n");
#endif
    return STATUS_SUCCESS;
}
