/* Trace-only probes for the readings R1 to R5 of design record 0113,
 * section 7. Test code: nothing here is product code or ships in a kit.
 * Every probe writes its lines to QEMU's debug console (port E9h), each line
 * starting with "PR98 " and the probe's tag, so that the rig's judge can
 * read them from one file.
 *
 * The probe VxD PR98.VXD publishes its state to the WDM probes through the
 * eight bytes that follow its VxD_Desc_Block: the tag 'PR98' and a pointer
 * to PR98_STATE. A WDM probe finds the block with VMM's Get_DDB.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_PR98_H
#define WINWDM_PR98_H

#define PR98_TAG 0x38395250UL           /* 'PR98' */
#define PR98_DDB_SIZE 0x50              /* VxD_Desc_Block of the 4.0 SDK (VMM.H) */

/* The VxD's phases, in the order the system gives its control messages. */
#define PR98_PHASE_NONE 0
#define PR98_PHASE_CRITICAL 1           /* Sys_Critical_Init seen */
#define PR98_PHASE_DEVICE_INIT 2        /* inside Device_Init */
#define PR98_PHASE_DEVICE_DONE 3        /* Device_Init returned */
#define PR98_PHASE_INIT_COMPLETE 4      /* Init_Complete seen */

typedef struct PR98_STATE {
    unsigned long Tag;
    volatile unsigned long Phase;
    unsigned long (__cdecl *Now)(void);  /* VMM Get_System_Time, ms since start */
    unsigned long TableNames;            /* names the VxD registered */
    long HostLoad;                       /* _PELDR_LoadModuleEx of WKNDIS.SYS */
    volatile unsigned long StubEntries;  /* DriverEntry calls of PR98STB.SYS */
    volatile unsigned long FailOnce;     /* 1: the stub's first entry fails */
    volatile unsigned long RetryCalls;   /* CM_Setup_DevNode calls made */
    unsigned char *Image;                /* PR98IMG.SYS read at Device_Init */
    unsigned long ImageSize;
} PR98_STATE;

#ifdef PR98_TRACE_BODY
#include "../../kernel/wkcc.h"
static void pr98Put(const char *text)
{
    while (*text) WkCcOutByte(0xe9, (unsigned char)*text++);
}

static void pr98Hex(unsigned long value)
{
    static const char digits[] = "0123456789abcdef";
    int bit;
    for (bit = 28; bit >= 0; bit -= 4) WkCcOutByte(0xe9, (unsigned char)digits[(value >> bit) & 15]);
}

/* One line: "PR98 <tag> <label> <value>". */
static void pr98Line(const char *tag, const char *label, unsigned long value)
{
    pr98Put("PR98 ");
    pr98Put(tag);
    pr98Put(" ");
    pr98Put(label);
    pr98Put(" ");
    pr98Hex(value);
    pr98Put("\r\n");
}

static void pr98Text(const char *tag, const char *label, const char *text)
{
    pr98Put("PR98 ");
    pr98Put(tag);
    pr98Put(" ");
    pr98Put(label);
    pr98Put(" ");
    pr98Put(text);
    pr98Put("\r\n");
}
#endif

#endif
