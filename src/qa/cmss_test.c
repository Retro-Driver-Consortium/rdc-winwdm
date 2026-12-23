/* Host tests for the Windows 95 CONFIGMG reading fixture.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <string.h>

#include "cmss_vxd.c"

static void (*callback)(unsigned long);
static unsigned long request, scheduleResult, operationResult;
static unsigned long locateResult, childResult, idResult, statusResult;
static unsigned long state, problemCode;
static unsigned int duplicate, absent, otherId, changeAfter;
static unsigned int inlineAppy, keepState, wrongProblem, deferredStart;
static unsigned int statusReads, disabled, enabled;
static char logText[8192];

static void reset(void)
{
    callback = NULL;
    request = scheduleResult = operationResult = 0;
    locateResult = childResult = idResult = statusResult = 0;
    state = DN_STARTED;
    problemCode = 0;
    duplicate = absent = otherId = changeAfter = 0;
    inlineAppy = keepState = wrongProblem = deferredStart = 0;
    statusReads = disabled = enabled = 0;
    pending = 0;
    stoppedId[0] = 0;
    logText[0] = 0;
}

unsigned long CmssLocate(DEVNODE *node, const char *id, unsigned long flags)
{
    assert(!flags);
    if (strcmp(id, "PCI\\VEN_8086&DEV_2668\\BUS_00&DEV_05&FUNC_00") == 0) {
        *node = 4;              /* record 0178: the PCI function is the target */
        return locateResult;
    }
    assert(strcmp(id, "PCI\\VEN_1B36&DEV_000D\\BUS_00&DEV_05&FUNC_00") == 0);
    *node = 1;
    return locateResult;
}

unsigned long CmssChild(DEVNODE *child, DEVNODE parent, unsigned long flags)
{
    assert(!flags && (parent == 1 || parent == 3));
    if (parent == 3 && childResult) return childResult;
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
    const char *value;

    assert(!flags);
    if (node < 2 || node > 5) {
        assert(0);
        return CR_NO_SUCH_DEVNODE;
    }
    if (node == 4 && idResult) return idResult;
    value = ids[node - 2];
    if (node == 4) {
        if (absent) value = ids[0];
        else if (otherId || (enabled && changeAfter)) value = ids[3];
    }
    assert(size > strlen(value));
    strcpy(id, value);
    return CR_SUCCESS;
}

unsigned long CmssStatus(unsigned long *status, unsigned long *problem, DEVNODE node, unsigned long flags)
{
    assert(!flags && node == 4);
    *status = state;
    *problem = problemCode;
    ++statusReads;
    if (request == CMSS_STATUS || statusReads == 2) return statusResult;
    return CR_SUCCESS;
}

unsigned long CmssDisable(DEVNODE node, unsigned long flags)
{
    assert(flags == CM_DISABLE_POLITE && node == 4 && state == DN_STARTED);
    ++disabled;
    if (!operationResult && !keepState) {
        state = 0;
        problemCode = wrongProblem ? 0 : CM_PROB_DISABLED;
    }
    return operationResult;
}

unsigned long CmssEnable(DEVNODE node, unsigned long flags)
{
    assert(!flags && node == 4 && !state);
    ++enabled;
    if (!operationResult && !keepState) {
        if (!deferredStart) state = DN_STARTED;
        problemCode = wrongProblem ? CM_PROB_DISABLED : 0;
    }
    return operationResult;
}

unsigned long CmssAtAppy(void (*handler)(unsigned long), unsigned long code, unsigned long flags)
{
    assert(!flags);
    if (scheduleResult) return scheduleResult;
    request = code;
    statusReads = 0;
    if (inlineAppy) handler(code);
    else callback = handler;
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

static void expectPhase(unsigned long code, int pass, const char *detail)
{
    unsigned long base = basePhase(code);
    const char *yes = base == CMSS_STOP ? "CMSS: stop PASS\n" :
                      base == CMSS_START ? "CMSS: start PASS\n" : "CMSS: status PASS\n";
    const char *no = base == CMSS_STOP ? "CMSS: stop FAIL\n" :
                     base == CMSS_START ? "CMSS: start FAIL\n" : "CMSS: status FAIL\n";

    logText[0] = 0;
    callback = NULL;
    assert(CmssControl(code) == 0);
    if (callback) callback(request);
    assert(!pending);
    assert(strstr(logText, pass ? yes : no));
    assert(!strstr(logText, pass ? no : yes));
    if (detail) assert(strstr(logText, detail));
}

int main(void)
{
    reset();
    assert(CmssControl(0) == 0 && CmssControl(0xffffffffUL) == 0);
    assert(CmssControl(28) == 50 && !callback);
    scheduleResult = 1;
    assert(CmssControl(CMSS_STOP) == 31 && !callback && !pending);
    assert(strstr(logText, "CMSS: stop FAIL\n"));
    assert(CmssControl(CMSS_STATUS) == 31 && !callback && !pending);
    assert(strstr(logText, "CMSS: request status\n"));
    assert(strstr(logText, "CMSS: status FAIL\n"));

    reset();
    expectPhase(CMSS_START, 0, "target already started");
    assert(!enabled);
    state = 0;
    expectPhase(CMSS_STOP, 0, "target already stopped");
    expectPhase(CMSS_START, 0, "does not match a successful stop");
    assert(!disabled && !enabled);

    reset();
    duplicate = 1;
    expectPhase(CMSS_STOP, 0, "ambiguous child match");
    duplicate = 0;
    absent = 1;
    expectPhase(CMSS_STOP, 0, "select keyboard 0000000d");
    absent = 0;
    locateResult = 0x0d;
    expectPhase(CMSS_STOP, 0, "locate controller 0000000d");
    locateResult = 0;
    childResult = 1;
    expectPhase(CMSS_STOP, 0, "select keyboard 00000001");
    childResult = 0;
    idResult = 0x1a; /* CR_BUFFER_SMALL */
    expectPhase(CMSS_STOP, 0, "select keyboard 0000001a");
    assert(!disabled);

    reset();
    operationResult = 0x22;
    assert(CmssControl(CMSS_STOP) == 0 && pending);
    assert(CmssControl(CMSS_START) == 170 && pending);
    assert(CmssControl(CMSS_STATUS) == 170 && pending);
    assert(strstr(logText, "CMSS: status FAIL\n"));
    assert(!strstr(logText, "CMSS: request status\n"));
    callback(request);
    assert(disabled == 1 && !enabled && !pending && state == DN_STARTED);
    assert(strstr(logText, "CMSS: start FAIL\n"));
    assert(strstr(logText, "CMSS: disable 00000022\nCMSS: stop FAIL\n"));
    operationResult = 0;
    keepState = 1;
    expectPhase(CMSS_STOP, 0, "after 00000000 flags 00000008");
    keepState = 0;
    statusResult = 1;
    expectPhase(CMSS_STOP, 0, "after 00000001");
    expectPhase(CMSS_START, 0, "does not match a successful stop");

    reset();
    wrongProblem = 1;
    expectPhase(CMSS_STOP, 0, "after 00000000 flags 00000000 problem 00000000");

    reset();
    expectPhase(CMSS_STOP, 1, "after 00000000 flags 00000000 problem 00000016");
    otherId = 1;
    expectPhase(CMSS_START, 0, "does not match a successful stop");
    assert(!enabled);

    reset();
    expectPhase(CMSS_STOP, 1, NULL);
    operationResult = 0x22;
    expectPhase(CMSS_START, 0, "enable 00000022");

    reset();
    expectPhase(CMSS_STOP, 1, NULL);
    deferredStart = 1;
    expectPhase(CMSS_START, 1, "after 00000000 flags 00000000 problem 00000000");
    expectPhase(CMSS_STATUS, 0, "status 00000000 flags 00000000 problem 00000000");
    state = DN_STARTED;
    expectPhase(CMSS_STATUS, 1, "status 00000000 flags 00000008 problem 00000000");
    assert(strstr(logText, "CMSS: request status\n"));
    assert(strstr(logText, "CMSS: target usb\\vid_0627&pid_0001\\keyboard\n"));
    problemCode = CM_PROB_DISABLED;
    expectPhase(CMSS_STATUS, 0, "status 00000000 flags 00000008 problem 00000016");
    statusResult = 1;
    expectPhase(CMSS_STATUS, 0, "status 00000001");
    assert(disabled == 1 && enabled == 1);

    reset();
    expectPhase(CMSS_STOP, 1, NULL);
    wrongProblem = 1;
    expectPhase(CMSS_START, 0, "after 00000000 flags 00000008 problem 00000016");

    reset();
    expectPhase(CMSS_STOP, 1, NULL);
    statusResult = 1;
    expectPhase(CMSS_START, 0, "after 00000001");

    reset();
    expectPhase(CMSS_STOP, 1, NULL);
    changeAfter = 1;
    expectPhase(CMSS_START, 0, "target ID changed during operation");

    reset();
    inlineAppy = 1;
    expectPhase(CMSS_STOP, 1, NULL);
    expectPhase(CMSS_START, 1, "after 00000000 flags 00000008 problem 00000000");
    assert(disabled == 1 && enabled == 1 && state == DN_STARTED);

    /* Record 0178: the HD Audio function, stopped and started itself. */
    reset();
    expectPhase(CMSS_HDA_STOP, 1, "locate HDA function 00000000");
    assert(!strstr(logText, "select hub"));
    expectPhase(CMSS_HDA_START, 1, "after 00000000 flags 00000008 problem 00000000");
    assert(disabled == 1 && enabled == 1);
    state = DN_STARTED;
    expectPhase(CMSS_HDA_STATUS, 1, "status 00000000 flags 00000008 problem 00000000");
    reset();
    locateResult = 0x0d;
    expectPhase(CMSS_HDA_STOP, 0, "locate HDA function 0000000d");
    assert(!disabled);
    return 0;
}
