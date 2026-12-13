/* WKN6.SYS on Windows 2000, XP and Server 2003 x86: the WDM 6.00 name table as the kernel lookup's second source
 * (design records 0089, section 3, and 0122; wkn6xp2.h).
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Supplies the 6.00 kernel names to the loader from kernel/wdm600.c over w120/wk600nt.c, with the
 * stubs' own lookup rules: the system first for a name the system may be asked (WkW120MayAsk),
 * then the backend's supplement and the 6.00 and 1.20 export tables.
 *
 * Windows XP and Server 2003: a name the guard refuses is read from the running kernel's and HAL's export
 * tables (WkN6NativeKernelName) rather than not bound.
 *
 * Windows 2000 (WKN6_NDIS50): the loader does not call MmGetSystemRoutineAddress for these names; the
 * "system" is the kernel's and the HAL's export tables, which it reads (WkN6NativeKernelName), and the data cells the table hands out
 * are those exports too. It lacks more than the 6.00 names, so the tables of the services (IoWMI...)
 * and of the C runtime (_vsnwprintf) are consulted after native names, before the stand-alone XP forms.
 */
#include <ntddk.h>
#include <stddef.h>
#include "wkn6xp2.h"
#include "../kernel/wdmext.h"
#include "../kernel/wdxpdata.h"
#include "../kernel/wkw120ask.h"

#ifdef WKN6_NDIS50
#include "../kernel/wdmsvc.h"
#endif
PVOID Wk600LookupWorkItemOverride(const char *name);
ULONG Wk600WorkLock(VOID);
VOID Wk600WorkUnlock(ULONG token);
VOID Wk600SetImageHolds(PVOID (*hold)(PVOID), PVOID (*release)(PVOID), PWORKER_THREAD_ROUTINE entry);
PWORKER_THREAD_ROUTINE Wk600NtWorkEntry(VOID);
extern const WK_RTL_EXPORT Wk600Exports[];
VOID Wk600NtSetLookup(PVOID (NTAPI *lookup)(const char *name));
PVOID Wk600NtLookupSupplement(const char *name);
BOOLEAN Wk600NtReady(VOID);
PVOID Wk600NativeData(const char *name, int (*same)(const char *, const char *));

static int sameName(const char *a, const char *b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

#ifdef WKN6_NDIS50
/* Only the Windows 2000 WKN6 image uses this branch. XP and Server 2003
 * use separate builds and support WMI callback registration natively. */
#define WK_WMIREG_FLAG_CALLBACK 0x80000000UL

static PVOID NTAPI systemAddress(const char *name)
{
    return WkN6NativeKernelName(name);
}

/* The data cells the table hands to an adopted image are the kernel's own exports. */
PVOID Wk600NativeData(const char *name, int (*same)(const char *, const char *))
{
    (void)same;
    return WkN6NativeKernelName(name);
}

/* Record 0099, section 3, item 8: 2000 cannot consume the WPP callback
 * block used with this XP flag. Leave that provider disabled and pass
 * ordinary device-object registration through to the resident kernel. */
static NTSTATUS NTAPI registerWmi(PDEVICE_OBJECT object, ULONG action)
{
    typedef NTSTATUS (NTAPI *WMI_REGISTER)(PDEVICE_OBJECT, ULONG);
    WMI_REGISTER native;
    if (action & WK_WMIREG_FLAG_CALLBACK) return STATUS_SUCCESS;
    native = (WMI_REGISTER)systemAddress("IoWMIRegistrationControl");
    return native ? native(object, action) : STATUS_NOT_SUPPORTED;
}

#else
static PVOID NTAPI systemAddress(const char *name)
{
    WCHAR wide[128];
    UNICODE_STRING u;
    unsigned i;
    for (i = 0; name[i]; ++i) {
        if (i == 127) return NULL;
        wide[i] = (WCHAR)(unsigned char)name[i];
    }
    /* A name the guard does not let us ask the system (one the 2000 catalogs lack, below the stubs' cutoff,
     * such as DbgPrintEx) is read from the running kernel's and HAL's export tables instead (wkn6load.c). */
    if (!WkW120MayAsk(name, i, 1)) return WkN6NativeKernelName(name);
    wide[i] = 0;
    u.Buffer = wide;
    u.Length = (USHORT)(i * sizeof(WCHAR));
    u.MaximumLength = (USHORT)(u.Length + sizeof(WCHAR));
    return MmGetSystemRoutineAddress(&u);
}
#endif

static PVOID tableAddress(const WK_RTL_EXPORT *table, const char *name)
{
    for (; table->Name; ++table)
        if (sameName(table->Name, name)) return table->Address;
    return NULL;
}

static int ready;
static PVOID holdImage(PVOID routine);
static PVOID releaseImage(PVOID hold);

/* The backend is set up on the first need, and the image holds go in with it, never after: a table whose
 * work items could be queued without a hold would leave them running in an unmapped image. On 2000 the
 * loader's export tables exist only once it has resolved a kernel name, so a setup before that fails
 * and is tried again. */
static int ensure(VOID)
{
    if (!ready) {
        Wk600NtSetLookup(systemAddress);
        if (!Wk600NtReady()) { Wk600NtSetLookup(NULL); return 0; }
        Wk600SetImageHolds(holdImage, releaseImage, Wk600NtWorkEntry());
        ready = 1;
    }
    return 1;
}

/* The work-item family of the table, whole (kernel/wdm600.c): the stubs' own override, which answers only
 * where the kernel has no IoSizeofWorkItem (the layout the kernel's IoAllocateWorkItem allocates is then
 * not the table's, so the family must not be mixed). */
PVOID WkN6TableOverride(const char *name)
{
#ifdef WKN6_NDIS50
    if (sameName(name, "IoWMIRegistrationControl")) return (PVOID)registerWmi;
#endif
    return ensure() ? Wk600LookupWorkItemOverride(name) : NULL;
}

/* The image the table's work items run in, held while one is queued or running (record 0088, the stubs'
 * holds): the driver object of this stub keeps both the stub and the vendor image mapped, and the worker's
 * entry (wk600nt.c) drops that reference after the last instruction here. */
static PDRIVER_OBJECT holdDriver;
static ULONG holds;
static BOOLEAN retiring, touched;

/* The work lock exists once the backend is set up (it is the backend's own spin lock over the raise and lower
 * routines it looked up); before that nothing is queued and nothing needs it. */

/* Called with the work lock held, as an item is queued (kernel/wdm600.c, submitWorkItem): it must not take it
 * again. A hold the retirement has closed is refused, and the item with it. */
static PVOID holdImage(PVOID routine)
{
    (void)routine;
    if (!holdDriver || retiring) return NULL;
    ObReferenceObject(holdDriver);
    ++holds;
    touched = TRUE;
    return &holds;
}

/* Called with no lock held, after the item's routine returned. The hold's reference on the driver object is
 * the worker's to drop, last and from the kernel's code (wk600nt.c, Wk600NtWorkEntry). */
static PVOID releaseImage(PVOID hold)
{
    ULONG token = Wk600WorkLock();
    PDRIVER_OBJECT driver = holdDriver;
    (void)hold;
    if (holds) --holds;   /* a release answers a hold it gave, so never below none */
    Wk600WorkUnlock(token);
    return driver;
}

/* After the native withdrawal: with no item pending the queue is closed for good. With one pending nothing
 * is closed and nothing is left to run later: the unload keeps the images (wkn6load.c). */
BOOLEAN WkN6TableRetire(BOOLEAN failedEntry)
{
    int locked = ready;   /* read once, so the unlock follows the lock */
    ULONG token = locked ? Wk600WorkLock() : 0;
    BOOLEAN drained = !holds && !(failedEntry && touched);
    if (drained) retiring = TRUE;
    if (locked) Wk600WorkUnlock(token);
    return drained;
}

VOID WkN6TableDetach(VOID)
{
    if (ready) {
        Wk600SetImageHolds(NULL, NULL, NULL);
        Wk600NtSetLookup(NULL);
        ready = 0;
    }
    holdDriver = NULL;
}

BOOLEAN WkN6TableReady(VOID)
{
    return ensure() != 0;
}

PVOID NTAPI WkN6TableGetRoutine(PUNICODE_STRING name)
{
    char text[128];
    unsigned i, count;
    if (!name || !name->Buffer || name->Length & 1) return NULL;
    count = name->Length / sizeof(WCHAR);
    if (!count || count >= sizeof(text)) return NULL;
    for (i = 0; i < count; ++i) {
        WCHAR ch = name->Buffer[i];
        if (!ch || ch > 0x7f) return NULL;
        text[i] = (char)ch;
    }
    text[count] = 0;
    return WkXp2Lookup(text);
}

#define WK_W120_TAG 0x6b4b7731UL

/* The completion form's driver reference (record 0088: no instruction of the stub runs after a drop that may
 * unload it). Two threads leave the stub here, and each leaves through kernel code:
 * - The completing thread's last act is a jump to the kernel's InterlockedExchange (completionEntry, below),
 *   which marks the record and returns the routine's status straight to the I/O manager.
 * - A system worker, queued with the record (preallocated with the hold, so queuing cannot fail), waits for that
 *   mark, frees the record and jumps to the kernel's dereference with its own return address, as wk600nt.c's
 *   workEntry does. The worker's reference keeps the stub mapped while the completing thread is still in it. */
extern PVOID Wk600NtDereference;
static PVOID kernelExchange;            /* the kernel's InterlockedExchange; set at attach */
#define WK_XP_DROP_LEFT 0x4c656674      /* the mark; never a returned status (completionEntry) */

typedef struct {
    LONG volatile Left;                 /* first: completionEntry addresses it as [ecx] */
    WORK_QUEUE_ITEM Item;
    PDRIVER_OBJECT Driver;
} WK_XP_COMPLETION_DROP;

static PDRIVER_OBJECT NTAPI completionDropTake(PVOID parameter)
{
    WK_XP_COMPLETION_DROP *drop = parameter;
    PDRIVER_OBJECT driver;
    LARGE_INTEGER interval;
    interval.QuadPart = -10000;         /* 1 ms, relative */
    while (drop->Left != WK_XP_DROP_LEFT)
        KeDelayExecutionThread(KernelMode, FALSE, &interval);
    driver = drop->Driver;
    ExFreePool(drop);
    return driver;
}

#if defined(_MSC_VER) && defined(_M_IX86)
static __declspec(naked) VOID NTAPI completionDropEntry(PVOID parameter)
{
    __asm {
        push dword ptr [esp + 4]
        call completionDropTake
        mov ecx, eax
        pop edx
        mov [esp], edx
        jmp dword ptr [Wk600NtDereference]
    }
}
#else
static VOID NTAPI completionDropEntry(PVOID parameter)
{
    ((LONG (FASTCALL *)(PVOID))Wk600NtDereference)(completionDropTake(parameter));
}
#endif

static BOOLEAN WkXpHoldCompletionImage(PDEVICE_OBJECT device, PVOID *image)
{
    WK_XP_COMPLETION_DROP *drop = ExAllocatePoolWithTag(NonPagedPool, sizeof(*drop), WK_W120_TAG);
    ULONG token;
    (void)device;
    *image = NULL;
    if (!drop) return FALSE;
    token = Wk600WorkLock();
    drop->Driver = holdImage(NULL) ? holdDriver : NULL;
    Wk600WorkUnlock(token);
    if (!drop->Driver) {
        ExFreePool(drop);
        return FALSE;
    }
    drop->Left = 0;
    ExInitializeWorkItem(&drop->Item, completionDropEntry, drop);
    *image = drop;
    return TRUE;
}

/* Called last in WkW120Completion, which completionEntry always wraps. */
static VOID WkXpReleaseCompletionImage(PVOID image)
{
    WK_XP_COMPLETION_DROP *drop = image;
    /* Release the route hold. The driver reference belongs to the worker. */
    (void)releaseImage(NULL);
    ExQueueWorkItem(&drop->Item, DelayedWorkQueue);
}

static PVOID kernelExchangeAddress(VOID);
static WK_XP_COMPLETION_DROP *NTAPI completionDropOf(PVOID context);
static NTSTATUS NTAPI WkW120Completion(PDEVICE_OBJECT device, PIRP irp, PVOID context);   /* wdxpirp.h */

/* The I/O manager reads only whether a completion routine returned STATUS_MORE_PROCESSING_REQUIRED, so the one
 * status equal to the mark is given back as STATUS_SUCCESS; every other status is returned as is. */
#if defined(_MSC_VER) && defined(_M_IX86)
static __declspec(naked) NTSTATUS NTAPI completionEntry(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    __asm {
        push dword ptr [esp + 12]
        call completionDropOf
        push eax
        push dword ptr [esp + 16]
        push dword ptr [esp + 16]
        push dword ptr [esp + 16]
        call WkW120Completion
        pop ecx
        cmp eax, WK_XP_DROP_LEFT
        jne keep
        xor eax, eax
    keep:
        mov [ecx], eax
        pop edx
        add esp, 12
        push edx
        mov edx, WK_XP_DROP_LEFT
        jmp dword ptr [kernelExchange]
    }
}
#else
/* Host builds: the same steps, with the exchange made through the same pointer. */
static NTSTATUS NTAPI completionEntry(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    WK_XP_COMPLETION_DROP *drop = completionDropOf(context);
    NTSTATUS status = WkW120Completion(device, irp, context);
    if (status == WK_XP_DROP_LEFT) status = STATUS_SUCCESS;
    drop->Left = status;
    return ((LONG (FASTCALL *)(LONG volatile *, LONG))kernelExchange)(&drop->Left, WK_XP_DROP_LEFT);
}
#endif
#define WK_XP_COMPLETION_ENTRY completionEntry
#include "../kernel/wdxpirp.h"

/* The record the completion's hold made (WK_W120_COMPLETION.Image), read before WkW120Completion frees it. */
static WK_XP_COMPLETION_DROP *NTAPI completionDropOf(PVOID context)
{
    return ((WK_W120_COMPLETION *)context)->Image;
}

#include "../kernel/wdxpstandalone.h"
#include "../kernel/wdmcpu.h"

NTSYSAPI NTSTATUS NTAPI RtlUnicodeToMultiByteN(PCHAR out, ULONG capacity, PULONG written,
    PCWSTR in, ULONG bytes);

static BOOLEAN WkXpDebugReady(void) { return TRUE; }

static ULONG WkXpDebugLine(char *line, size_t count)
{
    ANSI_STRING text;
    text.Length = (USHORT)count;
    text.MaximumLength = (USHORT)(count + 1);
    text.Buffer = line;
    /* Preserve counted bytes and never pass vendor text as a format. */
    return DbgPrint("%Z", &text);
}

#include "../kernel/wdxpdebug.h"
#include "../kernel/wdmdpnt.h"

/* Before the vendor image is bound; the backend is not set up yet, so no lock. */
VOID WkN6TableAttach(PDRIVER_OBJECT object)
{
    holdDriver = object;
    retiring = touched = FALSE;
    holds = 0;
    kernelExchange = kernelExchangeAddress();
    /* XP seeds the masks from Session Manager\Debug Print Filter at boot.
     * Read them here at PASSIVE_LEVEL before the vendor's entry. */
    wkDpNtInitialize(WkW120ComponentMasks, &WkW120Win2000Mask);
}

/* Kernel images are MSVC x86 only: the KINTERRUPT offsets are x86 ones, and the C forms of completionEntry and
 * completionDropEntry, which return into the stub after the exchange or the drop, are for host tests only. */
#if !(defined(_MSC_VER) && defined(_M_IX86)) && !defined(WK_HOST_TEST_ANY_ARCH)
#error "KINTERRUPT offsets 0x1c and 0x29 are x86 only (record 0089, section 3a); the C completion tails are host-test only"
#endif

/* The DDK leaves KINTERRUPT opaque. The Windows 2000 and XP x86
 * offsets are recorded in design record 0089, section 3a. */
static PKSPIN_LOCK interruptLock(PKINTERRUPT object)
{
    PKSPIN_LOCK lock;
    const UCHAR *source = (const UCHAR *)object + 0x1c;
    UCHAR *target = (UCHAR *)&lock;
    unsigned i;
    for (i = 0; i < sizeof(lock); ++i) target[i] = source[i];
    return lock;
}

static KIRQL NTAPI W120_KeAcquireInterruptSpinLock(PKINTERRUPT object)
{
    return WkXpAcquireInterruptLock(((const UCHAR *)object)[0x29], interruptLock(object));
}

static VOID NTAPI W120_KeReleaseInterruptSpinLock(PKINTERRUPT object, KIRQL old)
{
    WkXpReleaseInterruptLock(interruptLock(object), old);
}

static const WK_RTL_EXPORT WkXpExports[] = {
    { "DbgPrintEx", (PVOID)W120_DbgPrintEx },
    { "vDbgPrintEx", (PVOID)W120_vDbgPrintEx },
    { "vDbgPrintExWithPrefix", (PVOID)W120_vDbgPrintExWithPrefix },
    { "DbgQueryDebugFilterState", (PVOID)W120_DbgQueryDebugFilterState },
    { "DbgSetDebugFilterState", (PVOID)W120_DbgSetDebugFilterState },
    { "ExfInterlockedCompareExchange64", (PVOID)W120_ExfInterlockedCompareExchange64 },
    { "VerSetConditionMask", (PVOID)W120_VerSetConditionMask },
    { "IoForwardIrpSynchronously", (PVOID)W120_IoForwardIrpSynchronously },
    { "IoSetCompletionRoutineEx", (PVOID)W120_IoSetCompletionRoutineEx },
    { "KeAcquireInterruptSpinLock", (PVOID)W120_KeAcquireInterruptSpinLock },
    { "KeReleaseInterruptSpinLock", (PVOID)W120_KeReleaseInterruptSpinLock },
    { NULL, NULL }
};

PVOID WkXp2Lookup(const char *name)
{
    PVOID address;
    if (!ensure()) return NULL;
    /* The lookup routine looked up is the table's own, never the native one: a cached native resolver
     * would hand out the kernel's work-item family beside the table's queue routines. */
    if (sameName(name, "MmGetSystemRoutineAddress")) return (PVOID)WkN6TableGetRoutine;
    if (WkXpDataSize(name, sameName)) return Wk600NativeData(name, sameName);
    address = WkN6TableOverride(name);
    if (address) return address;
    address = systemAddress(name);
    if (address) return address;
    address = Wk600NtLookupSupplement(name);
    if (address) return address;
    address = tableAddress(Wk600Exports, name);
    if (address) return address;
    if (!sameName(name, "SeSinglePrivilegeCheck")) {   /* the 9x/3.x answer; NT kernels export their own */
        address = tableAddress(WkExtExports, name);
        if (address) return address;
    }
#ifdef WKN6_NDIS50
    address = tableAddress(WkSvcExports, name);
    if (!address) address = tableAddress(WkRtlExports, name);
    if (address) return address;
#endif
    address = tableAddress(WkXpExports, name);
    if (address == (PVOID)W120_ExfInterlockedCompareExchange64 &&
        !ExIsProcessorFeaturePresent(WK_PF_COMPARE_EXCHANGE_DOUBLE))
        return NULL;
    return address;
}

/* Last in the file: the DDKs map InterlockedExchange to the compiler's intrinsic, which has no address. The
 * kernel's export (a fastcall routine every NT x86 kernel exports) is what completionEntry jumps to. */
#undef InterlockedExchange
#ifdef _MSC_VER
NTKERNELAPI LONG FASTCALL InterlockedExchange(PLONG target, LONG value);   /* the 2000 DDK's declaration */
#else
NTKERNELAPI LONG FASTCALL InterlockedExchange(LONG volatile *target, LONG value);
#endif

static PVOID kernelExchangeAddress(VOID)
{
    return (PVOID)InterlockedExchange;
}
