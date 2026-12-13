/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define main objectFixture
#include "vmm_obj_test.c"
#undef main
#include "wdmsd.h"

static int failDescriptor, cacheDepth, sehNarrowed = 1, sehActive = 1;
int WkSehNarrowed(void) { return sehNarrowed; }
int WkSehActive(void) { return sehActive; }

/* The real timer code is linked for create and close, without running a pass. */
ULONG WkPlat31WdmLevel(VOID) { return WK_WDM_IMPLEMENTED_OPTED; }
ULONG WkPlatMilliseconds(VOID) { return 0; }
ULONGLONG WkPlatBootSystemTime(VOID) { return 0; }
ULONG_PTR WkPlatCurrentThread(VOID) { return 1; }
ULONG WK_CDECL WkVmmThreadExecTime(ULONG_PTR thread) { (void)thread; return 0; }
VOID WkPlatRequestPass(VOID) { abort(); }
VOID WkPlatArmTimer(ULONG ms) { (void)ms; abort(); }
BOOLEAN WkPlatHalt(ULONG token, BOOLEAN *advanced) { (void)token; (void)advanced; abort(); }
PVOID WkPlatNewContext(ULONG bytes, VOID (*entry)(VOID)) { (void)bytes; (void)entry; abort(); }
VOID WkPlatFreeContext(PVOID context) { (void)context; abort(); }
VOID WkPlatSwitch(PVOID from, PVOID to) { (void)from; (void)to; abort(); }
VOID WkPlatContextLimits(PVOID context, ULONG_PTR *low, ULONG_PTR *high)
{
    (void)context; (void)low; (void)high; abort();
}
void WkExRaiseStatus(unsigned long status) { (void)status; abort(); }

void *WkSdAllocate(unsigned long bytes)
{
    if (failDescriptor && !--failDescriptor) return NULL;
    return WkPoolAllocate(bytes);
}
void WkSdFree(void *p) { WkPoolFree(p); }
void WkSdLock(void) { CHECK(cacheDepth++ == 0); }
void WkSdUnlock(void) { CHECK(--cacheDepth == 0); }
void *WkRtlAllocate(unsigned long bytes) { return WkPoolAllocate(bytes); }
void WkRtlPureCall(void) { CHECK(FALSE); }

typedef NTSTATUS (*GET)(PVOID, PVOID *, PBOOLEAN);
typedef VOID (*RELEASE)(PVOID, BOOLEAN);

static PVOID lookup(const WK_EXPORT *entry, const char *name)
{
    for (; entry->Name; ++entry)
        if (!strcmp(entry->Name, name)) return entry->Address;
    abort();
}

static PVOID rtl(const char *name)
{
    const WK_RTL_EXPORT *entry;
    for (entry = WkRtlExports; entry->Name; ++entry)
        if (!strcmp(entry->Name, name)) return entry->Address;
    abort();
}

static void checkCreates(PVOID input, const void *expected, size_t size, int failOn)
{
    typedef NTSTATUS (*DIRECTORY)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES);
    typedef NTSTATUS (*CALLBACK)(PCALLBACK_OBJECT *, POBJECT_ATTRIBUTES, BOOLEAN, BOOLEAN);
    typedef NTSTATUS (*TIMER)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, TIMER_TYPE);
    typedef NTSTATUS (*CLOSE)(HANDLE);
    DIRECTORY directory = (DIRECTORY)find("ZwCreateDirectoryObject");
    CALLBACK callback = (CALLBACK)find("ExCreateCallback");
    TIMER timer = (TIMER)lookup(WkPrivateTimerExports, "ZwCreateTimer");
    CLOSE close = (CLOSE)find("ZwClose");
    GET get = (GET)find("ObGetObjectSecurity");
    RELEASE release = (RELEASE)find("ObReleaseObjectSecurity");
    OBJECT_ATTRIBUTES attributes = {0};
    unsigned int i;

    attributes.Length = sizeof(attributes);
    attributes.SecurityDescriptor = input;
    for (i = 0; i < 3; ++i) {
        HANDLE handle = NULL;
        ULONG_PTR value = 0;
        PCALLBACK_OBJECT cb = NULL;
        PVOID object = NULL, descriptor = NULL;
        BOOLEAN allocated = TRUE;
        NTSTATUS status;
        long baseline = blocksOut;

        failDescriptor = failOn;
        if (i == 0) {
            status = directory(&handle, 0, &attributes);
            if (NT_SUCCESS(status) && WkHandleLookup(handle, WK_HANDLE_OBJECT, &value))
                object = (PVOID)value;
        } else if (i == 1) {
            status = callback(&cb, &attributes, TRUE, TRUE);
            object = cb;
        } else {
            status = timer(&handle, 1, &attributes, NotificationTimer);
            if (NT_SUCCESS(status))
                CHECK(WkVxdReferencePrivateTimer(handle, 0, NULL, KernelMode, &object, NULL) == STATUS_SUCCESS);
        }
        CHECK(status == STATUS_SUCCESS && object);
        if (object)
            CHECK(get(object, &descriptor, &allocated) == STATUS_SUCCESS && !allocated);
        if (handle) CHECK(close(handle) == STATUS_SUCCESS);
        if (object && i != 0) WkObjectDereference(object);
        CHECK(expected ? descriptor && !memcmp(descriptor, expected, size) : !descriptor);
        release(descriptor, allocated);
        CHECK(!failDescriptor && blocksOut == baseline && !cacheDepth);
    }
}

int main(void)
{
    typedef NTSTATUS (*INIT_SD)(PVOID, ULONG);
    typedef NTSTATUS (*SET_DACL)(PVOID, BOOLEAN, PVOID, BOOLEAN);
    INIT_SD initSd = (INIT_SD)rtl("RtlCreateSecurityDescriptor");
    SET_DACL setDacl = (SET_DACL)rtl("RtlSetDaclSecurityDescriptor");
    GET get = (GET)find("ObGetObjectSecurity");
    RELEASE release = (RELEASE)find("ObReleaseObjectSecurity");
    unsigned char before[20] = {1, 0, 0, 0x80};
    unsigned char after[20] = {1, 0, 4, 0x80};
    ULONG_PTR absolute[5];
    unsigned char invalid[20] = {2, 0, 0, 0x80};
    unsigned char dacl[8] = {2, 0, 8};
    unsigned char malformedAcl[8] = {1, 0, 8};
    unsigned char oversizedAcl[8] = {2, 0, 0xfc, 0xff};
    struct {
        WK_SD_RELATIVE Header;
        unsigned char Dacl[8];
    } relative = { {1, 0, WK_SD_SELF_RELATIVE | WK_SD_DACL_PRESENT, 0, 0, 0, sizeof(WK_SD_RELATIVE)}, {2, 0, 8} };
    WK_SD_RELATIVE oversizedRelative = {1, 0, WK_SD_SELF_RELATIVE | WK_SD_DACL_PRESENT, 0, 0, 0, 65536};
    UNICODE_STRING name;
    UCHAR kind;
    PVOID old, latest, descriptor;
    BOOLEAN allocated = TRUE;
    PVOID object = WkObjectCreate(16, WK_OBJECT_OTHER, NULL);
    PVOID second = WkObjectCreate(16, WK_OBJECT_OTHER, NULL);

    CHECK(object && second);
    CHECK(get(object, &descriptor, &allocated) == STATUS_SUCCESS && !descriptor && !allocated);
    release(NULL, FALSE);
    release(NULL, TRUE);
    CHECK(WkObjectSetSecurity(NULL, before) == STATUS_OBJECT_TYPE_MISMATCH);
    CHECK(WkObjectSetSecurity(object, before) == STATUS_SUCCESS);
    CHECK(get(object, &old, &allocated) == STATUS_SUCCESS && old && !allocated);
    CHECK(WkObjectSetSecurity(second, before) == STATUS_SUCCESS);
    CHECK(get(second, &descriptor, &allocated) == STATUS_SUCCESS && descriptor == old && !allocated);
    release(descriptor, allocated);

    failDescriptor = 1;
    CHECK(WkObjectSetSecurity(object, after) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(get(object, &descriptor, &allocated) == STATUS_SUCCESS && descriptor == old && !allocated);
    release(descriptor, allocated);
    failDescriptor = 0;
    CHECK(WkObjectSetSecurity(object, invalid) == STATUS_INVALID_PARAMETER);
    CHECK(WkObjectSetSecurity(object, after) == STATUS_SUCCESS);
    CHECK(get(object, &latest, &allocated) == STATUS_SUCCESS && latest && latest != old && !allocated);
    CHECK(WkObjectSetSecurity(second, NULL) == STATUS_SUCCESS);
    WkObjectDereference(second);
    WkObjectDereference(object);
    CHECK(blocksOut == 2 && !memcmp(old, before, sizeof before) && !memcmp(latest, after, sizeof after));
    release(old, FALSE);
    release(latest, FALSE);
    release(WkPoolAllocate(20), TRUE);
    CHECK(!blocksOut && !cacheDepth);
    /* Populate the permanent system directories before measuring cleanup. */
    CHECK(WkNameForObject(NULL, &name, &kind, &descriptor) == STATUS_SUCCESS);
    CHECK(initSd(absolute, 1) == STATUS_SUCCESS);
    CHECK(setDacl(absolute, TRUE, dacl, FALSE) == STATUS_SUCCESS);
    checkCreates(absolute, &relative, sizeof(relative), 0);
    checkCreates(&relative, &relative, sizeof(relative), 0);
    checkCreates(invalid, NULL, 0, 0);
    CHECK(setDacl(absolute, TRUE, malformedAcl, FALSE) == STATUS_SUCCESS);
    checkCreates(absolute, NULL, 0, 0);
    CHECK(setDacl(absolute, TRUE, oversizedAcl, FALSE) == STATUS_SUCCESS);
    checkCreates(absolute, NULL, 0, 0);
    checkCreates(&oversizedRelative, NULL, 0, 0);
    checkCreates(&relative, NULL, 0, 1);
    checkCreates(&relative, NULL, 0, 2);
    sehNarrowed = 0;
    checkCreates((PVOID)1, NULL, 0, 0);
    sehNarrowed = 1;
    sehActive = 0;
    checkCreates((PVOID)1, NULL, 0, 0);
    sehActive = 1;
    vmmVersion = 0x030a;
    sehNarrowed = 0;
    CHECK(setDacl(absolute, TRUE, dacl, FALSE) == STATUS_SUCCESS);
    checkCreates(absolute, NULL, 0, 0);
    checkCreates((PVOID)1, NULL, 0, 0);
    printf("wdxpsecurity_test: %d of %d checks passed\n", checks - failures, checks);
    return failures != 0;
}
