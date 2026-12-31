/* The event and semaphore object types of NT 3.1 to 4.0 (design record 0185,
 * section 2): which kernel images they are taken from, and the order of the
 * checks before a cell is given out. The host supplies the calls.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_OBJTYPE_PURE_H
#define WH_OBJTYPE_PURE_H

#define WH_TYPE_MISMATCH ((long)0xC0000024UL)       /* STATUS_OBJECT_TYPE_MISMATCH */
#define WH_TYPE_BAD_PARAMETER ((long)0xC000000DUL)  /* STATUS_INVALID_PARAMETER */
#define WH_TYPE_NO_SERVICE ((unsigned long)-1)

/* The place of an object's type, from its body B, read in the kernel's own
 * ObReferenceObjectByPointer: the header is in no DDK. */
enum { WH_TYPE_BEHIND_8 = 1,    /* *(*(B - 8) + 0Ch) */
       WH_TYPE_BEHIND_C,        /* *(*(B - 0Ch) + 0Ch) */
       WH_TYPE_AT_10 };         /* *(B - 10h) */

typedef struct {
    unsigned long Stamp, Checksum, ImageSize;       /* the image's identity */
    unsigned long Table;                            /* its service table, in .data */
    unsigned long Section, Semaphore;               /* the two services' indices */
    unsigned long Routine;                          /* NtCreateSemaphore */
    int Form;
} WH_TYPE_ROW;

/* NtCreateSemaphore is exported by none of them: it is the one service
 * between CreateSection and CreateSymbolicLinkObject in a table kept in the
 * order of the names, and was read in each image: five arguments, and
 * STATUS_INVALID_PARAMETER for a count above the maximum. */
static const WH_TYPE_ROW whTypeRows[] = {
    { 0x2C51C0E8UL, 0x000C967AUL, 0x000C2000UL, 0xB1850UL, 0x1C, 0x1D, 0x70980UL, WH_TYPE_BEHIND_8 },  /* NT 3.1, 511 */
    { 0x2C921D20UL, 0x000C519CUL, 0x000C2000UL, 0xB1850UL, 0x1C, 0x1D, 0x70990UL, WH_TYPE_BEHIND_8 },  /* NT 3.1, 528 */
    { 0x2E6A07F7UL, 0x000BCFCEUL, 0x000BE000UL, 0x9DCE8UL, 0x1E, 0x1F, 0x6056EUL, WH_TYPE_BEHIND_C },  /* NT 3.5, 807 */
    { 0x2FC653BCUL, 0x000CEC3EUL, 0x000BBB80UL, 0x40898UL, 0x20, 0x21, 0x4C1D6UL, WH_TYPE_AT_10 },     /* NT 3.51, 1057 */
    { 0x3255A915UL, 0x000D90D0UL, 0x000D3FC0UL, 0x47AB8UL, 0x21, 0x22, 0x581E6UL, WH_TYPE_AT_10 }      /* NT 4.0, 1381 */
};

static __inline const WH_TYPE_ROW *WhTypeRow(unsigned long stamp, unsigned long checksum, unsigned long size)
{
    unsigned i;
    for (i = 0; i < sizeof(whTypeRows) / sizeof(whTypeRows[0]); ++i)
        if (whTypeRows[i].Stamp == stamp && whTypeRows[i].Checksum == checksum && whTypeRows[i].ImageSize == size)
            return &whTypeRows[i];
    return 0;
}

/* Every call returns an NTSTATUS where it says long. */
typedef struct {
    unsigned long (*Index)(const char *stub, unsigned char arguments);  /* a Zw stub's service, or NO_SERVICE */
    char *(*Export)(const char *name);                                  /* the kernel's, or 0 */
    char *Base;                                                         /* of the kernel's image */
    int (*Cell)(unsigned long rva, char **value);                       /* one pointer of .data; 0: not readable */
    long (*CreateEvent)(void **handle);
    int (*StubMake)(unsigned long index);                               /* the trap stub for the service */
    long (*StubCall)(void **handle, long count, long maximum);
    void (*StubFree)(void);
    long (*Reference)(void *handle, void *type, void **body);           /* kernel mode, no access asked */
    void (*Release)(void *body);
    void (*Close)(void *handle);
    long (*State)(void *body);
    long (*Raise)(void *body);                                          /* KeReleaseSemaphore by one */
    void *FileType, *EventType;                                         /* the kernel's own; 0: not exported */
    void (*Say)(const char *what);
} WH_TYPE_OPS;

static __inline void *WhTypeOf(const char *body, int form)
{
    if (form == WH_TYPE_AT_10) return *(void *const *)(body - 0x10);
    body = *(char *const *)(body - (form == WH_TYPE_BEHIND_8 ? 8 : 0x0C));
    return *(void *const *)(body + 0x0C);
}

/* Before any call: the stubs and the three cells of the table the row's
 * evidence rests on. Nothing else of the image is looked at. */
static __inline int WhTypeTableHolds(const WH_TYPE_OPS *ops, const WH_TYPE_ROW *row)
{
    char *value, *closeNt = ops->Export("NtClose"), *writeNt = ops->Export("NtWriteFile");
    unsigned long closeAt = ops->Index("ZwClose", 4), writeAt = ops->Index("ZwWriteFile", 0x24);
    if (!closeNt || !writeNt || closeAt == WH_TYPE_NO_SERVICE || writeAt == WH_TYPE_NO_SERVICE) return 0;
    if (ops->Index("ZwCreateSection", 0x1C) != row->Section ||
        ops->Index("ZwCreateSymbolicLinkObject", 0x10) != row->Section + 2 || row->Semaphore != row->Section + 1) return 0;
    if (!ops->Cell(row->Table + 4 * closeAt, &value) || value != closeNt) return 0;
    if (!ops->Cell(row->Table + 4 * writeAt, &value) || value != writeNt) return 0;
    return ops->Cell(row->Table + 4 * row->Semaphore, &value) && value == ops->Base + row->Routine;
}

/* A registry key's type (record 0218): read behind the body of KEY, a key the
 * host has just opened, on a kernel of the rows, and given out only if the
 * kernel takes it for that key and refuses it for an event. */
static __inline void *WhKeyTypeFind(const WH_TYPE_OPS *ops, const WH_TYPE_ROW *row, void *key)
{
    void *body, *type, *event;
    long status;
    if (!row || ops->Reference(key, 0, &body) < 0) return 0;
    type = WhTypeOf(body, row->Form);
    ops->Release(body);
    if (!type || ops->Reference(key, type, &body) < 0) return 0;
    ops->Release(body);
    if (ops->CreateEvent(&event) < 0) return 0;
    status = ops->Reference(event, type, &body);
    if (status >= 0) ops->Release(body);
    ops->Close(event);
    return status == WH_TYPE_MISMATCH ? type : 0;
}

/* A reference is given back at once, whatever was asked of it. */
static __inline long WhTypeTry(const WH_TYPE_OPS *ops, void *handle, void *type)
{
    void *body = 0;
    long status = ops->Reference(handle, type, &body);
    if (status >= 0) ops->Release(body);
    return status;
}

static __inline void *WhTypeRead(const WH_TYPE_OPS *ops, const WH_TYPE_ROW *row, void *handle, int semaphore)
{
    void *body = 0, *type = 0;
    if (ops->Reference(handle, 0, &body) < 0) return 0;
    if (!semaphore || (ops->State(body) == 0 && ops->Raise(body) == 0 && ops->State(body) == 1))
        type = WhTypeOf(body, row->Form);
    ops->Release(body);
    /* The kernel's check compares pointers: one that passes is the type, if
     * another is refused. */
    if (type && (WhTypeTry(ops, handle, type) < 0 || !ops->FileType ||
                 WhTypeTry(ops, handle, ops->FileType) != WH_TYPE_MISMATCH)) type = 0;
    return type;
}

static __inline void *WhTypeSemaphore(const WH_TYPE_OPS *ops, const WH_TYPE_ROW *row, void **handle)
{
    void *none = 0, *type = 0;
    long status;
    *handle = 0;
    if (!WhTypeTableHolds(ops, row)) {
        ops->Say("semaphore type: the service table is not as read");
        return 0;
    }
    if (!ops->StubMake(row->Semaphore)) {
        ops->Say("semaphore type: no memory for the stub");
        return 0;
    }
    status = ops->StubCall(&none, 2, 1);
    if (none) ops->Close(none);
    if (status != WH_TYPE_BAD_PARAMETER || none) ops->Say("semaphore type: the service does not check its counts");
    else if (ops->StubCall(handle, 0, 1) < 0 || !*handle) ops->Say("semaphore type: the service makes no object");
    else {
        type = WhTypeRead(ops, row, *handle, 1);
        if (!type) ops->Say("semaphore type: the object does not answer as a semaphore");
    }
    ops->StubFree();
    return type;
}

/* Either type is 0 when it could not be verified; the other does not wait
 * for it. row is 0 for a kernel nobody read. */
static __inline void WhTypesFind(const WH_TYPE_OPS *ops, const WH_TYPE_ROW *row, void **event, void **semaphore)
{
    void *eventHandle = 0, *semaphoreHandle = 0;
    *event = *semaphore = 0;
    if (!row) {
        ops->Say("object types: kernel not identified");
        return;
    }
    if (ops->CreateEvent(&eventHandle) < 0) eventHandle = 0;
    if (eventHandle) *event = WhTypeRead(ops, row, eventHandle, 0);
    if (*event && ops->EventType && *event != ops->EventType) *event = 0;
    if (!*event) ops->Say("event type: not verified");
    *semaphore = WhTypeSemaphore(ops, row, &semaphoreHandle);
    if (*event && *semaphore &&
        (*event == *semaphore || WhTypeTry(ops, eventHandle, *semaphore) != WH_TYPE_MISMATCH ||
         WhTypeTry(ops, semaphoreHandle, *event) != WH_TYPE_MISMATCH)) {
        *event = *semaphore = 0;
        ops->Say("object types: the two do not tell each other's handles apart");
    }
    if (semaphoreHandle) ops->Close(semaphoreHandle);
    if (eventHandle) ops->Close(eventHandle);
}

#endif
