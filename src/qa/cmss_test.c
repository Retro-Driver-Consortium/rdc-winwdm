/* Host tests for the Windows 95 CONFIGMG reading fixture.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <string.h>

#include "cmss_vxd.c"

static void (*callback)(unsigned long);
static unsigned long request, scheduleResult, operationResult;
static unsigned long state = DN_STARTED;
static unsigned int duplicate, disabled, enabled;
static char logText[8192];

unsigned long CmssLocate(DEVNODE *node, const char *id, unsigned long flags)
{
    assert(!flags && strcmp(id, "PCI\\VEN_1B36&DEV_000D\\BUS_00&DEV_05&FUNC_00") == 0);
    *node = 1;
    return CR_SUCCESS;
}

unsigned long CmssChild(DEVNODE *child, DEVNODE parent, unsigned long flags)
{
    assert(!flags && (parent == 1 || parent == 3));
    *child = parent + 1;
    return CR_SUCCESS;
}

unsigned long CmssSibling(DEVNODE *next, DEVNODE node, unsigned long flags)
{
    assert(!flags);
    if (node != 2 && !(duplicate && node == 4)) return CR_NO_SUCH_DEVNODE;
    *next = node + 1;
    return CR_SUCCESS;
}

unsigned long CmssId(DEVNODE node, char *id, unsigned long size, unsigned long flags)
{
    const char *ids[] = { "USB\\UNRELATED\\0", "usb\\rdcuxhci_root_hub\\0",
                          "usb\\vid_0627&pid_0001\\keyboard", "USB\\VID_0627&PID_0001\\other" };
    assert(!flags && node >= 2 && node <= 5 && size > strlen(ids[node - 2]));
    strcpy(id, ids[node - 2]);
    return CR_SUCCESS;
}

unsigned long CmssStatus(unsigned long *status, unsigned long *problem, DEVNODE node, unsigned long flags)
{
    assert(!flags && node == 4);
    *status = state;
    *problem = state ? 0 : 0x16;
    return CR_SUCCESS;
}

unsigned long CmssDisable(DEVNODE node, unsigned long flags)
{
    assert(flags == CM_DISABLE_POLITE && node == 4 && state == DN_STARTED);
    ++disabled;
    if (!operationResult) state = 0;
    return operationResult;
}

unsigned long CmssEnable(DEVNODE node, unsigned long flags)
{
    assert(!flags && node == 4 && !state);
    ++enabled;
    state = DN_STARTED;
    return CR_SUCCESS;
}

unsigned long CmssAtAppy(void (*handler)(unsigned long), unsigned long code, unsigned long flags)
{
    assert(!flags);
    if (scheduleResult) return scheduleResult;
    callback = handler;
    request = code;
    return CR_SUCCESS;
}

unsigned long CmssExchange(volatile unsigned long *word, unsigned long value)
{
    unsigned long previous = *word;

    *word = value;
    return previous;
}

void CmssPrint(const char *text)
{
    assert(strlen(logText) + strlen(text) < sizeof(logText));
    strcat(logText, text);
}

void CmssHex(unsigned long value)
{
    static const char digits[] = "0123456789abcdef";
    char number[9];
    int i;

    for (i = 7; i >= 0; --i) {
        number[i] = digits[value & 15];
        value >>= 4;
    }
    number[8] = 0;
    CmssPrint(number);
}

int main(void)
{
    assert(CmssControl(0) == 0 && CmssControl(0xffffffffUL) == 0);
    assert(CmssControl(28) == 50 && !callback);
    scheduleResult = 1;
    assert(CmssControl(CMSS_STOP) == 31 && !callback && !pending);
    scheduleResult = 0;

    assert(CmssControl(CMSS_START) == 0);
    callback(request);
    assert(!enabled && !pending);

    duplicate = 1;
    assert(CmssControl(CMSS_STOP) == 0);
    callback(request);
    assert(!disabled && !pending);
    duplicate = 0;

    operationResult = 0x22;
    assert(CmssControl(CMSS_STOP) == 0);
    assert(CmssControl(CMSS_START) == 170);
    callback(request);
    assert(disabled == 1 && !enabled && state == DN_STARTED);
    assert(strstr(logText, "CMSS: disable 00000022\n"));
    operationResult = 0;

    assert(CmssControl(CMSS_STOP) == 0);
    callback(request);
    assert(disabled == 2 && !state);
    assert(strstr(logText, "CMSS: after 00000000 flags 00000000 problem 00000016\n"));
    assert(CmssControl(CMSS_START) == 0);
    callback(request);
    assert(enabled == 1 && state == DN_STARTED && !pending);
    assert(strstr(logText, "CMSS: target usb\\vid_0627&pid_0001\\keyboard\n"));
    return 0;
}
