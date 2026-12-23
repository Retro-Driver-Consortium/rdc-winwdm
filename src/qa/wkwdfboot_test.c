/* Exercise the production boot publisher and native stub decision election.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdarg.h>
#include <ntddk.h>
#include "../kmdf/wkwdfclient.h"

typedef struct {
    PCWSTR Name;
    ULONG Bytes, Type;
    WCHAR Data[WK_WDF_BUILD_CHARS];
} VALUE;

typedef struct {
    PCWSTR Name;
    int Parent, Exists;
    VALUE Route, Build, Pending;
} KEY;

enum { ROOT, BOOT, READY, DECISION, DECIDED, BUILDS, BUILD, LEGACY, MSSERVICE, PUBLISHER,
       ENTRY_SERVICE };
#ifdef _WIN64
#define ACTIVE_BUILD L"amd64-1"
#define NEXT_BUILD L"amd64-2"
_Static_assert(sizeof(WK_WDFH_V1) == 16, "amd64 owner table size");
_Static_assert(offsetof(IO_STATUS_BLOCK, Information) == 8, "amd64 I/O status");
#else
#define ACTIVE_BUILD L"x86-1"
#define NEXT_BUILD L"x86-2"
#endif
_Static_assert(offsetof(WK_WDFH_V1, ResolveWdfLdrExport) == 8, "owner callback offset");

static const WCHAR entryPath[] = WK_WDFLDR_SERVICES L"WkWdfBootTest";

static KEY keys[] = {
    { WK_WDFLDR_ROOT, -1, 1, {L"Route", 0, 0, {0}}, {L"ActiveBuild", 0, 0, {0}},
      {L"PendingRoute", 0, 0, {0}} },
    { L"Boot", ROOT, 0, {L"Route", 0, 0, {0}}, {L"ActiveBuild", 0, 0, {0}}, {0} },
    { L"Ready", BOOT, 0, {0}, {0}, {0} },
    { L"Decision", BOOT, 0, {L"Pair", 0, 0, {0}}, {0}, {0} },
    { L"Ready", DECISION, 0, {0}, {0}, {0} },
    { L"Builds", ROOT, 1, {0}, {0}, {0} },
    { ACTIVE_BUILD, BUILDS, 1, {0}, {0}, {0} },
    { L"\\Registry\\Machine\\System\\CurrentControlSet\\Control\\Wdf\\Kmdf\\KmdfLibrary\\Versions\\1",
      -1, 0, {L"Service", 0, 0, {0}}, {0}, {0} },
    { WK_WDFLDR_SERVICES L"Wdf01000", -1, 0, {0}, {0}, {0} },
    { WK_WDF_BOOT_SERVICE, -1, 0, {0}, {0}, {0} },
    { entryPath, -1, 1, {0}, {0}, {0} }
};

static int waits, ownerQueries, ownerAvailable, ownerVersion, flushes, deleted, opened;
static NTSTATUS flushStatus, createStatus, writePairStatus, readyStatus;
static NTSTATUS openControlStatus, createBootStatus;
static unsigned bootMessages, ownerMessages, entered, publisherStarts;
enum { BOOT_ENTRY, BOOT_FAIL_STEP, BOOT_FAIL_STATUS };
static VALUE serviceValues[] = {
    {L"BootEntry", 0, 0, {0}},
    {L"BootFailStep", 0, 0, {0}},
    {L"BootFailStatus", 0, 0, {0}}
};
static PCWSTR loggedStep;
static ULONG loggedStatus;
static ULONG bootStatus, decisionStatus, earlyStatus;
static WCHAR bootStep[WK_WDF_BUILD_CHARS], decisionStep[WK_WDF_BUILD_CHARS];
static WCHAR earlyStep[WK_WDF_BUILD_CHARS];
static WK_WDFH_V1 *outputTable;
static IO_STATUS_BLOCK *ioResult;
static ULONG_PTR ownerInformationExtra;
static int ownerSizeAdjustment, ownerNullCallback;
static VALUE kitRoot = { L"KitRoot", 0, 0, {0} };
/* WKWDFX's ownership mark of the control key's Route, and the order of the
 * promotion's writes: D RouteSetBy deleted, F flush, R Route, P
 * PendingRoute deleted. */
static VALUE routeSetBy = { L"RouteSetBy", 0, 0, {0} };
static char promotion[16];
#ifdef WK_WDF_HOST_ROUTE
#define PROMOTED "DFRFP"
#else
#define PROMOTED "RFP"   /* WKWDFB.SYS: no mark there to drop */
#endif
static void promoted(char event)
{
    size_t n = strlen(promotion);
    assert(n + 1 < sizeof(promotion));
    promotion[n] = event;
    promotion[n + 1] = 0;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path);

void DbgPrint(const char *format, ...)
{
    va_list args;

    if (!strcmp(format, "WkWdfBoot: %ws: 0x%08lx\n")) {
        ++bootMessages;
    } else if (!strcmp(format, "WkWdf: %ws: 0x%08lx\n")) {
        va_start(args, format);
        loggedStep = va_arg(args, PCWSTR);
        loggedStatus = va_arg(args, ULONG);
        va_end(args);
        ++ownerMessages;
    }
}

static unsigned length(PCWSTR text)
{
    unsigned count = 0;
    while (text[count]) ++count;
    return count;
}

static int equal(PCWSTR a, PCWSTR b)
{
    unsigned chars = length(a);
    return chars == length(b) && !memcmp(a, b, chars * sizeof(WCHAR));
}

size_t RtlCompareMemory(const void *one, const void *two, size_t bytes)
{
    const unsigned char *left = one, *right = two;
    size_t same = 0;
    while (same < bytes && left[same] == right[same]) ++same;
    return same;
}

void RtlInitUnicodeString(PUNICODE_STRING s, PCWSTR text)
{
    s->Buffer = (WCHAR *)text;
    s->Length = length(text) * sizeof(WCHAR);
    s->MaximumLength = s->Length + sizeof(WCHAR);
}

int RtlEqualUnicodeString(PUNICODE_STRING a, PUNICODE_STRING b, BOOLEAN fold)
{
    (void)fold;
    return a->Length == b->Length && !memcmp(a->Buffer, b->Buffer, a->Length);
}

static KEY *find(OBJECT_ATTRIBUTES *oa)
{
    UNICODE_STRING *n = oa->Name;
    int parent = oa->Root ? (KEY *)oa->Root - keys : -1;
    unsigned i;
    if (parent < 0) {
        if (equal(n->Buffer, WK_WDF_BOOT_KEY)) return &keys[BOOT];
        if (equal(n->Buffer, WK_WDF_BOOT_KEY L"\\Ready")) return &keys[READY];
        if (equal(n->Buffer, WK_WDF_DECISION_KEY)) return &keys[DECISION];
    }
    for (i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i)
        if (keys[i].Parent == parent && equal(n->Buffer, keys[i].Name)) return &keys[i];
    return NULL;
}

NTSTATUS ZwOpenKey(PHANDLE handle, ACCESS_MASK access, OBJECT_ATTRIBUTES *attributes)
{
    KEY *key = find(attributes);
    if (key == &keys[ENTRY_SERVICE]) assert(access == KEY_SET_VALUE);
    if (!key || !key->Exists) return STATUS_OBJECT_NAME_NOT_FOUND;
    *handle = key;
    ++opened;
    return STATUS_SUCCESS;
}

NTSTATUS ZwCreateKey(PHANDLE handle, ACCESS_MASK access, OBJECT_ATTRIBUTES *attributes,
                      ULONG title, PVOID className, ULONG options, PULONG disposition)
{
    KEY *key = find(attributes);
    (void)access;
    (void)title;
    (void)className;
    assert(key && options == (key == &keys[ROOT] ? REG_OPTION_NON_VOLATILE : REG_OPTION_VOLATILE));
    if (key == &keys[ROOT]) {
        ++publisherStarts;
        if (!NT_SUCCESS(openControlStatus)) return openControlStatus;
    }
    if (key == &keys[BOOT] && !NT_SUCCESS(createBootStatus)) return createBootStatus;
    if (key == &keys[READY]) assert(keys[BOOT].Route.Bytes);
    if (key == &keys[DECISION]) {
        assert(attributes->Root == &keys[BOOT] && keys[BOOT].Exists);
        if (!NT_SUCCESS(createStatus)) return createStatus;
    }
    if (key == &keys[DECIDED]) {
        assert(keys[DECISION].Route.Bytes);
        if (!NT_SUCCESS(readyStatus)) return readyStatus;
    }
    *disposition = key->Exists ? REG_OPENED_EXISTING_KEY : REG_CREATED_NEW_KEY;
    key->Exists = 1;
    *handle = key;
    ++opened;
    return STATUS_SUCCESS;
}

static VALUE *value(HANDLE handle, PUNICODE_STRING name)
{
    KEY *key = handle;
    unsigned i;
    if (key == &keys[ENTRY_SERVICE]) {
        for (i = 0; i < sizeof(serviceValues) / sizeof(serviceValues[0]); ++i)
            if (equal(name->Buffer, serviceValues[i].Name)) return &serviceValues[i];
    }
    if (key == &keys[ROOT] && equal(name->Buffer, kitRoot.Name)) return &kitRoot;
    if (key == &keys[ROOT] && equal(name->Buffer, routeSetBy.Name)) return &routeSetBy;
    if (key->Route.Name && equal(name->Buffer, key->Route.Name)) return &key->Route;
    if (key->Build.Name && equal(name->Buffer, key->Build.Name)) return &key->Build;
    assert(key->Pending.Name && equal(name->Buffer, key->Pending.Name));
    return &key->Pending;
}

NTSTATUS ZwQueryValueKey(HANDLE key, PUNICODE_STRING name, int kind, PVOID buffer,
                         ULONG capacity, PULONG used)
{
    VALUE *v = value(key, name);
    PKEY_VALUE_PARTIAL_INFORMATION info = buffer;
    assert(kind == KeyValuePartialInformation);
    if (!v->Bytes) return STATUS_OBJECT_NAME_NOT_FOUND;
    *used = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + v->Bytes;
    if (*used > capacity) return STATUS_BUFFER_TOO_SMALL;
    info->Type = v->Type;
    info->DataLength = v->Bytes;
    memcpy(info->Data, v->Data, v->Bytes);
    return STATUS_SUCCESS;
}

NTSTATUS ZwSetValueKey(HANDLE key, PUNICODE_STRING name, ULONG title, ULONG type,
                       PVOID data, ULONG bytes)
{
    VALUE *v;
    (void)title;
    if (equal(name->Buffer, L"Entered")) {
        assert(key == &keys[BOOT] && type == REG_SZ && bytes == sizeof(L"1"));
        assert(!keys[READY].Exists && equal(data, L"1"));
        ++entered;
        return STATUS_SUCCESS;
    }
    if (equal(name->Buffer, L"LastStatus") || equal(name->Buffer, L"LastDecisionStatus")) {
        ULONG *stored = key == &keys[DECISION] ? &decisionStatus :
            equal(name->Buffer, L"LastStatus") ? &bootStatus : &earlyStatus;
        assert(type == REG_DWORD && bytes == sizeof(*stored));
        memcpy(stored, data, bytes);
        return STATUS_SUCCESS;
    }
    if (equal(name->Buffer, L"LastStep") || equal(name->Buffer, L"LastDecisionStep")) {
        WCHAR *stored = key == &keys[DECISION] ? decisionStep :
            equal(name->Buffer, L"LastStep") ? bootStep : earlyStep;
        assert(type == REG_SZ && bytes <= sizeof(bootStep));
        memcpy(stored, data, bytes);
        return STATUS_SUCCESS;
    }
    if (key == &keys[DECISION] && equal(name->Buffer, L"Pair") &&
        !NT_SUCCESS(writePairStatus)) return writePairStatus;
    v = value(key, name);
    if (v == &serviceValues[BOOT_ENTRY]) assert(!publisherStarts);
    if (v == &keys[ROOT].Route) promoted('R');
    assert(bytes <= sizeof(v->Data));
    memcpy(v->Data, data, bytes);
    v->Type = type;
    v->Bytes = bytes;
    return STATUS_SUCCESS;
}

NTSTATUS ZwDeleteValueKey(HANDLE key, PUNICODE_STRING name)
{
    VALUE *v = value(key, name);

    if (key == &keys[ENTRY_SERVICE]) {
        assert(v == &serviceValues[BOOT_FAIL_STEP] || v == &serviceValues[BOOT_FAIL_STATUS]);
    } else if (v == &routeSetBy) {
        assert(key == &keys[ROOT]);
        promoted('D');
    } else {
        assert(key == &keys[ROOT] && flushes && NT_SUCCESS(flushStatus));
        ++deleted;
        promoted('P');
    }
    if (!v->Bytes) return STATUS_OBJECT_NAME_NOT_FOUND;
    v->Bytes = 0;
    return STATUS_SUCCESS;
}

NTSTATUS ZwFlushKey(HANDLE key)
{
    assert(key == &keys[ROOT] && !keys[READY].Exists);
    assert(keys[ROOT].Route.Bytes || (*promotion && promotion[strlen(promotion) - 1] == 'D'));
    ++flushes;
    promoted('F');
    return flushStatus;
}

void ZwClose(HANDLE key) { assert(key && opened > 0); --opened; }

NTSTATUS KeDelayExecutionThread(int mode, BOOLEAN alertable, PLARGE_INTEGER time)
{
    assert(mode == KernelMode && !alertable && time->QuadPart == -1000000);
    ++waits;
    return STATUS_SUCCESS;
}

int KeGetCurrentIrql(void) { return PASSIVE_LEVEL; }
NTSTATUS ZwLoadDriver(PUNICODE_STRING name)
{
    assert(equal(name->Buffer, WK_WDF_OWNER_SERVICE));
    ++ownerQueries;
    return ownerAvailable ? STATUS_IMAGE_ALREADY_LOADED : STATUS_OBJECT_NAME_NOT_FOUND;
}

static NTSTATUS NTAPI resolve(PCSTR name, PVOID *address)
{
    (void)name;
    *address = NULL;
    return STATUS_INVALID_PARAMETER;
}

NTSTATUS IoGetDeviceObjectPointer(PUNICODE_STRING name, ACCESS_MASK access, PFILE_OBJECT *file,
                                    PDEVICE_OBJECT *device)
{
    assert(equal(name->Buffer, WK_WDF_OWNER_DEVICE) && access == FILE_READ_DATA);
    *file = (void *)&ownerAvailable;
    *device = (void *)&ownerAvailable;
    return STATUS_SUCCESS;
}

void KeInitializeEvent(KEVENT *event, int type, BOOLEAN set)
{
    assert(type == NotificationEvent);
    *event = set;
}

PIRP IoBuildDeviceIoControlRequest(ULONG code, PDEVICE_OBJECT device, PVOID input, ULONG inSize,
                                  PVOID output, ULONG outSize, BOOLEAN internal, KEVENT *event,
                                  IO_STATUS_BLOCK *result)
{
    assert(device && !input && !inSize && internal && !*event);
    assert(code == 0x80002000 && outSize == sizeof(WK_WDFH_V1));
    outputTable = output;
    ioResult = result;
    return (void *)&ownerAvailable;
}

NTSTATUS IoCallDriver(PDEVICE_OBJECT device, PIRP irp)
{
    assert(device && irp);
    outputTable->Size = sizeof(*outputTable) + ownerSizeAdjustment;
    outputTable->Version = ownerVersion;
    outputTable->ResolveWdfLdrExport = ownerNullCallback ? NULL : resolve;
    ioResult->Status = STATUS_SUCCESS;
    ioResult->Information = sizeof(*outputTable) | ownerInformationExtra;
    return STATUS_PENDING;
}

NTSTATUS KeWaitForSingleObject(KEVENT *event, int reason, int mode, BOOLEAN alertable,
                                PLARGE_INTEGER timeout)
{
    assert(event && reason == Executive && mode == KernelMode && !alertable && !timeout);
    return STATUS_SUCCESS;
}

void ObDereferenceObject(PFILE_OBJECT file) { assert(file); }

static void set(VALUE *value, PCWSTR text)
{
    value->Bytes = (length(text) + 1) * sizeof(WCHAR);
    value->Type = REG_SZ;
    memcpy(value->Data, text, value->Bytes);
}

static void reboot(void)
{
    unsigned i;
    assert(!opened);
    for (i = BOOT; i <= DECIDED; ++i) {
        keys[i].Exists = 0;
        keys[i].Route.Bytes = keys[i].Build.Bytes = 0;
    }
    waits = ownerQueries = ownerAvailable = flushes = deleted = 0;
    ownerVersion = 1;
    ownerInformationExtra = 0;
    ownerSizeAdjustment = ownerNullCallback = 0;
    flushStatus = createStatus = writePairStatus = readyStatus = STATUS_SUCCESS;
    openControlStatus = createBootStatus = STATUS_SUCCESS;
    bootMessages = ownerMessages = entered = publisherStarts = 0;
    bootStatus = decisionStatus = earlyStatus = 0;
    bootStep[0] = decisionStep[0] = earlyStep[0] = 0;
    promotion[0] = 0;
}

static ULONG serviceDword(const VALUE *value)
{
    ULONG data;

    assert(value->Type == REG_DWORD && value->Bytes == sizeof(data));
    memcpy(&data, value->Data, sizeof(data));
    return data;
}

static void checkServiceDiagnostics(void)
{
    DRIVER_OBJECT driver = {0};
    UNICODE_STRING path;
    const VALUE *marker = &serviceValues[BOOT_ENTRY];
    const VALUE *step = &serviceValues[BOOT_FAIL_STEP];
    const VALUE *status = &serviceValues[BOOT_FAIL_STATUS];
    const ULONG previousStatus = (ULONG)STATUS_INVALID_PARAMETER;

    RtlInitUnicodeString(&path, entryPath);
    reboot();
    assert(!marker->Bytes);
    openControlStatus = STATUS_ACCESS_DENIED;
    assert(DriverEntry(&driver, &path) == STATUS_ACCESS_DENIED);
    assert(serviceDword(marker) == 1 && serviceDword(status) == (ULONG)STATUS_ACCESS_DENIED);
    assert(step->Type == REG_SZ && step->Bytes == sizeof(L"OpenControl"));
    assert(equal(step->Data, L"OpenControl"));
    assert(!keys[BOOT].Exists && !bootStatus && !bootStep[0] && !driver.DriverUnload);

    reboot();
    assert(serviceDword(marker) == 1);
    createBootStatus = STATUS_INSUFFICIENT_RESOURCES;
    assert(DriverEntry(&driver, &path) == STATUS_INSUFFICIENT_RESOURCES);
    assert(serviceDword(status) == (ULONG)STATUS_INSUFFICIENT_RESOURCES);
    assert(step->Type == REG_SZ && step->Bytes == sizeof(L"CreateBoot"));
    assert(equal(step->Data, L"CreateBoot"));
    assert(!keys[BOOT].Exists && !bootStatus && !bootStep[0] && !driver.DriverUnload);

    reboot();
    assert(DriverEntry(&driver, &path) == STATUS_SUCCESS && driver.DriverUnload);
    assert(serviceDword(marker) == 1 && !step->Bytes && !status->Bytes);
    assert(keys[READY].Exists && !opened);

    reboot();
    keys[ENTRY_SERVICE].Exists = 0;
    openControlStatus = STATUS_ACCESS_DENIED;
    assert(DriverEntry(&driver, &path) == STATUS_ACCESS_DENIED);
    assert(!step->Bytes && !status->Bytes);

    reboot();
    serviceValues[BOOT_ENTRY].Bytes = 0;
    set(&serviceValues[BOOT_FAIL_STEP], L"PreviousStep");
    memcpy(serviceValues[BOOT_FAIL_STATUS].Data, &previousStatus, sizeof(previousStatus));
    serviceValues[BOOT_FAIL_STATUS].Bytes = sizeof(previousStatus);
    driver.DriverUnload = NULL;
    assert(DriverEntry(&driver, &path) == STATUS_SUCCESS && driver.DriverUnload);
    assert(keys[READY].Exists && !opened && !bootStatus && !bootStep[0]);
    assert(!marker->Bytes && serviceDword(status) == previousStatus);
    assert(step->Type == REG_SZ && step->Bytes == sizeof(L"PreviousStep"));
    assert(equal(step->Data, L"PreviousStep"));
    keys[ENTRY_SERVICE].Exists = 1;
}

int main(void)
{
    WK_WDF_BOOT boot;
    WK_WDFH_V1 table;
    WCHAR path[40];
    PCWSTR failureStep;
    int pair;
    unsigned i;

    checkServiceDiagnostics();
    reboot();
    assert(WkWdfReadBoot(&boot) == STATUS_IO_TIMEOUT && waits == 100);
#ifdef _WIN64
    reboot();
    assert(WkWdfChoosePair(&pair, &table) == STATUS_SUCCESS && pair == WK_WDF_MICROSOFT);
    assert(!waits && !ownerQueries && !keys[DECISION].Exists);
    keys[PUBLISHER].Exists = 1;
    assert(WkWdfChoosePair(&pair, &table) == STATUS_IO_TIMEOUT && waits == 100);
    keys[PUBLISHER].Exists = 0;
    keys[BOOT].Exists = 1;
    waits = 0;
    assert(WkWdfChoosePair(&pair, &table) == STATUS_IO_TIMEOUT && waits == 100);
    reboot();
#endif
    set(&kitRoot, L"\\??\\C:\\WDMKIT");
    assert(WkWdfReadKitRoot(&keys[ROOT], path, 40) == STATUS_SUCCESS);
    assert(equal(path, L"\\??\\C:\\WDMKIT"));
    set(&kitRoot, L"");
    assert(WkWdfReadKitRoot(&keys[ROOT], path, 40) == STATUS_INVALID_PARAMETER);
    set(&kitRoot, L"\\??\\UNC\\server\\share");
    assert(WkWdfReadKitRoot(&keys[ROOT], path, 40) == STATUS_INVALID_PARAMETER);
    set(&keys[ROOT].Pending, L"own");
    set(&keys[ROOT].Build, ACTIVE_BUILD);
    flushStatus = STATUS_ACCESS_DENIED;
    assert(WkWdfPublishBoot(&failureStep) == STATUS_ACCESS_DENIED);
#ifdef WK_WDF_HOST_ROUTE
    assert(equal(failureStep, L"FlushRouteSetBy"));
    assert(bootStatus == (ULONG)STATUS_ACCESS_DENIED && equal(bootStep, L"FlushRouteSetBy"));
    assert(flushes == 1 && !deleted && !keys[READY].Exists && bootMessages == 1);
    /* Not promoted: the route keeps no stale owner and stays as it was. */
    assert(!strcmp(promotion, "DF") && !keys[ROOT].Route.Bytes);
#else
    assert(equal(failureStep, L"FlushPromotedRoute"));
    assert(bootStatus == (ULONG)STATUS_ACCESS_DENIED && equal(bootStep, L"FlushPromotedRoute"));
#endif

    reboot();
    keys[BOOT].Exists = 1;
    assert(WkWdfPublishBoot(NULL) == STATUS_IO_TIMEOUT && waits == 100);
    assert(bootStatus == (ULONG)STATUS_IO_TIMEOUT && equal(bootStep, L"WaitBootReady"));
    assert(bootMessages == 1 && !opened);

    reboot();
    {
        DRIVER_OBJECT driver = {0};
        assert(DriverEntry(&driver, NULL) == STATUS_SUCCESS && flushes == sizeof(PROMOTED) / 3 && deleted == 1);
        assert(!driver.DriverUnload && !strcmp(promotion, PROMOTED));
    }
    set(&keys[ROOT].Pending, L"microsoft");
    set(&keys[ROOT].Build, NEXT_BUILD);
    assert(WkWdfPublishBoot(&failureStep) == STATUS_SUCCESS && deleted == 1 && !bootMessages);
    assert(!failureStep);
    assert(WkWdfReadBoot(&boot) == STATUS_SUCCESS && boot.Route == WK_WDF_OWN);
    assert(equal(boot.Build, ACTIVE_BUILD));
    assert(WkWdfChoosePair(&pair, &table) == STATUS_SUCCESS && pair == WK_WDF_MICROSOFT);
    assert(decisionStatus == (ULONG)STATUS_OBJECT_NAME_NOT_FOUND && equal(decisionStep, L"LoadOwner"));
    assert(ownerMessages == 1 && equal(loggedStep, decisionStep) && loggedStatus == decisionStatus);
    ownerAvailable = 1;
    assert(WkWdfChoosePair(&pair, &table) == STATUS_SUCCESS && pair == WK_WDF_MICROSOFT);
    assert(ownerQueries == 1);
    set(&keys[DECISION].Route, L"off");
    assert(WkWdfChoosePair(&pair, &table) == STATUS_INVALID_PARAMETER && ownerQueries == 1);
    keys[DECIDED].Exists = 0;
    assert(WkWdfChoosePair(&pair, &table) == STATUS_IO_TIMEOUT && waits == 100);

    reboot();
    assert(WkWdfPublishBoot(NULL) == STATUS_SUCCESS);
    assert(WkWdfReadBoot(&boot) == STATUS_SUCCESS && boot.Route == WK_WDF_MICROSOFT);
    assert(WkWdfChoosePair(&pair, &table) == STATUS_SUCCESS && pair == WK_WDF_MICROSOFT);
    assert(ownerQueries == 0);

    reboot();
    set(&keys[ROOT].Route, L"own");
    set(&keys[ROOT].Build, ACTIVE_BUILD);
    assert(WkWdfPublishBoot(NULL) == STATUS_SUCCESS);
    keys[BOOT].Build.Bytes -= sizeof(WCHAR);
    assert(WkWdfReadBoot(&boot) == STATUS_INVALID_PARAMETER);
    assert(WkWdfChoosePair(&pair, &table) == STATUS_INVALID_PARAMETER && !ownerQueries);
    set(&keys[BOOT].Build, ACTIVE_BUILD);
    ownerAvailable = 1;
    createStatus = STATUS_ACCESS_DENIED;
    assert(WkWdfChoosePair(&pair, &table) == STATUS_ACCESS_DENIED);
    assert(earlyStatus == (ULONG)STATUS_ACCESS_DENIED && equal(earlyStep, L"CreateDecision"));
    assert(!keys[DECISION].Exists && !ownerQueries);
    createStatus = STATUS_SUCCESS;
    assert(WkWdfChoosePair(&pair, &table) == STATUS_SUCCESS && pair == WK_WDF_OWN);
    assert(table.ResolveWdfLdrExport == resolve);
    ownerAvailable = 0;
    assert(WkWdfChoosePair(&pair, &table) == STATUS_OBJECT_NAME_NOT_FOUND && pair == WK_WDF_OWN);
    assert(decisionStatus == (ULONG)STATUS_OBJECT_NAME_NOT_FOUND && equal(decisionStep, L"LoadOwner"));
    assert(ownerQueries == 2 && equal(loggedStep, decisionStep) && loggedStatus == decisionStatus);

    for (i = 0; i < 2; ++i) {
        reboot();
        assert(WkWdfPublishBoot(NULL) == STATUS_SUCCESS);
        if (i) readyStatus = STATUS_ACCESS_DENIED;
        else writePairStatus = STATUS_ACCESS_DENIED;
        assert(WkWdfChoosePair(&pair, &table) == STATUS_ACCESS_DENIED);
        assert(ownerQueries == 1 && ownerMessages == 2 && !keys[DECIDED].Exists);
        assert(decisionStatus == (ULONG)STATUS_ACCESS_DENIED && loggedStatus == decisionStatus);
        assert(equal(decisionStep, i ? L"CreateDecisionReady" : L"WritePair") &&
               equal(loggedStep, decisionStep));
    }

    reboot();
    assert(WkWdfPublishBoot(NULL) == STATUS_SUCCESS);
    ownerAvailable = 1;
    ownerVersion = 2;
    assert(WkWdfChoosePair(&pair, &table) == STATUS_SUCCESS && pair == WK_WDF_MICROSOFT);

#ifdef _WIN64
    reboot();
    assert(WkWdfPublishBoot(NULL) == STATUS_SUCCESS);
    ownerAvailable = 1;
    /* Valid low bits must not hide a malformed native-width completion size. */
    ownerInformationExtra = (ULONG_PTR)1 << 32;
    assert(WkWdfChoosePair(&pair, &table) == STATUS_SUCCESS && pair == WK_WDF_MICROSOFT);

    reboot();
    assert(WkWdfPublishBoot(NULL) == STATUS_SUCCESS);
    ownerAvailable = 1;
    ownerSizeAdjustment = -4;  /* an x86-sized table with a successful completion */
    assert(WkWdfChoosePair(&pair, &table) == STATUS_SUCCESS && pair == WK_WDF_MICROSOFT);

    reboot();
    assert(WkWdfPublishBoot(NULL) == STATUS_SUCCESS);
    ownerAvailable = ownerNullCallback = 1;
    assert(WkWdfChoosePair(&pair, &table) == STATUS_SUCCESS && pair == WK_WDF_MICROSOFT);
#endif

    reboot();
    set(&keys[ROOT].Build, NEXT_BUILD);
    assert(WkWdfPublishBoot(&failureStep) == STATUS_OBJECT_NAME_NOT_FOUND);
    assert(failureStep && equal(failureStep, L"OpenActiveBuild"));
    assert(!keys[READY].Exists && entered == 1);
    reboot();
    set(&keys[ROOT].Route, L"invalid");
    assert(WkWdfPublishBoot(&failureStep) == STATUS_INVALID_PARAMETER);
    assert(failureStep && equal(failureStep, L"ReadRoute") && !keys[READY].Exists);
    reboot();
    keys[ROOT].Route.Bytes = 0;
    {
        DRIVER_OBJECT driver = {0};
        assert(DriverEntry(&driver, NULL) == STATUS_SUCCESS && driver.DriverUnload);
        driver.DriverUnload(&driver);
        assert(keys[READY].Exists && opened == 0);
    }
    assert(WkWdfReadBoot(&boot) == STATUS_SUCCESS && boot.Route == WK_WDF_OFF);
    assert(WkWdfChoosePair(&pair, &table) == STATUS_DEVICE_NOT_READY && !ownerQueries);
    assert(earlyStatus == (ULONG)STATUS_DEVICE_NOT_READY && equal(earlyStep, L"RouteOff"));
    /* The shared legacy predicate (wkwdflegacy.h): a partial or malformed
     * registration is none, so the capture stays off. */
    {
        static const PCWSTR malformed[] = { L"Wdf0100", L"Wdf01000x", L"Wdf01000" };
        unsigned i;
        for (i = 0; i < sizeof(malformed) / sizeof(malformed[0]); ++i) {
            reboot();
            keys[LEGACY].Exists = 1;
            keys[MSSERVICE].Exists = i != 2;
            set(&keys[LEGACY].Route, malformed[i]);
            assert(WkWdfPublishBoot(NULL) == STATUS_SUCCESS);
            assert(WkWdfReadBoot(&boot) == STATUS_SUCCESS && boot.Route == WK_WDF_OFF);
        }
        reboot();
        set(&keys[LEGACY].Route, L"Wdf01000");
        keys[LEGACY].Route.Type = REG_SZ + 1; /* REG_EXPAND_SZ */
        keys[MSSERVICE].Exists = 1;
        assert(WkWdfPublishBoot(NULL) == STATUS_SUCCESS);
        assert(WkWdfReadBoot(&boot) == STATUS_SUCCESS && boot.Route == WK_WDF_OFF);
    }
    reboot();
    keys[LEGACY].Exists = keys[MSSERVICE].Exists = 1;
    set(&keys[LEGACY].Route, L"Wdf01000");
    assert(WkWdfPublishBoot(NULL) == STATUS_SUCCESS);
    assert(WkWdfReadBoot(&boot) == STATUS_SUCCESS && boot.Route == WK_WDF_MICROSOFT);
    assert(!opened);
    keys[LEGACY].Exists = keys[MSSERVICE].Exists = 0;
    keys[LEGACY].Route.Bytes = 0;

    /* A promotion drops WKWDFX's mark before the route changes, for the
     * same value too: the promoted selection is the user's. */
    reboot();
    set(&keys[ROOT].Route, L"own");
    set(&routeSetBy, L"wkwdfx");
    set(&keys[ROOT].Pending, L"own");
    set(&keys[ROOT].Build, ACTIVE_BUILD);
    assert(WkWdfPublishBoot(NULL) == STATUS_SUCCESS);
    assert((!routeSetBy.Bytes) == (sizeof(PROMOTED) > 4) && !keys[ROOT].Pending.Bytes && !strcmp(promotion, PROMOTED));
    assert(WkWdfReadBoot(&boot) == STATUS_SUCCESS && boot.Route == WK_WDF_OWN);
    /* A capture with nothing pending keeps the mark. */
    reboot();
    set(&routeSetBy, L"wkwdfx");
    assert(WkWdfPublishBoot(NULL) == STATUS_SUCCESS && routeSetBy.Bytes && !*promotion);

    /* A pending microsoft is promoted though the own route it replaces has
     * lost its build registration and its ActiveBuild. */
    reboot();
    set(&keys[ROOT].Route, L"own");
    set(&routeSetBy, L"wkwdfx");
    set(&keys[ROOT].Pending, L"microsoft");
    keys[ROOT].Build.Bytes = 0;
    keys[BUILD].Exists = 0;
    assert(WkWdfPublishBoot(&failureStep) == STATUS_SUCCESS && !failureStep);
    assert(equal(keys[ROOT].Route.Data, L"microsoft") && !keys[ROOT].Pending.Bytes);
    assert((!routeSetBy.Bytes) == (sizeof(PROMOTED) > 4) && !strcmp(promotion, PROMOTED));
    assert(WkWdfReadBoot(&boot) == STATUS_SUCCESS && boot.Route == WK_WDF_MICROSOFT);
    keys[BUILD].Exists = 1;
    /* A pending own still needs its build before anything is promoted. */
    reboot();
    set(&keys[ROOT].Route, L"microsoft");
    set(&keys[ROOT].Pending, L"own");
    set(&keys[ROOT].Build, NEXT_BUILD);
    assert(WkWdfPublishBoot(&failureStep) == STATUS_OBJECT_NAME_NOT_FOUND);
    assert(equal(failureStep, L"OpenActiveBuild") && !*promotion && keys[ROOT].Pending.Bytes);
    keys[ROOT].Pending.Bytes = 0;
    puts("KMDF boot capture and owner election tests passed");
    return 0;
}
