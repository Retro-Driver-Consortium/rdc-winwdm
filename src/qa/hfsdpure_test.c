/* Native test of the WDMHOST FSD builder argument selection.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stddef.h>
#include <stdint.h>
/* The host-test DDK supplies its own calling-convention macro. */
#undef __cdecl
#include "vmm_hio_host/ntddk.h"
#include "../host/hfsdpure.h"

static int checks, failures;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

int main(void)
{
    static const struct {
        ULONG major, bufferless;
    } cases[] = {
        { IRP_MJ_PNP, IRP_MJ_FLUSH_BUFFERS },
        { IRP_MJ_POWER, IRP_MJ_FLUSH_BUFFERS },
        { IRP_MJ_FLUSH_BUFFERS, IRP_MJ_FLUSH_BUFFERS },
        { IRP_MJ_SHUTDOWN, IRP_MJ_SHUTDOWN },
        { IRP_MJ_READ, IRP_MJ_READ },
        { IRP_MJ_WRITE, IRP_MJ_WRITE }
    };
    LARGE_INTEGER offset, scratch;
    size_t i;
    char data = 0;
    PVOID buffer;

    offset.QuadPart = -0x100000001LL;
    scratch.QuadPart = -1;
    CHECK(WhFsdOffset(&offset, &scratch) == &offset);
    CHECK(offset.QuadPart == -0x100000001LL);
    CHECK(scratch.QuadPart == -1);
    CHECK(WhFsdOffset(NULL, &scratch) == &scratch);
    CHECK(scratch.QuadPart == 0);
    offset.QuadPart = 0;
    CHECK(WhFsdOffset(&offset, &scratch) == &offset);

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        ULONG major = cases[i].major;
        buffer = NULL;
        CHECK(WhFsdBuildMajor(major, &buffer, 0) == cases[i].bufferless);
        CHECK(buffer == NULL);
        CHECK(WhFsdBuildMajor(major, &buffer, 1) == major);
        CHECK(buffer == NULL);
        buffer = &data;
        CHECK(WhFsdBuildMajor(major, &buffer, 0) == cases[i].bufferless);
        CHECK(buffer == (cases[i].bufferless == major ? &data : NULL));
        buffer = &data;
        CHECK(WhFsdBuildMajor(major, &buffer, 1) == major);
        CHECK(buffer == &data);
    }
    printf("hfsdpure: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
