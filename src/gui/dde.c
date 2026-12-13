#include "kit.h"
#include <string.h>

/* The Win16 implementation uses the original Program Manager DDE protocol
 * because DDEML did not ship with Windows 3.0. */
#ifdef _WIN32
#include <ddeml.h>
static DWORD instance;
static HCONV conversation;
static HDDEDATA CALLBACK callback(UINT type,UINT format,HCONV c,HSZ a,HSZ b,
    HDDEDATA data,ULONG_PTR x,ULONG_PTR y)
{ (void)type;(void)format;(void)c;(void)a;(void)b;(void)data;(void)x;(void)y; return 0; }

LRESULT WkDdeMessage(HWND w,UINT m,WPARAM p,LPARAM l) {return DefWindowProc(w,m,p,l);}
static BOOL wkConnect(HWND owner,BOOL install)
{
    HSZ atom;
    UINT status;
    (void)owner;
    status=DdeInitialize(&instance,callback,APPCMD_CLIENTONLY,0);
    if (status!=DMLERR_NO_ERROR) {
        if (install) WK_TRACE("DdeInitialize","PROGMAN",status);
        return FALSE;
    }
    atom=DdeCreateStringHandle(instance,"PROGMAN",CP_WINANSI);
#ifdef WK_INSTALL_TRACE
    if (install && !atom) WK_TRACE("DdeCreateStringHandle","PROGMAN",DdeGetLastError(instance));
#endif
    conversation=atom ? DdeConnect(instance,atom,atom,NULL) : 0;
#ifdef WK_INSTALL_TRACE
    if (install && !conversation && atom) WK_TRACE("DdeConnect","PROGMAN",DdeGetLastError(instance));
#endif
    if (atom) DdeFreeStringHandle(instance,atom);
    if (!conversation) { DdeUninitialize(instance); instance=0; }
    return conversation!=0;
}
#define EXECUTE_TIMEOUT 5000UL
#define GROUP_RETRY_PAUSE 250UL

static BOOL transact(char *cmd,DWORD timeout)
{
    return DdeClientTransaction((LPBYTE)cmd,(DWORD)strlen(cmd)+1,conversation,0,0,
                                XTYP_EXECUTE,timeout,NULL)!=0;
}
static BOOL execute(HWND owner,char *cmd)
{
    (void)owner;
    return transact(cmd,EXECUTE_TIMEOUT);
}
static BOOL createGroup(char *cmd)
{
    DWORD version=GetVersion();
    BOOL retry=!(version & 0x80000000UL) && (version & 0xffUL)>=4;
    DWORD start=GetTickCount(), timeout=EXECUTE_TIMEOUT, elapsed;
    BOOL retried=FALSE;
    UINT status;

    /* On NT 4.0 the shell can accept the conversation and still reject the
     * first CreateGroup after an uninstall (record 0062). The command also
     * opens an existing group, so replay it before sending any AddItem. */
    while (!transact(cmd,timeout)) {
        status=DdeGetLastError(instance);
        if (!retry || status!=DMLERR_NOTPROCESSED) goto failed;
        elapsed=GetTickCount()-start;
        if (elapsed>=EXECUTE_TIMEOUT-GROUP_RETRY_PAUSE) goto failed;
        Sleep(GROUP_RETRY_PAUSE);
        elapsed=GetTickCount()-start;
        if (elapsed>=EXECUTE_TIMEOUT) goto failed;
        timeout=EXECUTE_TIMEOUT-elapsed;
        retried=TRUE;
    }
    if (retried) WK_TRACE("CreateGroup retry recovered",cmd,DMLERR_NO_ERROR);
    return TRUE;

failed:
    WK_TRACE(retried ? "CreateGroup retry failed" : "DdeClientTransaction",cmd,status);
    return FALSE;
}
static void wkDisconnect(HWND owner)
{ (void)owner; DdeDisconnect(conversation); DdeUninitialize(instance); instance=0; }
#else
#include <dde.h>
static HWND server;
static BOOL inviting, answered, accepted;
static HGLOBAL pending;

LRESULT WkDdeMessage(HWND owner,UINT m,WPARAM w,LPARAM l)
{
    if (m==WM_DDE_ACK && inviting) {
        GlobalDeleteAtom(LOWORD(l)); GlobalDeleteAtom(HIWORD(l));
        if (!server) server=(HWND)w;
        else if (server!=(HWND)w) PostMessage((HWND)w,WM_DDE_TERMINATE,(WPARAM)owner,0);
    } else if (m==WM_DDE_ACK && server==(HWND)w && (HGLOBAL)HIWORD(l)==pending) {
        accepted=!!(LOWORD(l)&0x8000); answered=TRUE;
    } else if (m==WM_DDE_TERMINATE && (HWND)w==server) {
        server=NULL; PostMessage((HWND)w,WM_DDE_TERMINATE,(WPARAM)owner,0);
    }
    return 0;
}
static BOOL wkConnect(HWND owner,BOOL install)
{
    ATOM a=GlobalAddAtom("PROGMAN");
    (void)install;
    server=NULL; inviting=TRUE;
    SendMessage(HWND_BROADCAST,WM_DDE_INITIATE,(WPARAM)owner,MAKELONG(a,a));
    inviting=FALSE; GlobalDeleteAtom(a);
    return server!=NULL;
}
static BOOL execute(HWND owner,char *cmd)
{
    MSG msg; DWORD start=GetTickCount();
    char far *p;
    pending=GlobalAlloc(GMEM_MOVEABLE|GMEM_DDESHARE,strlen(cmd)+1);
    if (!pending) return FALSE;
    p=GlobalLock(pending);
    if (!p) { GlobalFree(pending); return FALSE; }
    lstrcpy(p,cmd); GlobalUnlock(pending);
    answered=accepted=FALSE;
    if (!PostMessage(server,WM_DDE_EXECUTE,(WPARAM)owner,MAKELONG(0,pending))) {
        GlobalFree(pending); return FALSE;
    }
    while (!answered && server && GetTickCount()-start<5000UL) {
        if (PeekMessage(&msg,0,WM_DDE_FIRST,WM_DDE_LAST,PM_REMOVE)) DispatchMessage(&msg);
        else Yield();
    }
    if (answered) GlobalFree(pending);
    pending=NULL;
    return answered && accepted;
}
static void wkDisconnect(HWND owner)
{
    if (server) PostMessage(server,WM_DDE_TERMINATE,(WPARAM)owner,0);
    server=NULL;
}
#endif

#if defined(WK_WPA) && defined(WK_SETUP)
BOOL WkWirelessGroup(HWND owner,const char *dir,BOOL install)
{
    char command[2*PATH_CAP+90];
    BOOL ok;
    if (!wkConnect(owner,TRUE)) return FALSE;
    ok=execute(owner,"[ShowGroup(RDC WinWDM,1)]");
    if (ok) {
        if (install)
            wsprintf(command,"[AddItem(%s\\NDIS\\RDCWPA3.EXE,Wireless networks,%s\\NDIS\\RDCWPA3.EXE,0)]",dir,dir);
        else
            strcpy(command,"[DeleteItem(Wireless networks)]");
        ok=execute(owner,command);
    }
    wkDisconnect(owner);
    return ok;
}
#endif

BOOL WkGroup(HWND owner,const char *dir,BOOL install,BOOL wpa)
{
    char command[2*PATH_CAP+90]; BOOL ok;
#ifndef WK_WPA
    (void)wpa;
#endif
    if (!wkConnect(owner,install)) return FALSE;
    if (install) {
        strcpy(command,"[CreateGroup(RDC WinWDM)]");
#ifdef _WIN32
        ok=createGroup(command);
#else
        ok=execute(owner,command);
#endif
        if (!ok) {
            wkDisconnect(owner);
            return FALSE;
        }
        wsprintf(command,"[AddItem(%s\\INFO.EXE,RDC WinWDM Info,%s\\INFO.EXE,0)]",dir,dir);
        ok=execute(owner,command);
        if (ok) {
            wsprintf(command,"[AddItem(%s\\UNINST.EXE,Uninstall RDC WinWDM,%s\\UNINST.EXE,0)]",dir,dir);
            ok=execute(owner,command);
        }
#ifdef _WIN32
        /* RDC INF Converter, a Win32 program placed by the NT wizard only
         * (design record 0111, section 14). Draft wording for the
         * maintainers. */
        if (ok) {
            wsprintf(command,"[AddItem(%s\\INFCONV.EXE,RDC INF Converter,%s\\INFCONV.EXE,0)]",dir,dir);
            ok=execute(owner,command);
        }
#endif
#ifdef WK_WPA
        /* The supplicant's window, opened from the kit's NDIS folder where its
         * programs live (record 0036, sections 3.6 and 3.13): RDCWPA3.EXE,
         * the Program Manager client (design record 0126, section 9). */
        if (ok && wpa) {
            wsprintf(command,"[AddItem(%s\\NDIS\\RDCWPA3.EXE,Wireless networks,%s\\NDIS\\RDCWPA3.EXE,0)]",dir,dir);
            ok=execute(owner,command);
        }
#endif
        if (!ok) WK_TRACE("DdeClientTransaction",command,DdeGetLastError(instance));
    } else ok=execute(owner,"[DeleteGroup(RDC WinWDM)]");
    wkDisconnect(owner);
    return ok;
}
