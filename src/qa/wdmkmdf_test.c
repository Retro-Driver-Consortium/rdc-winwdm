/* Host reading of the portable KMDF services (record 0084, section 6).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wdmkmdf.h"
#include "wdmsd.h"

static int checks, failures;
#define CHECK(expr) do { \
    ++checks; \
    if (!(expr)) { \
        fprintf(stderr, "%d: %s\n", __LINE__, #expr); \
        ++failures; \
    } \
} while (0)

static int same(const char *left, const char *right) { return strcmp(left, right) == 0; }
static PVOID api(const char *name) { return WkKmdfLookup(TRUE, name, same); }

static ULONG selectedLevel, allocatedPool, allocatedSize;
static BOOLEAN failAllocation;
static PVOID userInput;
static PDEVICE_OBJECT shutdownDevice;

ULONG WkKmdfSelectedLevel(VOID) { return selectedLevel; }

NTSTATUS NTAPI WkKmdfRegisterLastChanceShutdown(PDEVICE_OBJECT device)
{
    shutdownDevice = device;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI WkKmdfQuerySystemInformation(ULONG infoClass, PVOID buffer, ULONG size, PULONG returned)
{
    if (infoClass != 1) return STATUS_NOT_SUPPORTED;
    *returned = sizeof(ULONG);
    if (size < *returned) return STATUS_INFO_LENGTH_MISMATCH;
    *(PULONG)buffer = 1;
    return STATUS_SUCCESS;
}

static volatile KIRQL WkIrql = PASSIVE_LEVEL;
static BOOLEAN dbcs;

ULONG WkPlatBcsToUni(PWSTR target, PUCHAR source, ULONG bytes)
{
    CHECK(WkIrql == PASSIVE_LEVEL);
    if (dbcs && source[0] == 0x81) {
        if (bytes == 1) {
            CHECK(source[1] == 0);
            *target = 0xfffd;
            return 2;
        }
        CHECK(bytes == 2);
        if (source[1] == 0) {
            *target = 0xfffd;
            return 1;
        }
        CHECK(source[1] == 0x41);
        *target = 0x3001;
    } else {
        CHECK(bytes == 1);
        *target = source[0] == 0x80 ? 0x20ac : source[0];
    }
    return 0;
}

#include "wdmkmdf_ansi_under_test.h"

PVOID WkKmdfAllocateSecurityDescriptor(ULONG pool, ULONG size)
{
    allocatedPool = pool;
    allocatedSize = size;
    return failAllocation ? NULL : malloc(size);
}

NTSTATUS WkKmdfCaptureUserSecurityDescriptor(PVOID input, ULONG pool, PVOID *output)
{
    userInput = input;
    allocatedPool = pool;
    *output = NULL;
    return STATUS_NOT_SUPPORTED;
}

void *WkSdAllocate(unsigned long bytes) { return malloc(bytes); }
void WkSdFree(void *block) { free(block); }
void WkSdLock(void) { }
void WkSdUnlock(void) { }

typedef BOOLEAN (NTAPI *GET_VERSION)(PULONG, PULONG, PULONG, PUNICODE_STRING);
typedef NTSTATUS (NTAPI *GET_SID)(const void *, PVOID *, PBOOLEAN);
typedef NTSTATUS (NTAPI *GET_ACL)(const void *, PBOOLEAN, PVOID *, PBOOLEAN);
typedef ULONG (NTAPI *SID_LENGTH)(const void *);
typedef NTSTATUS (NTAPI *ADD_ACE)(PVOID, ULONG, ACCESS_MASK, const void *);
typedef NTSTATUS (NTAPI *MAKE_RELATIVE)(const void *, PVOID, PULONG);
typedef NTSTATUS (NTAPI *CAPTURE)(PVOID, KPROCESSOR_MODE, ULONG, BOOLEAN, PVOID *);

static void testExports(void)
{
    typedef KAFFINITY (NTAPI *QUERY_ACTIVE_PROCESSORS)(VOID);
    const CCHAR *processors = api("KeNumberProcessors");
    QUERY_ACTIVE_PROCESSORS active = (QUERY_ACTIVE_PROCESSORS)api("KeQueryActiveProcessors");
    const WK_RTL_EXPORT *entry;
    const ULONG_PTR *bugCheck = api("KiBugCheckData");
    const BOOLEAN *debugger = api("KdDebuggerEnabled");
    PVOID const *deviceType = api("IoDeviceObjectType");
    /* Read the WDK 7.1 SE_EXPORTS prefix using its LUID and pointer slots. */
    typedef struct { ULONG Privileges[23][2]; const UCHAR *Sid[19]; } SE_PREFIX;
    const SE_PREFIX *const *security = api("SeExports");
    static const UCHAR world[] = { 1, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0 };
    static const UCHAR system[] = { 1, 1, 0, 0, 0, 0, 0, 5, 18, 0, 0, 0 };
    static const UCHAR admins[] = { 1, 2, 0, 0, 0, 0, 0, 5, 32, 0, 0, 0, 32, 2, 0, 0 };
    unsigned i;

    for (entry = WkKmdfExports; entry->Name; ++entry) {
        CHECK(entry->Address && api(entry->Name) == entry->Address);
        CHECK(!same(entry->Name, "PsGetVersion"));
        CHECK(!WkKmdfLookup(FALSE, entry->Name, same));
    }
    CHECK(entry - WkKmdfExports == 21 && !entry->Address);
    CHECK(processors && *processors == 1);
    CHECK(active && active() == 1);
    CHECK(!api("KeSetTargetProcessorDpc"));
    CHECK(!api("KeSetImportanceDpc"));
    CHECK(!api("MmLockPagableSectionByHandle"));
    CHECK(!api("RtlGetVersion"));
    CHECK(debugger && !*debugger);
    WkKmdfDebuggerEnabled = TRUE;
    CHECK(debugger && *debugger == TRUE);
    CHECK(bugCheck == WkKmdfBugCheckData);
    for (i = 0; bugCheck && i < 5; ++i) CHECK(!bugCheck[i]);
    for (i = 0; i < 5; ++i) WkKmdfBugCheckData[i] = 0x1234 + i;
    for (i = 0; bugCheck && i < 5; ++i) CHECK(bugCheck[i] == 0x1234 + i);
    CHECK(deviceType == &WkKmdfDeviceObjectType && !*deviceType);
    WkKmdfDeviceObjectType = &checks;
    CHECK(deviceType && *deviceType == &checks);
    CHECK(security && *security);
    if (security && *security) {
        CHECK((*security)->Privileges[0][0] == 2 && (*security)->Privileges[0][1] == 0);
        CHECK(!memcmp((*security)->Sid[1], world, sizeof(world)));
        CHECK(!memcmp((*security)->Sid[10], system, sizeof(system)));
        CHECK(!memcmp((*security)->Sid[11], admins, sizeof(admins)));
    }
}

static void testVersion(void)
{
    static const ULONG levels[][4] = {
        { 0x110, 5, 0, 2195 }, { 0x120, 5, 1, 2600 }, { 0x600, 6, 1, 7601 }
    };
    unsigned i;
    for (i = 0; i < sizeof(levels) / sizeof(levels[0]); ++i) {
        ULONG major = 0, minor = 0, build = 0;
        UNICODE_STRING csd = { 99, 99, NULL };
        GET_VERSION get;
        selectedLevel = levels[i][0];
        CHECK(!WkKmdfLookup(FALSE, "PsGetVersion", same));
        get = (GET_VERSION)api("PsGetVersion");
        CHECK(get != NULL);
        if (!get) continue;
        CHECK(!get(&major, &minor, &build, &csd));
        CHECK(major == levels[i][1] && minor == levels[i][2] && build == levels[i][3]);
        if (selectedLevel == 0x600) {
            CHECK(csd.Length == 28 && csd.MaximumLength == 30);
            CHECK(csd.Buffer && csd.Buffer[13] == '1' && !csd.Buffer[14]);
        } else {
            CHECK(csd.Length == 0 && csd.MaximumLength == 0 && !csd.Buffer);
        }
        CHECK(!get(NULL, NULL, NULL, NULL));
    }
}

static void testSecurity(void)
{
    typedef struct {
        UCHAR Revision, Reserved;
        USHORT Control;
        PVOID Owner, Group, Sacl, Dacl;
    } ABSOLUTE;
    ULONG owner[] = { 0x00000101, 0x05000000, 18 };
    ULONG group[] = { 0x00000201, 0x05000000, 32, 545 };
    ULONG acl[13] = { 0x00340002, 0 };
    ABSOLUTE sd = { 1, 0, 0x001d, owner, group, NULL, acl };
    ULONG buffer[32], size;
    WK_SD_RELATIVE *relative = (PVOID)buffer;
    struct {
        WK_SD_RELATIVE Sd;
        ULONG Gap[3], Sid[3];
    } gapped = { { 1, 0, WK_SD_SELF_RELATIVE, 32, 32, 0, 0 },
                 { 0, 0, 0 }, { 0x00000101, 0x05000000, 18 } };
    GET_SID getOwner = (GET_SID)api("RtlGetOwnerSecurityDescriptor");
    GET_SID getGroup = (GET_SID)api("RtlGetGroupSecurityDescriptor");
    GET_ACL getDacl = (GET_ACL)api("RtlGetDaclSecurityDescriptor");
    GET_ACL getSacl = (GET_ACL)api("RtlGetSaclSecurityDescriptor");
    SID_LENGTH lengthSid = (SID_LENGTH)api("RtlLengthSid");
    ADD_ACE add = (ADD_ACE)api("RtlAddAccessAllowedAce");
    MAKE_RELATIVE convert = (MAKE_RELATIVE)api("RtlAbsoluteToSelfRelativeSD");
    CAPTURE capture = (CAPTURE)api("SeCaptureSecurityDescriptor");
    PVOID part, copy;
    BOOLEAN present, defaulted;

    CHECK(lengthSid(owner) == 12 && lengthSid(group) == 16);
    CHECK(getOwner(&sd, &part, &defaulted) == STATUS_SUCCESS && part == owner && defaulted);
    CHECK(getGroup(&sd, &part, &defaulted) == STATUS_SUCCESS && part == group && !defaulted);
    CHECK(getDacl(&sd, &present, &part, &defaulted) == STATUS_SUCCESS &&
          present && part == acl && defaulted);
    CHECK(getSacl(&sd, &present, &part, &defaulted) == STATUS_SUCCESS &&
          present && !part && !defaulted);
    sd.Control &= ~WK_SD_SACL_PRESENT;
    part = acl;
    defaulted = TRUE;
    CHECK(getSacl(&sd, &present, &part, &defaulted) == STATUS_SUCCESS &&
          !present && part == acl && defaulted);
    sd.Revision = 2;
    CHECK(getOwner(&sd, &part, &defaulted) == (NTSTATUS)0xc0000058L);
    sd.Revision = 1;
    CHECK(add(acl, 2, 0x12345678, owner) == STATUS_SUCCESS);
    CHECK(acl[1] == 1 && acl[2] == 0x00140000 && acl[3] == 0x12345678);
    CHECK(!memcmp(acl + 4, owner, sizeof(owner)));
    CHECK(add(acl, 4, 0x11223344, group) == STATUS_SUCCESS);
    CHECK(acl[0] == 0x00340004 && acl[1] == 2 &&
          acl[7] == 0x00180000 && acl[8] == 0x11223344);
    CHECK(!memcmp(acl + 9, group, sizeof(group)));
    CHECK(add(acl, 2, 0, owner) == (NTSTATUS)0xc0000099L && acl[1] == 2);
    acl[2] = 0x00130000;
    CHECK(add(acl, 2, 0, owner) == (NTSTATUS)0xc0000077L && acl[1] == 2);
    acl[2] = 0x00140000;
    owner[0] = 0x00001001;
    CHECK(add(acl, 2, 0, owner) == (NTSTATUS)0xc0000078L && acl[1] == 2);
    owner[0] = 0x00000101;

    size = 0;
    CHECK(convert(&sd, NULL, &size) == STATUS_BUFFER_TOO_SMALL && size == 100);
    memset(buffer, 0xa5, sizeof(buffer));
    --size;
    CHECK(convert(&sd, relative, &size) == STATUS_BUFFER_TOO_SMALL && size == 100);
    CHECK(buffer[0] == 0xa5a5a5a5);
    CHECK(convert(&sd, relative, &size) == STATUS_SUCCESS);
    CHECK(relative->Control == (sd.Control | WK_SD_SELF_RELATIVE) && relative->Sacl == 0);
    CHECK(relative->Dacl == 20 && relative->Owner == 72 && relative->Group == 84);
    CHECK(getDacl(relative, &present, &part, &defaulted) == STATUS_SUCCESS &&
          present && defaulted && part == buffer + 5 && !memcmp(part, acl, sizeof(acl)));
    CHECK(getOwner(relative, &part, &defaulted) == STATUS_SUCCESS &&
          defaulted && part == buffer + 18 && !memcmp(part, owner, sizeof(owner)));
    CHECK(getGroup(relative, &part, &defaulted) == STATUS_SUCCESS &&
          !defaulted && part == buffer + 21 && !memcmp(part, group, sizeof(group)));
    CHECK(convert(relative, NULL, &size) == (NTSTATUS)0xc00000e7L);

    CHECK(capture(&sd, KernelMode, 1, FALSE, &copy) == STATUS_SUCCESS && copy == &sd);
    CHECK(capture(&sd, KernelMode, 1, TRUE, &copy) == STATUS_SUCCESS && copy && copy != &sd);
    CHECK(allocatedPool == 1 && allocatedSize == size && copy && !memcmp(copy, relative, size));
    free(copy);
    CHECK(capture(&gapped, KernelMode, 0, TRUE, &copy) == STATUS_SUCCESS && copy && copy != &gapped);
    CHECK(allocatedSize == sizeof(gapped) && copy && !memcmp(copy, &gapped, sizeof(gapped)));
    free(copy);
    gapped.Sd.Owner = 0xfffffffc;
    CHECK(capture(&gapped, KernelMode, 0, TRUE, &copy) == (NTSTATUS)0xc0000079L && !copy);
    failAllocation = TRUE;
    CHECK(capture(&sd, KernelMode, 0, TRUE, &copy) == STATUS_INSUFFICIENT_RESOURCES && !copy);
    CHECK(capture(NULL, KernelMode, 0, TRUE, &copy) == STATUS_SUCCESS && !copy);
    CHECK(capture(&sd, UserMode, 1, FALSE, &copy) == STATUS_NOT_SUPPORTED &&
          !copy && userInput == &sd && allocatedPool == 1);
}

static void testBackendCalls(void)
{
    typedef NTSTATUS (NTAPI *REGISTER)(PDEVICE_OBJECT);
    typedef NTSTATUS (NTAPI *QUERY)(ULONG, PVOID, ULONG, PULONG);
    typedef WCHAR (NTAPI *ANSI_CHAR)(PUCHAR *);
    typedef NTSTATUS (NTAPI *OPEN)(PVOID, ULONG, PVOID, ACCESS_MASK, PVOID, KPROCESSOR_MODE, PHANDLE);
    typedef NTSTATUS (NTAPI *SET_SECURITY)(HANDLE, ULONG, PVOID);
    REGISTER reg = (REGISTER)api("IoRegisterLastChanceShutdownNotification");
    QUERY query = (QUERY)api("ZwQuerySystemInformation");
    ANSI_CHAR ansi = (ANSI_CHAR)api("RtlAnsiCharToUnicodeChar");
    OPEN open = (OPEN)api("ObOpenObjectByPointer");
    SET_SECURITY set = (SET_SECURITY)api("ZwSetSecurityObject");
    DEVICE_OBJECT device;
    ULONG data = 0, length = 0;
    UCHAR chars[] = { 'a', 0x80 };
    UCHAR pair[] = { 0x81, 0x41, 0x81, 0 };
    PUCHAR cursor = chars;
    HANDLE handle = &device;

    CHECK(reg(&device) == STATUS_SUCCESS && shutdownDevice == &device);
    CHECK(query(9, &data, sizeof(data), &length) == STATUS_NOT_SUPPORTED);
    CHECK(query(1, &data, 0, &length) == STATUS_INFO_LENGTH_MISMATCH && length == 4);
    CHECK(query(1, &data, sizeof(data), &length) == STATUS_SUCCESS && data == 1);
    CHECK(ansi(&cursor) == 'a' && cursor == chars + 1);
    CHECK(ansi(&cursor) == 0x20ac && cursor == chars + 2);
    dbcs = TRUE;
    cursor = pair;
    CHECK(ansi(&cursor) == 0x3001 && cursor == pair + 2);
    CHECK(ansi(&cursor) == ' ' && cursor == pair + 4);
    WkIrql = APC_LEVEL;
    cursor = pair;
    CHECK(ansi(&cursor) == '?' && cursor == pair + 1);
    WkIrql = PASSIVE_LEVEL;
    CHECK(open(&device, 0, NULL, 0, NULL, KernelMode, &handle) == STATUS_NOT_SUPPORTED);
    CHECK(handle == &device);
    CHECK(set(NULL, 0, NULL) == STATUS_SUCCESS);
}

int main(void)
{
    testExports();
    testVersion();
    testSecurity();
    testBackendCalls();
    printf("wdmkmdf_test: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
