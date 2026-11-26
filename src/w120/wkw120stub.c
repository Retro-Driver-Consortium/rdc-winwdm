/* Windows 2000 WDM 1.20 loader stub; design record 0039, sections 3.2, 3.4
 * and 6; design record 0041, section 8; design record 0042, sections 4.1, 4.5
 * and 4.9. One source built twice: WKW120L.SYS (no usbd.sys) and
 * WKW120U.SYS (-DWKW120_USBD). The stub maps an adopted driver's image with
 * the binder, binds its imports by the resolver order, and calls the driver's
 * DriverEntry with the stub's driver object and path.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifdef WKW120_TEST
#include "../qa/wkw120stub_host.h"
#else
#include <ntddk.h>
#endif
#include "../include/wkvercap.h"
#include "../kernel/pebind.h"
#include "../kernel/wkw120ask.h"

#define WK120_TAG 0x30326b77UL

/* The kernel's exported data (design record 0042, section 4.5): the pointer
 * to the Safe Mode word, not the word itself. */
extern __declspec(dllimport) PULONG InitSafeBootMode;

/* The supplement's private exports (design record 0042, section 4.9),
 * imported undecorated from its import library: declared __cdecl so that the
 * import takes the undecorated name, and called with their stdcall convention
 * through the casts. */
__declspec(dllimport) NTSTATUS __cdecl WkW120Initialize(void);
__declspec(dllimport) VOID __cdecl WkW120SetSystemLookup(PVOID);
__declspec(dllimport) VOID __cdecl WkW120SetOptions(ULONG);

/* The generated tables (wkw120stubsys.c). */
extern const WKPB_ENTRY Wk120Overrides[], Wk120Supplement[], Wk120Option[];
extern const unsigned long Wk120OverrideCount, Wk120SupplementCount, Wk120OptionCount;
#ifdef WKW120_USBD
extern const WKPB_ENTRY Wk120SystemUsbd[];
extern const unsigned long Wk120SystemUsbdCount;
#endif

/* The per-driver state, in a driver object extension of the stub's, so that
 * two adopted services keep their mapping and their unload apart. */
static UCHAR Wk120ExtensionId;
typedef struct WK120_STATE {
    PUCHAR image;
    ULONG imageBytes;
    VOID (*systemUnload)(PDRIVER_OBJECT);
} WK120_STATE;

static VOID zero(PVOID p, unsigned long n)
{ PUCHAR q = p; while (n--) *q++ = 0; }
static VOID copy(PVOID d, const VOID *s, unsigned long n)
{ PUCHAR q = d; const UCHAR *p = s; while (n--) *q++ = *p++; }
static int equal(const char *a, const char *b, int fold)
{
    unsigned x, y;
    do {
        x = (unsigned char)*a++; y = (unsigned char)*b++;
        if (fold) { if (x >= 'A' && x <= 'Z') x += 32; if (y >= 'A' && y <= 'Z') y += 32; }
        if (x != y) return 0;
    } while (x);
    return 1;
}

static WK120_STATE *Wk120Alloc(PDRIVER_OBJECT d)
{
    WK120_STATE *state;
    if (!NT_SUCCESS(IoAllocateDriverObjectExtension(d, &Wk120ExtensionId,
                                                   sizeof(*state), (PVOID *)&state)))
        return NULL;
    return state;
}

static WK120_STATE *Wk120Get(PDRIVER_OBJECT d)
{
    return (WK120_STATE *)IoGetDriverObjectExtension(d, &Wk120ExtensionId);
}

/* The option of design record 0042, section 4.1: REG_DWORD WdmApproximate
 * under the kit's settings key, 1 opts in, any other type, size or value off
 * (wkvercap.h WkVerCapOptIn). Read by ZwOpenKey and ZwQueryValueKey into a
 * buffer of the header plus four bytes, so that a value larger than four
 * bytes overflows the buffer and is off; the real Type and DataLength are
 * the value's, its four bytes the value only when the length is four. */
static ULONG WkW120Option(VOID)
{
    OBJECT_ATTRIBUTES oa;
    UNICODE_STRING name;
    HANDLE key = NULL;
    ULONG buffer[(sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 4 + sizeof(ULONG) - 1) / sizeof(ULONG)];
    PKEY_VALUE_PARTIAL_INFORMATION info = (PKEY_VALUE_PARTIAL_INFORMATION)buffer;
    ULONG returned, value = 0;
    unsigned notes = 0;
    NTSTATUS status;
    int found;

    RtlInitUnicodeString(&name,
        L"\\Registry\\Machine\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit");
    InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    status = ZwOpenKey(&key, KEY_READ, &oa);
    if (!NT_SUCCESS(status)) return 0;
    RtlInitUnicodeString(&name, L"WdmApproximate");
    status = ZwQueryValueKey(key, &name, KeyValuePartialInformation, buffer, sizeof(buffer), &returned);
    ZwClose(key);
    /* Found when the query succeeded or the value overflowed the four bytes:
     * either way the header's Type and DataLength are the value's. */
    found = NT_SUCCESS(status) || status == STATUS_BUFFER_OVERFLOW;
    if (found && info->DataLength == 4)
        value = *(ULONG *)info->Data;
    return WkVerCapOptIn(found, found ? info->Type : 0, found ? info->DataLength : 0, value, &notes) ? 1 : 0;
}

/* Only a filename is accepted: adoption cannot redirect this privileged
 * load outside the documented system drivers folder. */
static NTSTATUS readImage(PUNICODE_STRING path, PUCHAR *file, PULONG size)
{
    HANDLE service = NULL, parameters = NULL, handle = NULL;
    OBJECT_ATTRIBUTES oa; IO_STATUS_BLOCK io; UNICODE_STRING name;
    NTSTATUS status;
    ULONG value[(sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 512 + sizeof(ULONG) - 1) / sizeof(ULONG)];
    PKEY_VALUE_PARTIAL_INFORMATION v = (PKEY_VALUE_PARTIAL_INFORMATION)value;
    ULONG returned, i, n;
    WCHAR filename[300];
    FILE_STANDARD_INFORMATION info;
    static const WCHAR prefix[] = L"\\SystemRoot\\System32\\Drivers\\";
    InitializeObjectAttributes(&oa, path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    status = ZwOpenKey(&service, KEY_READ, &oa);
    if (!NT_SUCCESS(status)) goto done;
    RtlInitUnicodeString(&name, L"Parameters");
    InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, service, NULL);
    status = ZwOpenKey(&parameters, KEY_READ, &oa);
    if (!NT_SUCCESS(status)) goto done;
    RtlInitUnicodeString(&name, L"WkW120Image");
    status = ZwQueryValueKey(parameters, &name, KeyValuePartialInformation, value, sizeof(value), &returned);
    if (!NT_SUCCESS(status)) goto done;
    status = STATUS_DRIVER_UNABLE_TO_LOAD;
    if (returned < FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) || v->Type != REG_SZ ||
        v->DataLength < 4 || v->DataLength > 512 || (v->DataLength & 1) ||
        v->DataLength > returned - FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data)) goto done;
    n = v->DataLength / sizeof(WCHAR);
    if (((PWSTR)v->Data)[n - 1] != 0) goto done;
    for (i = 0; i < n - 1; ++i) {
        WCHAR c = ((PWSTR)v->Data)[i];
        if (!c || c == '\\' || c == '/' || c == ':' || c == '.') {
            /* A dot belongs in a filename extension, but never as a path
             * component. Separators have already been excluded. */
            if (c != '.' || i == 0 || ((PWSTR)v->Data)[i - 1] == '.') goto done;
        }
    }
    i = sizeof(prefix) / sizeof(WCHAR) - 1;
    copy(filename, prefix, i * sizeof(WCHAR)); copy(filename + i, v->Data, v->DataLength);
    RtlInitUnicodeString(&name, filename);
    InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    status = ZwCreateFile(&handle, GENERIC_READ | SYNCHRONIZE, &oa, &io, NULL, FILE_ATTRIBUTE_NORMAL,
        FILE_SHARE_READ, FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE, NULL, 0);
    if (!NT_SUCCESS(status)) goto done;
    status = ZwQueryInformationFile(handle, &io, &info, sizeof(info), FileStandardInformation);
    if (!NT_SUCCESS(status)) goto done;
    status = STATUS_DRIVER_UNABLE_TO_LOAD;
    if (info.EndOfFile.HighPart || !info.EndOfFile.LowPart) goto done;
    *size = info.EndOfFile.LowPart;
    *file = ExAllocatePoolWithTag(NonPagedPool, *size, WK120_TAG);
    if (!*file) { status = STATUS_INSUFFICIENT_RESOURCES; goto done; }
    status = ZwReadFile(handle, NULL, NULL, NULL, &io, *file, *size, NULL, NULL);
    if (NT_SUCCESS(status) && io.Information != *size) status = STATUS_DRIVER_UNABLE_TO_LOAD;
done:
    if (!NT_SUCCESS(status)) DbgPrint("WKW120: file/registry failure NTSTATUS=0x%08lx\n", status);
    if (handle) ZwClose(handle);
    if (parameters) ZwClose(parameters);
    if (service) ZwClose(service);
    return status;
}

/* The system's names. A name the system's lookup could fault on is not
 * asked (kernel/wkw120ask.h): it answers NULL, and the next resolver or the
 * refusal follows. */
static PVOID kernelAddress(PVOID context, const char *module, const char *name, unsigned ordinal)
{
    WCHAR wide[128]; UNICODE_STRING u; unsigned i;
    (void)context; (void)ordinal;
    if (!name || (!equal(module, "ntoskrnl.exe", 1) && !equal(module, "hal.dll", 1))) return NULL;
    for (i = 0; name[i]; ++i) { if (i == 127) return NULL; wide[i] = (WCHAR)(unsigned char)name[i]; }
    if (!WkW120MayAsk(name, i, 1)) return NULL;
    wide[i] = 0; u.Buffer = wide; u.Length = (USHORT)(i * sizeof(WCHAR)); u.MaximumLength = u.Length + sizeof(WCHAR);
    return MmGetSystemRoutineAddress(&u);
}

/* The resolver order of design record 0039, section 3.4: the override table
 * (the supplement's forms, whatever the system has), the system's names, the
 * supplement's 2000 names, with the option its option names, and, in the
 * usbd build, usbd.sys. */
unsigned Wk120Resolvers(WKPB_RESOLVER *resolvers, ULONG opted)
{
    unsigned count = 0;
    zero(resolvers, 5 * sizeof(*resolvers));
    resolvers[count].Module = "ntoskrnl.exe"; resolvers[count].Table = Wk120Overrides;
    resolvers[count++].Count = Wk120OverrideCount;
    resolvers[count++].Callback = kernelAddress;
    resolvers[count].Module = "ntoskrnl.exe"; resolvers[count].Table = Wk120Supplement;
    resolvers[count++].Count = Wk120SupplementCount;
    /* The option names, only with the option in force for this load (design
     * record 0042, section 4.3): otherwise an import of one is refused, as
     * by default. */
    if (opted) {
        resolvers[count].Module = "ntoskrnl.exe"; resolvers[count].Table = Wk120Option;
        resolvers[count++].Count = Wk120OptionCount;
    }
#ifdef WKW120_USBD
    resolvers[count].Module = "usbd.sys"; resolvers[count].Table = Wk120SystemUsbd;
    resolvers[count++].Count = Wk120SystemUsbdCount;
#endif
    return count;
}

/* Whether the option is in force in the supplement: the setting it froze at
 * its initialization, which a later load's reading does not change (design
 * record 0042, section 4.1); another stub, or this one's earlier load, may
 * have initialized it. Read through the supplement's own lookup, which
 * answers an option name only with the option in force (section 4.3), so
 * that the static bind and a lookup at run time agree. */
static ULONG Wk120OptionInForce(VOID)
{
    PVOID (__stdcall *lookup)(PUNICODE_STRING) = 0;
    WCHAR wide[128]; UNICODE_STRING u; unsigned long i;
    const char *name;
    if (!Wk120OptionCount) return 0;
    for (i = 0; i < Wk120OverrideCount; ++i)
        if (equal(Wk120Overrides[i].Name, "MmGetSystemRoutineAddress", 0))
            lookup = (PVOID (__stdcall *)(PUNICODE_STRING))Wk120Overrides[i].Address;
    if (!lookup) return 0;
    name = Wk120Option[0].Name;
    for (i = 0; name[i]; ++i) { if (i == 127) return 0; wide[i] = (WCHAR)(unsigned char)name[i]; }
    wide[i] = 0; u.Buffer = wide; u.Length = (USHORT)(i * sizeof(WCHAR)); u.MaximumLength = u.Length + sizeof(WCHAR);
    return lookup(&u) ? 1 : 0;
}

static int validEntry(ULONG rva, ULONG bytes) { return rva != 0 && rva < bytes; }

#ifdef WKW120_TEST
/* The host test's entry (design record 0039, section 8): the fake binder
 * cannot place real code in the mapped image, so the test names its target
 * entry through this sentinel RVA; a real in-image RVA still runs validEntry
 * and the call. Wk120TestEntry is the test's. */
NTSTATUS Wk120TestEntry(PDRIVER_OBJECT d, PUNICODE_STRING path);
static ULONG Wk120TestEntryRva;
#endif

/* The stub's unload: the target's cleanup first, then the mapping. */
static VOID Wk120Unload(PDRIVER_OBJECT d)
{
    WK120_STATE *state = Wk120Get(d);
    if (state->systemUnload) state->systemUnload(d);
    if (state->image) { ExFreePool(state->image); state->image = NULL; }
}

NTSTATUS DriverEntry(PDRIVER_OBJECT d, PUNICODE_STRING path)
{
    WK120_STATE *state;
    PUCHAR file = NULL;
    ULONG fileSize = 0, imageBytes = 0, opted = 0;
    NTSTATUS status;
    WKPB_RESULT result;
    WKPB_RESOLVER resolvers[5];
    unsigned count;

    state = Wk120Alloc(d);
    if (!state) return STATUS_INSUFFICIENT_RESOURCES;

    /* The Safe Mode rule: the option is off whatever the setting (design
     * record 0042, section 4.5). */
    if (*InitSafeBootMode) opted = 0;
    else opted = WkW120Option();

    /* The supplement's private interfaces, before its initialization; a
     * failure is the answer, nothing mapped. */
    ((VOID (__stdcall *)(PVOID))WkW120SetSystemLookup)((PVOID)MmGetSystemRoutineAddress);
    ((VOID (__stdcall *)(ULONG))WkW120SetOptions)(opted);
    status = ((NTSTATUS (__stdcall *)(void))WkW120Initialize)();
    if (!NT_SUCCESS(status)) return status;

    status = readImage(path, &file, &fileSize);
    zero(&result, sizeof(result));
    if (!NT_SUCCESS(status)) goto failed;
    imageBytes = WkPbImageSize(file, fileSize);
    if (!imageBytes) goto failed;
    state->image = ExAllocatePoolWithTag(NonPagedPool, imageBytes, WK120_TAG);
    if (!state->image) { status = STATUS_INSUFFICIENT_RESOURCES; goto failed; }
    count = Wk120Resolvers(resolvers, Wk120OptionInForce());
    if (WkPbBind(file, fileSize, state->image, imageBytes, (ULONG_PTR)state->image,
                 resolvers, count, &result) != WKPB_OK) goto failed;
    ExFreePool(file); file = NULL;

#ifdef WKW120_TEST
    if (result.EntryRva == Wk120TestEntryRva)
        status = Wk120TestEntry(d, path);
    else {
        if (!validEntry(result.EntryRva, imageBytes)) goto failed;
        status = ((NTSTATUS (*)(PDRIVER_OBJECT, PUNICODE_STRING))(state->image + result.EntryRva))(d, path);
    }
#else
    if (!validEntry(result.EntryRva, imageBytes)) goto failed;
    status = ((NTSTATUS (*)(PDRIVER_OBJECT, PUNICODE_STRING))(state->image + result.EntryRva))(d, path);
#endif
    if (!NT_SUCCESS(status)) { ExFreePool(state->image); state->image = NULL; return status; }

    /* A NULL unload stays NULL and the mapping is kept. */
    if (d->DriverUnload && d->DriverUnload != Wk120Unload) {
        state->systemUnload = d->DriverUnload;
        d->DriverUnload = Wk120Unload;
    }
    return status;

failed:
    DbgPrint("WKW120: load refused module=%s name=%s ordinal=%u status=%d\n",
             result.Module, result.Name, result.Ordinal, result.Status);
    if (file) ExFreePool(file);
    if (state->image) { ExFreePool(state->image); state->image = NULL; }
    return STATUS_DRIVER_UNABLE_TO_LOAD;
}
