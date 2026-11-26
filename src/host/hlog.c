/* Host diagnostics: a tiny formatter that writes to the Bochs/QEMU debug
 * console port 0xE9 and to a small ring the control device returns. */
#include "host.h"

#define WH_RING 16384
static char ring[WH_RING];
static ULONG ringHead;
static BOOLEAN debugPort = TRUE;

static void emit(char c)
{
    if (debugPort) WkCcOutByte(0xe9, (unsigned char)c);
    ring[ringHead++ % WH_RING] = c;
}

static void emitText(const char *text)
{
    while (*text) emit(*text++);
}

/* A 64-bit value is divided by host/hmath.asm's helpers; a 32-bit one, the
 * common case and the one interrupt service routines log, by the CPU's. */
static void emitDigits(ULONGLONG value, unsigned base, int width, char pad, BOOLEAN negative, BOOLEAN upper)
{
    char digits[24];
    int count = 0;
    do {
        unsigned d;
        if (value >> 32) { d = (unsigned)(value % base); value /= base; }
        else { ULONG v = (ULONG)value; d = v % base; value = v / base; }
        digits[count++] = (char)(d < 10 ? '0' + d : (upper ? 'A' : 'a') + d - 10);
    } while (value && count < 24);
    if (negative) emit('-');
    while (width-- > count) emit(pad);
    while (count) emit(digits[--count]);
}

static void emitNumber(ULONG value, unsigned base, int width, char pad, BOOLEAN negative)
{
    emitDigits(value, base, width, pad, negative, FALSE);
}

void WhLogV(const char *format, va_list args)
{
    ULONG flags;
    /* Callers include interrupt service routines: mask interrupts instead of
     * taking a spin lock (the host targets uniprocessor x86 NT). */
    flags = WkCcSaveDisable();
    for (; *format; ++format) {
        int width = 0, size = 32;
        BOOLEAN wide = FALSE;
        char pad = ' ';
        if (*format != '%') { if (*format == '\n') emit('\r'); emit(*format); continue; }
        ++format;
        if (*format == '0') { pad = '0'; ++format; }
        while (*format >= '0' && *format <= '9') width = width * 10 + *format++ - '0';
        /* Length modifiers, as DbgPrint takes them: l is the 32-bit long, the
         * size of int on these targets, so %lu reads as %u; h takes the short
         * the argument was promoted from; ll and I64 take a 64-bit argument. */
        if (*format == 'l' && format[1] == 'l') { format += 2; size = 64; }
        else if (*format == 'I' && format[1] == '6' && format[2] == '4') { format += 3; size = 64; }
        else if (*format == 'l' || *format == 'w') { ++format; wide = TRUE; }
        else if (*format == 'h') { ++format; size = 16; }
        if (size == 64 && (*format == 'd' || *format == 'i')) {
            LONGLONG v = va_arg(args, LONGLONG);
            emitDigits(v < 0 ? 0u - (ULONGLONG)v : (ULONGLONG)v, 10, width, pad, (BOOLEAN)(v < 0), FALSE);
            continue;
        }
        if (size == 64 && (*format == 'u' || *format == 'x' || *format == 'X')) {
            emitDigits(va_arg(args, ULONGLONG), *format == 'u' ? 10 : 16, width, pad, FALSE, (BOOLEAN)(*format == 'X'));
            continue;
        }
        switch (*format) {
        case 'd': case 'i': {
            LONG v = va_arg(args, LONG);
            if (size == 16) v = (SHORT)v;
            emitNumber(v < 0 ? 0u - (ULONG)v : (ULONG)v, 10, width, pad, (BOOLEAN)(v < 0));
            break;
        }
        case 'u': case 'x': case 'X': {
            ULONG v = va_arg(args, ULONG);
            if (size == 16) v &= 0xFFFFu;
            emitDigits(v, *format == 'u' ? 10 : 16, width, pad, FALSE, (BOOLEAN)(*format == 'X'));
            break;
        }
        case 'p': emitNumber((ULONG)(ULONG_PTR)va_arg(args, PVOID), 16, 8, '0', FALSE); break;
        case 'c': emit((char)va_arg(args, int)); break;
        /* %s is narrow and %S wide; l and w make either wide and h narrow,
         * as in printf, so that the string is read in the width it has. */
        case 's': case 'S':
            if (size == 16 || (*format == 's' && !wide)) {
                const char *s = va_arg(args, const char *);
                emitText(s ? s : "(null)");
                break;
            } else {                                  /* NUL-terminated wide string */
                PCWSTR s = va_arg(args, PCWSTR);
                if (!s) emitText("(null)");
                else while (*s) emit((char)(*s < 0x80 ? *s : '?')), ++s;
                break;
            }
        case 'Z': {                                   /* PUNICODE_STRING */
            PCUNICODE_STRING u = va_arg(args, PCUNICODE_STRING);
            ULONG i;
            if (!u || !u->Buffer) emitText("(null)");
            else for (i = 0; i < u->Length / 2u; ++i) emit((char)(u->Buffer[i] < 0x80 && u->Buffer[i] >= 0x20 ? u->Buffer[i] : '.'));
            break;
        }
        case 'G': {                                   /* const GUID * */
            const GUID *g = va_arg(args, const GUID *);
            int i;
            if (!g) { emitText("(null)"); break; }
            emitNumber(g->Data1, 16, 8, '0', FALSE); emit('-');
            emitNumber(g->Data2, 16, 4, '0', FALSE); emit('-');
            emitNumber(g->Data3, 16, 4, '0', FALSE); emit('-');
            for (i = 0; i < 8; ++i) { emitNumber(g->Data4[i], 16, 2, '0', FALSE); if (i == 1) emit('-'); }
            break;
        }
        case '%': emit('%'); break;
        case 0: --format; emit('?'); break;         /* a format ending in a lone % */
        default: emit('?'); break;
        }
    }
    WkCcRestore(flags);
}

void WhLog(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    WhLogV(format, args);
    va_end(args);
}

void WhLogWide(const char *prefix, PCWSTR text, ULONG chars)
{
    UNICODE_STRING u;
    u.Buffer = (PWSTR)text;
    u.Length = u.MaximumLength = (USHORT)(chars * 2);
    WhLog("%s%Z\n", prefix, &u);
}

/* Copies the most recent log text (oldest first) for the control device. */
ULONG WhLogCopy(PCHAR buffer, ULONG capacity)
{
    ULONG head = ringHead, count = head < WH_RING ? head : WH_RING, start = head - count, i;
    if (count > capacity) { start += count - capacity; count = capacity; }
    for (i = 0; i < count; ++i) buffer[i] = ring[(start + i) % WH_RING];
    return count;
}
