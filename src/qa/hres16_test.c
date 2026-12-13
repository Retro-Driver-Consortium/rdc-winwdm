/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef uint32_t ULONG;
typedef void *PVOID;
#include "../host/hres16.h"

static ULONG answer;
static ULONG nativeStub(void) { return answer; }
static ULONG wrapperStub(void) { return 0; }

int main(void)
{
    static const ULONG widened[] = { 0x0350, 0x0351, 0x0400 };
    static const ULONG plain[] = { 0x0310, 0x0500, 0x0501, 0x0502, 0x0600 };
    PVOID native = (PVOID)(uintptr_t)nativeStub, wrapper = (PVOID)(uintptr_t)wrapperStub;
    size_t i;
    for (i = 0; i < sizeof(widened) / sizeof(widened[0]); ++i) {
        assert(WhResourceSharedBinding(widened[i], native, wrapper) == wrapper);
        assert(WhResourceSharedBinding(widened[i], NULL, wrapper) == NULL);
    }
    for (i = 0; i < sizeof(plain) / sizeof(plain[0]); ++i)
        assert(WhResourceSharedBinding(plain[i], native, wrapper) == NULL);
    /* Junk high half from the thread pointer, count in the low word. */
    assert(WhResourceSharedWiden(0xABCD0001UL) == 1);
    assert(WhResourceSharedWiden(0x80520000UL) == 0);
    assert(WhResourceSharedWiden(0xfcbf0001UL) == 1);
    assert(WhResourceSharedWiden(0x0000ffffUL) == 0xffff);
    puts("hres16_test ok");
    return 0;
}
