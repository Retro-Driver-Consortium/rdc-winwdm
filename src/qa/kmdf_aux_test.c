/*
 * kmdf_aux_test.c - host checks of the own KMDF's AuxKlibQueryModuleInformation
 * (kmdf/port/rdckmdfaux.c) over the system's module list as Windows 2000 and
 * XP answer it (issue 0009).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "aux_klib.h"

#include <stdio.h>
#include <stdlib.h>

#define WK_MODQUERY_FREE(list, tag) ExFreePoolWithTag((list), (tag))
#include "../kernel/wkmodquery.h"

static unsigned checks;

#define CHECK(condition) do { \
    ++checks; \
    if (!(condition)) { \
        fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
        exit(EXIT_FAILURE); \
    } \
} while (0)

#define MODULE_TAG 0x6d4b6452UL   /* 'mKdR', rdckmdfaux.c's */
/* RTL_PROCESS_MODULES and RTL_PROCESS_MODULE_INFORMATION on each host ABI. */
#ifdef _WIN64
#define HEADER 8
#define ENTRY 296
#define IMAGE_BASE 16
#define IMAGE_SIZE 24
#define NAME_OFFSET 38
#define PATH 40
#define BASE_ADDRESS UINT64_C(0xfffff80000400000)
#else
#define HEADER 4
#define ENTRY 284
#define IMAGE_BASE 8
#define IMAGE_SIZE 12
#define NAME_OFFSET 26
#define PATH 28
#define BASE_ADDRESS UINT32_C(0x80400000)
#endif
#define BASE_AT(i) (BASE_ADDRESS + (i) * (uintptr_t)0x10000)

/* Windows 2000: a query whose buffer cannot hold the count gets
 * STATUS_INFO_LENGTH_MISMATCH and no size; XP and later (sizesEmpty) tell the
 * size to it too, so only a reader that probes with no buffer sees the two
 * differ; silent tells no size to a buffer too small; badLength answers a
 * success with a length past the buffer (1) or shorter than the header (2). Each query lists growth more modules
 * than the last, for growthCalls queries. */
static int sizesEmpty, silent, poolFails, badLength;
static ULONG modules = 3, growth, growthCalls, queries, lengths[8];
static NTSTATUS refusal;
static long allocations;

NTSYSAPI NTSTATUS NTAPI ZwQuerySystemInformation(ULONG kind, PVOID buffer, ULONG length, PULONG returned)
{
    ULONG count = modules, need, i;
    UCHAR *out = buffer;

    CHECK(kind == 11 && returned != NULL);
    CHECK(queries < 50);   /* a reader with no bound would loop here */
    if (queries < sizeof(lengths) / sizeof(lengths[0]))
        lengths[queries] = buffer != NULL ? length : 0;
    ++queries;
    if (refusal)
        return refusal;
    if (growthCalls) {
        modules += growth;
        --growthCalls;
    }
    need = HEADER + count * ENTRY;
    if (buffer == NULL || length < sizeof(ULONG)) {
        if (sizesEmpty)
            *returned = need;
        return STATUS_INFO_LENGTH_MISMATCH;
    }
    *(ULONG *)out = count;
    if (length < need) {
        if (!silent)
            *returned = need;
        return STATUS_INFO_LENGTH_MISMATCH;
    }
    *returned = badLength == 1 ? length + 1 : badLength == 2 ? 2 : need;
    memset(out + sizeof(ULONG), 0, need - sizeof(ULONG));
    for (i = 0; i < count; ++i) {
        UCHAR *entry = out + HEADER + i * ENTRY;
        uintptr_t base = BASE_AT(i);
        ULONG size = 0x1000UL + i;
        USHORT offset = 12;
        memcpy(entry + IMAGE_BASE, &base, sizeof(base));
        memcpy(entry + IMAGE_SIZE, &size, sizeof(size));
        memcpy(entry + NAME_OFFSET, &offset, sizeof(offset));
        snprintf((char *)entry + PATH, 256, "\\SystemRoot\\M%04u.SYS", (unsigned)i);
    }
    return STATUS_SUCCESS;
}

PVOID ExAllocatePoolWithTag(POOL_TYPE pool, size_t bytes, ULONG tag)
{
    PVOID p;
    CHECK(pool == PagedPool && tag == MODULE_TAG && bytes > 0);
    if (poolFails)
        return NULL;
    p = malloc(bytes);
    CHECK(p != NULL);
    ++allocations;
    return p;
}

VOID ExFreePoolWithTag(PVOID p, ULONG tag)
{
    CHECK(p != NULL && tag == MODULE_TAG && allocations > 0);
    --allocations;
    free(p);
}

static void reset(int empty, int quiet, ULONG count, ULONG grow, ULONG calls)
{
    sizesEmpty = empty;
    silent = quiet;
    modules = count;
    growth = grow;
    growthCalls = calls;
    refusal = 0;
    poolFails = 0;
    badLength = 0;
    queries = 0;
    memset(lengths, 0, sizeof(lengths));
}

/* The framework's two calls: the size, then the list (fxbugcheckcallback.cpp). */
static void readsAll(ULONG count)
{
    AUX_MODULE_EXTENDED_INFO extended[40];
    AUX_MODULE_BASIC_INFO basic[40];
    ULONG size = 0, i;

    CHECK(count <= 40);
    CHECK(AuxKlibQueryModuleInformation(&size, sizeof(AUX_MODULE_EXTENDED_INFO), NULL) == STATUS_SUCCESS);
    CHECK(size == count * sizeof(AUX_MODULE_EXTENDED_INFO) && allocations == 0);
    size = sizeof(extended);
    CHECK(AuxKlibQueryModuleInformation(&size, sizeof(AUX_MODULE_EXTENDED_INFO), extended) == STATUS_SUCCESS);
    CHECK(size == count * sizeof(AUX_MODULE_EXTENDED_INFO));
    for (i = 0; i < count; ++i) {
        char name[32];
        snprintf(name, sizeof(name), "\\SystemRoot\\M%04u.SYS", (unsigned)i);
        CHECK((uintptr_t)extended[i].BasicInfo.ImageBase == BASE_AT(i));
        CHECK(extended[i].ImageSize == 0x1000UL + i && extended[i].FileNameOffset == 12);
        CHECK(!strcmp((const char *)extended[i].FullPathName, name));
    }
    size = sizeof(basic);
    CHECK(AuxKlibQueryModuleInformation(&size, sizeof(AUX_MODULE_BASIC_INFO), basic) == STATUS_SUCCESS);
    CHECK(size == count * sizeof(AUX_MODULE_BASIC_INFO));
    CHECK((uintptr_t)basic[count - 1].ImageBase == BASE_AT(count - 1));
    CHECK(allocations == 0);
}

int main(void)
{
    ULONG size;
    AUX_MODULE_BASIC_INFO small[2];

    (void)WkModQueryList;   /* the port's copy is the one under test; this file takes the header's bounds */
    #ifdef _WIN64
    _Static_assert(ENTRY * 13 < WK_MODQUERY_SLACK && ENTRY * 14 > WK_MODQUERY_SLACK, "amd64 slack");
#else
    _Static_assert(ENTRY * 14 < WK_MODQUERY_SLACK && ENTRY * 15 > WK_MODQUERY_SLACK, "x86 slack");
#endif

    /* Windows 2000: the size is asked with a buffer that holds the count. */
    reset(0, 0, 3, 0, 0);
    readsAll(3);
    CHECK(queries == 6 && lengths[0] == sizeof(ULONG) && lengths[1] == HEADER + 3 * ENTRY + WK_MODQUERY_SLACK);
    /* XP and later: the same reads, as no query goes without a buffer. */
    reset(1, 0, 3, 0, 0);
    readsAll(3);
    CHECK(queries == 6 && lengths[0] == sizeof(ULONG));
    /* Modules loaded between the calls: within the slack, then past it. */
    reset(0, 0, 3, 10, 1);
    size = 0;
    CHECK(AuxKlibQueryModuleInformation(&size, sizeof(AUX_MODULE_BASIC_INFO), NULL) == STATUS_SUCCESS);
    CHECK(size == 13 * sizeof(AUX_MODULE_BASIC_INFO) && queries == 2 && allocations == 0);
    reset(0, 0, 3, 20, 2);
    size = 0;
    CHECK(AuxKlibQueryModuleInformation(&size, sizeof(AUX_MODULE_BASIC_INFO), NULL) == STATUS_SUCCESS);
    CHECK(size == 43 * sizeof(AUX_MODULE_BASIC_INFO) && queries == 4 && allocations == 0);
    /* A list that keeps outgrowing the buffer: a bounded number of reads. */
    reset(0, 0, 3, 100, 1000);
    CHECK(AuxKlibQueryModuleInformation(&size, sizeof(AUX_MODULE_BASIC_INFO), NULL) == STATUS_INFO_LENGTH_MISMATCH);
    CHECK(queries == 1 + WK_MODQUERY_TRIES && allocations == 0);
    /* No size at all: a first guess, then twice the last buffer. */
    reset(0, 1, 3, 0, 0);
    readsAll(3);
    CHECK(lengths[1] == WK_MODQUERY_FIRST + WK_MODQUERY_SLACK);
    reset(0, 1, 90, 0, 0);
    size = 0;
    CHECK(AuxKlibQueryModuleInformation(&size, sizeof(AUX_MODULE_BASIC_INFO), NULL) == STATUS_SUCCESS);
    CHECK(size == 90 * sizeof(AUX_MODULE_BASIC_INFO) && queries == 3 && allocations == 0);
    CHECK(lengths[2] == 2 * (WK_MODQUERY_FIRST + WK_MODQUERY_SLACK) + WK_MODQUERY_SLACK);
    /* Over the bound (1 MB): not read. */
    reset(1, 0, 4000, 0, 0);
    CHECK(AuxKlibQueryModuleInformation(&size, sizeof(AUX_MODULE_BASIC_INFO), NULL) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(queries == 1 && allocations == 0);
    /* A refused class and no pool come back to the caller; nothing is left allocated. */
    reset(0, 0, 3, 0, 0);
    refusal = STATUS_NOT_IMPLEMENTED;
    CHECK(AuxKlibQueryModuleInformation(&size, sizeof(AUX_MODULE_BASIC_INFO), NULL) == STATUS_NOT_IMPLEMENTED);
    CHECK(queries == 1 && allocations == 0);
    reset(0, 0, 3, 0, 0);
    poolFails = 1;
    CHECK(AuxKlibQueryModuleInformation(&size, sizeof(AUX_MODULE_BASIC_INFO), NULL) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(queries == 1 && allocations == 0);
    /* A success whose length is past the buffer or short of the header: not read, the block freed by tag. */
    reset(0, 0, 3, 0, 0);
    badLength = 1;
    CHECK(AuxKlibQueryModuleInformation(&size, sizeof(AUX_MODULE_BASIC_INFO), NULL) == STATUS_INFO_LENGTH_MISMATCH);
    CHECK(queries == 2 && allocations == 0);
    reset(0, 0, 3, 0, 0);
    badLength = 2;
    CHECK(AuxKlibQueryModuleInformation(&size, sizeof(AUX_MODULE_BASIC_INFO), NULL) == STATUS_INFO_LENGTH_MISMATCH);
    CHECK(queries == 2 && allocations == 0);
    /* The caller's buffer too small, and a bad element size, as before. */
    reset(0, 0, 3, 0, 0);
    size = sizeof(small);
    CHECK(AuxKlibQueryModuleInformation(&size, sizeof(AUX_MODULE_BASIC_INFO), small) == STATUS_BUFFER_TOO_SMALL);
    CHECK(size == 3 * sizeof(AUX_MODULE_BASIC_INFO) && allocations == 0);
    CHECK(AuxKlibQueryModuleInformation(&size, 3, NULL) == STATUS_INVALID_PARAMETER);
    CHECK(AuxKlibQueryModuleInformation(NULL, sizeof(AUX_MODULE_BASIC_INFO), NULL) == STATUS_INVALID_PARAMETER);
    /* A list of no modules (NT 3.x's host with nothing hosted): the probe itself succeeds. */
    reset(0, 0, 0, 0, 0);
    size = 1;
    CHECK(AuxKlibQueryModuleInformation(&size, sizeof(AUX_MODULE_BASIC_INFO), NULL) == STATUS_SUCCESS);
    CHECK(size == 0 && queries == 2 && lengths[1] == HEADER + WK_MODQUERY_SLACK && allocations == 0);
    printf("kmdf_aux_test (%u-bit): %u checks, 0 failures\n", (unsigned)sizeof(PVOID) * 8, checks);
    return 0;
}
