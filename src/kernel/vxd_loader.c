/* PE loader for WDM driver images in the VMM backend (WINWDM.386), first stage.
 *
 * A Win32 program passes the bytes of an x86 .SYS file through
 * DeviceIoControl (WK_IOCTL_LOAD). The VxD maps the image into locked system
 * pages, applies its base relocations and links its imports against the
 * kernel services this backend implements. Names the backend lacks are
 * linked to a stub that returns STATUS_NOT_IMPLEMENTED and are reported to
 * the caller, so the same request audits a vendor driver (for example
 * ICHAUD.SYS) without running it. When every import resolved, or the caller
 * asked for it, the loader creates a driver object, calls DriverEntry, sends
 * IRP_MJ_CREATE, one buffered IRP_MJ_DEVICE_CONTROL and IRP_MJ_CLOSE to the
 * driver's first device, calls DriverUnload and frees the image.
 *
 * The second stage (design record 0004) links the same images against its
 * services first (vxd_host.h's export tables), then against the names
 * above; its Plug and Play manager (vxd_pnp.c) maps images through
 * WkLoaderMap and hosts them resident. PortCls, KS and a WinMM bridge are
 * still missing. */
#include <ntddk.h>
#include <ntimage.h>
#include "protocol.h"
#include "resident.h"
#include "vxd_host.h"
#include "wdmsvc.h"
#include "vxd_seh.h"
#include "wdmmodhook.h"

#ifndef IMAGE_REL_BASED_ABSOLUTE
#define IMAGE_REL_BASED_ABSOLUTE 0
#define IMAGE_REL_BASED_HIGHLOW 3
#endif

extern PVOID WkGetSystemPages(ULONG pages, PULONG handle);
extern void WkReturnSystemPages(ULONG handle);
extern KIRQL WkMaskInterrupts(void);
extern void WkRestoreInterrupts(KIRQL previous);
NTSTATUS NTAPI WkIoInitializeRemoveLockEx(PIO_REMOVE_LOCK, ULONG, ULONG, ULONG, ULONG);
NTSTATUS NTAPI WkIoAcquireRemoveLockEx(PIO_REMOVE_LOCK, PVOID, PCSTR, ULONG, ULONG);
VOID NTAPI WkIoReleaseRemoveLockEx(PIO_REMOVE_LOCK, PVOID, ULONG);
VOID NTAPI WkIoReleaseRemoveLockAndWaitEx(PIO_REMOVE_LOCK, PVOID, ULONG);
VOID NTAPI WkIoReuseIrp(PIRP, NTSTATUS);

/* Request and reply of WK_IOCTL_LOAD (see include/protocol.h). */
typedef struct {
    ULONG Flags;                       /* WK_LOAD_RUN: call DriverEntry even with missing imports */
    ULONG Code;                        /* device control code sent to the first device */
    ULONG Input;                       /* ULONG sent with it */
    ULONG ImageBytes;
    /* image bytes follow */
} WK_LOAD_REQUEST;

typedef struct {
    ULONG Status;                      /* loader result (NTSTATUS) */
    ULONG ImageSize;
    ULONG Imports, Missing;
    ULONG EntryStatus;                 /* DriverEntry result, or STATUS_PENDING when not called */
    ULONG Devices;
    ULONG CreateStatus, ControlStatus, CloseStatus;
    ULONG Reply, ReplyBytes;
    ULONG Unloaded;
    char MissingNames[2048];           /* "module!name" lines */
} WK_LOAD_REPLY;

#define WK_LOAD_RUN 1

static void zero(void *p, ULONG n) { UCHAR *b = p; while (n--) *b++ = 0; }
static void copy(void *d, const void *s, ULONG n) { UCHAR *a = d; const UCHAR *b = s; while (n--) *a++ = *b++; }
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int same(const char *a, const char *b)
{
    while (*a && lower(*a) == lower(*b)) ++a, ++b;
    return lower(*a) == lower(*b);
}

static void debugText(const char *text)
{
    while (*text) { __asm__ volatile ("outb %%al,%%dx" : : "a"(*text), "d"(0xe9)); ++text; }
}

/* ------------------------------------------------ services for drivers */

static PVOID NTAPI exAllocatePool(POOL_TYPE pool, SIZE_T bytes) { (void)pool; return WkResidentAllocate(bytes); }
static PVOID NTAPI exAllocatePoolWithTag(POOL_TYPE pool, SIZE_T bytes, ULONG tag) { (void)tag; return exAllocatePool(pool, bytes); }
static VOID NTAPI exFreePool(PVOID p) { WkResidentFree(p); }
static VOID NTAPI exFreePoolWithTag(PVOID p, ULONG tag) { (void)tag; WkResidentFree(p); }
static KIRQL NTAPI keGetCurrentIrql(void) { KIRQL l = WkMaskInterrupts(); WkRestoreInterrupts(l); return l; }
static ULONG __cdecl dbgPrint(PCSTR format, ...) { debugText(format); return 0; }
static NTSTATUS NTAPI notImplemented(void) { return STATUS_NOT_IMPLEMENTED; }
static void *__cdecl crtMemset(void *d, int c, size_t n) { UCHAR *p = d; while (n--) *p++ = (UCHAR)c; return d; }
static void *__cdecl crtMemcpy(void *d, const void *s, size_t n) { copy(d, s, (ULONG)n); return d; }

/* Spin locks on uniprocessor Windows 9x / 3.x: DISPATCH_LEVEL is
 * approximated by masking interrupts, as in the rest of this backend. */
static VOID NTAPI keInitializeSpinLock(PKSPIN_LOCK lock) { *lock = 0; }
static KIRQL __fastcall kfAcquireSpinLock(PKSPIN_LOCK lock) { (void)lock; return WkMaskInterrupts(); }
static VOID __fastcall kfReleaseSpinLock(PKSPIN_LOCK lock, KIRQL old) { (void)lock; WkRestoreInterrupts(old); }
static VOID __fastcall kefAcquireSpinLockAtDpcLevel(PKSPIN_LOCK lock) { (void)lock; }
static VOID __fastcall kefReleaseSpinLockFromDpcLevel(PKSPIN_LOCK lock) { (void)lock; }
static KIRQL __fastcall kfRaiseIrql(KIRQL level) { KIRQL old = WkMaskInterrupts(); if (level < DISPATCH_LEVEL) WkRestoreInterrupts(old); return old; }
static VOID __fastcall kfLowerIrql(KIRQL level) { if (level < DISPATCH_LEVEL) WkRestoreInterrupts(level); }
/* The VxD also runs on a 386 (no XADD or CMPXCHG): uniprocessor interlocked
 * operations mask interrupts around the update. */
static LONG interlockedAdd(volatile LONG *v, LONG add, BOOLEAN returnOld)
{
    KIRQL l = WkMaskInterrupts();
    LONG old = *v;
    *v = old + add;
    WkRestoreInterrupts(l);
    return returnOld ? old : old + add;
}
static LONG __fastcall interlockedIncrement(volatile LONG *v) { return interlockedAdd(v, 1, FALSE); }
static LONG __fastcall interlockedDecrement(volatile LONG *v) { return interlockedAdd(v, -1, FALSE); }
static LONG __fastcall interlockedExchangeAdd(volatile LONG *v, LONG x) { return interlockedAdd(v, x, TRUE); }
static LONG __fastcall interlockedExchange(volatile LONG *v, LONG x)
{
    KIRQL l = WkMaskInterrupts();
    LONG old = *v;
    *v = x;
    WkRestoreInterrupts(l);
    return old;
}
static LONG __fastcall interlockedCompareExchange(volatile LONG *v, LONG x, LONG c)
{
    KIRQL l = WkMaskInterrupts();
    LONG old = *v;
    if (old == c) *v = x;
    WkRestoreInterrupts(l);
    return old;
}
static UCHAR NTAPI readPortUchar(PUCHAR p) { UCHAR v; __asm__ volatile ("inb %w1,%0" : "=a"(v) : "Nd"((USHORT)(ULONG_PTR)p)); return v; }
static USHORT NTAPI readPortUshort(PUSHORT p) { USHORT v; __asm__ volatile ("inw %w1,%0" : "=a"(v) : "Nd"((USHORT)(ULONG_PTR)p)); return v; }
static ULONG NTAPI readPortUlong(PULONG p) { ULONG v; __asm__ volatile ("inl %w1,%0" : "=a"(v) : "Nd"((USHORT)(ULONG_PTR)p)); return v; }
static VOID NTAPI writePortUchar(PUCHAR p, UCHAR v) { __asm__ volatile ("outb %0,%w1" : : "a"(v), "Nd"((USHORT)(ULONG_PTR)p)); }
static VOID NTAPI writePortUshort(PUSHORT p, USHORT v) { __asm__ volatile ("outw %0,%w1" : : "a"(v), "Nd"((USHORT)(ULONG_PTR)p)); }
static VOID NTAPI writePortUlong(PULONG p, ULONG v) { __asm__ volatile ("outl %0,%w1" : : "a"(v), "Nd"((USHORT)(ULONG_PTR)p)); }
/* About one microsecond per read of the ISA system control port. */
static VOID NTAPI keStallExecutionProcessor(ULONG us) { while (us--) readPortUchar((PUCHAR)0x61); }
static VOID NTAPI rtlInitAnsiString(PANSI_STRING s, PCSZ text)
{
    USHORT n = 0;
    if (text) while (n < 0xfffe && text[n]) ++n;
    s->Buffer = (PCHAR)text; s->Length = n; s->MaximumLength = text ? n + 1 : 0;
}
/* Microsoft C 64-bit helpers (src/host/hmath.S). */
extern char whAllmul[], whAlldiv[], whAulldiv[], whAllrem[], whAullrem[], whAllshl[], whAllshr[], whAullshr[];

typedef struct { const char *Name; PVOID Address; } EXPORT;
static const EXPORT kernelExports[] = {
    { "IoCreateDevice", (PVOID)IoCreateDevice },
    { "IoDeleteDevice", (PVOID)IoDeleteDevice },
    { "IoAttachDeviceToDeviceStack", (PVOID)IoAttachDeviceToDeviceStack },
    { "IoDetachDevice", (PVOID)IoDetachDevice },
    { "IoGetAttachedDevice", (PVOID)IoGetAttachedDevice },
    { "IoAllocateIrp", (PVOID)IoAllocateIrp },
    { "IoFreeIrp", (PVOID)IoFreeIrp },
    { "IoInitializeIrp", (PVOID)IoInitializeIrp },
    { "IoReuseIrp", (PVOID)WkIoReuseIrp },
    { "IofCallDriver", (PVOID)IofCallDriver },
    { "IofCompleteRequest", (PVOID)IofCompleteRequest },
    { "IoInitializeRemoveLockEx", (PVOID)WkIoInitializeRemoveLockEx },
    { "IoAcquireRemoveLockEx", (PVOID)WkIoAcquireRemoveLockEx },
    { "IoReleaseRemoveLockEx", (PVOID)WkIoReleaseRemoveLockEx },
    { "IoReleaseRemoveLockAndWaitEx", (PVOID)WkIoReleaseRemoveLockAndWaitEx },
    { "RtlInitUnicodeString", (PVOID)RtlInitUnicodeString },
    { "ExAllocatePool", (PVOID)exAllocatePool },
    { "ExAllocatePoolWithTag", (PVOID)exAllocatePoolWithTag },
    { "ExFreePool", (PVOID)exFreePool },
    { "ExFreePoolWithTag", (PVOID)exFreePoolWithTag },
    { "KeGetCurrentIrql", (PVOID)keGetCurrentIrql },
    { "DbgPrint", (PVOID)dbgPrint },
    { "KeInitializeSpinLock", (PVOID)keInitializeSpinLock },
    { "KfAcquireSpinLock", (PVOID)kfAcquireSpinLock },
    { "KfReleaseSpinLock", (PVOID)kfReleaseSpinLock },
    { "KefAcquireSpinLockAtDpcLevel", (PVOID)kefAcquireSpinLockAtDpcLevel },
    { "KefReleaseSpinLockFromDpcLevel", (PVOID)kefReleaseSpinLockFromDpcLevel },
    { "KfRaiseIrql", (PVOID)kfRaiseIrql },
    { "KfLowerIrql", (PVOID)kfLowerIrql },
    { "InterlockedIncrement", (PVOID)interlockedIncrement },
    { "InterlockedDecrement", (PVOID)interlockedDecrement },
    { "InterlockedExchange", (PVOID)interlockedExchange },
    { "InterlockedExchangeAdd", (PVOID)interlockedExchangeAdd },
    { "InterlockedCompareExchange", (PVOID)interlockedCompareExchange },
    { "READ_PORT_UCHAR", (PVOID)readPortUchar },
    { "READ_PORT_USHORT", (PVOID)readPortUshort },
    { "READ_PORT_ULONG", (PVOID)readPortUlong },
    { "WRITE_PORT_UCHAR", (PVOID)writePortUchar },
    { "WRITE_PORT_USHORT", (PVOID)writePortUshort },
    { "WRITE_PORT_ULONG", (PVOID)writePortUlong },
    { "KeStallExecutionProcessor", (PVOID)keStallExecutionProcessor },
    { "RtlInitAnsiString", (PVOID)rtlInitAnsiString },
    { "_allmul", (PVOID)whAllmul },
    { "_alldiv", (PVOID)whAlldiv },
    { "_aulldiv", (PVOID)whAulldiv },
    { "_allrem", (PVOID)whAllrem },
    { "_aullrem", (PVOID)whAullrem },
    { "_allshl", (PVOID)whAllshl },
    { "_allshr", (PVOID)whAllshr },
    { "_aullshr", (PVOID)whAullshr },
    { "memset", (PVOID)crtMemset },
    { "memcpy", (PVOID)crtMemcpy },
    { NULL, NULL }
};

/* The second stage's services come first: where both stages give a name,
 * a hosted image takes the second stage's (its IRQL, its I/O manager). */
static const WK_EXPORT *const stage2Exports[] = {
    WkSchedExports, WkObjectExports, WkIoExports, WkMemoryExports, WkPciExports,
    WkDmaExports, WkRegistryExports, WkInterruptExports, WkPnpExports, WkWdmExports, WkFileExports,
    (const WK_EXPORT *)WkSvcExports, (const WK_EXPORT *)WkRtlExports, NULL
};

/* Modules other than the kernel and the HAL that this backend supplies, each
 * resolved by its own lookup (wdmmodhook.h); none yet. The kernel and the HAL
 * are never in it: they are looked up below. */
static const WK_MODULE_HOOK loaderModules[] = {
    { NULL, NULL }
};

PVOID WkLoaderLookup(const char *module, const char *name)
{
    const EXPORT *e;
    ULONG t;
    if (!same(module, "ntoskrnl.exe") && !same(module, "hal.dll")) {
        const WK_MODULE_HOOK *hook = WK_MODULE_HOOKS(loaderModules) ? WkModuleHookFind(loaderModules, module, same) : NULL;
        return hook ? hook->Lookup(name) : NULL;
    }
    for (t = 0; stage2Exports[t]; ++t) {
        const WK_EXPORT *x;
        for (x = stage2Exports[t]; x->Name; ++x) if (same(x->Name, name)) return x->Address;
    }
    for (e = kernelExports; e->Name; ++e) if (same(e->Name, name)) return e->Address;
    return NULL;
}

/* ------------------------------------------------------------- loader */

static void noteMissing(PVOID context, const char *module, const char *name)
{
    WK_LOAD_REPLY *r = context;
    ULONG used = 0, i;
    char line[96];
    ULONG n = 0;
    for (i = 0; module[i] && n < 40; ++i) line[n++] = module[i];
    line[n++] = '!';
    for (i = 0; name[i] && n < 92; ++i) line[n++] = name[i];
    line[n++] = '\n';
    while (used < sizeof(r->MissingNames) && r->MissingNames[used]) ++used;
    if (used + n + 1 < sizeof(r->MissingNames)) { copy(r->MissingNames + used, line, n); r->MissingNames[used + n] = 0; }
}

/* Map, relocate and link an image; each name not supplied is linked to a
 * stub and reported through note. *entry is the entry point. */
NTSTATUS WkLoaderMap(const UCHAR *file, ULONG size, PUCHAR *base, PULONG pageHandle, PULONG mappedSize,
    PVOID *entry, PULONG imports, PULONG missing,
    VOID (*note)(PVOID context, const char *module, const char *name), PVOID context)
{
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)file;
    const IMAGE_NT_HEADERS *nt;
    const IMAGE_SECTION_HEADER *section;
    PUCHAR image;
    ULONG imageSize, i;
    LONG delta;
    *imports = *missing = 0;
    if (size < sizeof(*dos) || dos->e_magic != IMAGE_DOS_SIGNATURE || (ULONG)dos->e_lfanew > size - sizeof(*nt))
        return STATUS_INVALID_IMAGE_FORMAT;
    nt = (const IMAGE_NT_HEADERS *)(file + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_I386 ||
        nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC) return STATUS_INVALID_IMAGE_FORMAT;
    imageSize = (nt->OptionalHeader.SizeOfImage + 4095) & ~4095UL;
    if (!imageSize || imageSize > 4 * 1024 * 1024 || nt->OptionalHeader.SizeOfHeaders > size) return STATUS_INVALID_IMAGE_FORMAT;
    image = WkGetSystemPages(imageSize / 4096, pageHandle);
    if (!image) return STATUS_INSUFFICIENT_RESOURCES;
    zero(image, imageSize);
    copy(image, file, nt->OptionalHeader.SizeOfHeaders);
    section = IMAGE_FIRST_SECTION(nt);
    for (i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++section) {
        ULONG raw = section->SizeOfRawData, virt = section->Misc.VirtualSize ? section->Misc.VirtualSize : raw;
        if (section->VirtualAddress + virt > imageSize) goto bad;
        if (raw > virt) raw = virt;
        if (raw && (section->PointerToRawData > size || raw > size - section->PointerToRawData)) goto bad;
        if (raw) copy(image + section->VirtualAddress, file + section->PointerToRawData, raw);
    }
    nt = (const IMAGE_NT_HEADERS *)(image + dos->e_lfanew);
    delta = (LONG)((ULONG_PTR)image - nt->OptionalHeader.ImageBase);
    if (delta) {
        const IMAGE_DATA_DIRECTORY *dir = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC];
        PUCHAR p = image + dir->VirtualAddress, end = p + dir->Size;
        if (!dir->Size && (nt->FileHeader.Characteristics & IMAGE_FILE_RELOCS_STRIPPED)) goto bad;
        if (dir->VirtualAddress + dir->Size > imageSize) goto bad;
        while (p + sizeof(IMAGE_BASE_RELOCATION) <= end) {
            PIMAGE_BASE_RELOCATION block = (PIMAGE_BASE_RELOCATION)p;
            PUSHORT entry = (PUSHORT)(block + 1);
            ULONG count;
            if (block->SizeOfBlock < sizeof(*block) || p + block->SizeOfBlock > end) goto bad;
            count = (block->SizeOfBlock - sizeof(*block)) / 2;
            for (i = 0; i < count; ++i) {
                ULONG type = entry[i] >> 12, offset = block->VirtualAddress + (entry[i] & 0xfff);
                if (type == IMAGE_REL_BASED_ABSOLUTE) continue;
                if (type != IMAGE_REL_BASED_HIGHLOW || offset + 4 > imageSize) goto bad;
                *(PLONG)(image + offset) += delta;
            }
            p += block->SizeOfBlock;
        }
    }
    {
        const IMAGE_DATA_DIRECTORY *dir = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
        PIMAGE_IMPORT_DESCRIPTOR d = (PIMAGE_IMPORT_DESCRIPTOR)(image + dir->VirtualAddress);
        if (dir->Size && dir->VirtualAddress + sizeof(*d) <= imageSize)
            for (; d->Name; ++d) {
                const char *module = (const char *)image + d->Name;
                PULONG names = (PULONG)(image + (d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk));
                PULONG slots = (PULONG)(image + d->FirstThunk);
                for (i = 0; names[i]; ++i) {
                    PVOID address;
                    ++*imports;
                    if (names[i] & 0x80000000UL) {
                        ++*missing;
                        note(context, module, "#ordinal");
                        slots[i] = (ULONG)(ULONG_PTR)notImplemented;
                        continue;
                    }
                    address = WkLoaderLookup(module, (const char *)image + names[i] + 2);
                    if (!address) {
                        ++*missing;
                        note(context, module, (const char *)image + names[i] + 2);
                        address = (PVOID)notImplemented;
                    }
                    slots[i] = (ULONG)(ULONG_PTR)address;
                }
            }
    }
    *mappedSize = imageSize;
    *entry = image + nt->OptionalHeader.AddressOfEntryPoint;
    *base = image;
    return STATUS_SUCCESS;
bad:
    WkReturnSystemPages(*pageHandle);
    return STATUS_INVALID_IMAGE_FORMAT;
}

static NTSTATUS NTAPI captureStatus(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device; (void)context;
    (void)irp;
    return STATUS_MORE_PROCESSING_REQUIRED;
}

/* One synchronous request to the top of the driver's first device stack. */
static NTSTATUS request(PDEVICE_OBJECT device, UCHAR major, ULONG code, PULONG buffer, ULONG *information)
{
    PDEVICE_OBJECT top = IoGetAttachedDevice(device);
    PIRP irp = IoAllocateIrp(top->StackSize, FALSE);
    PIO_STACK_LOCATION s;
    NTSTATUS status;
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    s = IoGetNextIrpStackLocation(irp);
    s->MajorFunction = major;
    if (major == IRP_MJ_DEVICE_CONTROL) {
        s->Parameters.DeviceIoControl.IoControlCode = code;
        s->Parameters.DeviceIoControl.InputBufferLength = sizeof(ULONG);
        s->Parameters.DeviceIoControl.OutputBufferLength = sizeof(ULONG);
        irp->Flags = IRP_BUFFERED_IO;
        irp->AssociatedIrp.SystemBuffer = buffer;
    }
    irp->IoStatus.Status = STATUS_NOT_SUPPORTED;
    IoSetCompletionRoutine(irp, captureStatus, NULL, TRUE, TRUE, TRUE);
    status = IoCallDriver(top, irp);
    /* The first stage has no waiting path for drivers that pend requests. */
    if (status != STATUS_PENDING) status = irp->IoStatus.Status;
    if (information) *information = (ULONG)irp->IoStatus.Information;
    IoFreeIrp(irp);
    return status;
}

typedef NTSTATUS (NTAPI *ENTRY)(PDRIVER_OBJECT, PUNICODE_STRING);

/* DIOCParams of a W32_DEVICEIOCONTROL call: the buffers are the caller's
 * linear addresses, valid in the current memory context. */
typedef struct {
    ULONG Internal1, VMHandle, Internal2, Code;
    PVOID In; ULONG InBytes; PVOID Out; ULONG OutBytes; PULONG Returned;
} DIOC_PARAMS;

int WkVxdLoad(DIOC_PARAMS *p)
{
    WK_LOAD_REQUEST *q = p->In;
    WK_LOAD_REPLY *r;
    PUCHAR image = NULL;
    ULONG handle = 0, i;
    struct { DRIVER_OBJECT Object; DRIVER_EXTENSION Extension; } *driver = NULL;
    if (!q || p->InBytes < sizeof(*q) || q->ImageBytes > p->InBytes - sizeof(*q) || !p->Out || p->OutBytes < sizeof(*r))
        return 0;
    r = WkResidentAllocate(sizeof(*r));
    if (!r) return 0;
    zero(r, sizeof(*r));
    r->EntryStatus = r->CreateStatus = r->ControlStatus = r->CloseStatus = STATUS_PENDING;
    {
        PVOID entry;
        r->Status = WkLoaderMap((const UCHAR *)(q + 1), q->ImageBytes, &image, &handle, &r->ImageSize,
            &entry, &r->Imports, &r->Missing, noteMissing, r);
    }
    {
        unsigned long where;
        int exceptions = WkSehScan((const UCHAR *)(q + 1), q->ImageBytes, &where);
        /* Reported with the missing names, so that only WK_LOAD_RUN runs it. */
        if (NT_SUCCESS(r->Status) && exceptions != WK_SEH_NONE) {
            ++r->Missing;
            noteMissing(r, "fs", "structured exceptions");
        }
    }
    debugText(NT_SUCCESS(r->Status) ? "WINWDM loader: image mapped\r\n" : "WINWDM loader: image rejected\r\n");
    if (NT_SUCCESS(r->Status) && (!r->Missing || (q->Flags & WK_LOAD_RUN))) {
        const IMAGE_NT_HEADERS *nt = (const IMAGE_NT_HEADERS *)(image + ((PIMAGE_DOS_HEADER)image)->e_lfanew);
        UNICODE_STRING path;
        driver = WkResidentAllocate(sizeof(*driver));
        if (!driver) r->Status = STATUS_INSUFFICIENT_RESOURCES;
        else {
            zero(driver, sizeof(*driver));
            driver->Object.Type = IO_TYPE_DRIVER;
            driver->Object.Size = sizeof(driver->Object);
            driver->Object.DriverStart = image;
            driver->Object.DriverSize = r->ImageSize;
            driver->Object.DriverExtension = &driver->Extension;
            driver->Extension.DriverObject = &driver->Object;
            RtlInitUnicodeString(&path, L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\WinWdmLoad");
            r->EntryStatus = ((ENTRY)(image + nt->OptionalHeader.AddressOfEntryPoint))(&driver->Object, &path);
            debugText(NT_SUCCESS(r->EntryStatus) ? "WINWDM loader: DriverEntry succeeded\r\n" : "WINWDM loader: DriverEntry failed\r\n");
        }
    }
    if (driver && NT_SUCCESS(r->EntryStatus)) {
        PDEVICE_OBJECT d;
        for (d = driver->Object.DeviceObject; d; d = d->NextDevice) ++r->Devices;
        d = driver->Object.DeviceObject;
        if (d) {
            ULONG buffer = q->Input, info = 0;
            d->Flags &= ~DO_DEVICE_INITIALIZING;
            r->CreateStatus = request(d, IRP_MJ_CREATE, 0, NULL, NULL);
            r->ControlStatus = request(d, IRP_MJ_DEVICE_CONTROL, q->Code, &buffer, &info);
            r->Reply = buffer;
            r->ReplyBytes = info;
            r->CloseStatus = request(d, IRP_MJ_CLOSE, 0, NULL, NULL);
        }
        if (driver->Object.DriverUnload) {
            driver->Object.DriverUnload(&driver->Object);
            r->Unloaded = 1;
        }
    }
    /* A driver that kept devices cannot have its image freed. */
    if (image && (!driver || !driver->Object.DeviceObject)) {
        WkReturnSystemPages(handle);
        if (driver) WkResidentFree(driver);
    }
    for (i = 0; i < sizeof(*r); ++i) ((PUCHAR)p->Out)[i] = ((PUCHAR)r)[i];
    if (p->Returned) *p->Returned = sizeof(*r);
    WkResidentFree(r);
    return 1;
}
