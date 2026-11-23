/* Optional I/O port wrappers for hosted drivers.
 *
 * A driver's configuration key may hold a PortQuirks DWORD:
 *   bit 0  log the driver's port writes (and the reads of bit 2) to the host log
 *   bit 1  write every byte or word as a read-modify-write of the enclosing
 *          DWORD
 *   bit 2  log port reads as well
 * Bit 1 exists for emulated devices whose register model only decodes
 * 32-bit accesses: QEMU's ES1370 ignores byte and word writes to offsets 1 - 3
 * of a register and turns a byte write to offset 0 into a DWORD write with
 * zero upper bytes, so the DAC1 rate select of its control register never
 * changes from 5512 Hz. Real
 * hardware does not need it. The flags apply to the image being linked;
 * WhPortQuirks is set by the loader for the duration of the link. */
#include "host.h"

#define WH_PORT_TRACE 1
#define WH_PORT_MERGE 2
#define WH_PORT_TRACE_READS 4
#define WH_PORT_TRACE_LIMIT 600

ULONG WhPortQuirks;
static ULONG active;                   /* union of the flags of all wrapped images */
static LONG traced;

typedef VOID (NTAPI *WRITE_UCHAR)(PUCHAR, UCHAR);
typedef VOID (NTAPI *WRITE_USHORT)(PUSHORT, USHORT);
typedef VOID (NTAPI *WRITE_ULONG)(PULONG, ULONG);
typedef UCHAR (NTAPI *READ_UCHAR)(PUCHAR);
typedef USHORT (NTAPI *READ_USHORT)(PUSHORT);
typedef ULONG (NTAPI *READ_ULONG)(PULONG);
static WRITE_UCHAR realWriteUchar;
static WRITE_USHORT realWriteUshort;
static WRITE_ULONG realWriteUlong;
static READ_UCHAR realReadUchar;
static READ_USHORT realReadUshort;
static READ_ULONG realReadUlong;

static void trace(const char *what, ULONG port, ULONG value)
{
    if (WhInterlockedAdd(&traced, 1) <= WH_PORT_TRACE_LIMIT) WhLog("port: %s %x = %x\n", what, port, value);
}

static VOID NTAPI wrapWriteUlong(PULONG port, ULONG value)
{
    if (active & WH_PORT_TRACE) trace("out32", (ULONG)(ULONG_PTR)port, value);
    realWriteUlong(port, value);
}

static void merge(ULONG port, ULONG value, ULONG bytes)
{
    ULONG aligned = port & ~3UL, shift = (port & 3) * 8, mask = (bytes == 1 ? 0xffUL : 0xffffUL) << shift, old;
    old = realReadUlong((PULONG)(ULONG_PTR)aligned);
    if (active & WH_PORT_TRACE) trace(bytes == 1 ? "out8 merged" : "out16 merged", port, value);
    realWriteUlong((PULONG)(ULONG_PTR)aligned, (old & ~mask) | ((value << shift) & mask));
}

static VOID NTAPI wrapWriteUchar(PUCHAR port, UCHAR value)
{
    ULONG p = (ULONG)(ULONG_PTR)port;
    if (active & WH_PORT_MERGE) { merge(p, value, 1); return; }
    if (active & WH_PORT_TRACE) trace("out8", p, value);
    realWriteUchar(port, value);
}

static VOID NTAPI wrapWriteUshort(PUSHORT port, USHORT value)
{
    ULONG p = (ULONG)(ULONG_PTR)port;
    if ((active & WH_PORT_MERGE) && (p & 3) != 3) { merge(p, value, 2); return; }
    if (active & WH_PORT_TRACE) trace("out16", p, value);
    realWriteUshort(port, value);
}

static UCHAR NTAPI wrapReadUchar(PUCHAR port)
{
    UCHAR v = realReadUchar(port);
    if (active & WH_PORT_TRACE_READS) trace("in8", (ULONG)(ULONG_PTR)port, v);
    return v;
}

static USHORT NTAPI wrapReadUshort(PUSHORT port)
{
    USHORT v = realReadUshort(port);
    if (active & WH_PORT_TRACE_READS) trace("in16", (ULONG)(ULONG_PTR)port, v);
    return v;
}

static ULONG NTAPI wrapReadUlong(PULONG port)
{
    ULONG v = realReadUlong(port);
    if (active & WH_PORT_TRACE_READS) trace("in32", (ULONG)(ULONG_PTR)port, v);
    return v;
}

/* Called by the linker for every HAL or NTOSKRNL name it resolved. */
PVOID WhPortWrap(const char *name, PVOID address)
{
    static const struct { const char *Name; PVOID Wrapper; PVOID *Real; } table[] = {
        { "WRITE_PORT_UCHAR", (PVOID)wrapWriteUchar, (PVOID *)&realWriteUchar },
        { "WRITE_PORT_USHORT", (PVOID)wrapWriteUshort, (PVOID *)&realWriteUshort },
        { "WRITE_PORT_ULONG", (PVOID)wrapWriteUlong, (PVOID *)&realWriteUlong },
        { "READ_PORT_UCHAR", (PVOID)wrapReadUchar, (PVOID *)&realReadUchar },
        { "READ_PORT_USHORT", (PVOID)wrapReadUshort, (PVOID *)&realReadUshort },
        { "READ_PORT_ULONG", (PVOID)wrapReadUlong, (PVOID *)&realReadUlong },
    };
    ULONG i;
    if (!WhPortQuirks || !address) return address;
    for (i = 0; i < sizeof(table) / sizeof(table[0]); ++i)
        if (!WhStrICmp(name, table[i].Name)) {
            if (!realReadUlong) realReadUlong = (READ_ULONG)WhSystemRoutine("READ_PORT_ULONG");
            if (!realWriteUlong) realWriteUlong = (WRITE_ULONG)WhSystemRoutine("WRITE_PORT_ULONG");
            if (!realReadUlong || !realWriteUlong) return address;
            *table[i].Real = address;
            active |= WhPortQuirks;
            return table[i].Wrapper;
        }
    return address;
}
