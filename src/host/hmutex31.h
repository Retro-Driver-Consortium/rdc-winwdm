/* A hosted driver's kernel mutex on NT 3.1 (record 0200). Included by
 * hio120.c, which knows the critical region, and by the host test.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_HMUTEX31_H
#define WINWDM_HMUTEX31_H

/* NT 3.1 orders its kernel mutexes by level. A wait for one whose level is
 * not above that of every mutex the thread owns stops the system with 0x0D,
 * and drivers for later Windows pass level 0 for all of them. The kernel's
 * other mutex, the one behind its Mutant objects, has the same owner,
 * recursion and abandonment, no level, and goes through the same waits. It
 * has the size of a KMUTEX. What it lacks is the exclusion of normal kernel
 * APCs while it is owned: the thread is in a critical region for that, once
 * for each time it owns the mutex.
 *
 * The object's Size is the kernel's 20h when the kernel made it, and nothing
 * in the dispatcher reads it back. The host writes its own mark there, so a
 * wait can tell this mutex from one that a program made. */
#define WH_MUTEX31_TYPE 2u
#define WH_MUTEX31_MARK 0x5752u
#define WH_MUTEX31_OBJECTS 64u          /* MAXIMUM_WAIT_OBJECTS */

typedef VOID (NTAPI *WH_MUTANT_INIT)(PRKMUTEX, BOOLEAN);
typedef LONG (NTAPI *WH_MUTANT_RELEASE)(PRKMUTEX, KPRIORITY, BOOLEAN, BOOLEAN);
typedef VOID (NTAPI *WH_MUTEX_REGION)(VOID);

static WH_MUTANT_INIT mutantInit;
static WH_MUTANT_RELEASE mutantRelease;
static WH_MUTEX_REGION mutexEnter, mutexLeave;
static ULONG mutexWaitIrql;             /* where a thread keeps the IRQL its next wait gives back, or 0 */

static BOOLEAN mutexOurs(const VOID *object)
{
    const USHORT *header = (const USHORT *)object;
    return (BOOLEAN)(header[0] == WH_MUTEX31_TYPE && header[1] == WH_MUTEX31_MARK);
}

/* How many of the marked objects a finished wait took. A wait gives the
 * index of the object that ended it, plus 80h where a mutex was abandoned.
 * For WaitAll the index says nothing: every object was taken. */
static ULONG mutexTaken(NTSTATUS status, BOOLEAN all, const ULONG *marks, ULONG marked)
{
    ULONG index = (ULONG)status;
    if (index >= 0x80 && index < 0x80 + WH_MUTEX31_OBJECTS) index -= 0x80;
    if (index >= WH_MUTEX31_OBJECTS) return 0;
    return all ? marked : (marks[index / 32] >> (index % 32)) & 1;
}

static VOID NTAPI mutexInitialize(PRKMUTEX mutex, ULONG level)
{
    (void)level;
    mutantInit(mutex, FALSE);
    ((PUSHORT)mutex)[1] = WH_MUTEX31_MARK;
}

/* The region is entered when the wait has taken the mutex, not before it: a
 * normal kernel APC may be what ends a wait for several objects. One that
 * comes between the wait and the region finds the mutex owned and nothing
 * under it changed yet, since the driver has not run. The object of a wait
 * may be gone when it returns, so its mark is read before. */
static NTSTATUS NTAPI mutexWaitOne(PVOID object, KWAIT_REASON reason, KPROCESSOR_MODE mode,
    BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    ULONG mark = mutexOurs(object);
    NTSTATUS status = KeWaitForSingleObject(object, reason, mode, alertable, timeout);
    if (mutexTaken(status, FALSE, &mark, mark)) mutexEnter();
    return status;
}

static NTSTATUS NTAPI mutexWaitMany(ULONG count, PVOID objects[], WAIT_TYPE type, KWAIT_REASON reason,
    KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER timeout, PKWAIT_BLOCK blocks)
{
    NTSTATUS status;
    ULONG marks[WH_MUTEX31_OBJECTS / 32], marked = 0, i;
    marks[0] = marks[1] = 0;
    if (count <= WH_MUTEX31_OBJECTS) {  /* the kernel refuses more */
        for (i = 0; i < count; ++i) {
            if (!mutexOurs(objects[i])) continue;
            marks[i / 32] |= 1ul << (i % 32);
            ++marked;
        }
    }
    status = KeWaitForMultipleObjects(count, objects, type, reason, mode, alertable, timeout, blocks);
    for (i = mutexTaken(status, (BOOLEAN)(type == WaitAll), marks, marked); i; --i) mutexEnter();
    return status;
}

/* The place is read from the code of the kernel's KeReleaseMutant. With Wait
 * TRUE it ends with
 *     mov al, [esp+n]        the IRQL its lock was taken at
 *     mov [thread+n], al
 *     jmp short              over the unlock
 * There must be one such place, and its register must be the one that the
 * routine loads with the thread at its start: mov eax, fs:[124h]; mov
 * thread, eax. */
static ULONG mutexFindWaitIrql(const UCHAR *code, ULONG bytes)
{
    static const UCHAR current[] = { 0x64, 0xa1, 0x24, 0x01, 0x00, 0x00, 0x8b };
    ULONG i, j, at, found = 0;
    UCHAR thread = 0xff;
    for (i = 0; i + 8 <= bytes && i < 0x20 && thread == 0xff; ++i) {
        for (j = 0; j < sizeof(current) && code[i + j] == current[j]; ++j) ;
        if (j == sizeof(current) && (code[i + 7] & 0xc7) == 0xc0) thread = (UCHAR)(code[i + 7] >> 3 & 7);
    }
    for (i = 0; i + 11 <= bytes; ++i) {
        if (code[i] != 0x8a || code[i + 1] != 0x44 || code[i + 2] != 0x24 || code[i + 4] != 0x88 ||
            code[i + 5] != (0x80 | thread) || code[i + 10] != 0xeb)
            continue;
        at = code[i + 6] | (ULONG)code[i + 7] << 8 | (ULONG)code[i + 8] << 16 | (ULONG)code[i + 9] << 24;
        if (found || at < 0x100 || at >= 0x300) return 0;
        found = at;
    }
    return found;
}

/* With Wait TRUE the kernel returns with its dispatcher lock held, for the
 * caller's next wait, and the leave takes the same lock. So the owner leaves
 * the region first, at DISPATCH_LEVEL, where the kernel only notes a waiting
 * APC. The release then finds that level as the caller's, and the caller's
 * own is put in its place: the next wait gives it back, and the APC runs in
 * that wait, with the mutex released. Where the place is not known, the
 * release is as with FALSE. The leave itself is good up to DISPATCH_LEVEL,
 * as the release is. A thread that does not own the mutex raises
 * STATUS_MUTANT_NOT_OWNED in the kernel, as later Windows does, and leaves
 * no region. */
static LONG NTAPI mutexRelease(PRKMUTEX mutex, BOOLEAN wait)
{
    LONG previous;
    if (!mutexOurs(mutex)) return KeReleaseMutex(mutex, wait);
    if (wait && mutexWaitIrql) {
        PUCHAR thread = (PUCHAR)KeGetCurrentThread();
        /* The owner's thread is at 18h of the object. */
        if (((const ULONG *)mutex)[6] == (ULONG)(ULONG_PTR)thread) {
            KIRQL irql;
            KeRaiseIrql(DISPATCH_LEVEL, &irql);
            mutexLeave();
            previous = mutantRelease(mutex, 1, FALSE, TRUE);
            thread[mutexWaitIrql] = irql;
            return previous;
        }
    }
    previous = mutantRelease(mutex, 1, FALSE, FALSE);
    mutexLeave();
    return previous;
}

#endif
