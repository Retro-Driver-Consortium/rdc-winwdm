/* HOSTCTL diagnostic report projections (record 0145).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef HOSTCTL_COLLECT_H
#define HOSTCTL_COLLECT_H

#include <stddef.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <stdint.h>
typedef uint32_t ULONG;
typedef uint16_t USHORT;
typedef uint8_t UCHAR;
#endif
#include "../include/wk_diag_snapshot.h"

#define HC_REPORT_BYTES (1024UL * 1024)
#define HC_EVENT_BYTES (256UL * 1024)
#define HC_NETWORK_BYTES (128UL * 1024)
#define HC_SNAPSHOT_BYTES (HC_REPORT_BYTES - HC_EVENT_BYTES - HC_NETWORK_BYTES)
#define HC_TAIL_BYTES 65536UL
#define HC_INPUT_LINE 1024U

/* Report wording (record 0145, approved by the maintainers). */
typedef enum {
    HC_OK, HC_NOT_INSTALLED, HC_NOT_APPLICABLE, HC_NOT_RUNNING, HC_DENIED,
    HC_MISSING, HC_READ_FAILED, HC_INVALID, HC_CHANGED, HC_NOT_OBSERVED,
    HC_REDACTED, HC_LIMIT
} HC_RESULT;

typedef struct {
    char *Data;
    size_t Used, Limit;
} HC_REPORT;

typedef struct {
    int (*Write)(void *context, const char *text, unsigned bytes);
    int (*Close)(void *context);
    int (*Publish)(void *context);
    void (*Discard)(void *context);
} HC_REPORT_SAVE;

const char *HcOmission(HC_RESULT reason);
size_t HcRemaining(const HC_REPORT *report);
int HcRaw(HC_REPORT *report, const char *line);
int HcField(HC_REPORT *report, const char *source, const char *field, const char *value);
int HcNumber(HC_REPORT *report, const char *source, const char *field, ULONG value);
int HcStatus(HC_REPORT *report, const char *source, HC_RESULT reason);
int HcPublishReport(const HC_REPORT_SAVE *ops, void *context, const HC_REPORT *report);
int HcDecimal(const char *text, ULONG *value);
void HcReportSystem(HC_REPORT *report, const char *family, ULONG major, ULONG minor,
                    int knownBuild, ULONG build, const char *machine, const char *csd);
void HcDigestHex(const unsigned char *digest, unsigned bytes, char *out);
int HcReplyValid(const WK_DIAG_REPLY *reply, ULONG bytes);
void HcAdapters(HC_REPORT *report, const char *source, const WK_DIAG_REPLY *reply,
                ULONG bytes, ULONG *ordinal);
void HcEvents(HC_REPORT *report, const char *source, const WK_EVLOG_REPLY *header,
              const WK_EVLOG_RECORD *records, ULONG bytes);
void HcTextLog(HC_REPORT *report, const char *source, char *text, unsigned bytes,
               int partial, int setup);
void HcPipeStatus(HC_REPORT *report, const char *text, unsigned bytes);
void HcWindowState(HC_REPORT *report, const char *value);

typedef int (*HC_IMAGE_READ)(void *context, ULONG at, void *out, unsigned bytes);
int HcImageVersion(HC_IMAGE_READ read, void *context, ULONG size, unsigned version[4]);

#endif
