/* Interrupt connection ABI (WDK 7.1 wdm.h).
 * Native pointer and KAFFINITY alignment place the connection union and
 * disconnect context at offset 4 on x86 and offset 8 on AMD64.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WDM600IRQ_H
#define WINWDM_WDM600IRQ_H

#define WK_600_CONNECT_FULLY   1
#define WK_600_CONNECT_LINE    2
#define WK_600_CONNECT_MESSAGE 3
#define WK_600_CONNECT_GROUP   4

typedef struct {
    PDEVICE_OBJECT Pdo;
    PKINTERRUPT *Interrupt;
    PKSERVICE_ROUTINE Routine;
    PVOID Context;
    PKSPIN_LOCK Lock;
    KIRQL Synchronize;
    BOOLEAN FloatingSave, Shared;
    ULONG Vector;
    KIRQL Irql;
    KINTERRUPT_MODE Mode;
    KAFFINITY Mask;
    USHORT Group;
} WK_600_FULLY_SPECIFIED;

typedef struct {
    PDEVICE_OBJECT Pdo;
    PKINTERRUPT *Interrupt;
    PKSERVICE_ROUTINE Routine;
    PVOID Context;
    PKSPIN_LOCK Lock;
    KIRQL Synchronize;
    BOOLEAN FloatingSave;
} WK_600_LINE_BASED;

typedef struct {
    PDEVICE_OBJECT Pdo;
    PKINTERRUPT *Interrupt;
    BOOLEAN (NTAPI *MessageRoutine)(PKINTERRUPT, PVOID, ULONG);
    PVOID Context;
    PKSPIN_LOCK Lock;
    KIRQL Synchronize;
    BOOLEAN FloatingSave;
    PKSERVICE_ROUTINE Fallback;
} WK_600_MESSAGE_BASED;

typedef struct {
    ULONG Version;
    union {
        WK_600_FULLY_SPECIFIED fully;
        WK_600_LINE_BASED line;
        WK_600_MESSAGE_BASED message;
    } u;
} WK_600_CONNECT;

typedef struct {
    ULONG Version;
    PKINTERRUPT Context;
} WK_600_DISCONNECT;

NTSTATUS NTAPI Wk600ConnectInterrupt(PKINTERRUPT *result, PKSERVICE_ROUTINE routine, PVOID context,
    PKSPIN_LOCK lock, ULONG vector, KIRQL irql, KIRQL synchronize, KINTERRUPT_MODE mode,
    BOOLEAN share, KAFFINITY processors, BOOLEAN floatingSave);
VOID NTAPI Wk600DisconnectInterrupt(PKINTERRUPT object);

#endif
