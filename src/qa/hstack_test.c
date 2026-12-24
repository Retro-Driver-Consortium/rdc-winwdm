/* The driver host's registry writes with little kernel stack left (design
 * record 0204): WhRunWithStack, WhSetValueKey, WhSetValue and
 * WhOpenKeyAccess of hkernel.c, extracted by hstack_test.py.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <string.h>

typedef void *PVOID, *HANDLE, **PHANDLE;
typedef unsigned int ULONG, *PULONG, ACCESS_MASK;
typedef int NTSTATUS, LONG;
typedef unsigned char BOOLEAN;
typedef unsigned short WCHAR;
typedef const WCHAR *PCWSTR;
typedef struct { const WCHAR *Buffer; } UNICODE_STRING, *PUNICODE_STRING;
typedef struct { HANDLE Root; PUNICODE_STRING Name; ULONG Flags; } OBJECT_ATTRIBUTES, *POBJECT_ATTRIBUTES;
typedef NTSTATUS (*WH_SYSTEM_ACTION)(PVOID);
#define NTAPI
#include <setjmp.h>
static jmp_buf handler;
static int guarded, raisedCode, raisedToCaller;
#define __try if (guarded = 1, !setjmp(handler))
#define __except(x) else
#define EXCEPTION_EXECUTE_HANDLER 1
#define GetExceptionCode() raisedCode
#define STATUS_UNSUCCESSFUL ((NTSTATUS)0xC0000001)
#define WhZero(p, n) memset(p, 0, n)
#define VOID void
#define TRUE 1
#define FALSE 0
#define OBJ_CASE_INSENSITIVE 0x40
#define REG_OPTION_NON_VOLATILE 0
#define STATUS_SUCCESS 0
#define STATUS_INSUFFICIENT_RESOURCES ((NTSTATUS)0xC000009A)
#define InitializeObjectAttributes(a, n, f, r, s) ((a)->Name = (n), (a)->Flags = (f), (a)->Root = (r))
#define CHECK(x) do { if (!(x)) { printf("hstack_test: line %d: %s\n", __LINE__, #x); return 1; } } while (0)

static ULONG left;
static int threads, onThread, refuse, sets, creates, opens, flushes, logs, setHere, createHere;
static char systemProcess, otherProcess;
static PVOID PsInitialSystemProcess = &systemProcess, processNow = &systemProcess;
static ULONG gotTitle, gotType, gotBytes, gotOptions;
static HANDLE gotKey;
static const void *gotName, *gotData;
static ACCESS_MASK gotAccess;

static PVOID IoGetCurrentProcess(void) { return processNow; }
static ULONG WhStackLeft(void) { return left; }
static LONG WhInterlockedAdd(volatile LONG *value, LONG add) { return *value += add; }
static void WhLog(const char *text, ULONG bytes) { (void)text; (void)bytes; ++logs; }
static void RtlInitUnicodeString(PUNICODE_STRING s, PCWSTR text) { s->Buffer = text; }
static NTSTATUS WhRunOnNewThread(WH_SYSTEM_ACTION action, PVOID context)
{
    NTSTATUS status;
    if (refuse) return STATUS_INSUFFICIENT_RESOURCES;
    ++threads;
    ++onThread;
    status = action(context);
    --onThread;
    return status;
}
static NTSTATUS ZwSetValueKey(HANDLE key, PUNICODE_STRING name, ULONG title, ULONG type, PVOID data, ULONG bytes)
{
    ++sets;
    setHere = !onThread;
    gotKey = key; gotName = name->Buffer; gotTitle = title; gotType = type; gotData = data; gotBytes = bytes;
    return 17;
}
static NTSTATUS ZwCreateKey(PHANDLE key, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes, ULONG title,
    PUNICODE_STRING className, ULONG options, ULONG *disposition)
{
    ++creates;
    createHere = !onThread;
    gotAccess = access; gotKey = attributes->Root; gotName = attributes->Name->Buffer; gotOptions = options;
    *disposition = 1;
    *key = &creates;
    return title || className ? -1 : 18;
}
static NTSTATUS ZwOpenKey(PHANDLE key, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes)
{ (void)access; (void)attributes; ++opens; *key = &opens; return onThread ? -1 : 19; }

static NTSTATUS ZwFlushKey(HANDLE key) { ++flushes; gotKey = key; return onThread ? 23 : 22; }

static void ExRaiseStatus(NTSTATUS code) { raisedToCaller = code; }

#include "hstack_under_test.h"

static NTSTATUS count(PVOID context) { ++*(int *)context; return onThread ? 21 : 20; }

static NTSTATUS raises(PVOID context) { (void)context; if (!guarded || !onThread) return 24; raisedCode = 77; longjmp(handler, 1); }

int main(void)
{
    static const WCHAR name[] = { 'V', 0 };
    static const ULONG value = 5;
    HANDLE key = &left, out = NULL;
    int ran = 0;

    CHECK(WH_STACK_MARGIN == 0x1800 && WH_INTERFACE_STACK > WH_STACK_MARGIN);
    left = WH_INTERFACE_STACK;
    CHECK(WhRunWithStack(count, &ran, WH_INTERFACE_STACK) == 20 && ran == 1 && !threads);
    left = WH_INTERFACE_STACK - 1;
    CHECK(WhRunWithStack(count, &ran, WH_INTERFACE_STACK) == 21 && ran == 2 && threads == 1);
    refuse = 1;                             /* no thread: not run on the stack that is short */
    CHECK(WhRunWithStack(count, &ran, WH_INTERFACE_STACK) == STATUS_INSUFFICIENT_RESOURCES && ran == 2);
    refuse = 0;
    CHECK(WhRunWithStack(raises, &ran, WH_INTERFACE_STACK) == STATUS_UNSUCCESSFUL && raisedToCaller == 77);
    threads = 0;

    left = WH_STACK_MARGIN;
    CHECK(WhSetValue(key, name, 4, &value, 4) == 17 && sets == 1 && setHere && !threads && !logs);
    CHECK(WhOpenKeyAccess(&out, key, name, TRUE, 7) == 18 && creates == 1 && createHere && !threads);
    left = WH_STACK_MARGIN - 1;
    gotKey = NULL; gotName = gotData = NULL; gotType = gotBytes = 0;
    CHECK(WhSetValue(key, name, 4, &value, 4) == 17 && sets == 2 && !setHere && threads == 1 && logs == 1);
    CHECK(gotKey == key && gotName == name && !gotTitle && gotType == 4 && gotData == &value && gotBytes == 4);
    gotKey = NULL; gotName = NULL; out = NULL;
    CHECK(WhOpenKeyAccess(&out, key, name, TRUE, 7) == 18 && creates == 2 && !createHere && threads == 2 && logs == 1);
    CHECK(out == &creates && gotKey == key && gotName == name && gotAccess == 7 && gotOptions == REG_OPTION_NON_VOLATILE);
    /* An open makes no hive grow. */
    CHECK(WhOpenKeyAccess(&out, key, name, FALSE, 7) == 19 && opens == 1 && threads == 2);
    /* Another process's handles mean nothing on a System thread. */
    processNow = &otherProcess;
    CHECK(WhSetValue(key, name, 4, &value, 4) == 17 && setHere && threads == 2);
    CHECK(WhOpenKeyAccess(&out, key, name, TRUE, 7) == 18 && createHere && threads == 2);
    CHECK(WhFlushKey(key) == 22 && threads == 2);
    processNow = &systemProcess;
    gotKey = NULL;
    CHECK(WhFlushKey(key) == 23 && gotKey == key && flushes == 2 && threads == 3);
    {
        UNICODE_STRING s = { name };
        OBJECT_ATTRIBUTES a = { NULL, &s, 0 };
        ULONG made = 0;
        CHECK(WhCreateKey(&out, 9, &a, 0, NULL, 1, &made) == 18 && !createHere && gotOptions == 1 && made == 1 && threads == 4);
    }
    refuse = 1;
    CHECK(WhSetValue(key, name, 4, &value, 4) == STATUS_INSUFFICIENT_RESOURCES && sets == 3);
    CHECK(WhOpenKeyAccess(&out, key, name, TRUE, 7) == STATUS_INSUFFICIENT_RESOURCES && creates == 4);
    printf("hstack_test: registry writes with little stack left passed\n");
    return 0;
}
