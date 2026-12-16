/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_NATIVE_PARSE_H
#define WK_NATIVE_PARSE_H

#include <stddef.h>

#define WK_INFO_REPORT_CAP (1024UL * 1024)
#define WK_INFO_9X_CAP (60U * 1024)
#define WK_INFO_FULL_CAP (2UL * WK_INFO_REPORT_CAP)

typedef enum {
    WK_INFO_OLD, WK_INFO_98FE, WK_INFO_98SE, WK_INFO_ME, WK_INFO_2000, WK_INFO_NT5
} WkInfoSystem;
typedef enum {
    WK_INFO_SUMMARY, WK_INFO_DRIVERS, WK_INFO_KMDF, WK_INFO_LOGS, WK_INFO_VIEWS
} WkInfoView;
typedef enum {
    WK_INFO_VALID, WK_INFO_INVALID, WK_INFO_UNSUPPORTED, WK_INFO_NO_MEMORY
} WkInfoParseResult;

typedef struct WkInfoReport WkInfoReport;
typedef void *(*WkInfoAlloc)(size_t);
typedef void (*WkInfoFree)(void *);

WkInfoSystem WkInfoChoose(int nineX, unsigned major, unsigned minor, unsigned build);
int WkInfoNineX(WkInfoSystem system);
/* The mutable input has exactly bytes report bytes. Keep it alive until the
 * returned report is freed. The format buffer holds an unsigned decimal version. */
WkInfoParseResult WkInfoParse(char *input, size_t bytes, WkInfoAlloc alloc,
                            WkInfoReport **report, char format[11]);
void WkInfoRender(const WkInfoReport *report, WkInfoSystem system, WkInfoView view,
                 char *out, size_t capacity);
void WkInfoComponents(const WkInfoReport *report, WkInfoSystem system,
                     char *out, size_t capacity);
void WkInfoRelease(WkInfoReport *report, WkInfoFree release);

#endif
