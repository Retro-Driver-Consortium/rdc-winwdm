/* wkrt.h - the run time of WINWDM's Win16 and Win32 programs, written for
 * this project in place of Open Watcom's library (design record 0023).
 *
 * The programs include this header where they included <stdio.h>, <io.h>,
 * <direct.h> and <dos.h>. The string and conversion functions keep the
 * prototypes of the compiler's <string.h> and <stdlib.h>, which <windows.h>
 * already brings in for Win32; their bodies are in rtstr.c and rtconv.c.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WKRT_H
#define WKRT_H
#include <stddef.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>

/* Streams: binary or text ("\n" written as CR LF, CR dropped and ^Z taken
 * as the end on reading), read or write, never both. */
typedef struct WkFile FILE;
#define EOF (-1)
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#if defined(_WIN32) || defined(WK_RT_HOST)
extern FILE *WkStdout(void);
extern FILE *WkStderr(void);
#define stdout (WkStdout())
#define stderr (WkStderr())
#endif

FILE *fopen(const char *path, const char *mode);
int fclose(FILE *f);
size_t fread(void *data, size_t size, size_t count, FILE *f);
size_t fwrite(const void *data, size_t size, size_t count, FILE *f);
char *fgets(char *line, int cap, FILE *f);
int fputs(const char *text, FILE *f);
int fflush(FILE *f);
int fseek(FILE *f, long offset, int whence);
long ftell(FILE *f);
int ferror(FILE *f);
int feof(FILE *f);
int fprintf(FILE *f, const char *format, ...);
int printf(const char *format, ...);
int sprintf(char *out, const char *format, ...);
int vsprintf(char *out, const char *format, va_list a);
#if defined(_WIN32) || defined(WK_RT_HOST)
int vsnprintf(char *out, size_t cap, const char *format, va_list a);
int snprintf(char *out, size_t cap, const char *format, ...);
int vfprintf(FILE *file, const char *format, va_list a);
int vprintf(const char *format, va_list a);
int sscanf(const char *text, const char *format, ...);
#endif
int remove(const char *path);
int rename(const char *from, const char *to);

/* The directory functions the programs call, by the names they call. */
int access(const char *path, int mode);
int mkdir(const char *path);
int rmdir(const char *path);
int chdir(const char *path);

#define _A_NORMAL 0x00
#define _A_RDONLY 0x01
#define _A_HIDDEN 0x02
#define _A_SYSTEM 0x04
#define _A_VOLID  0x08
#define _A_SUBDIR 0x10
#define _A_ARCH   0x20
#if defined(_WIN32) || defined(WK_RT_HOST)
struct find_t {
    void *handle;
    unsigned want, attrib;
    char name[260];
};
#else
/* The MS-DOS disk transfer area of functions 4Eh and 4Fh, used as one. */
#pragma pack(push, 1)
struct find_t {
    char reserved[21];
    char attrib;
    unsigned short wr_time, wr_date;
    unsigned long size;
    char name[13];
};
#pragma pack(pop)
#endif
/* Each returns 0, or the system's error number (18: no more files). */
unsigned _dos_getfileattr(const char *path, unsigned *attrib);
unsigned _dos_findfirst(const char *pattern, unsigned attrib, struct find_t *item);
unsigned _dos_findnext(struct find_t *item);
unsigned _dos_findclose(struct find_t *item);

/* The console start-up's argument vector (rtargs.c). */
int WkSplitArgs(const char *line, char **argv, char *text);
/* The windowed start-up's command tail, after the program's name (rtargs.c). */
char *WkCmdTail(char *line);

/* The platform's file handle under the streams (rtw32.c, rtw16.c). */
long WkOsOpen(const char *path, int write);
long WkOsRead(long handle, void *data, unsigned count);
long WkOsWrite(long handle, const void *data, unsigned count);
long WkOsSeek(long handle, long offset, int whence);
int WkOsClose(long handle);
#endif
