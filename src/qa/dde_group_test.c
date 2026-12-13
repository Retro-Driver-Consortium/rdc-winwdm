/* Exercise the NT wizard's DDE commands with a controlled clock and shell.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <ddeml.h>

#define WDM_KIT_GUI_H
#ifndef _WIN32
#define _WIN32
#endif
#define PATH_CAP 260
#define WK_INSTALL_TRACE
#define WK_TRACE testTrace
#define GROUP "[CreateGroup(RDC WinWDM)]"
#define DELETE_GROUP "[DeleteGroup(RDC WinWDM)]"

static DWORD version, ticks, sleepDelay, firstGroupDelay;
static unsigned inits, disconnects, deinits, sleeps, groups, shortcuts, deletes;
static unsigned groupFailures, groupError, lastError;
static BOOL failShortcut, failConnect, failAtom;
static unsigned failShortcutAt;
static const char *traceStep;
static char items[4][2*PATH_CAP+90];
static DWORD traceStatus;
static DWORD groupTimeout;
static int service, conv;

static unsigned DdeInitialize(DWORD *id, HDDEDATA (*callback)(UINT,UINT,HCONV,
    HSZ,HSZ,HDDEDATA,ULONG_PTR,ULONG_PTR), DWORD flags, DWORD reserved)
{
    assert(callback && flags==APPCMD_CLIENTONLY && !reserved);
    ++inits;
    *id=1;
    return DMLERR_NO_ERROR;
}

static HSZ DdeCreateStringHandle(DWORD id,const char *value,int page)
{
    assert(id==1 && !strcmp(value,"PROGMAN") && page==CP_WINANSI);
    return failAtom ? NULL : &service;
}

static HCONV DdeConnect(DWORD id,HSZ app,HSZ topic,void *context)
{
    assert(id==1 && app==&service && topic==app && !context);
    lastError=DMLERR_NO_CONV_ESTABLISHED;
    return failConnect ? NULL : &conv;
}

static void DdeFreeStringHandle(DWORD id,HSZ atom)
{
    assert(id==1 && atom==&service);
}

static unsigned DdeGetLastError(DWORD id)
{
    unsigned status=lastError;
    assert(id==1);
    lastError=0;
    return status;
}

static HDDEDATA DdeClientTransaction(LPBYTE data,DWORD bytes,HCONV conversation,
    HSZ item,UINT format,UINT type,DWORD timeout,DWORD *result)
{
    const char *command=(const char *)data;
    assert(conversation==&conv && !item && !format && type==XTYP_EXECUTE && !result);
    assert(bytes==strlen(command)+1 && timeout && timeout<=5000);
    if (!strcmp(command,GROUP)) {
        ++groups;
        groupTimeout=timeout;
        if (groups==1) ticks+=firstGroupDelay;
        if (groups<=groupFailures) {
            lastError=groupError;
            return NULL;
        }
    } else if (!strcmp(command,DELETE_GROUP)) {
        ++deletes;
    } else {
        assert(!strncmp(command,"[AddItem(",9));
        if (shortcuts<4) strcpy(items[shortcuts],command);
        ++shortcuts;
        if (failShortcut && (!failShortcutAt || shortcuts==failShortcutAt)) {
            lastError=DMLERR_NOTPROCESSED;
            return NULL;
        }
    }
    return &conv;
}

static void DdeDisconnect(HCONV conversation)
{
    assert(conversation==&conv);
    ++disconnects;
}

static void DdeUninitialize(DWORD id)
{
    assert(id==1);
    ++deinits;
}

static DWORD GetVersion(void) { return version; }
static DWORD GetTickCount(void) { return ticks; }

static void Sleep(DWORD duration)
{
    assert(duration==250);
    ++sleeps;
    ticks+=duration+sleepDelay;
}

static LRESULT DefWindowProc(HWND w,UINT m,WPARAM p,LPARAM l)
{
    (void)w; (void)m; (void)p; (void)l;
    return 0;
}

static int wsprintf(char *out,const char *format,...)
{
    int length;
    va_list args;
    va_start(args,format);
    length=vsnprintf(out,2*PATH_CAP+90,format,args);
    va_end(args);
    assert(length>0 && length<2*PATH_CAP+90);
    return length;
}

static void testTrace(const char *step,const char *detail,DWORD status)
{
    assert(detail && *detail);
    traceStep=step;
    traceStatus=status;
}

#include "../gui/dde.c"

static void reset(void)
{
    version=4;
    ticks=sleepDelay=firstGroupDelay=0;
    inits=disconnects=deinits=sleeps=groups=shortcuts=deletes=0;
    groupFailures=lastError=traceStatus=0;
    groupError=DMLERR_NOTPROCESSED;
    failShortcut=failConnect=failAtom=FALSE;
    failShortcutAt=0;
    traceStep=NULL;
    memset(items,0,sizeof(items));
}

static void closed(unsigned expectedDisconnects)
{
    assert(inits==1 && deinits==1 && disconnects==expectedDisconnects);
}

int main(void)
{
    const char *dir="C:\\WINNT\\WINWDM";

    reset();
    assert(WkGroup(NULL,dir,TRUE,FALSE));
    assert(groups==1 && shortcuts==3 && !sleeps && !traceStep);
    /* Info, Uninstall, then RDC INF Converter (record 0111, section 14). */
    assert(!strcmp(items[0],"[AddItem(C:\\WINNT\\WINWDM\\INFO.EXE,RDC WinWDM Info,C:\\WINNT\\WINWDM\\INFO.EXE,0)]"));
    assert(!strcmp(items[2],"[AddItem(C:\\WINNT\\WINWDM\\INFCONV.EXE,RDC INF Converter,C:\\WINNT\\WINWDM\\INFCONV.EXE,0)]"));
    closed(1);

    reset();
    failShortcut=TRUE;
    failShortcutAt=3;
    assert(!WkGroup(NULL,dir,TRUE,FALSE));
    assert(groups==1 && shortcuts==3 && traceStatus==DMLERR_NOTPROCESSED);
    closed(1);

    reset();
    ticks=UINT32_MAX-100;
    groupFailures=2;
    assert(WkGroup(NULL,dir,TRUE,FALSE));
    assert(groups==3 && sleeps==2 && shortcuts==3 && groupTimeout==4500);
    assert(traceStep && !strcmp(traceStep,"CreateGroup retry recovered") && !traceStatus);
    closed(1);

    reset();
    groupFailures=1;
    firstGroupDelay=4500;
    assert(WkGroup(NULL,dir,TRUE,FALSE));
    assert(groups==2 && sleeps==1 && groupTimeout==250 && shortcuts==3);
    closed(1);

    reset();
    groupFailures=100;
    assert(!WkGroup(NULL,dir,TRUE,FALSE));
    assert(groups==20 && sleeps==19 && groupTimeout==250 && !shortcuts);
    assert(traceStep && !strcmp(traceStep,"CreateGroup retry failed"));
    assert(traceStatus==DMLERR_NOTPROCESSED);
    closed(1);

    reset();
    groupFailures=1;
    sleepDelay=5000;
    assert(!WkGroup(NULL,dir,TRUE,FALSE));
    assert(groups==1 && sleeps==1 && !shortcuts);
    closed(1);

    reset();
    groupFailures=1;
    groupError=DMLERR_EXECACKTIMEOUT;
    assert(!WkGroup(NULL,dir,TRUE,FALSE));
    assert(groups==1 && !sleeps && traceStatus==DMLERR_EXECACKTIMEOUT);
    closed(1);

    reset();
    failShortcut=TRUE;
    assert(!WkGroup(NULL,dir,TRUE,FALSE));
    assert(groups==1 && shortcuts==1 && !sleeps && traceStatus==DMLERR_NOTPROCESSED);
    closed(1);

    reset();
    version=3;
    groupFailures=1;
    assert(!WkGroup(NULL,dir,TRUE,FALSE));
    assert(groups==1 && !sleeps && !shortcuts);
    closed(1);

    reset();
    version=0xC0000004UL;
    groupFailures=1;
    assert(!WkGroup(NULL,dir,TRUE,FALSE));
    assert(groups==1 && !sleeps && !shortcuts);
    closed(1);

    reset();
    failConnect=TRUE;
    assert(!WkGroup(NULL,dir,TRUE,FALSE));
    assert(!groups && !sleeps && traceStatus==DMLERR_NO_CONV_ESTABLISHED);
    closed(0);

    reset();
    failAtom=TRUE;
    assert(!WkGroup(NULL,dir,TRUE,FALSE));
    assert(!groups && !sleeps);
    closed(0);

    reset();
    assert(WkGroup(NULL,dir,FALSE,FALSE));
    assert(deletes==1 && !groups && !sleeps && !shortcuts);
    closed(1);
    puts("NT wizard DDE group tests passed");
    return 0;
}
