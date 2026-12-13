/* The host interface (design record 0030, section 3.5): what a translator
 * sees of WKNDIS.SYS. On NT the extension of \Device\WkNdis, and on
 * Windows 95 the reference data of WINWDM's descriptor, start with a
 * WKN_ANCHOR; its Table is the host's. Plain C types only, so that a
 * translator built against another NDIS reads it.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKNDISIF_H
#define WINWDM_WKNDISIF_H

#include <stddef.h>
#include "ndispure.h"

#define WKN_SIGNATURE 0x53444E57UL       /* "WNDS" */
#define WKN_VERSION   2UL

/* What a translator gives the host for one claim. Every routine may be
 * called at DISPATCH_LEVEL, never with a lock of the host held, and one at
 * a time for an instance. A handle stays the instance's until Withdrawn,
 * the last callback for it: every send and request given on it has had
 * its SendDone or RequestDone before Withdrawn comes. */
typedef struct {
    void *Context;
    /* A whole frame, valid only during the call. */
    void (*Receive)(void *context, const unsigned char *frame, unsigned length);
    void (*Status)(void *context, unsigned long status, const void *buffer, unsigned length);
    void (*StatusComplete)(void *context);
    void (*SendDone)(void *context, void *cookie, unsigned long status);
    /* The translator's buffer has been written (a query's answer) when
     * this comes, and is not touched after it. */
    void (*RequestDone)(void *context, void *cookie, unsigned long status, unsigned long done, unsigned long needed);
    void (*ResetDone)(void *context, unsigned long status);
    /* The claimed adapter is withdrawn; nothing more comes for its handle. */
    void (*Withdrawn)(void *context);
    /* An adapter became the instance's again, by its address (NT only):
     * adapter is its new handle. Only ever after Withdrawn of the old. */
    void (*Returned)(void *context, void *adapter);
} WKN_CLIENT;

typedef struct {
    unsigned long Size;
    /* Claims an adapter for instance (nonzero, the translator's own): see
     * ndispure.h's WkNdisClaim; *adapter is the host's handle of it, or 0
     * with WKN_ADAPTER_NOT_FOUND when nothing can be claimed yet. A handle
     * is a value the host checks on every call, never an address. */
    unsigned long (*Claim)(int instance, int hasNumber, unsigned number, int exact,
        const WKN_CLIENT *client, void **adapter);
    /* The instance goes (its halt), at PASSIVE_LEVEL and not from a
     * callback: returns once no callback to its client is running, and none
     * comes after; the completions of what it gave and was not completed
     * are dropped, and its buffers are not written. */
    void (*Release)(int instance);
    /* One OID: WKN_PENDING (RequestDone follows) or a final status, with
     * *done and *needed set. */
    unsigned long (*Request)(void *adapter, int set, unsigned long oid, void *buffer, unsigned long length,
        unsigned long *done, unsigned long *needed, void *cookie);
    /* One frame, copied before the call returns: WKN_PENDING (SendDone
     * follows) or a final status. */
    unsigned long (*Send)(void *adapter, const WKN_PIECE *pieces, unsigned count, void *cookie);
    /* A reset: WKN_PENDING (ResetDone follows), WKN_RESET_IN_PROGRESS when
     * one is already in the miniport, or a final status. */
    unsigned long (*Reset)(void *adapter);
    /* The number of the ready adapter of this permanent address, for an
     * exact claim by a Windows 95 node named by it (record 0030, section
     * 3.8; question 266): WKN_SUCCESS, or WKN_ADAPTER_NOT_FOUND. A table
     * whose Size does not reach this member has none. */
    unsigned long (*Find)(const unsigned char address[6], unsigned *number);
    /* Optional pair for a MAC with several protocol opens on one claim.
     * The binding value is an opaque tag, never dereferenced by the host.
     * The caller serializes sends on this tag with its close. */
    unsigned long (*SendBound)(void *adapter, const WKN_PIECE *pieces, unsigned count, void *cookie, void *binding);
    void (*CancelBinding)(void *adapter, void *binding);
    /* Release, with the status for original sends still held by the
     * translator. A 5.1 sweep returns WKN_REQUEST_ABORTED once any
     * required cancel notifications have run. An elevated call that
     * cannot wait for the sweep uses WKN_FAILURE. */
    unsigned long (*ReleaseWithSendStatus)(int instance);
    /* Connected shared level-triggered IRQ mask on Windows 95 for a claimed
     * adapter's controller. Called at initialization, at PASSIVE_LEVEL. */
    void (*QueryIrqs)(void *adapter, unsigned *connected);
} WKN_HOST_INTERFACE;

typedef void (*WKN_QUERY_CONTROLLER_IRQS)(void *pdo, unsigned *connected);

#define WKN_HAS_RELEASE_STATUS(table) ((table)->Size >= offsetof(WKN_HOST_INTERFACE, QueryIrqs) && \
    (table)->ReleaseWithSendStatus)
#define WKN_HAS_QUERY_IRQS(table) ((table)->Size >= offsetof(WKN_HOST_INTERFACE, QueryIrqs) + \
    sizeof((table)->QueryIrqs) && (table)->QueryIrqs)

#define WKN_HOST_BASE_SIZE offsetof(WKN_HOST_INTERFACE, SendBound)
#define WKN_HAS_BOUND_SENDS(table) ((table)->Size >= offsetof(WKN_HOST_INTERFACE, ReleaseWithSendStatus) && \
    (table)->SendBound && (table)->CancelBinding)

typedef struct {
    unsigned long Signature;
    unsigned long Version;
    const WKN_HOST_INTERFACE *Table;
} WKN_ANCHOR;

#endif
