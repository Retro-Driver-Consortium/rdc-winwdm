/* Host diagnostics at the Bochs/QEMU debug port and the control device ring. */
#include "host.h"
#include "hcov2d.h"
#include "../kernel/wdmfmt.h"
#include "../kernel/wdmdpnt.h"

#define WH_RING 16384
static char ring[WH_RING];
static volatile LONG ringHead;
static BOOLEAN debugPort = TRUE;
static const volatile BOOLEAN *kernelDebugger;      /* the kernel's KdDebuggerEnabled */

void WhLogKernelDebugger(const volatile BOOLEAN *enabled) { kernelDebugger = enabled; }

/* AT is the character's own place in the ring. */
static void emit(ULONG at, char c)
{
    if (debugPort) WkCcOutByte(0xe9, (unsigned char)c);
    ring[at % WH_RING] = c;
}

static volatile ULONG componentMasks[WK_DP_END];
static volatile ULONG win2000Mask = 1;

void WhLogInit(void)
{
    wkDpNtInitialize(componentMasks, &win2000Mask);
}

NTSTATUS NTAPI WhDbgQueryDebugFilterState(ULONG component, ULONG level)
{
    return wkDpQuery(componentMasks, win2000Mask, component, level);
}

NTSTATUS NTAPI WhDbgSetDebugFilterState(ULONG component, ULONG level, BOOLEAN enabled)
{
    volatile ULONG *target;
    ULONG old, updated, mask = levelMask(level);
    if (component < WK_DP_END) target = &componentMasks[component];
    else if (component == WK_DP_WIN2000) target = &win2000Mask;
    else return STATUS_INVALID_PARAMETER_1;
    do {
        old = *target;
        updated = enabled ? old | mask : old & ~mask;
    } while ((ULONG)WhInterlockedCompareExchange((volatile LONG *)target, (LONG)updated, (LONG)old) != old);
    return STATUS_SUCCESS;
}

typedef NTSTATUS (NTAPI *WH_ANSI_CONVERT)(PCHAR, ULONG, PULONG, PCWSTR, ULONG);
static WH_ANSI_CONVERT ansiConvert;

unsigned WkFormatAnsiChar(unsigned short c, unsigned char bytes[2])
{
    WH_ANSI_CONVERT convert = ansiConvert;
    ULONG written;
    /* XP's Unicode debug formats require PASSIVE_LEVEL. NLS is pageable. */
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return 0;
    if (!convert) {
        /* The first host log can precede system module discovery. */
        convert = (WH_ANSI_CONVERT)WhSystemRoutine("RtlUnicodeToMultiByteN");
        if (!convert) return 0;
        ansiConvert = convert;
    }
    if (!NT_SUCCESS(convert((PCHAR)bytes, 2, &written, &c, sizeof(c)))) return 0;
    return (unsigned)written;
}

unsigned short WkFormatWideChar(unsigned char c)
{
    typedef NTSTATUS (NTAPI *CONVERT)(PWSTR, ULONG, PULONG, const char *, ULONG);
    static CONVERT convert;
    WCHAR wide;
    ULONG written;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return '?';
    if (!convert) {
        convert = (CONVERT)WhSystemRoutine("RtlMultiByteToUnicodeN");
        if (!convert) return '?';
    }
    if (NT_SUCCESS(convert(&wide, sizeof(wide), &written, (const char *)&c, 1)) &&
        written == sizeof(wide))
        return wide;
    return '?';
}

static void logV(int mode, const char *prefix, const char *format, va_list args,
    ULONG component, ULONG level)
{
    char buffer[WK_DEBUG_BYTES + 1];
    size_t i, count = WkDebugFormat(buffer, WK_DEBUG_BYTES, mode, prefix, format, args, WkFormatAnsiChar);
    ULONG flags, at;
    buffer[count] = 0;
    if (mode & WK_FMT_DEBUG) WhCov2DebugPrint(buffer, (USHORT)count, component, level);
    /* The whole text's place is taken in one step, so that another processor
     * writing at the same time, at any IRQL, gets the place after it. */
    at = (ULONG)WhInterlockedFetchAdd(&ringHead, (LONG)count);
    flags = WkCcSaveDisable();
    for (i = 0; i < count; ++i) emit(at + (ULONG)i, buffer[i]);
    WkCcRestore(flags);
    /* A driver's own text goes to a kernel debugger too, where the system
     * runs with one; without one nothing is called. */
    if ((mode & WK_FMT_DEBUG) && kernelDebugger && *kernelDebugger) DbgPrint("%s", buffer);
}

void WhLogV(const char *format, va_list args)
{
    /* DPFLTR_DEFAULT_ID (101) and DPFLTR_INFO_LEVEL (3) on Windows 7. */
    logV(WK_FMT_DEBUG | WK_FMT_XP, NULL, format, args, 101, 3);
}

ULONG WhLogExV(const char *prefix, ULONG component, ULONG level, const char *format, va_list args)
{
    if (component != WK_DP_WIN2000 && !wkDpPrintEnabled(componentMasks, win2000Mask, component, level))
        return STATUS_SUCCESS;
    logV(WK_FMT_DEBUG | WK_FMT_XP, prefix, format, args, component, level);
    return 1;
}

void WhLogInternalV(const char *format, va_list args)
{
    logV(WK_FMT_INTERNAL, NULL, format, args, 0, 0);
}

void WhLog(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    WhLogInternalV(format, args);
    va_end(args);
}

void WhLogWide(const char *prefix, PCWSTR text, ULONG chars)
{
    UNICODE_STRING u;
    u.Buffer = (PWSTR)text;
    u.Length = u.MaximumLength = (USHORT)(chars * 2);
    WhLog("%s%wZ\n", prefix, &u);
}

/* Copies the most recent log text (oldest first) for the control device. */
ULONG WhLogCopy(PCHAR buffer, ULONG capacity)
{
    ULONG head = (ULONG)ringHead, count = head < WH_RING ? head : WH_RING, start = head - count, i;
    if (count > capacity) { start += count - capacity; count = capacity; }
    for (i = 0; i < count; ++i) buffer[i] = ring[(start + i) % WH_RING];
    return count;
}
