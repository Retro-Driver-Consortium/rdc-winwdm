/* Host test of the qualification trace routines (src/kernel/ks_avstream_trace.h):
 * each call writes one complete record, the tag WK_AVS_QTAG before every
 * line, the value and the line end included, every byte with interrupts
 * masked, so an interrupt that traces in turn lands before or after a record,
 * never inside it or its tag. The release judge (src/qa/ks_file_read.py)
 * refuses a reading that holds a tagged line.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>

#define WK_CC_H  /* the port and interrupt flag below stand in for wkcc.h's */
static char out[1024];
static size_t used;
static int masked, unmaskedBytes, pending, raiseAt, written;
static void interrupt(void);
static void WkCcOutByte(unsigned short port, unsigned char v)
{
    if (!masked) ++unmaskedBytes;
    if (raiseAt && ++written == raiseAt) pending = 1;   /* the device raises it at this byte */
    if (port == 0xe9 && used + 1 < sizeof(out)) out[used++] = (char)v;
    out[used] = 0;
    if (pending && !masked) interrupt();   /* an unmasked writer can be interrupted between bytes */
}
static unsigned long WkCcSaveDisable(void)
{
    unsigned long was = (unsigned long)masked;
    if (pending && !masked) interrupt();   /* one already pending runs before the mask is taken */
    masked = 1;
    return was;
}
static void WkCcRestore(unsigned long was)
{
    masked = (int)was;
    if (pending && !masked) interrupt();   /* an interrupt held while masked arrives here */
}

#define WK_AVS_QUALIFICATION
#define WK_AVS_QEMU_TRACE
#include "../kernel/ks_avstream_trace.h"

static void interrupt(void)
{
    pending = 0;
    WkAvsTraceValue("AVStream: interrupt=0x", 7);
}

static int failures;
static void expect(const char *what, const char *want)
{
    if (strcmp(out, want)) {
        printf("FAIL %s: got \"%s\"\n", what, out);
        ++failures;
    }
    if (unmaskedBytes) {
        printf("FAIL %s: %d bytes written with interrupts enabled\n", what, unmaskedBytes);
        ++failures;
    }
    used = 0;
    out[0] = 0;
    unmaskedBytes = 0;
}

int main(void)
{
    if (strcmp(WK_AVS_QTAG, "[QTRACE] ")) { printf("FAIL tag text\n"); ++failures; }
    WkAvsTrace("WKW120: image route DOS\r\n");
    expect("one line", "[QTRACE] WKW120: image route DOS\r\n");
    WkAvsTraceParts("WKW120: IFSMgr ", "open", "\r\n");
    expect("one line from three parts", "[QTRACE] WKW120: IFSMgr open\r\n");
    WkAvsTraceParts("KS.SYS", "!", "KsCreatePin");
    expect("parts without a line end", "[QTRACE] KS.SYS!KsCreatePin\r\n");
    WkAvsTraceValue("WKW120: DOS carry=0x", 0x1234abcdUL);
    expect("value line", "[QTRACE] WKW120: DOS carry=0x1234abcd\r\n");
    WkAvsTrace("first\r\nsecond\r\n");
    expect("two lines in one message", "[QTRACE] first\r\n[QTRACE] second\r\n");
    WkAvsTrace("no line end");
    expect("a line end added", "[QTRACE] no line end\r\n");
    WkAvsTrace("");
    expect("empty message", "");
    /* an interrupt raised inside the tag, and one inside the text, arrive after the record, whole */
    raiseAt = 3;
    written = 0;
    WkAvsTraceValue("WKW120: VMM init state=0x", 0x10000000UL);
    expect("interrupt raised inside the tag",
           "[QTRACE] WKW120: VMM init state=0x10000000\r\n[QTRACE] AVStream: interrupt=0x00000007\r\n");
    raiseAt = 20;
    written = 0;
    WkAvsTraceValue("WKW120: VMM init state=0x", 0x10000000UL);
    raiseAt = 0;
    expect("interrupt during a record",
           "[QTRACE] WKW120: VMM init state=0x10000000\r\n[QTRACE] AVStream: interrupt=0x00000007\r\n");
    /* raised before the call, between records: it runs at the first unmasked point */
    pending = 1;
    WkAvsTraceParts("WKW120: IFSMgr ", "read", "\r\n");
    expect("interrupt pending before a record",
           "[QTRACE] AVStream: interrupt=0x00000007\r\n[QTRACE] WKW120: IFSMgr read\r\n");
    printf("avstream_trace_test: %s\n", failures ? "FAILED" : "complete tagged records, masked, passed");
    return failures != 0;
}
