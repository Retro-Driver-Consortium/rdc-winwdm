/* names.h - the host build of the run time (src/rt) for make check: each
 * runtime name renamed, so that the run time's own definitions, not the
 * host's C library, are what qa/rt_test.c calls (design record 0023,
 * section 8.1). Included first, by -include, in every file of the host
 * build; with wkos.c in place of the platform files.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_RT_HOST_NAMES_H
#define WK_RT_HOST_NAMES_H
#define WK_RT_HOST 1
#define memset wk_memset
#define memcpy wk_memcpy
#define memmove wk_memmove
#define memcmp wk_memcmp
#define memchr wk_memchr
#define strlen wk_strlen
#define strcpy wk_strcpy
#define strcat wk_strcat
#define strcmp wk_strcmp
#define strncmp wk_strncmp
#define stricmp wk_stricmp
#define strnicmp wk_strnicmp
#define strchr wk_strchr
#define strrchr wk_strrchr
#define strstr wk_strstr
#define toupper wk_toupper
#define tolower wk_tolower
#define strtoul wk_strtoul
#define atol wk_atol
#define atoi wk_atoi
#define abs wk_abs
#define fopen wk_fopen
#define fclose wk_fclose
#define fread wk_fread
#define fwrite wk_fwrite
#define fgets wk_fgets
#define fputs wk_fputs
#define fflush wk_fflush
#define fseek wk_fseek
#define ftell wk_ftell
#define ferror wk_ferror
#define feof wk_feof
#define fprintf wk_fprintf
#define printf wk_printf
#define sprintf wk_sprintf
#define vsprintf wk_vsprintf
#define remove wk_remove
#define rename wk_rename
#include <stddef.h>
/* Not declared by the host's <string.h>. */
int stricmp(const char *a, const char *b);
int strnicmp(const char *a, const char *b, size_t n);
#endif
