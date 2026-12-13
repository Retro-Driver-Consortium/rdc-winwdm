/* Common event log and its versioned control payloads (record 0140).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WK_EVLOG_H
#define WK_EVLOG_H

/* Include the platform declarations of ULONG, USHORT and UCHAR first. */
#define WK_EVLOG_VERSION 1U
#define WK_EVLOG_CAPACITY 256U

#define WK_EVLOG_ERROR 1U
#define WK_EVLOG_WARN  2U
#define WK_EVLOG_INFO  3U
#define WK_EVLOG_DEBUG 4U

/* The least significant byte is the first character on the wire. */
#define WK_EVLOG_HOST 0x54534f48UL
#define WK_EVLOG_W120 0x30323157UL
#define WK_EVLOG_WKN6 0x364e4b57UL
#define WK_EVLOG_WKN5 0x354e4b57UL
#define WK_EVLOG_KMDF 0x46444d4bUL
#define WK_EVLOG_SETP 0x50544553UL

#define WK_EVLOG_COMMON_LAST 0x00ffU
#define WK_EVLOG_COMPONENT_FIRST 0x0100U
#define WK_EVLOG_COMPONENT_LAST  0x0fffU

/* These names and IDs apply to all tags. Only the user-mode reader
 * instantiates the table. The final column is the declared argument count. */
#define WK_EVLOG_COMMON_EVENTS(X) \
    X(START,    0x0000, "start",    0) \
    X(STOP,     0x0001, "stop",     0) \
    X(FAIL,     0x0002, "fail",     1) \
    X(STATUS,   0x0003, "status",   1) \
    X(OVERFLOW, 0x0004, "overflow", 1)

#define WK_EVLOG_ID(symbol, id, name, count) WK_EVLOG_##symbol = id,
enum { WK_EVLOG_COMMON_EVENTS(WK_EVLOG_ID) };
#undef WK_EVLOG_ID

typedef struct {
    ULONG Seq;
    ULONG Tick;
    ULONG Tag;
    USHORT Id;
    UCHAR Level;
    UCHAR ArgCount;
    ULONG Args[4];
} WK_EVLOG_RECORD;

#define WK_EVLOG_READ      1U
#define WK_EVLOG_SET_LEVEL 2U

typedef struct {
    ULONG Version;
    ULONG Operation;
    ULONG Level;                    /* Zero on read, 1 through 4 on set. */
} WK_EVLOG_REQUEST;

typedef struct {
    ULONG Version;
    ULONG RecordSize;
    ULONG Capacity;
    ULONG Retained;
    ULONG Lost;
    ULONG Generation;
    ULONG Level;
} WK_EVLOG_REPLY;                   /* Immediately followed by Retained records. */

#define WK_EVLOG_MAX_REPLY (sizeof(WK_EVLOG_REPLY) + \
                            WK_EVLOG_CAPACITY * sizeof(WK_EVLOG_RECORD))
#define WK_EVLOG_LINE_BYTES (20U + 4U * 9U + 2U + 1U) /* CRLF and NUL included. */

/* All callbacks and their data must be resident. TryLock must be bounded
 * and restore the incoming interrupt state and IRQL on failure. Unlock
 * restores the token from a successful TryLock. Load, Store and Increment
 * act atomically on aligned ULONGs. Mirror is optional and runs after
 * Unlock at the caller's original IRQL. It must be bounded and consume
 * the complete line synchronously without reentering the event API. */
typedef struct {
    ULONG (*Milliseconds)(void);
    int (*TryLock)(ULONG *token);
    void (*Unlock)(ULONG token);
    ULONG (*Load)(const volatile ULONG *value);
    void (*Store)(volatile ULONG *target, ULONG value);
    void (*Increment)(volatile ULONG *value);
    void (*Mirror)(const char *line, ULONG bytes);
    /* Optional ring-only text sink, called after the mirror. Same contract. */
    void (*Text)(const char *line, ULONG bytes);
} WK_EVLOG_ENV;

/* One ring per linked image. Initialize or reinitialize with the ring
 * quiescent. The level and mirror settings are already type-checked
 * DWORDs from the caller, with zero for an absent or invalid setting. */
void WkEvLogInit(const WK_EVLOG_ENV *env, ULONG level, ULONG mirror);

/* Use only defined tags and event IDs and check each argument's source.
 * Pass scalar diagnostics or status codes. Exclude SSIDs, keys, passwords,
 * MACs, serial numbers, instance IDs, user names, file paths, pointers to
 * user data, and derivatives of secrets or identifiers (including packed
 * bytes and hashes). A scalar type cannot enforce this at call sites. */
void WkEvLogEvent(ULONG tag, ULONG id, ULONG level, ULONG count,
                  ULONG arg0, ULONG arg1, ULONG arg2, ULONG arg3);

/* SetLevel returns zero for an invalid level or a busy ring. Copy returns
 * the bytes written, or zero on contention or a short buffer. A failed
 * copy leaves the buffer alone. Supply resident storage for the reply. */
int WkEvLogSetLevel(ULONG level);
/* The output buffer is ULONG-aligned, as in a buffered control request. */
ULONG WkEvLogCopy(void *out, ULONG capacity);

/* Render lowercase hex with a decimal level, CRLF and trailing NUL.
 * Returns the byte count before NUL, or zero with the buffer untouched
 * for an invalid record or insufficient space. */
ULONG WkEvLogRender(const WK_EVLOG_RECORD *record, char *out, ULONG capacity);

#endif
