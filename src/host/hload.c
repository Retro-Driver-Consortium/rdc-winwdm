/* PE image loader for kernel-mode drivers that NT's own loader rejects or
 * cannot link (NT 3.1 rejects 32-byte section alignment; NT 3.1 - 4.0 lack
 * many WDM imports). The image is mapped into non-paged pool, relocated and
 * linked against the loaded system modules and the host's export tables. */
#ifndef WH_LINK_HOST_TEST
#include "host.h"
#endif
#include "../kernel/wdxpdata.h"

/* PE section flags (older DDK headers omit them). */
#ifndef IMAGE_SCN_MEM_DISCARDABLE
#define IMAGE_SCN_MEM_DISCARDABLE 0x02000000UL
#endif
#ifndef IMAGE_SCN_MEM_EXECUTE
#define IMAGE_SCN_MEM_EXECUTE 0x20000000UL
#endif
#ifndef IMAGE_SCN_MEM_READ
#define IMAGE_SCN_MEM_READ 0x40000000UL
#endif

static int sameDataImport(const char *a, const char *b)
{
    return !WhStrICmp(a, b);
}

#include "hmodules.h"
#include "htree.h"
#include "hpure.h"
#ifndef WH_LINK_HOST_TEST
#include "../include/wkvercap.h"
#include "../include/wk_boot.h"

NTKERNELAPI BOOLEAN NTAPI MmIsAddressValid(PVOID address);
#ifndef IMAGE_REL_BASED_ABSOLUTE
#define IMAGE_REL_BASED_ABSOLUTE 0
#define IMAGE_REL_BASED_HIGH 1
#define IMAGE_REL_BASED_LOW 2
#define IMAGE_REL_BASED_HIGHLOW 3
#define IMAGE_REL_BASED_HIGHADJ 4
#endif

static WH_MODULE *WhModules;

typedef struct {
    LIST_ENTRY InLoadOrderLinks;
    LIST_ENTRY InMemoryOrderLinks;
    LIST_ENTRY InInitializationOrderLinks;
    PVOID DllBase;
    PVOID EntryPoint;
    ULONG SizeOfImage;
    UNICODE_STRING FullDllName;
    UNICODE_STRING BaseDllName;
} WH_LDR_ENTRY;

static BOOLEAN readable(const VOID *p, ULONG bytes)
{
    ULONG_PTR a = (ULONG_PTR)p, end = a + bytes;
    if ((ULONG_PTR)p < 0x80000000UL || end < a) return FALSE;
    for (a &= ~(ULONG_PTR)(PAGE_SIZE - 1); a < end; a += PAGE_SIZE)
        if (!MmIsAddressValid((PVOID)a)) return FALSE;
    return TRUE;
}

static PIMAGE_NT_HEADERS headers(PUCHAR base)
{
    PIMAGE_DOS_HEADER dos = (PIMAGE_DOS_HEADER)base;
    PIMAGE_NT_HEADERS nt;
    if (!readable(base, sizeof(*dos)) || dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew > 0x1000) return NULL;
    nt = (PIMAGE_NT_HEADERS)(base + dos->e_lfanew);
    if (!readable(nt, sizeof(*nt)) || nt->Signature != IMAGE_NT_SIGNATURE) return NULL;
    return nt;
}

static void baseName(char *out, PCWSTR name, ULONG chars)
{
    ULONG i, n = 0;
    for (i = 0; i < chars && n + 1 < WH_MAX_NAME; ++i) {
        WCHAR c = name[i];
        if (c == L'\\' || c == L'/' || c == L':') { n = 0; continue; }
        out[n++] = (char)(c >= 'A' && c <= 'Z' ? c + 32 : c);
    }
    out[n] = 0;
}

static unsigned linkLevel = WH_LEVEL_HOST, linkWhy, linkNotes;

static WH_MODULE *addModule(const char *name, PUCHAR base, ULONG size, BOOLEAN hosted,
    BOOLEAN loading)
{
    WH_MODULE *m = WhAlloc(NonPagedPool, sizeof(*m)), **tail = &WhModules;
    KIRQL old;
    if (!m) return NULL;
    WhCopy(m->Name, name, WhStrLen(name) + 1);
    m->Base = base;
    m->Size = size;
    m->Hosted = hosted;
    m->Loading = loading;
    if (hosted) {
        m->Allocation = base;
        m->Level = (USHORT)linkLevel;
        m->Why = (UCHAR)linkWhy;
        m->Notes = (UCHAR)linkNotes;
    }
    KeAcquireSpinLock(&WhGlobalLock, &old);
    while (*tail) tail = &(*tail)->Next;
    *tail = m;
    KeReleaseSpinLock(&WhGlobalLock, old);
    return m;
}

static WH_MODULE *findModule(const char *name)
{
    WH_MODULE *m;
    for (m = WhModules; m; m = m->Next) if (!WhStrICmp(m->Name, name)) return m;
    return NULL;
}

/* A consumer can retain an export or a forwarded address indefinitely.
 * Looking up a hosted provider pins it before handing out its descriptor. */
WH_MODULE *WhFindModule(const char *name)
{
    KIRQL old;
    WH_MODULE *m;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    m = findModule(name);
    if (m && (m->Retiring || m->Loading)) m = NULL;
    if (m && m->Hosted) m->Pinned = TRUE;
    KeReleaseSpinLock(&WhGlobalLock, old);
    return m;
}

static void unlinkModule(WH_MODULE *module)
{
    WH_MODULE **p;
    KIRQL old;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    for (p = &WhModules; *p; p = &(*p)->Next)
        if (*p == module) { *p = module->Next; break; }
    KeReleaseSpinLock(&WhGlobalLock, old);
}

void WhRetireModule(WH_MODULE *module)
{
    unlinkModule(module);
    WhFree(module->Allocation);
    WhFree(module);
}

/* What the loader put in the import slots of a kernel and a HAL routine: an
 * address inside each image. MSVC reads the slot for the address of a routine
 * the DDK declares dllimport, as these two are. */
#if defined(_MSC_VER)
#define importedKernel ((PVOID)IoCreateDevice)
#define importedHal ((PVOID)HalGetBusData)
#else
extern PVOID importedKernel __asm__("__imp__IoCreateDevice@28");
extern PVOID importedHal __asm__("__imp__HalGetBusData@20");
#endif

/* The pages between a resident routine and the header of the same
 * non-paged image are present, so they are read directly; MmIsAddressValid
 * on the HAL's pages crashed NT 3.1 (STOP 0x0A) while the system started. */
static int readResident(void *context, unsigned long address, void *out, unsigned long bytes)
{
    (void)context;
    WhCopy(out, (PVOID)(ULONG_PTR)address, bytes);
    return 1;
}

/* NT 3.1, and any start with no record of its own: walks down from a
 * routine of the module to its image header (WhScanImage). */
static void scanModule(const char *name, PVOID routine)
{
    ULONG size = 0;
    unsigned long base = WhScanImage((unsigned long)(ULONG_PTR)routine, readResident, NULL, &size);
    if (!base) { WhLog("host: %s not found by address scan from %p\n", name, routine); return; }
    addModule(name, (PUCHAR)(ULONG_PTR)base, size, FALSE, FALSE);
    WhLog("host: %s found at %p by address scan\n", name, (PVOID)(ULONG_PTR)base);
}

/* The loaded module list of NT 3.5 - 4.0 starts with the kernel and the HAL. */
static void walkLoaderList(void *context, void *record)
{
    WH_LDR_ENTRY *own = record, *e;
    LIST_ENTRY *link;
    ULONG guard = 0;
    (void)context;
    for (link = own->InLoadOrderLinks.Flink; link && link != &own->InLoadOrderLinks && guard < 512; link = link->Flink, ++guard) {
        char name[WH_MAX_NAME];
        if (!readable(link, sizeof(*link))) break;
        e = CONTAINING_RECORD(link, WH_LDR_ENTRY, InLoadOrderLinks);
        if (!readable(e, sizeof(*e)) || !e->DllBase || !e->BaseDllName.Buffer ||
            !readable(e->BaseDllName.Buffer, e->BaseDllName.Length) || !headers(e->DllBase)) continue;
        baseName(name, e->BaseDllName.Buffer, e->BaseDllName.Length / 2u);
        if (!WhStrICmp(name, "ntkrnlmp.exe") || !WhStrICmp(name, "ntkrnlpa.exe") || !WhStrICmp(name, "ntkrpamp.exe"))
            WhCopy(name, "ntoskrnl.exe", 13);
        if (!WhStrICmp(name, "halmps.dll") || !WhStrICmp(name, "halapic.dll") || !WhStrICmp(name, "halaacpi.dll"))
            WhCopy(name, "hal.dll", 8);
        if (!WhFindModule(name)) addModule(name, e->DllBase, e->SizeOfImage, FALSE, FALSE);
    }
}

static int recordReadable(void *context, void *record)
{
    (void)context;
    return readable(record, sizeof(WH_LDR_ENTRY));
}

static int systemModuleFound(void *context, int hal)
{
    (void)context;
    return WhFindModule(hal ? "hal.dll" : "ntoskrnl.exe") != NULL;
}

/* NT 3.1 keeps a different record behind DriverSection, and a boot start
 * has none yet: the kernel and the HAL from routines this image imports
 * from them. */
static void scanSystemModule(void *context, int hal)
{
    (void)context;
    if (hal) scanModule("hal.dll", (PVOID)importedHal);
    else scanModule("ntoskrnl.exe", (PVOID)importedKernel);
}

NTSTATUS WhFindSystemModules(PDRIVER_OBJECT self)
{
    static const WH_SYSTEM_MODULES_OPS ops = { NULL, recordReadable, walkLoaderList, systemModuleFound, scanSystemModule };
    unsigned how = WhSystemModules(&ops, self->DriverSection);
    if (how & WH_MODS_NO_RECORD)
        WhLog("host: system modules: no loader record of its own (DriverSection %p, DriverStart %p)%s%s\n",
              self->DriverSection, self->DriverStart, how & WH_MODS_SCAN_KERNEL ? ", the kernel by address scan" : "",
              how & WH_MODS_SCAN_HAL ? ", the HAL by address scan" : "");
    else
        WhLog("host: system modules: the loader's list%s%s\n", how & WH_MODS_SCAN_KERNEL ? ", the kernel by address scan" : "",
              how & WH_MODS_SCAN_HAL ? ", the HAL by address scan" : "");
    if (how & WH_MODS_INCOMPLETE) {
        WhLog("host: kernel module list incomplete\n");
        return STATUS_NOT_FOUND;
    }
    {
        PIMAGE_NT_HEADERS nt = headers(WhFindModule("ntoskrnl.exe")->Base);
        WhNtVersion = (nt->OptionalHeader.MajorOperatingSystemVersion << 8) | nt->OptionalHeader.MinorOperatingSystemVersion;
        if (WhNtVersion < 0x0300 || WhNtVersion == 0x030a) WhNtVersion = 0x0310;   /* NT 3.1 marks its kernel 1.0 */
        if (WhNtVersion == 0x0332) WhNtVersion = 0x0350;
        if (WhNtVersion == 0x0333) WhNtVersion = 0x0351;
        {
            /* The image header does not tell NT 3.5 from 3.1: both kernels
             * mark themselves 1.0 (read from the systems' own NTOSKRNL.EXE).
             * The build number NT 3.51 and 4.0 export tells those (1057,
             * 1381); of the two without it, NT 3.5 exports KeTickCount and
             * NT 3.1 does not. */
            WH_MODULE *kernel = WhFindModule("ntoskrnl.exe");
            PULONG build = WhModuleExport(kernel, "NtBuildNumber", 0, FALSE);
            ULONG number = build ? *build & 0x3fff : 0;
            if (!build) WhLog("host: the kernel's NtBuildNumber not found\n");
            if (number >= 1381) WhNtVersion = 0x0400;
            else if (number >= 1057) WhNtVersion = 0x0351;
            else if (number) WhNtVersion = 0x0350;
            else WhNtVersion = WhModuleExport(kernel, "KeTickCount", 0, FALSE) ? 0x0350 : 0x0310;
        }
        WhLog("host: kernel %x.%02x at %p, HAL at %p\n", WhNtVersion >> 8, WhNtVersion & 0xff,
              WhFindModule("ntoskrnl.exe")->Base, WhFindModule("hal.dll")->Base);
    }
    return STATUS_SUCCESS;
}

/* A system module's bytes that MmIsAddressValid calls not valid but that a
 * read at PASSIVE_LEVEL brings in: inside the image and in a section that is
 * not discardable. At a boot start NT 3.51's kernel export directory read
 * as not valid, so that NtBuildNumber and KeTickCount were not found and the
 * host took the system for 3.1; it starts on a page it shares with the
 * pageable PAGEKD and PAGEPO sections (the likely cause, inferred). */
static BOOLEAN residentOnTouch(WH_MODULE *module, ULONG rva, ULONG bytes)
{
    PIMAGE_NT_HEADERS nt;
    PIMAGE_SECTION_HEADER section;
    WH_SECTION_SPAN spans[32];
    char name[9];
    ULONG i, count;
    int found;
    if (module->Hosted || KeGetCurrentIrql() != PASSIVE_LEVEL) return FALSE;
    nt = headers(module->Base);
    if (!nt) return FALSE;
    section = IMAGE_FIRST_SECTION(nt);
    count = nt->FileHeader.NumberOfSections < 32 ? nt->FileHeader.NumberOfSections : 32;
    if (!readable(section, count * sizeof(*section))) return FALSE;
    for (i = 0; i < count; ++i) {
        spans[i].Address = section[i].VirtualAddress;
        spans[i].Size = section[i].Misc.VirtualSize ? section[i].Misc.VirtualSize : section[i].SizeOfRawData;
        spans[i].Characteristics = section[i].Characteristics;
    }
    found = WhTouchSection(module->Hosted, KeGetCurrentIrql() == PASSIVE_LEVEL, rva, bytes, module->Size, spans, count);
    if (found < 0) return FALSE;
    WhCopy(name, section[found].Name, 8);
    name[8] = 0;
    WhLog("host: %s: %x not valid, read in its section %s\n", module->Name, rva, name);
    return TRUE;
}

/* follow: whether an export that is a forwarder is followed. A lookup that
 * a forwarder into a usbd.sys file makes does not follow a second one, so
 * that no chain of forwarders through that file recurses (design record
 * 0024, section 3.1). */
static PVOID moduleExport(WH_MODULE *module, const char *name, USHORT ordinal, BOOLEAN byOrdinal, BOOLEAN follow)
{
    PIMAGE_NT_HEADERS nt = headers(module->Base);
    PIMAGE_DATA_DIRECTORY dir;
    PIMAGE_EXPORT_DIRECTORY exp;
    PULONG functions, names;
    PUSHORT ordinals;
    ULONG index = (ULONG)-1, rva;
    LONG low, high;
    if (!nt) return NULL;
    dir = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    if (!dir->VirtualAddress || !dir->Size) return NULL;
    exp = (PIMAGE_EXPORT_DIRECTORY)(module->Base + dir->VirtualAddress);
    if (!readable(exp, sizeof(*exp)) && !residentOnTouch(module, dir->VirtualAddress, sizeof(*exp))) return NULL;
    functions = (PULONG)(module->Base + exp->AddressOfFunctions);
    names = (PULONG)(module->Base + exp->AddressOfNames);
    ordinals = (PUSHORT)(module->Base + exp->AddressOfNameOrdinals);
    if (byOrdinal) {
        index = ordinal - exp->Base;
    } else {
        low = 0;
        high = (LONG)exp->NumberOfNames - 1;
        while (low <= high) {
            LONG mid = (low + high) / 2;
            const char *candidate = (const char *)(module->Base + names[mid]);
            const char *a = name, *b = candidate;
            int cmp;
            while (*a && *a == *b) ++a, ++b;
            cmp = (UCHAR)*a - (UCHAR)*b;
            if (!cmp) { index = ordinals[mid]; break; }
            if (cmp < 0) high = mid - 1; else low = mid + 1;
        }
        if (index == (ULONG)-1) {             /* unsorted tables of hand-made images */
            ULONG i;
            for (i = 0; i < exp->NumberOfNames; ++i) {
                const char *candidate = (const char *)(module->Base + names[i]);
                const char *a = name, *b = candidate;
                while (*a && *a == *b) ++a, ++b;
                if (!*a && !*b) { index = ordinals[i]; break; }
            }
        }
    }
    if (index >= exp->NumberOfFunctions) return NULL;
    rva = functions[index];
    if (!rva) return NULL;
    if (rva >= dir->VirtualAddress && rva < dir->VirtualAddress + dir->Size) {
        char dll[WH_MAX_NAME];
        const char *forward = (const char *)(module->Base + rva), *dot = forward;
        ULONG n;
        if (!follow) return NULL;
        while (*dot && *dot != '.') ++dot;
        n = (ULONG)(dot - forward);
        if (!*dot || n + 5 > sizeof(dll)) return NULL;
        WhCopy(dll, forward, n);
        WhCopy(dll + n, ".sys", 5);
        if (!WhStrICmp(dll, "ntoskrnl.sys")) WhCopy(dll, "ntoskrnl.exe", 13);
        if (!WhStrICmp(dll, "hal.sys")) WhCopy(dll, "hal.dll", 8);
        /* Into usbd.sys where a file of it is used: that file's export alone,
         * never the host's table, so that a file is never mixed with it. */
        if (WhDepFileFirst(dll) && !WhHookedModule(dll)) {
            WH_MODULE *file = WhFindModule(dll);
            if (file) return moduleExport(file, dot + 1, 0, FALSE, FALSE);
        }
        return WhResolveImport(dll, dot + 1);
    }
    return module->Base + rva;
}

PVOID WhModuleExport(WH_MODULE *module, const char *name, USHORT ordinal, BOOLEAN byOrdinal)
{
    return moduleExport(module, name, ordinal, byOrdinal, TRUE);
}

/* Find the native cell in readable, non-executable image data. Verify
 * its full extent and never accept an export forwarder or a code address. */
static PVOID moduleData(WH_MODULE *module, const char *name, ULONG bytes)
{
    PIMAGE_NT_HEADERS nt;
    PIMAGE_SECTION_HEADER section;
    PVOID address;
    ULONG rva, i;
    if (!module) return NULL;
    nt = headers(module->Base);
    if (!nt) return NULL;
    address = moduleExport(module, name, 0, FALSE, FALSE);
    if (!address) return NULL;
    rva = (ULONG)((PUCHAR)address - module->Base);
    if ((rva & (bytes - 1)) || rva >= module->Size || bytes > module->Size - rva)
        return NULL;
    section = IMAGE_FIRST_SECTION(nt);
    if (!readable(section, nt->FileHeader.NumberOfSections * sizeof(*section))) return NULL;
    for (i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++section) {
        ULONG size = section->Misc.VirtualSize ? section->Misc.VirtualSize : section->SizeOfRawData;
        ULONG offset = rva - section->VirtualAddress;
        ULONG flags = section->Characteristics;
        if (offset < size && bytes <= size - offset && (flags & IMAGE_SCN_MEM_READ) &&
            !(flags & (IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_DISCARDABLE)) &&
            (readable(address, bytes) || residentOnTouch(module, rva, bytes)))
            return address;
    }
    return NULL;
}

PVOID WhSystemData(const char *name, ULONG bytes)
{
    PVOID address = moduleData(WhFindModule("ntoskrnl.exe"), name, bytes);
    return address ? address : moduleData(WhFindModule("hal.dll"), name, bytes);
}

PVOID WhSystemRoutine(const char *name)
{
    WH_MODULE *m = WhFindModule("ntoskrnl.exe");
    PVOID p = m ? WhModuleExport(m, name, 0, FALSE) : NULL;
    if (!p && (m = WhFindModule("hal.dll"))) p = WhModuleExport(m, name, 0, FALSE);
    return p;
}

static void reportBootProviderOpen(NTSTATUS fileStatus, NTSTATUS providerStatus)
{
    static BOOLEAN warned;
    KIRQL old;
    BOOLEAN say;
    switch (WhBootProviderOpenFailure((ULONG)fileStatus, (ULONG)providerStatus)) {
    case WH_BOOT_PROVIDER_ERROR:
        WhLog("host: boot image provider open failed (%x)\n", providerStatus);
        break;
    case WH_BOOT_PROVIDER_NEEDED:
        KeAcquireSpinLock(&WhGlobalLock, &old);
        say = !warned;
        warned = TRUE;
        KeReleaseSpinLock(&WhGlobalLock, old);
        if (say)
            WhLog("host: WDMHOST boot start needs a boot image provider when the hosted image path is unavailable. "
                  "Use Start=1 or supply a provider. Later load requests are honoured.\n");
        break;
    }
}

/* A file that does not open, asked of a boot provider by its base name
 * (design record 0035, section 2): a driver that holds whole image files in
 * memory for a start at which no file opens. PASSIVE_LEVEL, no lock held.
 * STATUS_SUCCESS with a pool copy of the bytes, as a file's are read; else
 * a failure, which the caller replaces with the file's own. */
static NTSTATUS bootImage(PCUNICODE_STRING path, PVOID *data, ULONG *size,
    NTSTATUS openStatus)
{
    UNICODE_STRING name;
    PFILE_OBJECT fileObject;
    PDEVICE_OBJECT provider;
    WK_BOOT_IMAGE request;
    KEVENT done;
    IO_STATUS_BLOCK io;
    PIRP irp;
    NTSTATUS status;
    PVOID buffer;
    if (!path || !path->Buffer || !WhBootName((const unsigned short *)path->Buffer, path->Length / 2u, request.Name, WK_BOOT_NAME_CHARS))
        return STATUS_OBJECT_NAME_INVALID;
    request.Base = NULL;
    request.Size = 0;
    RtlInitUnicodeString(&name, WK_BOOT_PROVIDER_NAME);
    status = IoGetDeviceObjectPointer(&name, FILE_READ_ATTRIBUTES, &fileObject, &provider);
    if (!NT_SUCCESS(status)) {
        reportBootProviderOpen(openStatus, status);
        return status;
    }
    KeInitializeEvent(&done, NotificationEvent, FALSE);
    irp = IoBuildDeviceIoControlRequest(WK_BOOT_IOCTL_IMAGE, provider, &request, sizeof(request), NULL, 0, TRUE, &done, &io);
    if (!irp) status = STATUS_INSUFFICIENT_RESOURCES;
    else {
        status = IoCallDriver(provider, irp);
        if (status == STATUS_PENDING) {
            KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
            status = io.Status;
        }
    }
    ObDereferenceObject(fileObject);
    if (!NT_SUCCESS(status)) return status;
    if (!request.Base || !request.Size || request.Size > 64 * 1024 * 1024) return STATUS_INVALID_IMAGE_FORMAT;
    buffer = WhAlloc(PagedPool, request.Size);
    if (!buffer) return STATUS_INSUFFICIENT_RESOURCES;
    WhCopy(buffer, request.Base, request.Size);
    *data = buffer;
    *size = request.Size;
    WhLog("host: %s from the boot provider (%u bytes)\n", request.Name, request.Size);
    return STATUS_SUCCESS;
}

NTSTATUS WhReadFile(PCUNICODE_STRING path, PVOID *data, ULONG *size)
{
    OBJECT_ATTRIBUTES attributes;
    IO_STATUS_BLOCK io;
    FILE_STANDARD_INFORMATION info;
    HANDLE file;
    NTSTATUS status;
    PVOID buffer;
    *data = NULL;
    InitializeObjectAttributes(&attributes, (PUNICODE_STRING)path, OBJ_CASE_INSENSITIVE, NULL, NULL);
    status = ZwCreateFile(&file, GENERIC_READ | SYNCHRONIZE, &attributes, &io, NULL, FILE_ATTRIBUTE_NORMAL,
                          FILE_SHARE_READ, FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE, NULL, 0);
    /* Only where the file does not open: a system with files and no
     * provider reads as before. */
    if (!NT_SUCCESS(status)) return NT_SUCCESS(bootImage(path, data, size, status)) ? STATUS_SUCCESS : status;
    status = ZwQueryInformationFile(file, &io, &info, sizeof(info), FileStandardInformation);
    if (NT_SUCCESS(status) && (info.EndOfFile.HighPart || info.EndOfFile.LowPart > 64 * 1024 * 1024))
        status = STATUS_FILE_TOO_LARGE;
    if (NT_SUCCESS(status)) {
        buffer = WhAlloc(PagedPool, info.EndOfFile.LowPart);
        if (!buffer) status = STATUS_INSUFFICIENT_RESOURCES;
        else {
            LARGE_INTEGER offset;
            offset.QuadPart = 0;
            status = ZwReadFile(file, NULL, NULL, NULL, &io, buffer, info.EndOfFile.LowPart, &offset, NULL);
            if (NT_SUCCESS(status) && io.Information != info.EndOfFile.LowPart) status = STATUS_END_OF_FILE;
            if (NT_SUCCESS(status)) { *data = buffer; *size = info.EndOfFile.LowPart; }
            else WhFree(buffer);
        }
    }
    ZwClose(file);
    return status;
}

static NTSTATUS relocate(PUCHAR base, PIMAGE_NT_HEADERS nt, ULONG imageSize)
{
    PIMAGE_DATA_DIRECTORY dir = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC];
    LONG delta = (LONG)((ULONG_PTR)base - nt->OptionalHeader.ImageBase);
    PUCHAR p, end;
    if (!delta) return STATUS_SUCCESS;
    if (!dir->VirtualAddress || !dir->Size) {
        if (nt->FileHeader.Characteristics & IMAGE_FILE_RELOCS_STRIPPED) return STATUS_ILLEGAL_DLL_RELOCATION;
        return STATUS_SUCCESS;
    }
    if (dir->VirtualAddress + dir->Size > imageSize) return STATUS_INVALID_IMAGE_FORMAT;
    p = base + dir->VirtualAddress;
    end = p + dir->Size;
    while (p + sizeof(IMAGE_BASE_RELOCATION) <= end) {
        PIMAGE_BASE_RELOCATION block = (PIMAGE_BASE_RELOCATION)p;
        ULONG count, i;
        PUSHORT entry = (PUSHORT)(block + 1);
        if (block->SizeOfBlock < sizeof(*block) || p + block->SizeOfBlock > end) break;
        count = (block->SizeOfBlock - sizeof(*block)) / 2;
        for (i = 0; i < count; ++i) {
            ULONG type = entry[i] >> 12, offset = block->VirtualAddress + (entry[i] & 0xfff);
            PUCHAR at = base + offset;
            if (type == IMAGE_REL_BASED_ABSOLUTE) continue;
            if (offset + 4 > imageSize) return STATUS_INVALID_IMAGE_FORMAT;
            switch (type) {
            case IMAGE_REL_BASED_HIGHLOW: *(PULONG)at += (ULONG)delta; break;
            case IMAGE_REL_BASED_HIGH: *(PUSHORT)at = (USHORT)((((ULONG)*(PUSHORT)at << 16) + (ULONG)delta) >> 16); break;
            case IMAGE_REL_BASED_LOW: *(PUSHORT)at = (USHORT)(*(PUSHORT)at + delta); break;
            case IMAGE_REL_BASED_HIGHADJ:
                if (i + 1 < count) {
                    LONG v = (*(PUSHORT)at << 16) + (SHORT)entry[++i];
                    *(PUSHORT)at = (USHORT)((v + delta + 0x8000) >> 16);
                }
                break;
            default:
                WhLog("host: relocation type %u not supported\n", type);
                return STATUS_INVALID_IMAGE_FORMAT;
            }
        }
        p += block->SizeOfBlock;
    }
    return STATUS_SUCCESS;
}

/* ------------------------------------------------- the level an image is told */

/* Design record 0006, sections 3 and 9 (wording approval: roadmap question 566): WdmLevel in
 * a driver's entry under Drivers, and in the host's key for the system; the
 * mark LevelsPending and IgnoreLevels in the host's key. Set by
 * WhLevelForImage, read when the image is linked, as WhPortQuirks is. */
/* WdmMaxLevel, the maximum reported level (record 0006, section 13): its value,
 * and the level the host reports with it in force (WH_LEVEL_HOST without one).
 * It is a level setting like the others: ignored when they are. */
static WH_LEVEL_VALUE capValue;
static unsigned capLevel = WH_LEVEL_HOST;
static unsigned implementedLevel = WH_LEVEL_HOST;
BOOLEAN WhApproximate;
static BOOLEAN approximateRequested;
static WH_LEVEL_VALUE systemValue;
static BOOLEAN levelsIgnored, levelsMarkFound, levelsMarked, levelsMarkTried;
/* A mark found at the host's start: the levels stay ignored for every later
 * load of that system start too (a boot provider's request, design record
 * 0035, section 3), whose WhLevelBegin no longer finds the mark. */
static BOOLEAN levelsFoundAtStart;
/* A mark that could not be written and flushed: no later load of that
 * system start is told a level of its own either. */
static BOOLEAN levelsNoMark;
/* WdmApproximate as the first loading cycle read it. */
static BOOLEAN approximateTaken;
static HANDLE levelsKey;               /* the host's key, between Begin and End */

static WH_LEVEL_VALUE readNamed(HANDLE key, PCWSTR name)
{
    WH_LEVEL_VALUE v;
    ULONG type, value = 0, bytes = 4;
    v.Have = key && NT_SUCCESS(WhQueryValue(key, name, &type, &value, &bytes)) && type == REG_DWORD;
    v.Value = value;
    return v;
}

static WH_LEVEL_VALUE readLevel(HANDLE key) { return readNamed(key, L"WdmLevel"); }

/* WdmMaxLevel: missing is none; one that is not a REG_DWORD of four bytes is there and is
 * no level, so that it is ignored and logged, not read as absent or as a short number. */
static WH_LEVEL_VALUE readCap(HANDLE key)
{
    ULONG type = 0, value = 0, bytes = 4;
    NTSTATUS s;
    WH_LEVEL_VALUE none = { 0, 0 };
    if (!key) return none;
    s = WhQueryValue(key, L"WdmMaxLevel", &type, &value, &bytes);
    if (s == STATUS_OBJECT_NAME_NOT_FOUND) return none;
    return WhLevelValueOf(1, NT_SUCCESS(s) ? type : 0, NT_SUCCESS(s) ? bytes : 0, value);
}

static int writeOptInMark(void *context)
{
    ULONG one = 1;
    return NT_SUCCESS(WhSetValue((HANDLE)context, L"LevelsPending", REG_DWORD, &one, 4));
}
static int flushOptInMark(void *context) { return NT_SUCCESS(ZwFlushKey((HANDLE)context)); }

void WhLevelBegin(HANDLE hostKey)
{
    WH_LEVEL_VALUE none = { 0, 0 };
    ULONG type, value = 0, bytes = 4;
    unsigned why, notes, capNotes, optionNotes;
    NTSTATUS optionStatus;
    int requested;
    WH_LEVEL_MARK_OPS markOps;
    levelsKey = hostKey;
    systemValue = readLevel(hostKey);
    levelsIgnored = NT_SUCCESS(WhQueryValue(hostKey, L"IgnoreLevels", &type, &value, &bytes)) && value == 1;
    bytes = 4;
    levelsMarkFound = NT_SUCCESS(WhQueryValue(hostKey, L"LevelsPending", &type, &value, &bytes)) || levelsFoundAtStart;
    levelsFoundAtStart = levelsMarkFound;
    if (levelsMarkFound) WhLog("host: Level settings were ignored: the last start did not finish.\n");
    else if (levelsIgnored) WhLog("host: level settings ignored (IgnoreLevels)\n");
    levelsIgnored = levelsIgnored || levelsMarkFound || levelsNoMark;
    levelsMarked = levelsMarkTried = FALSE;
    /* The setting is read once, at the host's first loading cycle: a later
     * cycle of the same system start (a boot provider's request, record
     * 0035) keeps that answer, so that a change takes effect at the next
     * start, as the user documents say. */
    if (!approximateTaken) {
        bytes = 4; type = 0; value = 0;
        optionStatus = WhQueryValue(hostKey, L"WdmApproximate", &type, &value, &bytes);
        requested = WkVerCapOptIn(optionStatus != STATUS_OBJECT_NAME_NOT_FOUND,
            NT_SUCCESS(optionStatus) ? type : 0, NT_SUCCESS(optionStatus) ? bytes : 0, value, &optionNotes);
        approximateRequested = (BOOLEAN)requested;
        approximateTaken = TRUE;
        if (optionNotes) WhLog("host: WdmApproximate not understood, ignored\n");
    }
    requested = approximateRequested;
    /* Every opt-in start needs a mark, including uncapped and capped starts.
     * Nothing is published to the resolver until both operations succeed. */
    if (requested && !levelsIgnored && WhLevelNeedsMark(requested, WH_LEVEL_HOST, WH_LEVEL_HOST)) {
        levelsMarkTried = TRUE;
        markOps.Context = hostKey;
        markOps.Write = writeOptInMark;
        markOps.Flush = flushOptInMark;
        levelsMarked = (BOOLEAN)WhLevelStartOptIn(requested, levelsIgnored, &markOps);
        if (!levelsMarked) {
            levelsIgnored = TRUE;
            WhLog("host: LevelsPending write or flush failed; WdmApproximate ignored for this start\n");
        }
    }
    WhApproximate = (BOOLEAN)WhLevelOptIn(requested, levelsIgnored, levelsMarked, levelsMarked);
    implementedLevel = WhLevelImplemented(WhApproximate);
    capValue = readCap(hostKey);
    WhSystemLevel = WhLevelChooseCapped(none, systemValue, implementedLevel, capValue, levelsIgnored, &why, &notes, &capNotes);
    capLevel = (capNotes & WKVC_NOTE_LOWERED) ? (unsigned)capValue.Value : implementedLevel;
    if (capValue.Have && levelsIgnored) WhLog("host: WdmMaxLevel ignored for this start\n");
    if (capNotes & WKVC_NOTE_NOT_UNDERSTOOD) WhLog("host: WdmMaxLevel %x not understood, ignored\n", capValue.Value);
    if (capNotes & WKVC_NOTE_ABOVE)
        WhLog("host: WdmMaxLevel %s is above the level this host implements (%s), ignored\n",
              WkVerCapName(WKVC_WDM, capValue.Value), WkVerCapName(WKVC_WDM, implementedLevel));
    if (capNotes & WKVC_NOTE_LOWERED) WhLog("host: maximum reported WDM level %s (WdmMaxLevel)\n", WkVerCapName(WKVC_WDM, capLevel));
    if (notes & WH_NOTE_SYSTEM_NOT_UNDERSTOOD) WhLog("host: system-wide WdmLevel %x not understood, automatic\n", systemValue.Value);
    if (notes & WH_NOTE_SYSTEM_10) WhLog("host: system-wide WdmLevel 1.0 not honoured on NT, automatic\n");
    if (notes & WH_NOTE_NOT_RAISED)
        WhLog("host: system-wide WdmLevel %x above %s, not raised\n", systemValue.Value,
              capLevel < implementedLevel ? "the maximum reported level" : "the host's level");
    if (why == WH_WHY_SYSTEM) WhLog("host: system-wide WDM level %x\n", WhSystemLevel);
}

/* entry: the image's own key, or NULL to open Drivers\<name>. */
void WhLevelForImage(HANDLE entry, PCWSTR name)
{
    HANDLE own = entry;
    WH_LEVEL_VALUE value;
    if (!own && levelsKey) {
        HANDLE drivers;
        if (NT_SUCCESS(WhOpenKey(&drivers, levelsKey, L"Drivers", FALSE))) {
            if (!NT_SUCCESS(WhOpenKey(&own, drivers, name, FALSE))) own = NULL;
            ZwClose(drivers);
        }
    }
    value = readLevel(own);
    if (own && own != entry) ZwClose(own);
    {
        unsigned capNotes;
        linkLevel = WhLevelChooseCapped(value, systemValue, implementedLevel, capValue, levelsIgnored, &linkWhy, &linkNotes, &capNotes);
    }
    /* Before the first image that is told a level of its own is loaded, the
     * mark, written and flushed: found at the next start, it says this one
     * did not finish. Without it on the disk no image is told a level of its
     * own in this start, so that a start that stops is not repeated. */
    if (linkLevel != implementedLevel && !levelsMarked && levelsKey) {
        ULONG one = 1;
        int written, flushed;
        levelsMarkTried = TRUE;
        written = NT_SUCCESS(WhSetValue(levelsKey, L"LevelsPending", REG_DWORD, &one, 4));
        flushed = written && NT_SUCCESS(ZwFlushKey(levelsKey));
        levelsMarked = written && flushed;
        linkLevel = WhLevelAfterMark(linkLevel, implementedLevel, written, flushed, &linkWhy, &linkNotes);
        if (!levelsMarked) {
            WhLog("host: the mark LevelsPending could not be %s: level settings ignored for this start\n",
                  written ? "flushed" : "written");
            levelsIgnored = TRUE;
            /* The answer MmGetSystemRoutineAddress gives goes back to the host's level too: no
             * lowered level is kept without a mark on the disk. */
            WhSystemLevel = implementedLevel;
        }
    }
    if (linkWhy == WH_WHY_AUTOMATIC && !linkNotes) return;
    WhLog("host: %S told WDM level %x (%s)%s%s%s%s%s\n", name, linkLevel,
          linkWhy == WH_WHY_OWN ? "its own setting" : linkWhy == WH_WHY_SYSTEM ? "the system-wide setting" :
          linkWhy == WH_WHY_CAP ? "the maximum reported level" : "automatic",
          linkNotes & WH_NOTE_OWN_NOT_UNDERSTOOD ? "; its value not understood" : "",
          linkNotes & WH_NOTE_NOT_RAISED ? (capLevel < implementedLevel && !levelsIgnored ? "; above the maximum reported level, lowered to it" : "; above the host's level, not raised") : "",
          linkNotes & WH_NOTE_SYSTEM_10 ? "; a system-wide 1.0 is not honoured on NT" : "",
          linkNotes & WH_NOTE_IGNORED ? "; ignored for this start" : "",
          linkNotes & WH_NOTE_NO_MARK ? "; the mark could not be kept" : "");
}

void WhLevelEnd(void)
{
    UNICODE_STRING name;
    /* Also a mark written whose flush failed, so that none is left. */
    if (WhLevelRemoveMark(levelsMarked, levelsMarkTried, levelsMarkFound) && levelsKey) {
        RtlInitUnicodeString(&name, L"LevelsPending");
        ZwDeleteValueKey(levelsKey, &name);
        ZwFlushKey(levelsKey);
    }
    levelsKey = NULL;
    /* Each loading cycle writes and flushes its own mark (record 0035). */
    if (levelsMarkTried && !levelsMarked) levelsNoMark = TRUE;
    levelsMarked = levelsMarkTried = FALSE;
    linkLevel = WH_LEVEL_HOST;
    linkWhy = linkNotes = 0;
}

static void put(PCHAR out, ULONG capacity, ULONG *used, const char *text)
{
    while (*text && *used < capacity) out[(*used)++] = *text++;
}

typedef struct {
    char Name[WH_MAX_NAME];
    ULONG Next;                       /* next module, past this one's imports */
    USHORT Level;
    UCHAR Why;
} WH_LEVEL_ROW;

/* A module row is followed by the names in its import descriptors. Copy
 * both while retirement is excluded so formatting needs no image pointers. */
static ULONG levelRows(WH_LEVEL_ROW *rows, ULONG count)
{
    WH_MODULE *m;
    ULONG used = 0;
    KIRQL old;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    for (m = WhModules; m; m = m->Next) {
        PIMAGE_NT_HEADERS nt;
        PIMAGE_DATA_DIRECTORY dir;
        ULONG module;
        if (!m->Hosted || m->Retiring || m->Loading) continue;
        module = used++;
        nt = (PIMAGE_NT_HEADERS)(m->Base + ((PIMAGE_DOS_HEADER)m->Base)->e_lfanew);
        dir = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
        if (dir->VirtualAddress && dir->Size) {
            PIMAGE_IMPORT_DESCRIPTOR d;
            for (d = (PIMAGE_IMPORT_DESCRIPTOR)(m->Base + dir->VirtualAddress); d->Name; ++d) {
                const char *name = (const char *)(m->Base + d->Name);
                SIZE_T length = WhStrLen(name);
                if (length >= WH_MAX_NAME) continue;  /* cannot match a module name */
                if (used < count) WhCopy(rows[used].Name, name, length + 1);
                ++used;
            }
        }
        if (module < count) {
            WhCopy(rows[module].Name, m->Name, sizeof(m->Name));
            rows[module].Level = m->Level;
            rows[module].Why = m->Why;
            rows[module].Next = used;
        }
    }
    KeReleaseSpinLock(&WhGlobalLock, old);
    return used;
}

static const char *levelName(unsigned level)
{
    return WkVerCapName(WKVC_WDM, level);
}

/* HOSTCTL level: every hosted image, its answer and why; a library's users.
 * Wording: record 0006, section 9. Approval: roadmap question 566. */
ULONG WhLevelText(PCHAR out, ULONG capacity)
{
    WH_LEVEL_ROW *rows;
    ULONG used = 0, count, copied, i, j;
    unsigned reported = (capLevel < implementedLevel && !levelsIgnored) ? capLevel : implementedLevel;
    if (levelsMarkFound) put(out, capacity, &used, "Level settings were ignored: the last start did not finish.\r\n");
    else if (capLevel < implementedLevel && !levelsIgnored) {
        put(out, capacity, &used, "Maximum reported WDM level: ");
        put(out, capacity, &used, WkVerCapName(WKVC_WDM, capLevel));
        put(out, capacity, &used, " (WdmMaxLevel)\r\n");
    }
    put(out, capacity, &used, "Implemented WDM level for this start: ");
    put(out, capacity, &used, levelName(implementedLevel));
    put(out, capacity, &used, WhApproximate ? " (WdmApproximate in force)\r\n" :
        approximateRequested ? " (WdmApproximate ignored)\r\n" : " (WdmApproximate off)\r\n");
    if (used == capacity) return used;
    count = levelRows(NULL, 0);
    if (!count) return used;
    for (;;) {
        if (count > MAXULONG / sizeof(*rows)) return used;
        rows = WhAlloc(NonPagedPool, count * sizeof(*rows));
        if (!rows) return used;
        copied = levelRows(rows, count);
        if (copied <= count) break;
        WhFree(rows);
        count = copied;
    }
    for (i = 0; i < copied && used < capacity; i = rows[i].Next) {
        const WH_LEVEL_ROW *m = &rows[i];
        put(out, capacity, &used, m->Name);
        put(out, capacity, &used, "   ");
        put(out, capacity, &used, levelName(m->Level));
        put(out, capacity, &used, m->Why == WH_WHY_OWN ? " (its own setting" : m->Why == WH_WHY_SYSTEM ? " (the system-wide setting" : m->Why == WH_WHY_CAP ? " (the maximum reported level" : " (automatic");
        if (m->Level != reported) {
            put(out, capacity, &used, "; the host reports ");
            put(out, capacity, &used, levelName(reported));
        }
        put(out, capacity, &used, ")\r\n");
        for (j = 0; j < copied && used < capacity; j = rows[j].Next) {
            ULONG k;
            if (j == i) continue;
            for (k = j + 1; k < rows[j].Next; ++k) {
                if (!WhStrICmp(rows[k].Name, m->Name)) {
                    put(out, capacity, &used, "    a library, used by ");
                    put(out, capacity, &used, rows[j].Name);
                    put(out, capacity, &used, "\r\n");
                    break;
                }
            }
        }
    }
    WhFree(rows);
    return used;
}

/* Loads dll from the folder of the importing image (from) and from
 * System32\Drivers: in that order, or the other for usbd.sys (driversFirst,
 * design record 0024, question 142), the second tried as WhDepTryNext says.
 * For usbd.sys a failure where neither folder holds the file is
 * STATUS_OBJECT_NAME_NOT_FOUND, else the failure of the attempt that found
 * one. */
static NTSTATUS loadDependency(const char *dll, PCUNICODE_STRING from, BOOLEAN driversFirst)
{
    unsigned level = linkLevel, why = linkWhy, notes = linkNotes;
    WCHAR entry[WH_MAX_NAME];
    WCHAR beside[260], drivers[260];
    UNICODE_STRING u;
    WH_MODULE *m;
    ULONG i, cut = 0, n;
    NTSTATUS status, first, besideStatus = STATUS_SUCCESS;
    ULONG length;
    n = from->Length / 2u;
    /* The importing image's folder: up to its last backslash, over the whole
     * path; a folder and name that do not fit are refused (not absent), never
     * cut short into another folder (record 0024, section 3.1). */
    length = 0;
    while (dll[length]) ++length;
    {
        int fits;
        cut = WhDepFolderEnd((const unsigned short *)from->Buffer, n, length, 250, &fits);
        if (!fits) { besideStatus = STATUS_NAME_TOO_LONG; cut = 0; }
    }
    for (i = 0; i < cut; ++i) beside[i] = from->Buffer[i];
    /* A library answers for itself, from its own entry (its name without
     * the extension), the system-wide value or automatic: it inherits from
     * none of its users (design record 0006, section 3, point 5). */
    n = WhLibraryEntryLength(dll);
    for (i = 0; i < n && i < WH_MAX_NAME - 1; ++i) entry[i] = (WCHAR)dll[i];
    entry[i] = 0;
    WhLevelForImage(NULL, entry);
    for (i = 0; dll[i] && cut + i < 250; ++i) beside[cut + i] = (WCHAR)dll[i];
    beside[cut + i] = 0;
    WhWcsCopy(drivers, L"\\SystemRoot\\System32\\Drivers\\", 260);
    n = (ULONG)WhWcsLen(drivers);
    for (i = 0; dll[i] && n + i < 250; ++i) drivers[n + i] = (WCHAR)dll[i];
    drivers[n + i] = 0;
    RtlInitUnicodeString(&u, driversFirst ? drivers : beside);
    if (!driversFirst && !NT_SUCCESS(besideStatus)) status = first = besideStatus;
    else status = first = WhLoadImage(&u, dll, &m);
    if (!NT_SUCCESS(status) && WhDepTryNext(driversFirst, (unsigned long)status)) {
        RtlInitUnicodeString(&u, driversFirst ? beside : drivers);
        if (driversFirst && !NT_SUCCESS(besideStatus)) status = besideStatus;
        else status = WhLoadImage(&u, dll, &m);
        /* Found in neither: said as absent; found in the second and refused:
         * that failure. */
        if (driversFirst && !NT_SUCCESS(status) && WhDepAbsent((unsigned long)status)) status = STATUS_OBJECT_NAME_NOT_FOUND;
    } else if (!NT_SUCCESS(status)) {
        status = first;
    }
    if (NT_SUCCESS(status)) {
        typedef NTSTATUS (NTAPI *DLLINIT)(PUNICODE_STRING);
        DLLINIT init;
        m = WhFindModule(dll);
        init = (DLLINIT)WhModuleExport(m, "DllInitialize", 0, FALSE);
        if (init) init(&WhHostRegistryPath);
    }
    linkLevel = level;
    linkWhy = why;
    linkNotes = notes;
    return status;
}
#endif

/* Each name of an import descriptor whose module gives none, logged as the
 * linker logs a name not found, so that a missing dependency's names are
 * listed as a missing kernel name is. The count logged. */
static ULONG unlinkedNames(WH_MODULE *module, const char *dll, PULONG lookup)
{
    ULONG count = 0;
    for (; *lookup; ++lookup, ++count) {
        if (*lookup & IMAGE_ORDINAL_FLAG32) WhLog("host: %s: unresolved %s!#%u\n", module->Name, dll, (unsigned)(*lookup & 0xffff));
        else WhLog("host: %s: unresolved %s!%s\n", module->Name, dll, (const char *)(module->Base + *lookup + 2));
    }
    return count ? count : 1;
}

/* An unreviewed interface can publish work, timers, DPCs, threads, or
 * callbacks. Only the work-item wrappers have a matching rundown here. */
static BOOLEAN trackedWorkImport(const char *dll, const char *name)
{
    return (BOOLEAN)(!WhStrICmp(dll, "ntoskrnl.exe") &&
        (!WhStrICmp(name, "IoAllocateWorkItem") || !WhStrICmp(name, "IoQueueWorkItem") ||
         !WhStrICmp(name, "IoFreeWorkItem")));
}

static NTSTATUS link(WH_MODULE *module, PIMAGE_NT_HEADERS nt, PCUNICODE_STRING path)
{
    PIMAGE_DATA_DIRECTORY dir = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    /* This project's STREAM.SYS, known by its mark and not by its name alone,
     * gets the host's MmProbeAndLockPages, which returns with the MDL not
     * locked where the kernel's raised; every other image keeps the
     * kernel's (design record 0033, section 3.10; hpure.h). */
    PIMAGE_DATA_DIRECTORY exports = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    BOOLEAN streamLock = WhStreamLockImage(module->Name, module->Base, exports->Size ? exports->VirtualAddress : 0) != 0;
    PIMAGE_IMPORT_DESCRIPTOR d;
    PUCHAR base = module->Base;
    ULONG missing = 0;
    /* An image built for _except_handler3, in any descriptor of the
     * kernel's, is given the host's whole set of the compiler's handlers in
     * every one; any other keeps the kernel's own (design record 0007,
     * section 4a; hpure.h). */
    BOOLEAN imageSeh3;
    if (!dir->VirtualAddress || !dir->Size) return STATUS_SUCCESS;
    imageSeh3 = WhSehImageImports(base, dir->VirtualAddress) != 0;
    for (d = (PIMAGE_IMPORT_DESCRIPTOR)(base + dir->VirtualAddress); d->Name; ++d) {
        const char *dll = (const char *)(base + d->Name);
        PULONG lookup = (PULONG)(base + (d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk));
        PULONG iat = (PULONG)(base + d->FirstThunk);
        WH_MODULE *target = NULL;
        BOOLEAN fileFirst = WhDepFileFirst(dll) && WhHookedModule(dll) == NULL;
        /* Hosted NT takes KS from WDMHOST alone (records 0024 and 0050).
         * A loaded KS image cannot supply a deferred AVStream routine. */
        BOOLEAN ksModule = !WhStrICmp(dll, "ks.sys");
        BOOLEAN virtualModule = !WhStrICmp(dll, "portcls.sys") || ksModule ||
                                !WhStrICmp(dll, "ntoskrnl.exe") || !WhStrICmp(dll, "hal.dll") ||
                                WhHookedModule(dll) != NULL;
        BOOLEAN seh3;
        if (!WhStrICmp(dll, "ndis.sys")) {
            KIRQL old;
            KeAcquireSpinLock(&WhGlobalLock, &old);
            module->Pinned = TRUE;
            KeReleaseSpinLock(&WhGlobalLock, old);
        }
        if (fileFirst) {
            /* usbd.sys (design record 0024): a module of that name already
             * there, the system's or one loaded for an earlier image, else
             * the file in System32\Drivers, then beside the image; the
             * host's own table only where there is no file at all. */
            NTSTATUS status = STATUS_SUCCESS;
            target = WhFindModule(dll);
            if (!target) {
                status = loadDependency(dll, path, TRUE);
                if (NT_SUCCESS(status)) target = WhFindModule(dll);
            }
            switch (WhDepAnswer(TRUE, target != NULL, (unsigned long)status)) {
            case WH_DEP_TABLE:
                WhLog("host: %s: no %s file; the host's own routines answer\n", module->Name, dll);
                break;
            case WH_DEP_REFUSED:
                WhLog("host: %s: %s found and not loaded (%x); its names are not linked\n", module->Name, dll, status);
                missing += unlinkedNames(module, dll, lookup);
                continue;
            default:
                break;
            }
        } else if (!virtualModule) {
            target = WhFindModule(dll);
            if (!target && NT_SUCCESS(loadDependency(dll, path, FALSE))) target = WhFindModule(dll);
            if (!target) {
                WhLog("host: %s: dependency %s not found\n", module->Name, dll);
                missing += unlinkedNames(module, dll, lookup);
                continue;
            }
            if (target->Hosted) {
                if (module->Why != WH_WHY_AUTOMATIC && module->Why != WH_WHY_CAP)
                    WhLog("host: %s has a level of its own and imports %s, which answers for itself\n", module->Name, target->Name);
            }
        }
        seh3 = imageSeh3 && !target && !WhStrICmp(dll, "ntoskrnl.exe");
        for (; *lookup; ++lookup, ++iat) {
            PVOID address;
            if ((*lookup & IMAGE_ORDINAL_FLAG32) ||
                !trackedWorkImport(dll, (const char *)(base + *lookup + 2)))
                module->WorkUnknown = TRUE;
            if (seh3 && !(*lookup & IMAGE_ORDINAL_FLAG32) &&
                (address = WhSehRoutine((const char *)(base + *lookup + 2))) != NULL) {
                *iat = (ULONG)(ULONG_PTR)address;
                continue;
            }
            if (*lookup & IMAGE_ORDINAL_FLAG32) {
                USHORT ordinal = (USHORT)(*lookup & 0xffff);
                address = target ? WhModuleExport(target, NULL, ordinal, TRUE) : NULL;
                if (!address) { WhLog("host: %s: unresolved %s!#%u\n", module->Name, dll, ordinal); ++missing; continue; }
            } else {
                const char *name = (const char *)(base + *lookup + 2);
                address = target ? WhModuleExport(target, name, 0, FALSE) : WhResolveImport(dll, name);
                if (!address) { WhLog("host: %s: unresolved %s!%s\n", module->Name, dll, name); ++missing; continue; }
                if (!target && !WkXpDataSize(name, sameDataImport))
                    address = WhPortWrap(name, address);
                /* Bound to the routine of the image's level (record 0006). */
                if (!target && !WhStrICmp(dll, "ntoskrnl.exe") && !WhStrICmp(name, "IoIsWdmVersionAvailable"))
                    address = WhLevelRoutine(module->Level);
                if (streamLock && !target && !WhStrICmp(dll, "ntoskrnl.exe") && !WhStrICmp(name, "MmProbeAndLockPages")) {
                    address = (PVOID)WhStreamProbeAndLock;
                    WhLog("host: %s: MmProbeAndLockPages linked to the host's, under an exception frame\n", module->Name);
                }
            }
            *iat = (ULONG)(ULONG_PTR)address;
        }
    }
    return missing ? STATUS_PROCEDURE_NOT_FOUND : STATUS_SUCCESS;
}

#ifndef WH_LINK_HOST_TEST
static NTSTATUS loadImage(PCUNICODE_STRING path, const char *name, WH_MODULE **out,
    BOOLEAN fresh)
{
    PVOID file;
    ULONG size, imageSize, i;
    PIMAGE_DOS_HEADER dos;
    PIMAGE_NT_HEADERS nt, mapped;
    PIMAGE_SECTION_HEADER section;
    PUCHAR image;
    WH_MODULE *module;
    NTSTATUS status;
    KIRQL old;
    *out = NULL;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    module = findModule(name);
    if (module && !fresh && !module->Retiring && !module->Loading) {
        if (module->Hosted) module->Pinned = TRUE;
        *out = module;
    }
    KeReleaseSpinLock(&WhGlobalLock, old);
    if (module) return *out ? STATUS_SUCCESS : STATUS_DEVICE_BUSY;
    status = WhReadFile(path, &file, &size);
    if (!NT_SUCCESS(status)) { WhLog("host: cannot read %Z (%x)\n", path, status); return status; }
    status = STATUS_INVALID_IMAGE_FORMAT;
    dos = file;
    if (size < sizeof(*dos) || dos->e_magic != IMAGE_DOS_SIGNATURE || (ULONG)dos->e_lfanew > size - sizeof(*nt)) goto done;
    nt = (PIMAGE_NT_HEADERS)((PUCHAR)file + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_I386 ||
        nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC) goto done;
    imageSize = (nt->OptionalHeader.SizeOfImage + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    if (!imageSize || imageSize > 32 * 1024 * 1024 || nt->OptionalHeader.SizeOfHeaders > size) goto done;
    image = WhAlloc(NonPagedPool, imageSize);
    if (!image) { status = STATUS_INSUFFICIENT_RESOURCES; goto done; }
    WhCopy(image, file, nt->OptionalHeader.SizeOfHeaders);
    section = IMAGE_FIRST_SECTION(nt);
    for (i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++section) {
        ULONG raw = section->SizeOfRawData, virt = section->Misc.VirtualSize ? section->Misc.VirtualSize : raw;
        if (section->VirtualAddress + virt > imageSize) goto bad;
        if (raw > virt) raw = virt;
        if (raw && (section->PointerToRawData > size || raw > size - section->PointerToRawData)) goto bad;
        if (raw) WhCopy(image + section->VirtualAddress, (PUCHAR)file + section->PointerToRawData, raw);
    }
    mapped = (PIMAGE_NT_HEADERS)(image + dos->e_lfanew);
    status = relocate(image, mapped, imageSize);
    if (!NT_SUCCESS(status)) goto bad;
    module = addModule(name, image, imageSize, TRUE, fresh);
    if (!module) { status = STATUS_INSUFFICIENT_RESOURCES; goto bad; }
    status = link(module, mapped, path);
    if (!NT_SUCCESS(status)) {
        unlinkModule(module);
        WhFree(module);
        goto bad;
    }
    WhLog("host: mapped %s at %p (%u bytes, alignment %x/%x)\n", name, image, imageSize,
          nt->OptionalHeader.SectionAlignment, nt->OptionalHeader.FileAlignment);
    WhLog("host: loaded %s from %Z (%u file bytes)\n", name, path, size);
    *out = module;
    goto done;
bad:
    WhFree(image);
done:
    WhFree(file);
    return status;
}

NTSTATUS WhLoadImage(PCUNICODE_STRING path, const char *name, WH_MODULE **out)
{
    return loadImage(path, name, out, FALSE);
}

/* Reserve the name and keep exports private until DriverEntry succeeds.
 * A failed entry can leave the reservation and mapping resident. */
NTSTATUS WhLoadFreshImage(PCUNICODE_STRING path, const char *name, WH_MODULE **out)
{
    return loadImage(path, name, out, TRUE);
}

PIMAGE_NT_HEADERS WhImageHeaders(PVOID base) { return headers(base); }

/* ndis.sys for hosted images: WKNDIS.SYS, the NDIS 5 miniport host (design
 * record 0030, section 3.2), loaded once from System32\Drivers, beside this
 * host, with its DllInitialize called; never the system's own ndis.sys. A
 * host that is not there or not loaded is tried once and said once. */
PVOID WhNdisLookup(const char *name)
{
    static WH_MODULE *host;
    static BOOLEAN tried;
    if (!tried) {
        UNICODE_STRING u;
        tried = TRUE;
        RtlInitUnicodeString(&u, L"\\SystemRoot\\System32\\Drivers\\WKNDIS.SYS");
        if (NT_SUCCESS(WhLoadImage(&u, "wkndis.sys", &host))) {
            typedef NTSTATUS (NTAPI *DLLINIT)(PUNICODE_STRING);
            DLLINIT init;
            host = WhFindModule("wkndis.sys");
            init = (DLLINIT)WhModuleExport(host, "DllInitialize", 0, FALSE);
            if (init) init(&WhHostRegistryPath);
        } else {
            host = NULL;
            WhLog("host: ndis.sys: WKNDIS.SYS not loaded; NDIS names are not linked\n");
        }
    }
    return host ? WhModuleExport(host, name, 0, FALSE) : NULL;
}
#endif
