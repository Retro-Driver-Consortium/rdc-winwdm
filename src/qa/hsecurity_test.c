/* Host regressions for NT security services and timer compatibility.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef void VOID, *PVOID, *PSECURITY_DESCRIPTOR, *PACL;
typedef uint8_t UCHAR, BOOLEAN, *PBOOLEAN;
typedef uint16_t USHORT;
typedef uint32_t ULONG;
typedef uintptr_t ULONG_PTR;
typedef int32_t NTSTATUS;
#define NT_SUCCESS(s) ((s) >= 0)
#define SECURITY_DESCRIPTOR_REVISION 1
#define STATUS_SUCCESS                 ((NTSTATUS)0)
#define STATUS_ACCESS_VIOLATION        ((NTSTATUS)0xc0000005)
#define STATUS_UNKNOWN_REVISION        ((NTSTATUS)0xc0000058)
#define STATUS_INVALID_ACL             ((NTSTATUS)0xc0000077)
#define STATUS_INVALID_SID             ((NTSTATUS)0xc0000078)
#define STATUS_INVALID_SECURITY_DESCR  ((NTSTATUS)0xc0000079)
#define STATUS_INSUFFICIENT_RESOURCES  ((NTSTATUS)0xc000009a)
#include "../host/hsdcapture.h"
#include "../host/hzwservice.h"
#include "../host/hsynctimer.h"

static void service(void)
{
    const UCHAR expected[] = {0xb8, 0x96, 0, 0, 0, 0x8d, 0x54, 0x24, 4, 0xcd, 0x2e, 0xc2, 12, 0};
    const WH_ZW_ANCHOR anchors[] = {{11, 0x1001}, {19, 0x1002}, {114, 0x1003}, {176, 0x1004}};
    ULONG words[512] = {0}, slot;
    UCHAR stub[WH_ZW_STUB_BYTES];
    unsigned i;
    WhEncodeZw(stub, 150, 12);
    assert(!memcmp(stub, expected, sizeof(expected)));
    assert(WhDecodeZw(stub, 12, &slot) && slot == 150);
    assert(!WhDecodeZw(stub, 4, &slot));
    stub[9] ^= 1;
    assert(!WhDecodeZw(stub, 12, &slot));
    for (i = 0; i < WH_ZW_ANCHORS; ++i) words[8 + anchors[i].Slot] = anchors[i].Address;
    words[158] = 0x1005;
    assert(WhFindZwSlot(words, 512, anchors, 0x1005, &slot) && slot == 150);
    assert(!WhFindZwSlot(words, 184, anchors, 0x1005, &slot));
    words[159] = 0x1005;
    assert(!WhFindZwSlot(words, 512, anchors, 0x1005, &slot));
    words[159] = 0;
    memcpy(words + 200, words, 185 * sizeof(words[0]));
    assert(!WhFindZwSlot(words, 512, anchors, 0x1005, &slot));
    memset(words + 200, 0, 185 * sizeof(words[0]));
    words[8 + anchors[1].Slot] = 0;
    assert(!WhFindZwSlot(words, 512, anchors, 0x1005, &slot));
}

typedef struct {
    int Live, Reads, Fault, FailAlloc, Change;
} CAPTURE_TEST;

static NTSTATUS readBytes(PVOID context, PVOID to, const VOID *from, ULONG size, ULONG alignment)
{
    CAPTURE_TEST *t = context;
    assert((alignment == 1 || alignment == 4) && !(size && ((ULONG_PTR)from & (alignment - 1))));
    if (++t->Reads == t->Fault) return STATUS_ACCESS_VIOLATION;
    memcpy(to, from, size);
    if (t->Live && t->Change) ((UCHAR *)to)[2] ^= 0x20;
    return STATUS_SUCCESS;
}

static PVOID allocate(PVOID context, ULONG bytes)
{
    CAPTURE_TEST *t = context;
    if (t->FailAlloc) return NULL;
    ++t->Live;
    return calloc(1, bytes);
}

static VOID release(PVOID context, PVOID block)
{
    CAPTURE_TEST *t = context;
    assert(t->Live-- == 1);
    free(block);
}

static void capture(void)
{
    ULONG owner[] = {0x101, 0x05000000, 18};
    ULONG dacl[] = {0x001a0002, 1, 0x00100000, 1, 0x00000001, 0x05000000, 0};
    WH_SD_ABSOLUTE sd = {{1, 0x55, WH_SD_DACL_PRESENT | WH_SD_SACL_PRESENT}, owner, owner, NULL, dacl};
    CAPTURE_TEST t = {0};
    WH_SD_CAPTURE ops = {readBytes, allocate, release, &t, 0};
    PSECURITY_DESCRIPTOR out = &sd, second;
    WH_SD_RELATIVE *copy;

    assert(WhCaptureDescriptor(&ops, NULL, 0, &out) == STATUS_SUCCESS && !out && !t.Reads);
    assert(WhCaptureDescriptor(&ops, &sd, 1, &out) == STATUS_SUCCESS && out != &sd && t.Live == 1);
    copy = out;
    assert(copy->Header.Control == (sd.Header.Control | WH_SD_SELF_RELATIVE) && copy->Header.Sbz1 == 0x55);
    assert(copy->Owner == 20 && copy->Group == 32 && copy->Sacl == 0 && copy->Dacl == 44);
    assert(!memcmp((UCHAR *)copy + copy->Owner, owner, sizeof(owner)));
    assert(!memcmp((UCHAR *)copy + copy->Dacl, dacl, 26));
    assert(!((UCHAR *)copy)[71]); /* Four-byte rounding is zero-filled. */
    t.Live = 0;
    assert(WhCaptureDescriptor(&ops, copy, 0, &second) == STATUS_SUCCESS);
    assert(!memcmp(copy, second, 72));
    free(copy);
    release(&t, second);
    out = NULL;
    sd.Header.Revision = 2;
    t.Reads = 0; /* Native no-capture returns the input without reading it. */
    ops.Kernel = 1;
    assert(WhCaptureDescriptor(&ops, &sd, 1, &out) == STATUS_SUCCESS && out == &sd && !t.Reads);
    ops.Kernel = 0;
    out = NULL;
    sd.Header.Revision = 1;
    owner[0] = 0x1001;
    assert(WhCaptureDescriptor(&ops, &sd, 0, &out) == STATUS_INVALID_SID && !out && !t.Live);
    owner[0] = 0x101;
    dacl[0] = 0x00070002;
    assert(WhCaptureDescriptor(&ops, &sd, 0, &out) == STATUS_INVALID_ACL && !out && !t.Live);
    dacl[0] = 0x001a0002;
    dacl[2] = 0x00140000;
    assert(WhCaptureDescriptor(&ops, &sd, 0, &out) == STATUS_INVALID_ACL && !out && !t.Live);
    dacl[2] = 0x00100000;
    t.FailAlloc = 1;
    assert(WhCaptureDescriptor(&ops, &sd, 0, &out) == STATUS_INSUFFICIENT_RESOURCES && !out && !t.Live);
    t.FailAlloc = 0;
    t.Fault = t.Reads + 6;
    assert(WhCaptureDescriptor(&ops, &sd, 0, &out) == STATUS_ACCESS_VIOLATION && !out && !t.Live);
    t.Change = 1;
    assert(WhCaptureDescriptor(&ops, &sd, 0, &out) == STATUS_INVALID_ACL && !out && !t.Live);

    ops.Kernel = 1;
    t.Change = 0;
    dacl[0] = 0x00070002;
    assert(WhCaptureDescriptor(&ops, &sd, 0, &out) == STATUS_SUCCESS && t.Live == 1);
    copy = out;
    assert(copy->Dacl == 20 && copy->Owner == 28 && copy->Group == 40 && copy->Sacl == 0);
    assert(!memcmp((UCHAR *)copy + copy->Dacl, dacl, 7));
    release(&t, out);

    {
        UCHAR sid[8 + 4 * 16] = {9, 16};
        UCHAR acl[8] = {1, 0, 8, 0, 1}; /* Invalid revision and missing ACE. */
        WH_SD_ABSOLUTE malformed = {{1, 0, WH_SD_SACL_PRESENT | WH_SD_DACL_PRESENT},
                                    sid, sid, acl, acl};
        WH_SD_RELATIVE early = {{1, 0, WH_SD_SELF_RELATIVE | WH_SD_DACL_PRESENT}, 0, 0, 0, 2};

        assert(WhCaptureDescriptor(&ops, &malformed, 0, &out) == STATUS_SUCCESS);
        copy = out;
        assert(copy->Sacl == 20 && copy->Dacl == 28 && copy->Owner == 36 && copy->Group == 108);
        assert(!memcmp((UCHAR *)copy + copy->Sacl, acl, sizeof(acl)));
        assert(!memcmp((UCHAR *)copy + copy->Owner, sid, sizeof(sid)));
        release(&t, out);

        assert(WhCaptureDescriptor(&ops, &early, 0, &out) == STATUS_SUCCESS);
        assert(((WH_SD_RELATIVE *)out)->Dacl == 20); /* Nonzero pointer with AclSize zero. */
        release(&t, out);

        /* A field whose component is not copied is cleared, as natively. */
        early.Sacl = 0x1234;
        assert(WhCaptureDescriptor(&ops, &early, 0, &out) == STATUS_SUCCESS);
        assert(!((WH_SD_RELATIVE *)out)->Sacl && ((WH_SD_RELATIVE *)out)->Dacl == 20 &&
               !((WH_SD_RELATIVE *)out)->Owner);
        release(&t, out);
        early.Sacl = 0;

        malformed.Header.Revision = 2;
        out = NULL;
        assert(WhCaptureDescriptor(&ops, &malformed, 0, &out) == STATUS_UNKNOWN_REVISION &&
               !out && !t.Live);
        malformed.Header.Revision = 1;
        ops.Kernel = 0;
        assert(WhCaptureDescriptor(&ops, &early, 0, &out) == STATUS_INVALID_ACL && !out && !t.Live);
        assert(WhCaptureDescriptor(&ops, &malformed, 0, &out) == STATUS_INVALID_SID && !out && !t.Live);
        malformed.Owner = malformed.Group = NULL;
        assert(WhCaptureDescriptor(&ops, &malformed, 0, &out) == STATUS_INVALID_ACL && !out && !t.Live);
    }
}

static pthread_mutex_t dispatcher = PTHREAD_MUTEX_INITIALIZER;

typedef struct {
    unsigned Tag, Signal, Claims;
} FAKE_TIMER;

static void *fakeWait(void *context)
{
    FAKE_TIMER *timer = context;
    pthread_mutex_lock(&dispatcher);
    if (timer->Signal) {
        ++timer->Claims;
        if (timer->Tag == 1) timer->Signal = 0;
    }
    pthread_mutex_unlock(&dispatcher);
    return NULL;
}

static void timers(void)
{
    unsigned native, sync;
    for (native = 6; native <= 7; ++native) {
        for (sync = 0; sync <= 1; ++sync) {
            FAKE_TIMER timer = {WhSyncTimerTag(native, 1, sync), 1, 0};
            pthread_t waiters[2];
            unsigned i;
            for (i = 0; i < 2; ++i) assert(!pthread_create(&waiters[i], NULL, fakeWait, &timer));
            for (i = 0; i < 2; ++i) assert(!pthread_join(waiters[i], NULL));
            assert(timer.Claims == (sync ? 1U : 2U) && timer.Signal == !sync);
        }
    }
    {
        int first, second, absent;
        WH_SYNC_TIMER_ENTRY tail = {NULL, &second}, head = {&tail, &first};
        WH_SYNC_TIMER_ENTRY *list = &head;
        assert(!WhDetachSyncTimer(&list, &absent) && list == &head && head.Next == &tail);
        assert(WhDetachSyncTimer(&list, &second) == &tail && !tail.Timer && !head.Next);
        assert(WhDetachSyncTimer(&list, &first) == &head && !head.Timer && !list);
    }
}

static void cadence(void)
{
    WK_U64 due = 1000;
    assert(WhAdvanceSyncTimer(&due, 1020, 100, 0) && due == 1100);
    assert(WhAdvanceSyncTimer(&due, 1150, 100, 0) && due == 1200);
    assert(WhAdvanceSyncTimer(&due, 1490, 100, 0) && due == 1500);
    assert(WhAdvanceSyncTimer(&due, 1500, 100, 0) && due == 1600);
    assert(WhAdvanceSyncTimer(&due, 1599, 100, 0) && due == 1700);
    due = 1000;
    assert(!WhAdvanceSyncTimer(&due, 1099, 100, 1) && due == 1100);
    due = 1000;
    assert(WhAdvanceSyncTimer(&due, 1201, 100, 1) && due == 1300);
    due = 0x100000020ULL;
    assert(WhAdvanceSyncTimer(&due, 0x100000027ULL, 20, 0) && due == 0x100000034ULL);
    due = 0ULL - 50;
    assert(WhAdvanceSyncTimer(&due, 10, 100, 0) && due == 50);
}

int main(void)
{
    service();
    capture();
    timers();
    cadence();
    puts("hsecurity_test: Zw slot and stub, bounded descriptor capture, dispatcher tag and timer cadence");
    return 0;
}
