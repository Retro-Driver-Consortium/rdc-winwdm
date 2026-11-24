/* Pieces of the host that touch nothing of the system, for the build host's
 * test (qa/hpure_test.c).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_HPURE_H
#define WINWDM_HPURE_H

/* The number of an interface link, \DosDevices\WDMIF<number>, and nothing
 * else; FALSE (0) for any other text. */
static inline int WhInterfaceNumber(const unsigned short *text, unsigned long chars, unsigned long *number)
{
    static const char prefix[] = "\\DOSDEVICES\\WDMIF";
    unsigned long i, n = 0, value = 0;
    if (!text) return 0;
    for (i = 0; prefix[i]; ++i) {
        unsigned short c;
        if (i >= chars) return 0;
        c = text[i];
        if (c >= 'a' && c <= 'z') c = (unsigned short)(c - 32);
        if (c != (unsigned char)prefix[i]) return 0;
    }
    for (; i < chars; ++i, ++n) {
        if (n == 9 || text[i] < '0' || text[i] > '9') return 0;
        value = value * 10 + (text[i] - '0');
    }
    if (!n) return 0;
    *number = value;
    return 1;
}

/* A thread of the host's own, which must have ended before the host's image
 * can go. Its handle is kept until a reference to its object is, and a thread
 * whose object could not be referenced is waited for by the handle. */
typedef struct {
    void *Context;
    long (*Reference)(void *context, void *handle, void **object);   /* NTSTATUS */
    void (*Tell)(void *context);                                     /* asks it to end */
    void (*WaitObject)(void *context, void *object);                 /* waits, lets the reference go */
    void (*WaitHandle)(void *context, void *handle);
    void (*Close)(void *context, void *handle);
} WH_OWN_THREAD_OPS;
typedef struct { void *Handle, *Object; } WH_OWN_THREAD;

/* Takes the thread whose handle is given; the status of the reference. */
static inline long WhOwnThreadTake(const WH_OWN_THREAD_OPS *ops, WH_OWN_THREAD *thread, void *handle)
{
    long status;
    thread->Object = 0;
    status = ops->Reference(ops->Context, handle, &thread->Object);
    if (status >= 0) {
        ops->Close(ops->Context, handle);
        thread->Handle = 0;
    } else {
        thread->Object = 0;
        thread->Handle = handle;
    }
    return status;
}

/* Tells it to end and returns when it has. */
static inline void WhOwnThreadEnd(const WH_OWN_THREAD_OPS *ops, WH_OWN_THREAD *thread)
{
    if (!thread->Object && !thread->Handle) return;
    ops->Tell(ops->Context);
    if (thread->Object) ops->WaitObject(ops->Context, thread->Object);
    else {
        ops->WaitHandle(ops->Context, thread->Handle);
        ops->Close(ops->Context, thread->Handle);
    }
    thread->Object = thread->Handle = 0;
}
#endif
