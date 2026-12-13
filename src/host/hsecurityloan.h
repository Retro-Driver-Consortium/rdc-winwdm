/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_SECURITY_LOAN_H
#define WH_SECURITY_LOAN_H

typedef struct WH_SECURITY_LOAN {
    struct WH_SECURITY_LOAN *Next;
    void *Object;
    void *Descriptor;
} WH_SECURITY_LOAN;

typedef struct {
    const WH_SECURITY_OPS *Query;
    void *(*Allocate)(unsigned long);
    long (*Reference)(void *);
    void (*Dereference)(void *);
    unsigned char (*Lock)(void);
    void (*Unlock)(unsigned char);
    WH_SECURITY_LOAN **Loans;
} WH_SECURITY_LOAN_OPS;

/* A fresh descriptor address identifies this loan. The object reference
 * and the copy both survive replacement of the native descriptor. */
static long WhSecurityBorrow(const WH_SECURITY_LOAN_OPS *ops, void *object,
                             void **descriptor, unsigned char *allocated)
{
    WH_SECURITY_LOAN *loan;
    unsigned char copied, token;
    void *copy;
    long status;

    *descriptor = 0;
    *allocated = 0;
    loan = ops->Allocate(sizeof(*loan));
    if (!loan) return -1073741670L; /* STATUS_INSUFFICIENT_RESOURCES */
    status = ops->Reference(object);
    if (status < 0) {
        ops->Query->Free(loan);
        return status;
    }

    status = WhSecurityGet(ops->Query, object, &copy, &copied);
    if (status < 0 || !copy) {
        ops->Dereference(object);
        ops->Query->Free(loan);
        return status;
    }

    loan->Descriptor = copy;
    loan->Object = object;
    token = ops->Lock();
    loan->Next = *ops->Loans;
    *ops->Loans = loan;
    ops->Unlock(token);
    *descriptor = copy;
    return status;
}

static void WhSecurityReturn(const WH_SECURITY_LOAN_OPS *ops, void *descriptor)
{
    WH_SECURITY_LOAN **link, *loan;
    unsigned char token;

    if (!descriptor) return;
    token = ops->Lock();
    link = ops->Loans;
    while (*link && (*link)->Descriptor != descriptor) link = &(*link)->Next;
    loan = *link;
    if (loan) *link = loan->Next;
    ops->Unlock(token);
    if (loan) {
        ops->Query->Free(loan->Descriptor);
        ops->Dereference(loan->Object);
        ops->Query->Free(loan);
    }
}
#endif
