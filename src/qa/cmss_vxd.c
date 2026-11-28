/* Ring-0 CONFIGMG stop/start fixture for Windows 95, task 3.2-R.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "cmss.h"

#ifndef _MSC_VER
#define __cdecl
#endif

/* Windows 95 DDK, INC32/CONFIGMG.H. */
#define CR_SUCCESS 0UL
#define CR_NO_SUCH_DEVNODE 0x0dUL
#define CM_DISABLE_POLITE 0UL
#define DN_STARTED 8UL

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

static void result(const char *label, unsigned long rc)
{
    CmssPrint(label);
    CmssHex(rc);
    CmssPrint("\n");
}

static int begins(const char *id, const char *prefix)
{
    while (*prefix) {
        char c = *id++;
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        if (c != *prefix++) return 0;
    }
    return 1;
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
        rc = CmssId(node, id, sizeof(id), 0);
        if (rc != CR_SUCCESS) return rc;
        id[sizeof(id) - 1] = 0;
        if (begins(id, prefix)) {
            if (*selected) return CR_NO_SUCH_DEVNODE;
            *selected = node;
        }
        rc = CmssSibling(&node, node, 0);
    }
    if (rc == CR_NO_SUCH_DEVNODE && *selected) return CR_SUCCESS;
    return rc;
}

static unsigned long showStatus(const char *label, DEVNODE node, unsigned long *status)
{
    unsigned long problem;
    unsigned long rc = CmssStatus(status, &problem, node, 0);

    CmssPrint(label);
    CmssHex(rc);
    if (rc == CR_SUCCESS) {
        CmssPrint(" flags ");
        CmssHex(*status);
        CmssPrint(" problem ");
        CmssHex(problem);
    }
    CmssPrint("\n");
    return rc;
}

static void __cdecl runPhase(unsigned long code)
{
    DEVNODE controller, hub, keyboard;
    unsigned long rc, status;
    char id[256];

    rc = CmssLocate(&controller, "PCI\\VEN_1B36&DEV_000D\\BUS_00&DEV_05&FUNC_00", 0);
    result("CMSS: locate controller ", rc);
    if (rc != CR_SUCCESS) goto done;
    rc = selectChild(controller, "USB\\RDCUXHCI_ROOT_HUB\\", &hub);
    result("CMSS: select hub ", rc);
    if (rc != CR_SUCCESS) goto done;
    rc = selectChild(hub, "USB\\VID_0627&PID_0001\\", &keyboard);
    result("CMSS: select keyboard ", rc);
    if (rc != CR_SUCCESS) goto done;
    rc = CmssId(keyboard, id, sizeof(id), 0);
    result("CMSS: get keyboard ID ", rc);
    if (rc != CR_SUCCESS) goto done;
    id[sizeof(id) - 1] = 0;
    CmssPrint("CMSS: target ");
    CmssPrint(id);
    CmssPrint("\n");

    rc = showStatus("CMSS: before ", keyboard, &status);
    if (rc != CR_SUCCESS) goto done;
    if (code == CMSS_STOP) {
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
        CmssPrint("CMSS: enable begin\n");
        rc = CmssEnable(keyboard, 0);
        result("CMSS: enable ", rc);
    }
    if (rc == CR_SUCCESS) showStatus("CMSS: after ", keyboard, &status);

done:
    CmssExchange(&pending, 0);
}

unsigned long __cdecl CmssControl(unsigned long code)
{
    unsigned long rc;

    if (code == 0 || code == 0xffffffffUL) return 0;
    if (code != CMSS_STOP && code != CMSS_START) return 50; /* ERROR_NOT_SUPPORTED */
    /* Exchange a single busy bit so a second caller cannot queue an opposite
     * phase before CONFIGMG finishes this callback. */
    if (CmssExchange(&pending, 1)) return 170; /* ERROR_BUSY */
    CmssPrint(code == CMSS_STOP ? "CMSS: request stop\n" : "CMSS: request start\n");
    rc = CmssAtAppy(runPhase, code, 0);
    if (rc == CR_SUCCESS) return 0;
    result("CMSS: schedule failed ", rc);
    CmssExchange(&pending, 0);
    return 31; /* ERROR_GEN_FAILURE */
}
