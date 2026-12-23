/* The guest drivers of design record 0185, one image a define. Each is a
 * legacy driver whose DriverEntry makes a system thread; the thread runs the
 * cases and writes a line for each with DbgPrint, which both backends put on
 * the debug port whole, with interrupts off:
 *
 *   <image>: <what> ok | FAILED
 *   <image>: <name> <value, eight hexadecimal digits>
 *   <image>: checks <n> / failed <n>       (the closing lines)
 *
 * Every result a case promises is one check and is counted, one that could
 * not be made because an earlier step failed being FAILED too; a start that
 * fails closes with that failure. A run is read by its last closing lines.
 *
 * WKGIDLE (WK_GAPS_IDLE; Windows 95, NT 4.0, NT 3.51): section 1.7. A device
 *   registered for 3 s is asked down once after about 3 s, not while it is
 *   busied each second, again after a new idle spell, never after a cancel;
 *   the caller's stack is whole after the registration.
 * WKGTYPE (WK_GAPS_TYPE; NT 3.1 to 4.0): section 2.4. WKGHAND.EXE gives the
 *   handles of an event and a semaphore; each is asked for as both types.
 * WKGRAISE (WK_GAPS_RAISE; NT 3.1 and 3.5): section 3.4. RtlRaiseException's
 *   record, its continuation, its declined and nested cases, below
 *   DISPATCH_LEVEL.
 * WKGRIRQL, WKGRDPC (WK_GAPS_RAISE with WK_GAPS_RAISE_LEVEL 1 and 2): one
 *   raise at DISPATCH_LEVEL each, in a thread that has raised its IRQL and in
 *   a DPC. The outcome is the system's ExRaiseStatus's and may be the
 *   system's end, so each is an image and a run of its own and closes before
 *   the raise; one that comes back is judged and closes again. The host's log
 *   says which way the raise took.
 * WKGPROF (WK_GAPS_PROFILE; Windows 95): section 4.5. CONFIGMG itself
 *   broadcasts the query of a profile change and its cancellation, and sets
 *   the current profile again, at appy time; CONFIGMG's answers and the order of what the registration is
 *   told are judged. Then it says that it is ready for WKGBCAST.EXE, which is
 *   to be run within ten minutes, judges its five broadcasts and closes. It
 *   stays registered, for a real dock's.
 * WKGPCTL (WK_GAPS_PROFILE with WK_GAPS_PROFILE_CONTROL): the same calls of
 *   CONFIGMG with nothing registered, for a run in which WKGPROF does not
 *   close. WINWDM's hook is in SHELL's chain in both: it is put there at
 *   Init_Complete, not by a registration.
 * WKGVIEW (WK_GAPS_VIEW; Windows 95): section 5.4. Views of the display
 *   adapter's memory opened and closed without taking linear memory anew, and
 *   three that overlap open at once, their addresses printed.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include "../kernel/wkddk.h"
#include "../kernel/wkcc.h"

#if defined(WK_GAPS_IDLE)
#define NAME "WKGIDLE"
#elif defined(WK_GAPS_TYPE)
#define NAME "WKGTYPE"
#elif defined(WK_GAPS_RAISE_LEVEL) && WK_GAPS_RAISE_LEVEL == 1
#define NAME "WKGRIRQL"
#elif defined(WK_GAPS_RAISE_LEVEL)
#define NAME "WKGRDPC"
#elif defined(WK_GAPS_RAISE)
#define NAME "WKGRAISE"
#elif defined(WK_GAPS_PROFILE_CONTROL)
#define NAME "WKGPCTL"
#elif defined(WK_GAPS_PROFILE)
#define NAME "WKGPROF"
#elif defined(WK_GAPS_VIEW)
#define NAME "WKGVIEW"
#endif

static ULONG checks, failed;

/* Each line is one call of DbgPrint, so that no other thread's comes inside
 * it, and is written nowhere else. */
static VOID number(PCSTR name, ULONG value)
{
    DbgPrint(NAME ": %s %08lx\n", name, value);
}

static VOID check(int ok, PCSTR what)
{
    ++checks;
    if (!ok) ++failed;
    DbgPrint(NAME ": %s %s\n", what, ok ? "ok" : "FAILED");
}

#if !defined(WK_GAPS_RAISE) && !defined(WK_GAPS_VIEW) && !defined(WK_GAPS_TYPE)
static VOID pause(ULONG ms)
{
    LARGE_INTEGER due;
    due.HighPart = -1;
    due.LowPart = (ULONG)-(LONG)(ms * 10000);
    KeDelayExecutionThread(KernelMode, FALSE, &due);
}
#endif

static VOID finish(VOID)
{
    number("checks", checks);
    number("failed", failed);
}

/* ------------------------------------------------------------------ */
#if defined(WK_GAPS_IDLE)

static PDEVICE_OBJECT device;
static volatile LONG downs;
static volatile DEVICE_POWER_STATE state = PowerDeviceD0;

static NTSTATUS NTAPI power(PDEVICE_OBJECT target, PIRP irp)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    NTSTATUS status = irp->IoStatus.Status;
    PoStartNextPowerIrp(irp);
    if (stack->MinorFunction == IRP_MN_SET_POWER && stack->Parameters.Power.Type == DevicePowerState) {
        state = stack->Parameters.Power.State.DeviceState;
        PoSetPowerState(target, DevicePowerState, stack->Parameters.Power.State);
        if (state == PowerDeviceD3) InterlockedIncrement((PLONG)&downs);
        number("IRP_MN_SET_POWER to state", state);
        status = irp->IoStatus.Status = STATUS_SUCCESS;
    }
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

static VOID NTAPI poweredUp(PDEVICE_OBJECT target, UCHAR minor, POWER_STATE to, PVOID context, PIO_STATUS_BLOCK status)
{
    (void)target; (void)minor; (void)to; (void)status;
    KeSetEvent((PKEVENT)context, IO_NO_INCREMENT, FALSE);
}

static VOID up(VOID)
{
    static KEVENT done;                /* a completion after the wait has ended finds it */
    static BOOLEAN outstanding;        /* and may come at any time: no second request then */
    LARGE_INTEGER due;
    POWER_STATE to;
    NTSTATUS status;
    BOOLEAN ended;
    if (outstanding) {
        check(FALSE, "D0 asked for");
        check(FALSE, "D0 reached");
        return;
    }
    KeInitializeEvent(&done, NotificationEvent, FALSE);
    to.DeviceState = PowerDeviceD0;
    due.QuadPart = -100000000;         /* 10 s */
    status = PoRequestPowerIrp(device, IRP_MN_SET_POWER, to, poweredUp, &done, NULL);
    check(status == STATUS_PENDING, "D0 asked for");
    ended = (BOOLEAN)(status == STATUS_PENDING &&
        KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, &due) == STATUS_SUCCESS);
    if (status == STATUS_PENDING && !ended) outstanding = TRUE;
    check(ended && state == PowerDeviceD0, "D0 reached");
}

/* The registration's answer; the caller's stack where it was. */
static PULONG enter(ULONG conservation, ULONG performance)
{
    ULONG before, after;
    PULONG cell;
    __asm mov before, esp
    cell = PoRegisterDeviceForIdleDetection(device, conservation, performance, PowerDeviceD3);
    __asm mov after, esp
    check(before == after, "the stack after the registration");
    return cell;
}

/* Milliseconds until the device is asked down, or 0 in limit. */
static ULONG untilDown(ULONG limit)
{
    LONG before = downs;
    ULONG waited;
    for (waited = 0; waited < limit; waited += 100) {
        pause(100);
        if (downs != before) return waited + 100;
    }
    return 0;
}

static VOID run(VOID)
{
    PULONG cell = enter(3, 3);
    ULONG ms, i;
    LONG before;
    check(cell != NULL, "registered");
    if (!cell) return;
    check(enter(5, 3) == cell, "the same counter for a second call");
    ms = untilDown(8000);
    number("asked down after ms", ms);
    check(ms >= 1900 && ms <= 6000 && state == PowerDeviceD3, "asked down when idle");
    check(untilDown(6000) == 0, "asked once in a spell");
    up();
    PoSetDeviceBusy(cell);
    before = downs;
    for (i = 0; i < 20; ++i) {
        pause(500);
        PoSetDeviceBusy(cell);
    }
    check(downs == before, "not asked while busy");
    ms = untilDown(8000);
    number("asked down after ms", ms);
    check(ms >= 1900 && ms <= 6000, "asked down in a new spell");
    up();
    PoSetDeviceBusy(cell);
    check(enter(0, 0) == NULL, "cancelled");
    check(untilDown(8000) == 0, "not asked after the cancel");
    check(enter((ULONG)-1, (ULONG)-1) == NULL, "no class time-outs for this type");
    PoSetDeviceBusy(cell);
}

static NTSTATUS prepare(PDRIVER_OBJECT driver)
{
    NTSTATUS status = IoCreateDevice(driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &device);
    if (!NT_SUCCESS(status)) return status;
    driver->MajorFunction[IRP_MJ_POWER] = power;
    device->Flags |= DO_POWER_PAGABLE;
    device->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}

/* ------------------------------------------------------------------ */
#elif defined(WK_GAPS_TYPE)
#include "wkgtype.h"

static NTSTATUS ask(HANDLE handle, POBJECT_TYPE type)
{
    PVOID object;
    NTSTATUS status = ObReferenceObjectByHandle(handle, 0, type, KernelMode, &object, NULL);
    if (NT_SUCCESS(status)) ObDereferenceObject(object);
    return status;
}

static NTSTATUS NTAPI opened(PDEVICE_OBJECT target, PIRP irp)
{
    (void)target;
    irp->IoStatus.Status = STATUS_SUCCESS;
    irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

/* In the program's own context, for its handles. */
static NTSTATUS NTAPI control(PDEVICE_OBJECT target, PIRP irp)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    WKGTYPE_HANDLES *handles = irp->AssociatedIrp.SystemBuffer;
    NTSTATUS status = STATUS_INVALID_DEVICE_REQUEST;
    (void)target;
    if (stack->Parameters.DeviceIoControl.IoControlCode == WKGTYPE_CHECK &&
        stack->Parameters.DeviceIoControl.InputBufferLength >= sizeof(*handles)) {
        check(*ExEventObjectType != NULL, "an event type");
        check(*ExSemaphoreObjectType != NULL, "a semaphore type");
        check(ask(handles->Event, *ExEventObjectType) == STATUS_SUCCESS, "an event as an event");
        check(ask(handles->Semaphore, *ExSemaphoreObjectType) == STATUS_SUCCESS, "a semaphore as a semaphore");
        check(ask(handles->Event, *ExSemaphoreObjectType) == STATUS_OBJECT_TYPE_MISMATCH, "an event as a semaphore");
        check(ask(handles->Semaphore, *ExEventObjectType) == STATUS_OBJECT_TYPE_MISMATCH, "a semaphore as an event");
        finish();
        status = STATUS_SUCCESS;
    }
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

static NTSTATUS prepare(PDRIVER_OBJECT driver)
{
    UNICODE_STRING name, link;
    PDEVICE_OBJECT device;
    NTSTATUS status;
    RtlInitUnicodeString(&name, L"\\Device\\WKGTYPE");
    RtlInitUnicodeString(&link, L"\\DosDevices\\WKGTYPE");
    status = IoCreateDevice(driver, 0, &name, FILE_DEVICE_UNKNOWN, 0, FALSE, &device);
    if (!NT_SUCCESS(status)) return status;
    status = IoCreateSymbolicLink(&link, &name);
    if (!NT_SUCCESS(status)) {
        IoDeleteDevice(device);
        return status;
    }
    driver->MajorFunction[IRP_MJ_CREATE] = driver->MajorFunction[IRP_MJ_CLOSE] = opened;
    driver->MajorFunction[IRP_MJ_DEVICE_CONTROL] = control;
    /* WDMHOST.SYS calls DriverEntry itself, so no I/O manager clears the flag
     * after it; until it is clear an open is refused, as no such device. */
    device->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}

/* ------------------------------------------------------------------ */
#elif defined(WK_GAPS_RAISE)

#define CODE_A ((NTSTATUS)0xE0000001L)
#define NEW_EAX 0x12345678UL

/* Exported by every NT kernel; the 2000 DDK does not declare it. */
NTSYSAPI VOID NTAPI RtlRaiseException(PEXCEPTION_RECORD record);
static VOID (NTAPI *raise)(PEXCEPTION_RECORD record);

/* EAX after the call; popped is 0 when ESP is where the filter left it: a
 * word is pushed under the argument, which a filter that continues takes off.
 * callSite is the address the call returns to, the exception's. */
static ULONG popped, callSite;
static ULONG __declspec(naked) __cdecl raiseRaw(PEXCEPTION_RECORD record)
{
    __asm {
        push ebx
        mov ebx, esp
        lea eax, called
        mov callSite, eax
        push 0
        push dword ptr [ebx+8]
        call dword ptr raise
    called:
        mov ecx, ebx
        sub ecx, esp
        mov popped, ecx
        mov esp, ebx
        pop ebx
        ret
    }
}

static VOID fill(PEXCEPTION_RECORD record, ULONG flags)
{
    RtlZeroMemory(record, sizeof(*record));
    record->ExceptionCode = CODE_A;
    record->ExceptionFlags = flags;
    record->NumberParameters = 2;
    record->ExceptionInformation[0] = 0x11;
    record->ExceptionInformation[1] = 0x22;
}

/* The record as fill made it: code, flags, parameters, and the address of
 * raiseRaw's call. */
static int original(PEXCEPTION_RECORD r, ULONG flags)
{
    if ((ULONG)(ULONG_PTR)r->ExceptionAddress != callSite)
        number("exception address less the call's", (ULONG)(ULONG_PTR)r->ExceptionAddress - callSite);
    return r->ExceptionCode == CODE_A && r->ExceptionFlags == flags && !r->ExceptionRecord && r->NumberParameters == 2 &&
        r->ExceptionInformation[0] == 0x11 && r->ExceptionInformation[1] == 0x22 &&
        (ULONG)(ULONG_PTR)r->ExceptionAddress == callSite;
}

/* What ExRaiseStatus raises in its place: the code alone, not continuable. */
static int replacement(PEXCEPTION_RECORD r)
{
    return r->ExceptionCode == CODE_A && (r->ExceptionFlags & EXCEPTION_NONCONTINUABLE) && !r->NumberParameters;
}

static ULONG seen, calls;
static int recordFilter(PEXCEPTION_POINTERS info)
{
    seen = original(info->ExceptionRecord, EXCEPTION_NONCONTINUABLE) ? 1 : 0;
    return EXCEPTION_EXECUTE_HANDLER;
}

static VOID ordinary(PCSTR what)
{
    EXCEPTION_RECORD record;
    ULONG order = 0;
    fill(&record, EXCEPTION_NONCONTINUABLE);
    seen = 0;
    __try {
        __try {
            raiseRaw(&record);
            order = 100;
        } __finally {
            order = order * 10 + (AbnormalTermination() ? 1 : 5);
        }
    } __except (recordFilter(GetExceptionInformation())) {
        order = order * 10 + 2;
    }
    check(seen == 1 && order == 12, what);
}

/* ---- at DISPATCH_LEVEL: WKGRIRQL and WKGRDPC */
#ifdef WK_GAPS_RAISE_LEVEL
static int levelFilter(PEXCEPTION_POINTERS info)
{
    seen |= replacement(info->ExceptionRecord) ? 1 : 2;
    return EXCEPTION_EXECUTE_HANDLER;
}

static VOID raiseHere(VOID)
{
    EXCEPTION_RECORD record;
    fill(&record, EXCEPTION_NONCONTINUABLE);
    __try {
        raiseRaw(&record);
        seen |= 8;
    } __except (levelFilter(GetExceptionInformation())) {
        seen |= 4;
    }
}

#if WK_GAPS_RAISE_LEVEL == 2
static KEVENT dpcDone;
static VOID NTAPI raisingDpc(PKDPC dpc, PVOID context, PVOID a, PVOID b)
{
    (void)dpc; (void)context; (void)a; (void)b;
    raiseHere();
    KeSetEvent(&dpcDone, IO_NO_INCREMENT, FALSE);
}
#endif

static VOID run(VOID)
{
#if WK_GAPS_RAISE_LEVEL == 2
    static KDPC dpc;                   /* the image never goes, so a DPC run after the wait finds it */
    LARGE_INTEGER due;
    BOOLEAN ran;
#else
    KIRQL old;
#endif
    ULONG outcome;
    raise = RtlRaiseException;
    ordinary("a record with two parameters, unwound");
    /* The raise may be the system's end: what is judged before it is closed
     * here, and closed again with the raise's own outcome if it comes back. */
    finish();
    DbgPrint(NAME ": a raise at DISPATCH_LEVEL follows, by the system's ExRaiseStatus\n");
    seen = 0;
#if WK_GAPS_RAISE_LEVEL == 2
    KeInitializeEvent(&dpcDone, NotificationEvent, FALSE);
    KeInitializeDpc(&dpc, raisingDpc, NULL);
    due.QuadPart = -100000000;         /* 10 s */
    ran = (BOOLEAN)(KeInsertQueueDpc(&dpc, NULL, NULL) &&
        KeWaitForSingleObject(&dpcDone, Executive, KernelMode, FALSE, &due) == STATUS_SUCCESS);
    check(ran, "the DPC ran within 10 s");
    outcome = ran ? seen : 0;          /* read once: what a late DPC does is not this run's */
#else
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    raiseHere();
    KeLowerIrql(old);
    outcome = seen;
#endif
    number("the raise's outcome", outcome);
    check(outcome == 5, "the raise came back handled, as the status alone");
}

static NTSTATUS prepare(PDRIVER_OBJECT driver) { (void)driver; return STATUS_SUCCESS; }

/* ---- below it: WKGRAISE */
#else
static int continueFilter(PEXCEPTION_POINTERS info)
{
    if (calls++ || !original(info->ExceptionRecord, 0)) return EXCEPTION_EXECUTE_HANDLER;
    seen = 1;
    info->ContextRecord->Eax = NEW_EAX;
    info->ContextRecord->Esp += 4;
    return EXCEPTION_CONTINUE_EXECUTION;
}

static int declineFilter(PEXCEPTION_POINTERS info)
{
    number("asked with code", info->ExceptionRecord->ExceptionCode);
    if (!calls++) {
        if (original(info->ExceptionRecord, EXCEPTION_NONCONTINUABLE)) seen |= 1;
        return EXCEPTION_CONTINUE_SEARCH;
    }
    if (replacement(info->ExceptionRecord)) seen |= 2;
    return EXCEPTION_EXECUTE_HANDLER;
}

/* An exception inside the filter of another: a raise or a fault that goes out
 * of it, for which the filter is asked a second time and a handler outside
 * takes it, or a fault that the filter's own __try takes. */
enum { FILTER_RAISES, FILTER_FAULTS, FILTER_CATCHES };
static int badFilter(PEXCEPTION_POINTERS info, int how, NTSTATUS inside)
{
    volatile ULONG *nothing = NULL;
    if (calls++) {
        if (info->ExceptionRecord->ExceptionCode == inside) seen |= 2;
        return EXCEPTION_CONTINUE_SEARCH;
    }
    if (original(info->ExceptionRecord, EXCEPTION_NONCONTINUABLE)) seen |= 1;
    if (how == FILTER_RAISES) {
        EXCEPTION_RECORD inner;
        fill(&inner, EXCEPTION_NONCONTINUABLE);
        inner.ExceptionCode = inside;
        raise(&inner);
    } else if (how == FILTER_FAULTS) *nothing = 1;
    else {
        __try {
            *nothing = 1;
        } __except (GetExceptionCode() == (ULONG)inside ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
            seen |= 8;
        }
        return EXCEPTION_EXECUTE_HANDLER;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

static VOID inFilter(int how, NTSTATUS inside, PCSTR what)
{
    EXCEPTION_RECORD record;
    calls = seen = 0;
    fill(&record, EXCEPTION_NONCONTINUABLE);
    __try {
        __try {
            raiseRaw(&record);
        } __except (badFilter(GetExceptionInformation(), how, inside)) {
            seen |= 16;
        }
    } __except (GetExceptionCode() == (ULONG)inside ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        seen |= 4;
    }
    if (how == FILTER_CATCHES) check(seen == (1 | 8 | 16) && calls == 1, what);
    else check(seen == (1 | 2 | 4) && calls == 2, what);
}

/* Declined by all: the outermost registration of a system thread is the
 * system's own, whose filter may stop the system the first time it is asked,
 * so the chain ends with this routine's for the while. */
static VOID declined(VOID)
{
    EXCEPTION_RECORD record;
    ULONG * volatile own;
    volatile ULONG outer;
    calls = seen = 0;
    fill(&record, EXCEPTION_NONCONTINUABLE);
    __asm {
        mov eax, fs:[0]
        mov own, eax
    }
    outer = *own;
    *own = 0xffffffff;
    __try {
        raiseRaw(&record);
    } __except (declineFilter(GetExceptionInformation())) {
        seen |= 4;
    }
    *own = outer;
    check(seen == (1 | 2 | 4) && calls == 2, "declined by all, the replacement of the same code taken");
}

static NTSTATUS NTAPI raisingDispatch(PDEVICE_OBJECT target, PIRP irp)
{
    EXCEPTION_RECORD record;
    (void)target; (void)irp;
    fill(&record, EXCEPTION_NONCONTINUABLE);
    raiseRaw(&record);
    return STATUS_SUCCESS;
}

static PDEVICE_OBJECT device;
static VOID run(VOID)
{
    EXCEPTION_RECORD record;
    ULONG value = 0;
    KIRQL old;
    PIRP irp;
    raise = RtlRaiseException;
    ordinary("a record with two parameters, unwound");
    fill(&record, 0);
    popped = 1;
    calls = seen = 0;
    __try {
        value = raiseRaw(&record);
    } __except (continueFilter(GetExceptionInformation())) {
        value = 0;
    }
    check(seen == 1 && calls == 1, "a continuable record, whole, asked for once");
    check(value == NEW_EAX, "continued with a changed EAX");
    check(popped == 0, "continued with a raised ESP");
    seen = 0;
    irp = IoAllocateIrp((CCHAR)(device->StackSize + 1), FALSE);
    check(irp != NULL, "an IRP for the I/O manager's case");
    if (irp) {
        IoGetNextIrpStackLocation(irp)->MajorFunction = IRP_MJ_DEVICE_CONTROL;
        __try {
            IoCallDriver(device, irp);
        } __except (recordFilter(GetExceptionInformation())) {
            seen |= 4;
        }
        IoFreeIrp(irp);
    }
    check(seen == 5, "raised through the I/O manager");
    declined();
    inFilter(FILTER_RAISES, CODE_A + 1, "a raise in a filter, taken outside it");
    inFilter(FILTER_FAULTS, STATUS_ACCESS_VIOLATION, "a fault in a filter, taken outside it");
    inFilter(FILTER_CATCHES, STATUS_ACCESS_VIOLATION, "a fault in a filter, taken by its own __try");
    KeRaiseIrql(APC_LEVEL, &old);
    ordinary("at APC_LEVEL");
    KeLowerIrql(old);
}

static NTSTATUS prepare(PDRIVER_OBJECT driver)
{
    NTSTATUS status = IoCreateDevice(driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &device);
    if (!NT_SUCCESS(status)) return status;
    driver->MajorFunction[IRP_MJ_DEVICE_CONTROL] = raisingDispatch;
    device->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}
#endif

/* ------------------------------------------------------------------ */
#elif defined(WK_GAPS_PROFILE) || defined(WK_GAPS_VIEW)

/* A cdecl service of a VxD's, of up to three arguments, by int 20h with the
 * flat data selector in FS, as WINWDM's own calls of them are made. */
#define VXD_SERVICE(name, service, device) \
static ULONG __declspec(naked) __cdecl name(ULONG a, ULONG b, ULONG c) \
{ \
    __asm push ebp \
    __asm mov ebp, esp \
    __asm push fs \
    __asm mov ax, ds \
    __asm mov fs, ax \
    __asm push dword ptr [ebp+16] \
    __asm push dword ptr [ebp+12] \
    __asm push dword ptr [ebp+8] \
    __asm _emit 0xcd \
    __asm _emit 0x20 \
    __asm _emit service \
    __asm _emit 0x00 \
    __asm _emit device \
    __asm _emit 0x00 \
    __asm add esp, 12 \
    __asm pop fs \
    __asm pop ebp \
    __asm ret \
}

#if defined(WK_GAPS_PROFILE)
VXD_SERVICE(setProfile, 0x45, 0x33)            /* _CONFIGMG_Set_HW_Prof(profile, flags) */
VXD_SERVICE(callAtAppyTime, 0x4e, 0x33)        /* _CONFIGMG_Call_At_Appy_Time(routine, reference, flags) */
VXD_SERVICE(profileInfo, 0x52, 0x33)           /* _CONFIGMG_Get_Hardware_Profile_Info(index, information, flags) */
VXD_SERVICE(broadcastChange, 0x58, 0x33)       /* _CONFIGMG_Broadcast_Device_Change_Message(wParam, lParam, flags) */
#define QUERY_CHANGE_CONFIG 0x17               /* DBT.H's DBT_QUERYCHANGECONFIG */
#define CONFIG_CHANGE_CANCELLED 0x19           /* and DBT_CONFIGCHANGECANCELED */
#define BROADCAST_SEND 0                       /* CONFIGMG.H's CM_BROADCAST_* */
#define BROADCAST_QUERY 1

typedef struct { USHORT Version, Size; GUID Event; } PROFILE_CHANGE;
typedef struct { ULONG Profile; char Name[80]; ULONG Flags; } PROFILE_INFO;    /* CONFIGMG.H's HWPROFILEINFO */

/* A whole line to the port alone, for a routine that may call nothing of
 * WINWDM's. */
static VOID port(PCSTR text)
{
    ULONG flags = WkCcSaveDisable();
    while (*text) WkCcOutByte(0xe9, (UCHAR)*text++);
    WkCcRestore(flags);
}

#ifndef WK_GAPS_PROFILE_CONTROL
/* What the registration was told, in order: by the one thread that tells. */
enum { NOT_PROFILE, QUERY, CANCELLED, COMPLETE };
#define EVENTS 64
static volatile UCHAR events[EVENTS];
static volatile ULONG told;
static volatile LONG refuse;

static NTSTATUS NTAPI profileChanged(PVOID structure, PVOID context)
{
    static const GUID known = { 0xcb3a4000, 0x46f0, 0x11d0, { 0xb0, 0x8f, 0x00, 0x60, 0x97, 0x13, 0x05, 0x3f } };
    PROFILE_CHANGE *change = structure;
    ULONG event = change->Event.Data1 - known.Data1, i;
    (void)context;
    if (event > COMPLETE || change->Version != 1 || change->Size != sizeof(*change) ||
        change->Event.Data2 != known.Data2 || change->Event.Data3 != known.Data3) event = NOT_PROFILE;
    for (i = 0; i < 8; ++i) if (change->Event.Data4[i] != known.Data4[i]) event = NOT_PROFILE;
    if (told < EVENTS) events[told] = (UCHAR)event;
    ++told;
    number("told, number", told);
    DbgPrint(event == QUERY ? NAME ": QUERY_CHANGE\n" : event == CANCELLED ? NAME ": CHANGE_CANCELLED\n" :
        event == COMPLETE ? NAME ": CHANGE_COMPLETE\n" : NAME ": not a profile's event\n");
    DbgPrint(NAME ": profile event %lu\n", event);
    return event == QUERY && refuse ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}

/* Whether what was told from the from'th on is the sequence, once or, for a
 * producer that may broadcast more than once, one or more times over. */
static BOOLEAN toldSince(ULONG from, const UCHAR *sequence, ULONG length, BOOLEAN again)
{
    ULONG end = told, i;
    if (end > EVENTS || end <= from || (end - from) % length || (!again && end - from != length)) return FALSE;
    for (i = from; i < end; ++i) if (events[i] != sequence[(i - from) % length]) return FALSE;
    return TRUE;
}

#endif

#define NO_ANSWER 0xffffffffUL
static volatile ULONG appyDone, results[3], current;
/* Entered by CONFIGMG, not through WINWDM: it calls CONFIGMG and the port
 * alone, none of WINWDM's routines. The query and its cancellation are
 * CONFIGMG's broadcasts of them alone. _CONFIGMG_Query_Change_HW_Prof is not
 * used: once its broadcast is allowed it goes on to prepare an undocking,
 * which on a machine with no profile for the undocked state asks the user in
 * a box, and waits for the answer at appy time. */
static VOID __cdecl atAppyTime(ULONG step)
{
    if (step == 1) {
        PROFILE_INFO information;
        information.Profile = 0;
        results[0] = profileInfo((ULONG)-1, (ULONG)&information, 0);
        current = information.Profile;
        port(NAME ": Broadcast_Device_Change_Message, the query\n");
        results[1] = broadcastChange(QUERY_CHANGE_CONFIG, 0, BROADCAST_QUERY);
        port(NAME ": Broadcast_Device_Change_Message, the cancellation\n");
        results[2] = broadcastChange(CONFIG_CHANGE_CANCELLED, 0, BROADCAST_SEND);
    } else {
        port(NAME ": Set_HW_Prof\n");
        results[0] = setProfile(current, 0, 0);
    }
    port(NAME ": the producer's step ended\n");
    appyDone = step;
}

/* Set while a step that CONFIGMG took has not ended: it may still broadcast
 * and write its answers, so nothing told or answered from then on counts. */
static BOOLEAN unfinished;

static BOOLEAN step(ULONG number_)
{
    ULONG waited, answer;
    results[0] = results[1] = results[2] = NO_ANSWER;
    answer = callAtAppyTime((ULONG)atAppyTime, number_, 0);
    number("Call_At_Appy_Time", answer);
    if (answer) return FALSE;
    unfinished = TRUE;
    /* Told as it goes, so that a log which stops says whether this thread did. */
    for (waited = 0; waited < 60000 && appyDone != number_; waited += 100) {
        if (waited % 10000 == 9900) number("the producer waited for, ms", waited + 100);
        pause(100);
    }
    pause(2000);
    if (appyDone == number_) unfinished = FALSE;
    return (BOOLEAN)!unfinished;
}

/* One of CONFIGMG's answers, printed and judged: CR_SUCCESS, or it failed. */
static VOID answered(ULONG result, PCSTR name)
{
    number(name, result);
    check(result == 0, name);
}

static VOID run(VOID)
{
#ifndef WK_GAPS_PROFILE_CONTROL
    static const UCHAR givenUp[2] = { QUERY, CANCELLED }, set[1] = { COMPLETE };
    /* A second query would close the first with a cancellation of WINWDM's
     * own, and hide that the broadcast one was lost. A change does not, so a
     * change comes between: each of the five, left out, is missed here. */
    static const UCHAR bridge[5] = { QUERY, CANCELLED, COMPLETE, QUERY, COMPLETE };
    ULONG from, waited;
#endif
    BOOLEAN ended, profile;
    ULONG got[3], i;
    /* The desktop first: CONFIGMG broadcasts to programs too. */
    pause(60000);
#ifndef WK_GAPS_PROFILE_CONTROL
    number("told before the producer", from = told);
    refuse = 1;
#endif
    ended = step(1);
    for (i = 0; i < 3; ++i) got[i] = ended ? results[i] : NO_ANSWER;
    check(ended, "a change asked for and given up");
    profile = (BOOLEAN)(got[0] == 0);
    answered(got[0], "Get_Hardware_Profile_Info");
    answered(got[1], "the query broadcast, no refusal passed on");
    answered(got[2], "the cancellation broadcast");
#ifndef WK_GAPS_PROFILE_CONTROL
    check(!unfinished && toldSince(from, givenUp, 2, TRUE), "QUERY_CHANGE, then CHANGE_CANCELLED");
    refuse = 0;
    from = told;
#endif
    /* Without the current profile's number there is nothing to set: the step
     * is not made, and each of its results has failed. */
    if (!profile) DbgPrint(NAME ": no current profile, Set_HW_Prof not called\n");
    ended = (BOOLEAN)(profile && step(2));
    check(ended, "the current profile set again");
    answered(ended ? results[0] : NO_ANSWER, "Set_HW_Prof");
#ifndef WK_GAPS_PROFILE_CONTROL
    /* CONFIGMG makes this broadcast at an appy time after the call. */
    for (waited = 0; !unfinished && waited < 60000 && told == from; waited += 100) pause(100);
    pause(2000);
    check(!unfinished && toldSince(from, set, 1, TRUE), "CHANGE_COMPLETE alone");
    from = told;
    if (unfinished) DbgPrint(NAME ": a step has not ended, WKGBCAST.EXE is not asked for\n");
    else {
        DbgPrint(NAME ": ready for WKGBCAST.EXE\n");
        for (waited = 0; waited < 600000 && told - from < 5; waited += 100) pause(100);
    }
    pause(2000);
    check(!unfinished && toldSince(from, bridge, 5, FALSE), "WKGBCAST.EXE's query, cancellation, change, query and change");
#endif
}

#ifdef WK_GAPS_PROFILE_CONTROL
static NTSTATUS prepare(PDRIVER_OBJECT driver) { (void)driver; return STATUS_SUCCESS; }
#else
static NTSTATUS prepare(PDRIVER_OBJECT driver)
{
    static PVOID entry;
    return IoRegisterPlugPlayNotification(EventCategoryHardwareProfileChange, 0, NULL, driver, profileChanged, NULL, &entry);
}
#endif

/* ------------------------------------------------------------------ */
#else
VXD_SERVICE(demandPageInfo, 0x6f, 0x01)        /* _GetDemandPageInfo(information, flags) */

static HANDLE section;

static ULONG freeLinearPages(VOID)
{
    ULONG information[16];
    RtlZeroMemory(information, sizeof(information));
    demandPageInfo((ULONG)information, 0, 0);
    return information[5];                     /* DILin_Total_Free */
}

/* A count that the service did not fill in (0), or does not know
 * (FFFFFFFFh), says nothing. */
static int noneTaken(ULONG before, ULONG after)
{
    return before != 0 && before != 0xffffffff && after == before;
}

static PUCHAR view(ULONG physical, ULONG bytes)
{
    PVOID base = NULL;
    LARGE_INTEGER offset;
    ULONG size = bytes;
    NTSTATUS status;
    offset.QuadPart = 0;
    offset.LowPart = physical;
    status = ZwMapViewOfSection(section, (HANDLE)-1, &base, 0, bytes, &offset, &size, ViewShare, 0,
        PAGE_READWRITE | PAGE_NOCACHE);
    return NT_SUCCESS(status) ? (PUCHAR)base + (physical - offset.LowPart) : NULL;
}

static NTSTATUS close(PVOID at) { return ZwUnmapViewOfSection((HANDLE)-1, at); }

static ULONG pci(ULONG slot, ULONG offset)
{
    ULONG flags = WkCcSaveDisable(), selector = WkCcInDword(0xcf8), value;
    WkCcOutDword(0xcf8, 0x80000000UL | slot << 11 | offset);
    value = WkCcInDword(0xcfc);
    WkCcOutDword(0xcf8, selector);
    WkCcRestore(flags);
    return value;
}

static VOID run(VOID)
{
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES attributes;
    ULONG slot, bar = 0, i, before, after, refused = 0, wrong = 0, extra = 0;
    PUCHAR whole, bios;
    static const ULONG order[2][3] = { { 0, 1, 2 }, { 2, 1, 0 } };
    RtlInitUnicodeString(&name, L"\\Device\\PhysicalMemory");
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    check(NT_SUCCESS(ZwOpenSection(&section, SECTION_MAP_READ | SECTION_MAP_WRITE, &attributes)), "\\Device\\PhysicalMemory opened");
    if (!section) return;
    for (slot = 0; slot < 32 && !bar; ++slot)
        if (pci(slot, 0) != 0xffffffff && pci(slot, 8) >> 16 == 0x0300) bar = pci(slot, 0x10) & ~15UL;
    number("the display's memory", bar);
    check(bar != 0, "a display adapter's memory");
    if (!bar) return;
    whole = view(bar, 0x100000);
    check(whole != NULL && NT_SUCCESS(close(whole)), "1 MB viewed");
    before = freeLinearPages();
    for (i = 0; i < 2000; ++i) {
        ULONG at = (i * 7 % 200) << 12, bytes = (1 + i % 50) << 12;
        PUCHAR v = view(bar + at, bytes);
        if (!v || !NT_SUCCESS(close(v))) ++refused;
    }
    after = freeLinearPages();
    number("free linear pages before 2000 views", before);
    number("after", after);
    check(!refused, "2000 views opened and closed");
    check(noneTaken(before, after), "and no linear memory taken");
    bios = view(0x400, 0x100);
    check(bios != NULL && *(USHORT *)(bios + 0x13) >= 512 && *(USHORT *)(bios + 0x13) <= 640, "the BIOS data area's memory size");
    check(bios != NULL && NT_SUCCESS(close(bios)), "and that view closed");
    for (i = 0; i < 2; ++i) {
        static const ULONG at[3] = { 0, 0, 0x10000 }, bytes[3] = { 0x100000, 0x20000, 0x30000 };
        PUCHAR v[3];
        ULONG k;
        for (k = 0; k < 3; ++k) v[k] = view(bar + at[k], bytes[k]);
        /* The VMM may give them addresses in common: section 5.3. */
        number("the first of three views, 1 MB, at", (ULONG)v[0]);
        number("the second, the first 128 KB, at", (ULONG)v[1]);
        number("the third, from 64 KB, at", (ULONG)v[2]);
        check(v[0] && v[1] && v[2], "three views at once");
        if (!v[0] || !v[1] || !v[2]) {
            ++wrong;
            ++extra;
            for (k = 0; k < 3; ++k) if (v[k]) close(v[k]);
            continue;
        }
        if (*(ULONG *)(v[0] + 0x10040) != *(ULONG *)(v[1] + 0x10040) ||
            *(ULONG *)(v[0] + 0x10040) != *(ULONG *)(v[2] + 0x40)) ++wrong;
        for (k = 0; k < 3; ++k)
            if (!NT_SUCCESS(close(v[order[i][k]]))) ++wrong;
        for (k = 0; k < 3; ++k)
            if (close(v[k]) != STATUS_NOT_MAPPED_VIEW) ++extra;
    }
    check(!wrong, "the same bytes through each, and closed by their bases");
    check(!extra, "a second close of each refused");
    whole = view(bar, 0x100000);
    check(whole != NULL && NT_SUCCESS(close(whole + 0x1234)), "a view alone closed from inside");
}

static NTSTATUS prepare(PDRIVER_OBJECT driver) { (void)driver; return STATUS_SUCCESS; }
#endif
#endif

/* ------------------------------------------------------------------ */
#ifndef WK_GAPS_TYPE
static VOID NTAPI worker(PVOID context)
{
    (void)context;
    run();
    finish();
    PsTerminateSystemThread(STATUS_SUCCESS);
}
#endif

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    NTSTATUS status;
    (void)path;                                 /* no unload: the work goes on to the end */
    status = prepare(driver);
    if (!NT_SUCCESS(status)) {
        number("prepared", status);
        check(FALSE, "prepared");
        finish();
        return status;
    }
#ifndef WK_GAPS_TYPE
    {
        HANDLE handle;
        status = PsCreateSystemThread(&handle, THREAD_ALL_ACCESS, NULL, NULL, NULL, worker, NULL);
        if (NT_SUCCESS(status)) ZwClose(handle);
        else {
            /* What prepare made is left, so the image stays. */
            number("a thread", status);
            check(FALSE, "a thread");
            finish();
        }
    }
#endif
    return STATUS_SUCCESS;
}
