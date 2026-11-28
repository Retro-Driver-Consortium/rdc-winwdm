/* Ring-0 CONFIGMG stop/start fixture for Windows 95, task 3.2-R.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "cmss.h"

#ifndef _MSC_VER
#define __cdecl
#endif

/* Windows 98 SE DDK, INC_WIN98_CONFIGMG.H. */
#define CR_SUCCESS 0UL
#define CR_NO_SUCH_DEVNODE 0x0dUL
#define CM_DISABLE_POLITE 0UL
#define DN_STARTED 8UL
#define CM_PROB_DISABLED 0x16UL

typedef unsigned long DEVNODE;
unsigned long __cdecl CmssLocate(DEVNODE *, const char *, unsigned long);
unsigned long __cdecl CmssChild(DEVNODE *, DEVNODE, unsigned long);
unsigned long __cdecl CmssSibling(DEVNODE *, DEVNODE, unsigned long);
unsigned long __cdecl CmssId(DEVNODE, char *, unsigned long, unsigned long);
unsigned long __cdecl CmssStatus(unsigned long *, unsigned long *, DEVNODE, unsigned long);
unsigned long __cdecl CmssDisable(DEVNODE, unsigned long);
unsigned long __cdecl CmssEnable(DEVNODE, unsigned long);
unsigned long __cdecl CmssAtAppy(void (__cdecl *)(unsigned long), unsigned long, unsigned long);
unsigned long __cdecl CmssExchange(volatile unsigned long *, unsigned long);
void __cdecl CmssPrint(const char *);
void __cdecl CmssHex(unsigned long);

static volatile unsigned long pending;
static char stoppedId[256];

static void result(const char *label, unsigned long rc)
{
    CmssPrint(label);
    CmssHex(rc);
    CmssPrint("\n");
}

static char upper(char c)
{
    return c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
}

static int matches(const char *id, const char *pattern, int exact)
{
    while (*pattern) {
        if (upper(*id++) != upper(*pattern++)) return 0;
    }
    return !exact || !*id;
}

static unsigned long readId(DEVNODE node, char *id, unsigned long size)
{
    unsigned long rc = CmssId(node, id, size, 0);

    id[size - 1] = 0;
    return rc;
}

/* The fixture has one matching child at each level. Reject an ambiguous
 * match before issuing any operation that can change the tree. */
static unsigned long selectChild(DEVNODE parent, const char *prefix, DEVNODE *selected)
{
    DEVNODE node;
    char id[256];
    unsigned long rc;

    *selected = 0;
    rc = CmssChild(&node, parent, 0);
    while (rc == CR_SUCCESS) {
        rc = readId(node, id, sizeof(id));
        if (rc != CR_SUCCESS) return rc;
        if (matches(id, prefix, 0)) {
            if (*selected) {
                CmssPrint("CMSS: ambiguous child match\n");
                return CR_NO_SUCH_DEVNODE;
            }
            *selected = node;
        }
        rc = CmssSibling(&node, node, 0);
    }
    if (rc == CR_NO_SUCH_DEVNODE && *selected) return CR_SUCCESS;
    return rc;
}

static unsigned long showStatus(const char *label, DEVNODE node, unsigned long *status, unsigned long *problem)
{
    unsigned long rc = CmssStatus(status, problem, node, 0);

    CmssPrint(label);
    CmssHex(rc);
    if (rc == CR_SUCCESS) {
        CmssPrint(" flags ");
        CmssHex(*status);
        CmssPrint(" problem ");
        CmssHex(*problem);
    }
    CmssPrint("\n");
    return rc;
}

static void verdict(int stop, int pass)
{
    if (stop) CmssPrint(pass ? "CMSS: stop PASS\n" : "CMSS: stop FAIL\n");
    else CmssPrint(pass ? "CMSS: start PASS\n" : "CMSS: start FAIL\n");
}

static void __cdecl runPhase(unsigned long code)
{
    DEVNODE controller, hub, keyboard;
    unsigned long rc, status, problem;
    char id[sizeof(stoppedId)], afterId[sizeof(stoppedId)];
    unsigned int i;
    int stop = code == CMSS_STOP;
    int pass = 0;

    if (stop) stoppedId[0] = 0;
    rc = CmssLocate(&controller, "PCI\\VEN_1B36&DEV_000D\\BUS_00&DEV_05&FUNC_00", 0);
    result("CMSS: locate controller ", rc);
    if (rc != CR_SUCCESS) goto done;
    rc = selectChild(controller, "USB\\RDCUXHCI_ROOT_HUB\\", &hub);
    result("CMSS: select hub ", rc);
    if (rc != CR_SUCCESS) goto done;
    rc = selectChild(hub, "USB\\VID_0627&PID_0001\\", &keyboard);
    result("CMSS: select keyboard ", rc);
    if (rc != CR_SUCCESS) goto done;
    rc = readId(keyboard, id, sizeof(id));
    result("CMSS: get keyboard ID ", rc);
    if (rc != CR_SUCCESS) goto done;
    CmssPrint("CMSS: target ");
    CmssPrint(id);
    CmssPrint("\n");

    rc = showStatus("CMSS: before ", keyboard, &status, &problem);
    if (rc != CR_SUCCESS) goto done;
    if (stop) {
        if (!(status & DN_STARTED)) {
            CmssPrint("CMSS: target already stopped\n");
            goto done;
        }
        CmssPrint("CMSS: disable begin\n");
        rc = CmssDisable(keyboard, CM_DISABLE_POLITE);
        result("CMSS: disable ", rc);
    } else {
        if (status & DN_STARTED) {
            CmssPrint("CMSS: target already started\n");
            goto done;
        }
        if (!stoppedId[0] || !matches(id, stoppedId, 1)) {
            CmssPrint("CMSS: target does not match a successful stop\n");
            goto done;
        }
        CmssPrint("CMSS: enable begin\n");
        rc = CmssEnable(keyboard, 0);
        result("CMSS: enable ", rc);
    }
    if (rc != CR_SUCCESS) goto done;
    rc = showStatus("CMSS: after ", keyboard, &status, &problem);
    if (rc != CR_SUCCESS) goto done;
    if (stop ? ((status & DN_STARTED) || problem != CM_PROB_DISABLED)
             : !(status & DN_STARTED)) goto done;

    rc = readId(keyboard, afterId, sizeof(afterId));
    result("CMSS: get after ID ", rc);
    if (rc != CR_SUCCESS) goto done;
    if (!matches(id, afterId, 1)) {
        CmssPrint("CMSS: target ID changed during operation\n");
        goto done;
    }

    /* Keep only the ID across appy callbacks. CONFIGMG owns the handle. */
    if (stop) {
        for (i = 0; id[i]; ++i) stoppedId[i] = id[i];
        stoppedId[i] = 0;
    }
    pass = 1;

done:
    if (!stop) stoppedId[0] = 0;
    verdict(stop, pass);
    CmssExchange(&pending, 0);
}

unsigned long __cdecl CmssControl(unsigned long code)
{
    unsigned long rc;

    if (code == 0 || code == 0xffffffffUL) return 0;
    if (code != CMSS_STOP && code != CMSS_START) return 50; /* ERROR_NOT_SUPPORTED */
    /* Exchange a single busy bit so a second caller cannot queue an opposite
     * phase before CONFIGMG finishes this callback. */
    if (CmssExchange(&pending, 1)) {
        CmssPrint("CMSS: request rejected while busy\n");
        verdict(code == CMSS_STOP, 0);
        return 170; /* ERROR_BUSY */
    }
    CmssPrint(code == CMSS_STOP ? "CMSS: request stop\n" : "CMSS: request start\n");
    rc = CmssAtAppy(runPhase, code, 0);
    if (rc == CR_SUCCESS) return 0;
    result("CMSS: schedule failed ", rc);
    stoppedId[0] = 0;
    verdict(code == CMSS_STOP, 0);
    CmssExchange(&pending, 0);
    return 31; /* ERROR_GEN_FAILURE */
}
