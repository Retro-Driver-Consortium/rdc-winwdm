/* rtfile.c - the streams of WINWDM's programs over the platform's file
 * handles (WkOs* in rtw32.c and rtw16.c), Win16 and Win32 alike (design
 * record 0023). Written for this project.
 *
 * A stream reads or writes, never both. Writes go straight to the handle
 * (fflush has nothing to do); reads go through a buffer, which fgets needs.
 * Text mode writes "\n" as CR LF and, on reading, drops CR and stops at ^Z.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkrt.h"

#define STREAMS 8
#define BUFFER 512

struct WkFile {
    long handle;
    unsigned char open, write, text, error, end, standard;
    unsigned next, filled;      /* the read buffer's position and length */
    char buffer[BUFFER];
};

static struct WkFile streams[STREAMS];

FILE *WkStream(long handle, int write, int text)
{
    int i;
    for (i = 0; i < STREAMS; ++i) {
        if (!streams[i].open) {
            FILE *f = &streams[i];
            memset(f, 0, sizeof(*f) - BUFFER);
            f->handle = handle; f->open = 1;
            f->write = (unsigned char)write; f->text = (unsigned char)text;
            return f;
        }
    }
    return NULL;
}

FILE *fopen(const char *path, const char *mode)
{
    int write, text = 1;
    long handle;
    FILE *f;
    const char *m;
    if (mode[0] != 'r' && mode[0] != 'w') return NULL;
    write = mode[0] == 'w';
    for (m = mode + 1; *m; ++m) {
        if (*m == 'b') text = 0;
        else if (*m != 't') return NULL;
    }
    handle = WkOsOpen(path, write);
    if (handle == -1) return NULL;
    f = WkStream(handle, write, text);
    if (!f) WkOsClose(handle);
    return f;
}

int fclose(FILE *f)
{
    int failed = f->error;
    if (f->standard) return 0;
    if (WkOsClose(f->handle)) failed = 1;
    f->open = 0;
    return failed ? EOF : 0;
}

/* One byte of a read stream, or EOF; text mode drops CR and ends at ^Z. */
static int next(FILE *f)
{
    int c;
    for (;;) {
        if (f->end) return EOF;
        if (f->next == f->filled) {
            long got = WkOsRead(f->handle, f->buffer, BUFFER);
            if (got <= 0) { if (got < 0) f->error = 1; f->end = 1; return EOF; }
            f->next = 0; f->filled = (unsigned)got;
        }
        c = (unsigned char)f->buffer[f->next++];
        if (!f->text) return c;
        if (c == 0x1A) { f->end = 1; return EOF; }
        if (c != '\r') return c;
    }
}

size_t fread(void *data, size_t size, size_t count, FILE *f)
{
    unsigned char *p = data;
    size_t total = size * count, done = 0;
    int c;
    if (!size || !count || f->write) return 0;
    while (done < total) {
        if (!f->text && f->next == f->filled && total - done >= BUFFER) {
            /* A large binary read goes to the caller's buffer directly. */
            long got = WkOsRead(f->handle, p + done, (unsigned)(total - done));
            if (got <= 0) { if (got < 0) f->error = 1; f->end = 1; break; }
            done += (size_t)got;
            continue;
        }
        if ((c = next(f)) == EOF) break;
        p[done++] = (unsigned char)c;
    }
    return done / size;
}

static int out(FILE *f, const char *data, unsigned n)
{
    if (!n) return 0;
    if (WkOsWrite(f->handle, data, n) != (long)n) { f->error = 1; return -1; }
    return 0;
}

size_t fwrite(const void *data, size_t size, size_t count, FILE *f)
{
    const char *p = data, *start;
    size_t total = size * count, i;
    if (!size || !count || !f->write) return 0;
    if (!f->text) return out(f, p, (unsigned)total) ? 0 : count;
    for (start = p, i = 0; i < total; ++i) {
        if (p[i] == '\n') {
            if (out(f, start, (unsigned)(p + i - start)) || out(f, "\r\n", 2)) return i / size;
            start = p + i + 1;
        }
    }
    return out(f, start, (unsigned)(p + total - start)) ? 0 : count;
}

char *fgets(char *line, int cap, FILE *f)
{
    int n = 0, c = 0;
    if (cap <= 0 || f->write) return NULL;
    while (n < cap - 1 && (c = next(f)) != EOF) {
        line[n++] = (char)c;
        if (c == '\n') break;
    }
    if (!n || (c == EOF && f->error)) return NULL;
    line[n] = 0;
    return line;
}

int fputs(const char *text, FILE *f)
{
    size_t n = strlen(text);
    return fwrite(text, 1, n, f) == n ? 0 : EOF;
}

int fflush(FILE *f)
{
    return f && f->error ? EOF : 0;
}

int fseek(FILE *f, long offset, int whence)
{
    if (whence == SEEK_CUR && !f->write) offset -= (long)(f->filled - f->next);
    if (WkOsSeek(f->handle, offset, whence) == -1) return -1;
    f->next = f->filled = 0; f->end = 0;
    return 0;
}

long ftell(FILE *f)
{
    long at = WkOsSeek(f->handle, 0, SEEK_CUR);
    if (at == -1) return -1;
    return f->write ? at : at - (long)(f->filled - f->next);
}

int ferror(FILE *f)
{
    return f->error;
}

int feof(FILE *f)
{
    return f->end && !f->error;
}

#if defined(_WIN32) || defined(WK_RT_HOST)
extern long WkOsStandard(int which);

static FILE *standard(int which, FILE **slot)
{
    if (!*slot) {
        *slot = WkStream(WkOsStandard(which), 1, 1);
        if (*slot) (*slot)->standard = 1;
    }
    return *slot;
}

static FILE *out1, *out2;
FILE *WkStdout(void) { return standard(1, &out1); }
FILE *WkStderr(void) { return standard(2, &out2); }
#endif
