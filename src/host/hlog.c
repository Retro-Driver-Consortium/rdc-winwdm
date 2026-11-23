/* Host diagnostics: a tiny formatter that writes to the Bochs/QEMU debug
 * console port 0xE9 and to a small ring the control device returns. */
#include "host.h"

#define WH_RING 16384
static char ring[WH_RING];
static ULONG ringHead;
static BOOLEAN debugPort = TRUE;

static void emit(char c)
{
    if (debugPort) __asm__ volatile ("outb %%al,%%dx" : : "a"(c), "d"(0xe9));
    ring[ringHead++ % WH_RING] = c;
}

static void emitText(const char *text)
{
    while (*text) emit(*text++);
}

static void emitNumber(ULONG value, unsigned base, int width, char pad, BOOLEAN negative)
{
    char digits[16];
    int count = 0;
    do {
        unsigned d = value % base;
        digits[count++] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
        value /= base;
    } while (value && count < 16);
    if (negative) emit('-');
    while (width-- > count) emit(pad);
    while (count) emit(digits[--count]);
}

void WhLogV(const char *format, __builtin_va_list args)
{
    ULONG flags;
    /* Callers include interrupt service routines: mask interrupts instead of
     * taking a spin lock (the host targets uniprocessor x86 NT). */
    __asm__ volatile ("pushfl; popl %0; cli" : "=r"(flags) : : "memory");
    for (; *format; ++format) {
        int width = 0;
        char pad = ' ';
        if (*format != '%') { if (*format == '\n') emit('\r'); emit(*format); continue; }
        ++format;
        if (*format == '0') { pad = '0'; ++format; }
        while (*format >= '0' && *format <= '9') width = width * 10 + *format++ - '0';
        switch (*format) {
        case 'd': {
            LONG v = __builtin_va_arg(args, LONG);
            emitNumber(v < 0 ? (ULONG)-v : (ULONG)v, 10, width, pad, v < 0);
            break;
        }
        case 'u': emitNumber(__builtin_va_arg(args, ULONG), 10, width, pad, FALSE); break;
        case 'x': emitNumber(__builtin_va_arg(args, ULONG), 16, width, pad, FALSE); break;
        case 'p': emitNumber((ULONG)(ULONG_PTR)__builtin_va_arg(args, PVOID), 16, 8, '0', FALSE); break;
        case 'c': emit((char)__builtin_va_arg(args, int)); break;
        case 's': { const char *s = __builtin_va_arg(args, const char *); emitText(s ? s : "(null)"); break; }
        case 'S': {                                   /* NUL-terminated wide string */
            PCWSTR s = __builtin_va_arg(args, PCWSTR);
            if (!s) emitText("(null)");
            else while (*s) emit((char)(*s < 0x80 ? *s : '?')), ++s;
            break;
        }
        case 'Z': {                                   /* PUNICODE_STRING */
            PCUNICODE_STRING u = __builtin_va_arg(args, PCUNICODE_STRING);
            ULONG i;
            if (!u || !u->Buffer) emitText("(null)");
            else for (i = 0; i < u->Length / 2u; ++i) emit((char)(u->Buffer[i] < 0x80 && u->Buffer[i] >= 0x20 ? u->Buffer[i] : '.'));
            break;
        }
        case 'G': {                                   /* const GUID * */
            const GUID *g = __builtin_va_arg(args, const GUID *);
            int i;
            if (!g) { emitText("(null)"); break; }
            emitNumber(g->Data1, 16, 8, '0', FALSE); emit('-');
            emitNumber(g->Data2, 16, 4, '0', FALSE); emit('-');
            emitNumber(g->Data3, 16, 4, '0', FALSE); emit('-');
            for (i = 0; i < 8; ++i) { emitNumber(g->Data4[i], 16, 2, '0', FALSE); if (i == 1) emit('-'); }
            break;
        }
        case '%': emit('%'); break;
        default: emit('?'); break;
        }
    }
    __asm__ volatile ("pushl %0; popfl" : : "r"(flags) : "memory", "cc");
}

void WhLog(const char *format, ...)
{
    __builtin_va_list args;
    __builtin_va_start(args, format);
    WhLogV(format, args);
    __builtin_va_end(args);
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
