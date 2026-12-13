/* The VMM's hardware fault records (record 0007, section 4, step 7).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include "../kernel/vxd_fault.h"

static unsigned int checks;
static int failures;

#define CHECK(e) do { ++checks; if (!(e)) { puts("FAIL " #e); ++failures; } } while (0)

static void records(void)
{
    static const struct {
        unsigned int Vector, Code, Delta, Count, P0, P1;
    } cases[] = {
        { 0, 0xc0000094U, 0, 0, 0, 0 }, { 1, 0x80000004U, 0, 0, 0, 0 },
        { 3, 0x80000003U, 1, 3, 0, 0 }, { 4, 0xc0000095U, 1, 0, 0, 0 },
        { 6, 0xc000001dU, 0, 0, 0, 0 },
        { 13, 0xc0000005U, 0, 0, 0, 0 }, { 14, 0xc0000005U, 0, 2, 1, 0xfedcba98U },
        { 16, 0xc0000005U, 0, 0, 0, 0 }, { 19, 0xc0000005U, 0, 0, 0, 0 },
        { WK_FAULT_UNKNOWN, 0xc0000005U, 0, 0, 0, 0 }
    };
    WK_FAULT f = {0, 0x40, 0x1020, 0x28, 0x202, 2, 0xfedcba98U, 0x1234};
    WK_FAULT_INFO got;
    unsigned int i;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        f.Vector = cases[i].Vector;
        WkFaultInfo(&f, 1, 0, &got);
        CHECK(got.Code == cases[i].Code);
        CHECK(got.Address == 0x1020 - cases[i].Delta);
        CHECK(got.ContextEip == 0x1020 - (cases[i].Vector == 3));
        CHECK(got.Count == cases[i].Count);
        CHECK(got.Parameter[0] == cases[i].P0 && got.Parameter[1] == cases[i].P1);
        CHECK(got.Parameter[2] == 0);
    }
    f.Vector = 5;
    WkFaultInfo(&f, 0, 0, &got);
    CHECK(got.Code == 0xc000008cU && got.Address == 0 && got.ContextEip == 0 && got.Count == 0);
    f.Vector = 13;
    WkFaultInfo(&f, 0, 0, &got);
    CHECK(got.Code == 0xc0000005U && got.Address == 0 && got.ContextEip == 0 && got.Count == 2);
    CHECK(got.Parameter[0] == 0 && got.Parameter[1] == 0xffffffffU);
    f.Vector = 14;
    f.Error = 5;
    WkFaultInfo(&f, 1, 0, &got);
    CHECK(got.Count == 2 && got.Parameter[0] == 0 && got.Parameter[1] == 0xfedcba98U);
    WkFaultInfo(&f, 0, 0, &got);
    CHECK(got.Code == 0xc0000005U && got.Address == 0 && got.Count == 0);
    f.Vector = 0;
    WkFaultInfo(&f, 1, 1, &got);
    CHECK(got.Code == 0xc0000095U);
    WkFaultInfo(&f, 0, 1, &got);
    CHECK(got.Code == 0xc0000094U && got.Address == 0);
}

static void continuationAddresses(void)
{
    WK_FAULT fault = {6, 0x40, 0x1020, 0x28, 0x202, 0, 0, 0x1234};
    CHECK(WkFaultValid(&fault, fault.Cs, fault.Esp, 0x1000, 0x1100));
    fault.Vector = WK_FAULT_UNKNOWN;
    CHECK(!WkFaultValid(&fault, fault.Cs, fault.Esp, 0x1000, 0x1100));
    fault.Vector = 6;
    fault.Eip = 0;
    CHECK(!WkFaultValid(&fault, fault.Cs, fault.Esp, 0, 0x1100));
    fault.Vector = 3;
    fault.Eip = 1;
    CHECK(!WkFaultValid(&fault, fault.Cs, fault.Esp, 0, 0x1100));
}

static int redirect(WK_FAULT_SLOT *slot, unsigned int *frame, unsigned int start,
    unsigned int end)
{
    unsigned int key = slot->Fault.Esp - WK_FAULT_ESP_BYTES - 0x14;
    if (!WkFaultCanRedirect(&slot->Fault, 0x28, key, start, end)) return 0;
    WkFaultRedirectTrap(slot, frame);
    return 1;
}

static void into(void)
{
    const unsigned int start = 0x1000, end = 0x1100;
    WK_FAULT fault = {4, 0x4030, end, 0x28, 0x202, 0, 0, 0x1234};
    WK_FAULT_SLOT slot = {0};
    unsigned int frame[12] = {0};
    WK_FAULT_INFO info;
    CHECK(WkFaultValid(&fault, fault.Cs, fault.Esp, start, end));
    WkFaultInfo(&fault, 1, 0, &info);
    CHECK(info.Address == end - 1 && info.ContextEip == end);
    slot.Fault = fault;
    frame[WK_FAULT_EIP] = end;
    CHECK(redirect(&slot, frame, start, end));
    CHECK(slot.Ready && frame[WK_FAULT_EIP] == fault.Target && slot.Fault.Eip == end);
    fault.Eip = start;
    CHECK(!WkFaultValid(&fault, fault.Cs, fault.Esp, start, end));
    fault.Eip = end + 1;
    CHECK(!WkFaultValid(&fault, fault.Cs, fault.Esp, start, end));
    WkFaultInfo(&fault, 0, 0, &info);
    CHECK(info.Address == 0 && info.ContextEip == 0);
}

static void slots(void)
{
    const WK_FAULT f = {0, 0x40, 0x1020, 0x28, 0x202, 0, 0, 0x1234};
    WK_FAULT_SLOT table[WK_FAULT_SLOTS];
    WK_FAULT got;
    WK_FAULT_INFO info;
    memset(table, 0, sizeof(table));
    memset(&got, 0, sizeof(got));
    got.Vector = WK_FAULT_UNKNOWN;
    /* A refused hook has no observation to publish. */
    CHECK(!WkFaultTake(table, f.Target, f.Esp, &got));
    WkFaultInfo(&got, 0, 0, &info);
    CHECK(info.Code == 0xc0000005U && info.Address == 0 && info.Count == 0);

    table[0].Fault = f;
    CHECK(!WkFaultReady(&table[0], f.Eip));
    CHECK(!WkFaultTake(table, f.Target, f.Esp, &got));
    CHECK(WkFaultReady(&table[0], f.Target));
    table[1].Fault = f;
    table[1].Fault.Vector = 6;
    table[1].Fault.Esp = 0x10;
    CHECK(WkFaultReady(&table[1], f.Target));
    CHECK(WkFaultTake(table, f.Target, 0x10, &got) && got.Vector == 6);
    CHECK(!WkFaultTake(table, f.Target, 0x10, &got));
    CHECK(!WkFaultTake(table, f.Target, 0x44, &got));
    CHECK(WkFaultTake(table, f.Target, f.Esp, &got) && got.Vector == 0);
    CHECK(!WkFaultTake(table, f.Target, f.Esp, &got));
    CHECK(WkFaultReady(&table[0], f.Target));
    CHECK(!WkFaultTake(table, f.Target + 1, f.Esp, &got));
    CHECK(!WkFaultTake(table, f.Target, f.Esp, &got));

    CHECK(WkFaultValid(&f, 0x28, 0x40, 0x1000, 0x1100));
    CHECK(!WkFaultValid(&f, 0x2b, 0x40, 0x1000, 0x1100));
    CHECK(!WkFaultValid(&f, 0x30, 0x40, 0x1000, 0x1100));
    CHECK(!WkFaultValid(&f, 0x28, 0x44, 0x1000, 0x1100));
    CHECK(!WkFaultValid(&f, 0x28, 0x40, 0x1000, 0x1020));
    CHECK(!WkFaultValid(&f, 0x28, 0x40, 0x1021, 0x1100));
    got = f;
    got.Vector = 3;
    CHECK(!WkFaultValid(&got, 0x28, 0x40, 0x1020, 0x1100));
    got = f;
    got.Flags = 0x20202;
    CHECK(!WkFaultValid(&got, 0x28, 0x40, 0x1000, 0x1100));
    got = f;
    got.Cs = 0x2b;
    CHECK(WkFaultReady(&table[0], f.Target));
    table[0].Fault = got;
    CHECK(WkFaultTake(table, f.Target, f.Esp, &got));
    WkFaultInfo(&got, WkFaultValid(&got, 0x28, 0x40, 0x1000, 0x1100), 1, &info);
    CHECK(info.Code == 0xc0000094U && info.Address == 0);
    CHECK(info.ContextEip == 0);
}

static void breakpoints(void)
{
    const unsigned int start = 0x1000, end = 0x1100, target = 0x2000;
    WK_FAULT_SLOT table[WK_FAULT_SLOTS];
    WK_FAULT_SLOT *slot = &table[0];
    WK_FAULT fault;
    WK_FAULT_INFO info;
    unsigned int frame[WK_FAULT_ESP_BYTES / sizeof(unsigned int)] = {0};
    unsigned int *ip = &frame[WK_FAULT_EIP];
    memset(table, 0, sizeof(table));
    *ip = start + 1;
    slot->Fault.Vector = 3;
    slot->Fault.Esp = 0x4000 + WK_FAULT_ESP_BYTES;
    slot->Fault.Eip = *ip;
    slot->Fault.Cs = 0x28;
    slot->Fault.Flags = 0x202;
    slot->Fault.Target = target;
    CHECK(!slot->Ready && *ip == start + 1);
    slot->Fault.Vector = 6;
    CHECK(!redirect(slot, frame, start, end));
    slot->Fault.Vector = 3;
    slot->Fault.Cs = 0x2b;
    CHECK(!redirect(slot, frame, start, end));
    slot->Fault.Cs = 0;
    CHECK(!redirect(slot, frame, start, end));
    slot->Fault.Cs = 0x28;
    slot->Fault.Flags |= 0x20000;
    CHECK(!redirect(slot, frame, start, end));
    slot->Fault.Flags = 0x202;
    CHECK(!slot->Ready && *ip == start + 1);

    slot->Fault.Eip = *ip = start;
    CHECK(!redirect(slot, frame, start, end));
    slot->Fault.Eip = *ip = end + 1;
    CHECK(!redirect(slot, frame, start, end));
    CHECK(!slot->Ready && *ip == end + 1);

    slot->Fault.Eip = *ip = start + 1;
    slot->Key = 0x1234;
    CHECK(redirect(slot, frame, start, end));
    CHECK(slot->Ready && slot->Key == 0 && *ip == target);
    CHECK(WkFaultTake(table, target, 0x4030, &fault));
    CHECK(fault.Vector == 3 && fault.Target == target && fault.Eip == start + 1);
    CHECK(fault.Esp == 0x4030 && fault.Cs == 0x28 && fault.Flags == 0x202);

    slot->Fault.Eip = *ip = end;
    CHECK(WkFaultInRange(3, end, start, end));
    CHECK(redirect(slot, frame, start, end));
    CHECK(slot->Ready && *ip == target);
    CHECK(WkFaultTake(table, target, 0x4030, &fault));
    CHECK(WkFaultValid(&fault, 0x28, 0x4030, start, end));
    WkFaultInfo(&fault, 1, 0, &info);
    CHECK(info.Code == 0x80000003U && info.Address == end - 1 && info.ContextEip == end - 1);
    CHECK(info.Count == 3 && !info.Parameter[0] && !info.Parameter[1] && !info.Parameter[2]);
}

static void singleSteps(void)
{
    const unsigned int start = 0x1000, end = 0x1100, target = 0x2000;
    WK_FAULT_SLOT table[WK_FAULT_SLOTS] = {0};
    WK_FAULT_SLOT *slot = &table[0];
    WK_FAULT fault;
    WK_FAULT_INFO info;
    unsigned int frame[WK_FAULT_ESP_BYTES / sizeof(unsigned int)] = {0};
    unsigned int *ip = &frame[WK_FAULT_EIP], *flags = &frame[WK_FAULT_FLAGS];
    slot->Fault.Vector = 1;
    slot->Fault.Esp = 0x4030;
    slot->Fault.Eip = *ip = start;
    slot->Fault.Cs = 0x28;
    slot->Fault.Flags = *flags = 0x303;
    slot->Fault.Target = target;
    slot->Fault.Cs = 0x2b;
    CHECK(!redirect(slot, frame, start, end));
    slot->Fault.Cs = 0x28;
    slot->Fault.Flags = *flags = 0x20303;
    CHECK(!redirect(slot, frame, start, end));
    CHECK(!slot->Ready && *ip == start && *flags == 0x20303);
    slot->Fault.Flags = *flags = 0x303;

    slot->Fault.Eip = *ip = start - 1;
    CHECK(!redirect(slot, frame, start, end));
    slot->Fault.Eip = *ip = end + 1;
    CHECK(!redirect(slot, frame, start, end));
    CHECK(!slot->Ready && *ip == end + 1 && *flags == 0x303);

    slot->Fault.Eip = *ip = start;
    slot->Key = 0x1234;
    CHECK(WkFaultInRange(1, start, start, end));
    CHECK(redirect(slot, frame, start, end));
    CHECK(slot->Ready && slot->Key == 0 && *ip == target);
    CHECK(*flags == 0x203);
    CHECK(WkFaultTake(table, target, 0x4030, &fault) && fault.Eip == start);

    slot->Fault.Eip = *ip = end;
    *flags = 0x303;
    CHECK(WkFaultInRange(1, end, start, end));
    CHECK(redirect(slot, frame, start, end));
    CHECK(WkFaultTake(table, target, 0x4030, &fault));
    CHECK(WkFaultValid(&fault, 0x28, 0x4030, start, end));
    WkFaultInfo(&fault, 1, 0, &info);
    CHECK(info.Code == 0x80000004U && info.Address == end && info.ContextEip == end);
    CHECK(info.Count == 0);
}

typedef struct INPUT {
    unsigned int Ip;
    const unsigned char *Code;
    unsigned int Length, Address, Segment, Width, Divisor, Reads;
} INPUT;

static int readOperand(void *opaque, unsigned int segment, unsigned int address, unsigned int bytes,
    unsigned int *value)
{
    INPUT *in = opaque;
    unsigned int i;
    if (segment == WK_FAULT_CS_SEG && address - in->Ip < in->Length) {
        unsigned int offset = address - in->Ip;
        if (bytes > in->Length - offset) return 0;
        *value = 0;
        for (i = 0; i < bytes; ++i) *value |= (unsigned int)in->Code[offset + i] << (i * 8);
        return 1;
    }
    if (!in->Width || address != in->Address || segment != in->Segment || bytes != in->Width) return 0;
    ++in->Reads;
    *value = in->Divisor;
    return 1;
}

static void divide(void)
{
    static const struct {
        unsigned char Code[16];
        unsigned int Length, Address, Segment, Width, Overflow;
    } cases[] = {
        { {0xf6, 0xf0}, 2, 0, 0, 0, 0 },             /* div al */
        { {0xf6, 0xfc}, 2, 0, 0, 0, 1 },             /* idiv ah */
        { {0xf6, 0xf2}, 2, 0, 0, 0, 1 },             /* div dl */
        { {0xf6, 0xfa}, 2, 0, 0, 0, 1 },             /* idiv dl */
        { {0xf7, 0xf1}, 2, 0, 0, 0, 1 },             /* div ecx */
        { {0xf7, 0xfa}, 2, 0, 0, 0, 1 },             /* idiv edx */
        { {0x66, 0xf7, 0xf1}, 3, 0, 0, 0, 0 },       /* div cx */
        { {0x66, 0x66, 0xf7, 0xfa}, 4, 0, 0, 0, 1 }, /* idiv dx */
        { {0xf3, 0xf6, 0x33}, 3, 0x20, WK_FAULT_DS, 1, 1 },
        { {0xf6, 0x7d, 0xfc}, 3, 0x7c, WK_FAULT_SS, 1, 1 },
        { {0x66, 0xf7, 0x73, 0xfe}, 4, 0x1e, WK_FAULT_DS, 2, 1 },
        { {0x66, 0xf7, 0x3d, 0x98, 0x76, 0x54, 0x32}, 7, 0x32547698, WK_FAULT_DS, 2, 1 },
        { {0xf7, 0x34, 0x24}, 3, 0x60, WK_FAULT_SS, 4, 1 },
        { {0x64, 0xf7, 0x7c, 0x95, 0x04}, 5, 0x90, WK_FAULT_FS, 4, 1 },
        { {0x67, 0xf7, 0x36, 0x34, 0x12}, 5, 0x1234, WK_FAULT_DS, 4, 1 },
        { {0x26, 0x65, 0x67, 0xf7, 0x7b, 0xfc}, 6, 0x8c, WK_FAULT_GS, 4, 1 },
        { {0x67, 0xf6, 0x7a, 0xfc}, 4, 0x84, WK_FAULT_SS, 1, 1 },
        { {0x67, 0x67, 0xf7, 0x80, 0, 0}, 6, 0, 0, 0, 0 }, /* /0 TEST */
        { {0xf0, 0xf7, 0xfa}, 3, 0, 0, 0, 0 },
        { {0xf7, 0x34}, 2, 0, 0, 0, 0 },             /* truncated SIB */
        { {0xf7, 0x73, 0xfe}, 3, 0, 0, 0, 0 },       /* unreadable divisor */
        { {0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0xf7,0xfa}, 16, 0, 0, 0, 0 },
    };
    const unsigned int regs[] = {0x100, 0x10000, 3, 0x20, 0x60, 0x80, 8, 0x10};
    unsigned int i;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        INPUT in;
        in.Ip = 0x1fff;               /* reads may straddle a page boundary */
        in.Code = cases[i].Code;
        in.Length = cases[i].Length;
        in.Address = cases[i].Address;
        in.Segment = cases[i].Segment;
        in.Width = cases[i].Width;
        in.Divisor = 1;
        in.Reads = 0;
        CHECK(WkFaultDivideOverflow(in.Ip, regs, readOperand, &in) == (int)cases[i].Overflow);
        if (in.Width) {
            CHECK(in.Reads == 1);
            in.Divisor = in.Width == 1 ? 0x100 : in.Width == 2 ? 0x10000 : 0;
            CHECK(!WkFaultDivideOverflow(in.Ip, regs, readOperand, &in));
            CHECK(in.Reads == 2);
        }
    }
}

int main(void)
{
    records();
    continuationAddresses();
    slots();
    breakpoints();
    into();
    singleSteps();
    divide();
    printf("vmm_fault_test: %u checks, %d failed\n", checks, failures);
    return failures != 0;
}
