/* wkwpa.c - the Wireless networks window (record 0036, section 3.7).
 * NT uses the service's named pipe; Windows 95, 98 and ME hold the
 * supplicant here and use the host directly. No key is logged, shown or
 * kept here: the PMK goes to the supplicant, which keeps it. Nothing here
 * was read on a guest. Wording approval: roadmap question 566.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include "wkrt.h"
#include "wkwpaui.h"
#include "wkwpastatewords.h"
#include "wkwpahost.h"
#include "wkwpapipe.h"
#include "wkwpanew.h"

#ifndef WM_APP
#define WM_APP 0x8000
#endif
#ifndef LR_SHARED
#define LR_SHARED 0x8000
#endif
#ifndef DEFAULT_GUI_FONT
#define DEFAULT_GUI_FONT 17
#endif

/* User-visible literals, including display formats. */
enum {
    T_VERSION, T_TITLE, T_EMPTY, T_NO_ADAPTER, T_NO_WPA, T_SERVICE,
    T_DENIED, T_TRANSPORT, T_START, T_SEEN, T_REFRESH, T_KEY, T_AUTO,
    T_CONNECT, T_ADD, T_NAME, T_OPEN_SEC, T_WEP_SEC, T_PSK_SEC,
    T_SAVED, T_FORGET, T_OPEN, T_EXIT, T_EXIT_9X, T_BAD_PSK, T_BAD_WEP,
    T_SAVE_FAILED, T_NAME_BAD, T_SCAN_ROW, T_SAVED_ROW, T_CURRENT,
    T_DISABLED, T_NO_NAME, T_RUN, T_RUN_FAILED
};
static const char *const Text[] = {
    "WKWPA 1.0", "RDC Wireless Networks", "",
    "No wireless adapter that this program can use was found.",
    "WPA and WPA2 networks cannot be joined with this adapter.",
    WKUI_SERVICE, WKUI_DENIED, WKUI_TRANSPORT, WKUI_START,
    "Networks seen", "Refresh", "Key:", "Connect automatically",
    "Connect", "Add a network by name...", "Name:", "Open", "WEP",
    "WPA-Personal or WPA2-Personal", "Saved networks", "Forget", "Open",
    "Exit", "Exit (stops WPA)",
    "The key must be 8 to 63 characters, or 64 hexadecimal digits.",
    "The key must be 5 or 13 characters, or 10 or 26 hexadecimal digits.",
    "The network could not be saved.",
    "The network name must contain 1 to 32 bytes.",
    "%s\t%s\t%d dBm", "%s%s%s", " [connected]", " [off]",
    "Wireless adapter",
    "Start Wireless networks and join automatically when Windows starts",
    "The start with Windows could not be changed."
};

#define CLASS_NAME WKUI_WINDOW_CLASS
#define MUTEX_NAME "WINWDM_WKWPA_WINDOW"
#define MSG_TRAY (WM_APP+1)
#define MSG_OPEN (WM_APP+2)
#define MSG_INIT (WM_APP+3)
#define MSG_TRY_TRAY (WM_APP+4)
#define ICON_PROGRAM 1   /* wkwpa.rc: the program's icon, then the tray's */
#define ICON_TRAY 2      /* ICON_TRAY + WKUI_TRAY_OFF, _BUSY, _ON */
#define ID_TICK 1
#define ID_SCAN 2
#define ID_OPEN 100
#define ID_EXIT 101
#define ID_RUN 102
enum {
    C_ADAPTER=200, C_STATE, C_FAILURE, C_INFO, C_SEEN_LABEL, C_SEEN,
    C_REFRESH, C_REASON, C_KEY_LABEL, C_KEY, C_AUTO, C_CONNECT, C_ADD,
    C_NAME_LABEL, C_NAME, C_SECURITY, C_SAVED_LABEL, C_SAVED, C_FORGET,
    C_FOOTER, C_ADAPTER_TEXT, C_WZC
};
/* The new-shell window's template carries these numbers (wkwpares.h). */
typedef char WkIdsAgree[(C_ADAPTER==WKID_ADAPTER && C_STATE==WKID_STATE && C_FAILURE==WKID_FAILURE &&
                         C_INFO==WKID_INFO && C_REFRESH==WKID_REFRESH && C_REASON==WKID_REASON &&
                         C_CONNECT==WKID_CONNECT && C_FOOTER==WKID_FOOTER &&
                         C_ADAPTER_TEXT==WKID_ADAPTER_TEXT && C_WZC==WKID_WZC &&
                         ICON_PROGRAM==WKID_ICON_PROGRAM && ICON_TRAY==WKID_ICON_STATE) ? 1 : -1];

/* The shell 4.0 layout keeps cbSize acceptable to the first tray shell.
 * It also avoids depending on the newer layout in a build host's headers. */
typedef struct WkTrayData {
    DWORD cbSize;
    HWND hWnd;
    UINT uID, uFlags, uCallbackMessage;
    HICON hIcon;
    char szTip[64];
} WkTrayData;
typedef BOOL (WINAPI *WkNotifyIcon)(DWORD, WkTrayData *);

typedef struct Adapter {
    char permanent[13];
    int wireless, served;
    char description[256];
} Adapter;

static HINSTANCE Instance;
static HWND Window, Controls[C_WZC-C_ADAPTER+1];
static HFONT Font;
static HMODULE Shell;
static WkNotifyIcon NotifyIcon;
static WkTrayData Tray;
static HICON TrayIcons[WKUI_TRAY_COUNT];
static int TrayIcon;   /* WKUI_TRAY_ of the state shown */
static int TrayStale;  /* a NIM_MODIFY failed: the timer modifies, else adds, again */
static int StatusState; /* WKUI_STATE_ from the last STATUS read */
static int Is9x, Family, HostResult, HasTray, WantTray, ByName, Ready, Closing;
static int AddingTray, TrayRestarted, TrayMayExist, DestroyAfterTrayAdd;
/* Windows 95, 98, ME, NT 4.0 and 2000: the new-shell window of wkwpanew.c
 * (design record 0126, section 2), whose controls of the same numbers this
 * file's lines, adapter choice and buttons reach through Control. */
static int NewShell;
static UINT TaskbarMessage;
static int ScanCount, SavedCount, AdapterCount, AdapterOk, AdapterUnsupported;
static int EventsReady, FailureNotFound, LastJoinedWep;
static int SendBusy;   /* 95, 98, ME: the last command timed out behind a join or was cut */
static unsigned long Sequence;
static unsigned Tick;
static char Reply[WKUI_REPLY_MAX+1], StateText[WKUI_TEXT_MAX];
static char EventReply[WKUI_REPLY_MAX+1];
static WkUiScanItem Scan[WKUI_SCAN_MAX];
static WkUiSaved Saved[WKUI_SAVED_MAX];
static Adapter Adapters[64];
static int AdapterPosition=-1;
static int ComboMap[64];   /* the combobox's items: the adapters that are wireless */
static WkUiNetwork Network;
static char Key[65], Commands[8][WKUI_CMD_MAX];
static unsigned char LastSsid[32];
static unsigned long LastSsidLength;

static HWND Control(int id) { return NewShell ? GetDlgItem(Window,id) : Controls[id-C_ADAPTER]; }
static void Put(int id, const char *text)
{
    if (id==C_FAILURE) FailureNotFound=0;
    SetWindowTextA(Control(id), text);
}

static void PutFailure(const char *text)
{
    if (!Closing) Put(C_FAILURE,text);
}

static void ClearNotFound(void)
{
    if (FailureNotFound) PutFailure(Text[T_EMPTY]);
}

static void Copy(char *out, const char *in, unsigned cap)
{
    unsigned n;
    for (n=0; n+1<cap && in[n]; ++n) out[n]=in[n];
    out[n]=0;
}

/* The notification area's tip: the title, then the state line, cut at the
 * tip's 63 bytes. */
static void TipText(char *out, unsigned cap)
{
    unsigned n;
    Copy(out,Text[T_TITLE],cap);
    if (!StateText[0]) return;
    n=(unsigned)strlen(out);
    if (n+3<cap) { Copy(out+n," - ",cap-n); n+=3; }
    if (n+1<cap) Copy(out+n,StateText,cap-n);
}

static void SetState(const char *text, int icon);

static int Decimal(const char *text, unsigned long *value);
static int Send(const char *command);

/* What WkWpaInfo says of the supplicant: read in this process on Windows 95,
 * 98 and ME, where it runs here, and from the service on the NT family. */
static unsigned long InfoBits(void)
{
    unsigned long bits;
    if (Is9x) return WkWpaInfo();
    if (!Send("WKWPA_INFO") || !Decimal(Reply,&bits)) return 0;
    return bits;
}

static void Info(void)
{
    char text[WKUI_TEXT_MAX];
    unsigned long bits;
    if (Closing) return;
    bits=InfoBits();
    if (Closing) return;
    WkUiInfoText(bits,Family,text,sizeof(text));
    if (!*text && Is9x && HostResult!=WKWPA_OK) Copy(text,Text[T_START],sizeof(text));
    Put(C_INFO,text);
    /* The XP family: the user may stop Wireless Zero Configuration here
     * (record 0036, section 3.11). */
    ShowWindow(Control(C_WZC),!Is9x && (bits&WKWPA_INFO_WZC) ? SW_SHOW : SW_HIDE);
}

/* The service control manager for WkUiStopWzc, found at run time as the
 * pipe's calls are, so that the window still loads on Windows 95. */
typedef SC_HANDLE (WINAPI *WzcOpenManager)(LPCSTR, LPCSTR, DWORD);
typedef SC_HANDLE (WINAPI *WzcOpenService)(SC_HANDLE, LPCSTR, DWORD);
typedef BOOL (WINAPI *WzcChange)(SC_HANDLE, DWORD, DWORD, DWORD, LPCSTR, LPCSTR,
                                 LPDWORD, LPCSTR, LPCSTR, LPCSTR, LPCSTR);
typedef BOOL (WINAPI *WzcControl)(SC_HANDLE, DWORD, LPSERVICE_STATUS);
typedef BOOL (WINAPI *WzcQuery)(SC_HANDLE, LPSERVICE_STATUS);
typedef BOOL (WINAPI *WzcClose)(SC_HANDLE);
typedef struct WzcCalls {
    WzcOpenManager openManager;
    WzcOpenService openService;
    WzcChange change;
    WzcControl control;
    WzcQuery query;
    WzcClose close;
} WzcCalls;
static void *WzcOpenManagerOp(void *ctx)
{
    return ((WzcCalls *)ctx)->openManager(NULL,NULL,SC_MANAGER_CONNECT);
}
static void *WzcOpenServiceOp(void *ctx, void *manager, const char *name)
{
    return ((WzcCalls *)ctx)->openService((SC_HANDLE)manager,name,
        SERVICE_CHANGE_CONFIG|SERVICE_STOP|SERVICE_QUERY_STATUS);
}
static int WzcDisableOp(void *ctx, void *service)
{
    return ((WzcCalls *)ctx)->change((SC_HANDLE)service,SERVICE_NO_CHANGE,SERVICE_DISABLED,
        SERVICE_NO_CHANGE,NULL,NULL,NULL,NULL,NULL,NULL,NULL)!=0;
}
static int WzcStopOp(void *ctx, void *service, unsigned long *error)
{
    SERVICE_STATUS status;
    if (((WzcCalls *)ctx)->control((SC_HANDLE)service,SERVICE_CONTROL_STOP,&status)) return 1;
    *error=GetLastError();
    return 0;
}
static int WzcQueryOp(void *ctx, void *service, unsigned long *state)
{
    SERVICE_STATUS status;
    if (!((WzcCalls *)ctx)->query((SC_HANDLE)service,&status)) return 0;
    *state=status.dwCurrentState;
    return 1;
}
static void WzcSleepOp(void *ctx, unsigned long ms) { (void)ctx; Sleep(ms); }
static void WzcCloseOp(void *ctx, void *handle) { ((WzcCalls *)ctx)->close((SC_HANDLE)handle); }
static const WkUiScmOps WzcOps = {
    WzcOpenManagerOp, WzcOpenServiceOp, WzcDisableOp, WzcStopOp, WzcQueryOp, WzcSleepOp, WzcCloseOp
};

/* The start with Windows of 95, 98 and ME (WkUiSetRun): Setup's
 * RunServices value, for the whole machine as Setup writes it. */
static int RunRead(void *ctx)
{
    HKEY key;
    LONG result;
    DWORD type, size=0;
    (void)ctx;
    result=RegOpenKeyExA(HKEY_LOCAL_MACHINE,WKUI_RUN_KEY,0,KEY_QUERY_VALUE,&key);
    if (result==ERROR_FILE_NOT_FOUND) return WKUI_RUN_OFF;
    if (result!=ERROR_SUCCESS) return WKUI_RUN_UNKNOWN;
    result=RegQueryValueExA(key,WKUI_RUN_NAME,NULL,&type,NULL,&size);
    RegCloseKey(key);
    if (result==ERROR_SUCCESS || result==ERROR_MORE_DATA) return WKUI_RUN_ON;
    return result==ERROR_FILE_NOT_FOUND ? WKUI_RUN_OFF : WKUI_RUN_UNKNOWN;
}

static int RunWrite(void *ctx, const char *data)
{
    HKEY key;
    DWORD disposition;
    LONG result;
    (void)ctx;
    if (RegCreateKeyExA(HKEY_LOCAL_MACHINE,WKUI_RUN_KEY,0,NULL,0,KEY_SET_VALUE,NULL,&key,&disposition)!=ERROR_SUCCESS)
        return 0;
    result=RegSetValueExA(key,WKUI_RUN_NAME,0,REG_SZ,(const BYTE *)data,(DWORD)strlen(data)+1);
    RegCloseKey(key);
    return result==ERROR_SUCCESS;
}

static int RunDelete(void *ctx)
{
    HKEY key;
    LONG result;
    (void)ctx;
    result=RegOpenKeyExA(HKEY_LOCAL_MACHINE,WKUI_RUN_KEY,0,KEY_SET_VALUE,&key);
    if (result==ERROR_FILE_NOT_FOUND) return 1;
    if (result!=ERROR_SUCCESS) return 0;
    result=RegDeleteValueA(key,WKUI_RUN_NAME);
    RegCloseKey(key);
    return result==ERROR_SUCCESS || result==ERROR_FILE_NOT_FOUND;
}

static const WkUiRunOps RunOps={ RunRead, RunWrite, RunDelete };

static void ToggleRun(void)
{
    char program[MAX_PATH+1];
    DWORD n;
    int state, want;
    state=RunRead(NULL);
    want=state==WKUI_RUN_ON ? WKUI_RUN_OFF : WKUI_RUN_ON;
    n=GetModuleFileNameA(NULL,program,MAX_PATH);
    if (!n || n>=MAX_PATH) n=0;
    program[n]=0;
    if (state==WKUI_RUN_UNKNOWN || WkUiSetRun(&RunOps,NULL,program,want)!=want)
        MessageBoxA(Window,Text[T_RUN_FAILED],Text[T_TITLE],MB_OK|MB_ICONEXCLAMATION);
}

/* The button: asked first, defaulting to No; then disabled and stopped. */
static void StopWzc(void)
{
    HMODULE security;
    WzcCalls calls;
    HCURSOR oldCursor;
    int result=WKUI_WZC_FAILED;
    if (Closing || Is9x) return;
    if (MessageBoxA(Window,WkUiWzcText(WKUI_WZC_QUESTION),Text[T_TITLE],
                    MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)!=IDYES || Closing) return;
    /* ADVAPI32.DLL is among the window's own imports, so it is loaded. */
    security=GetModuleHandleA("ADVAPI32.DLL");
    calls.openManager=(WzcOpenManager)GetProcAddress(security,"OpenSCManagerA");
    calls.openService=(WzcOpenService)GetProcAddress(security,"OpenServiceA");
    calls.change=(WzcChange)GetProcAddress(security,"ChangeServiceConfigA");
    calls.control=(WzcControl)GetProcAddress(security,"ControlService");
    calls.query=(WzcQuery)GetProcAddress(security,"QueryServiceStatus");
    calls.close=(WzcClose)GetProcAddress(security,"CloseServiceHandle");
    oldCursor=SetCursor(LoadCursorA(NULL,IDC_WAIT));
    if (calls.openManager && calls.openService && calls.change && calls.control &&
        calls.query && calls.close)
        result=WkUiStopWzc(&WzcOps,&calls);
    SetCursor(oldCursor);
    if (Closing) return;
    Put(C_FAILURE,WkUiWzcText(result==WKUI_WZC_STOPPED ? WKUI_WZC_DONE :
                              result==WKUI_WZC_DISABLED ? WKUI_WZC_HALF_DONE : WKUI_WZC_NOT_DONE));
    Info();
}

/* No caller interprets a failed transport as a supplicant reply. */
static int Send(const char *command)
{
    DWORD bytes, error;
    int result;
    if (Closing) return 0;
    Reply[0]=0;
    SendBusy=0;
    if (Is9x) {
        result=WkHostCommand(command,Reply,WKUI_REPLY_MAX,NULL);
        Reply[WKUI_REPLY_MAX]=0;
        if (Closing) return 0;
        if (result==WKWPA_OK) return 1;
        /* A command that timed out behind a slow join (BUSY) or was cut
         * (SHORT) leaves the state line to the next tick. */
        if (WkUiHostLost(result,HostResult)) {
            Info();
            if (!Closing) SetState(Text[T_START],WKUI_TRAY_OFF);
        } else SendBusy=1;
    } else {
        bytes=0;
        if (pipeRequest(command,Reply,WKUI_REPLY_MAX,&bytes)) {
            if (Closing) return 0;
            if (bytes>WKUI_REPLY_MAX) bytes=WKUI_REPLY_MAX;
            Reply[bytes]=0;
            if (!strcmp(Reply,WKUI_STARTING_REPLY)) {
                SetState(Text[T_START],WKUI_TRAY_OFF);
                Reply[0]=0;
                return 0;
            }
            return 1;
        }
        if (Closing) return 0;
        error=GetLastError();
        SetState(Text[error==ERROR_ACCESS_DENIED ? T_DENIED :
                      (error==ERROR_FILE_NOT_FOUND || error==ERROR_PIPE_BUSY || error==ERROR_SEM_TIMEOUT ?
                       T_SERVICE : T_TRANSPORT)],WKUI_TRAY_OFF);
    }
    Reply[0]=0;
    return 0;
}

static int Ok(const char *command)
{
    unsigned n;
    if (!Send(command)) return 0;
    n=(unsigned)strlen(Reply);
    while (n && (Reply[n-1]=='\r' || Reply[n-1]=='\n')) Reply[--n]=0;
    return !strcmp(Reply,"OK");
}

static int Decimal(const char *text, unsigned long *value)
{
    unsigned long n, digit;
    if (*text<'0' || *text>'9') return 0;
    n=0;
    while (*text>='0' && *text<='9') {
        digit=(unsigned long)(*text++-'0');
        if (n>(0xffffffffUL-digit)/10UL) return 0;
        n=n*10+digit;
    }
    if (*text=='\r') ++text;
    if (*text=='\n') ++text;
    if (*text) return 0;
    *value=n;
    return 1;
}

static int SavedMatch(const unsigned char *ssid, unsigned long length)
{
    int i;
    for (i=0;i<SavedCount;++i)
        if (Saved[i].ssidLength==length && !memcmp(Saved[i].ssid,ssid,length))
            return i;
    return -1;
}

static int Choice(void)
{
    int index, security;
    char name[33];
    memset(&Network,0,sizeof(Network));
    if (ByName) {
        GetWindowTextA(Control(C_NAME),name,sizeof(name));
        Network.ssidLength=(unsigned long)strlen(name);
        memcpy(Network.ssid,name,Network.ssidLength);
        index=(int)SendMessageA(Control(C_SECURITY),CB_GETCURSEL,0,0);
        security=index==0 ? WKUI_SEC_OPEN :
                 (index==1 ? WKUI_SEC_WEP : WKUI_SEC_WPA2);
        Network.hidden=1;
    } else {
        index=(int)SendMessageA(Control(C_SEEN),LB_GETCURSEL,0,0);
        if (index<0 || index>=ScanCount) return 0;
        Network.ssidLength=Scan[index].ssidLength;
        memcpy(Network.ssid,Scan[index].ssid,Network.ssidLength);
        security=Scan[index].security;
    }
    Network.security=security;
    Network.automatic=SendMessageA(Control(C_AUTO),BM_GETCHECK,0,0)==BST_CHECKED;
    return Network.ssidLength!=0;
}

static void Selection(void)
{
    int chosen, supported, saved, needsKey;
    if (Closing) return;
    if (NewShell) { WkNewSelection(); return; }
    chosen=Choice();
    supported=chosen && Network.security<=WKUI_SEC_WPA2;
    saved=chosen && SavedMatch(Network.ssid,Network.ssidLength)>=0;
    needsKey=supported && Network.security!=WKUI_SEC_OPEN && !saved;
    EnableWindow(Control(C_KEY),needsKey);
    EnableWindow(Control(C_CONNECT),supported && AdapterOk);
    Put(C_REASON,AdapterUnsupported ? Text[T_NO_WPA] :
        (chosen && !supported ? WkUiSecurityName(Network.security) : Text[T_EMPTY]));
    if (!needsKey) SetWindowTextA(Control(C_KEY),Text[T_EMPTY]);
    WkUiWipe(&Network,sizeof(Network));
}

static int ReadSavedReply(void)
{
    if (!Send("LIST_NETWORKS") || Closing) return 0;
    if (FailureNotFound && WkUiNoEnabledSaved(Reply)) ClearNotFound();
    return !Closing;
}

static void ReadSaved(void)
{
    int i;
    char name[33], row[80];
    /* The new-shell window reads both lists in ReadScan. */
    if (NewShell || !ReadSavedReply()) return;
    SavedCount=WkUiParseSaved(Reply,Saved,WKUI_SAVED_MAX);
    SendMessageA(Control(C_SAVED),LB_RESETCONTENT,0,0);
    for (i=0;i<SavedCount;++i) {
        WkUiSsidText(Saved[i].ssid,Saved[i].ssidLength,name,sizeof(name));
        sprintf(row,Text[T_SAVED_ROW],name,Saved[i].current ? Text[T_CURRENT] : Text[T_EMPTY],
                Saved[i].disabled ? Text[T_DISABLED] : Text[T_EMPTY]);
        SendMessageA(Control(C_SAVED),LB_ADDSTRING,0,(LPARAM)row);
    }
    EnableWindow(Control(C_FORGET),FALSE);
    Selection();
}

static void ReadScan(void)
{
    int i, selected;
    char name[33], row[160];
    unsigned char ssid[32];
    unsigned long length;
    int security;
    if (Closing) return;
    if (NewShell) { ScanCount=WkNewRead(); return; }
    selected=(int)SendMessageA(Control(C_SEEN),LB_GETCURSEL,0,0);
    length=0; security=0;
    if (selected>=0 && selected<ScanCount) {
        length=Scan[selected].ssidLength; security=Scan[selected].security;
        memcpy(ssid,Scan[selected].ssid,length);
    }
    if (!Send("SCAN_RESULTS") || Closing) return;
    ScanCount=WkUiParseScan(Reply,Scan,WKUI_SCAN_MAX);
    SendMessageA(Control(C_SEEN),LB_RESETCONTENT,0,0);
    for (i=0;i<ScanCount;++i) {
        WkUiSsidText(Scan[i].ssid,Scan[i].ssidLength,name,sizeof(name));
        sprintf(row,Text[T_SCAN_ROW],name,WkUiSecurityName(Scan[i].security),Scan[i].signal);
        SendMessageA(Control(C_SEEN),LB_ADDSTRING,0,(LPARAM)row);
        if (length==Scan[i].ssidLength && security==Scan[i].security &&
            !memcmp(ssid,Scan[i].ssid,length))
            SendMessageA(Control(C_SEEN),LB_SETCURSEL,i,0);
    }
    Selection();
}

static char *Token(char **cursor)
{
    char *start, *p;
    p=*cursor;
    while (*p==' ') ++p;
    start=p;
    while (*p && *p!=' ') ++p;
    if (*p) *p++=0;
    *cursor=p;
    return start;
}

static void ReadAdapters(void)
{
    char *line, *next, *p, *address, *wireless, *served;
    int i, selected, wirelessCount, valid, position, at;
    unsigned j;
    if (!Send("WKWPA_ADAPTERS") || Closing) return;
    /* A protocol failure keeps the list and the selection as they were. */
    if (!strncmp(Reply,"FAIL",4)) return;
    AdapterCount=0; wirelessCount=0; selected=-1;
    line=Reply;
    while (*line && AdapterCount<64) {
        next=strchr(line,'\n');
        if (next) *next++=0;
        p=strchr(line,'\r'); if (p) *p=0;
        p=line;
        Token(&p); address=Token(&p); wireless=Token(&p); served=Token(&p);
        valid=strlen(address)==12;
        for (j=0;address[j];++j)
            if (!((address[j]>='0' && address[j]<='9') ||
                  (address[j]>='a' && address[j]<='f') ||
                  (address[j]>='A' && address[j]<='F'))) valid=0;
        while (*p==' ') ++p;
        if (valid) {
            i=AdapterCount++;
            Copy(Adapters[i].permanent,address,sizeof(Adapters[i].permanent));
            Copy(Adapters[i].description,*p ? p : Text[T_NO_NAME],sizeof(Adapters[i].description));
            Adapters[i].wireless=!strcmp(wireless,"yes");
            Adapters[i].served=!strcmp(served,"served");
            if (Adapters[i].wireless) ++wirelessCount;
            if (Adapters[i].served) selected=i;
        }
        if (!next) break;
        line=next;
    }
    SendMessageA(Control(C_ADAPTER),CB_RESETCONTENT,0,0);
    position=-1;
    for (i=0;i<AdapterCount;++i) {
        if (!Adapters[i].wireless) continue;
        at=(int)SendMessageA(Control(C_ADAPTER),CB_ADDSTRING,0,(LPARAM)Adapters[i].description);
        if (at>=0 && at<64) ComboMap[at]=i;
    }
    if (selected<0 && AdapterCount) selected=0;
    for (i=0;i<64 && selected>=0;++i) {
        if (i>=SendMessageA(Control(C_ADAPTER),CB_GETCOUNT,0,0)) break;
        if (ComboMap[i]==selected) position=i;
    }
    AdapterOk=selected>=0 && Adapters[selected].wireless && Adapters[selected].served;
    AdapterUnsupported=selected>=0 && !Adapters[selected].wireless;
    if (Is9x && (WkWpaInfo() & WKWPA_INFO_NO_ADAPTER)) AdapterOk=0;
    if (Closing) return;
    if (NewShell) WkNewAdapter(AdapterOk,AdapterUnsupported);
    AdapterPosition=position;
    if (position>=0) SendMessageA(Control(C_ADAPTER),CB_SETCURSEL,position,0);
    ShowWindow(Control(C_ADAPTER),wirelessCount>1 ? SW_SHOW : SW_HIDE);
    ShowWindow(Control(C_ADAPTER_TEXT),wirelessCount>1 ? SW_HIDE : SW_SHOW);
    Put(C_ADAPTER_TEXT,selected<0 ? Text[T_NO_ADAPTER] :
        (!Adapters[selected].wireless ? Text[T_NO_WPA] :
         (!AdapterOk ? Text[T_NO_ADAPTER] : Adapters[selected].description)));
    Selection();
}

static void ReadStatus(void)
{
    WkUiStatus status;
    char text[WKUI_TEXT_MAX];
    if (Send("STATUS") && !Closing) {
        WkUiParseStatus(Reply,&status);
        StatusState=status.state;
        if (NewShell) WkNewStatus(&status,!IsWindowVisible(Window) || IsIconic(Window));
        if (LastJoinedWep && status.security==WKUI_SEC_OPEN &&
            status.ssidLength==LastSsidLength &&
            !memcmp(status.ssid,LastSsid,LastSsidLength)) status.security=WKUI_SEC_WEP;
        WkUiStateText(&status,text,sizeof(text));
        SetState(text,WkUiTrayIcon(status.state));
    } else {
        /* A STATUS that timed out behind a join keeps the line, but not the
         * name it gave while looking or connecting: an automatic join may
         * have moved on to another network. */
        if (!Closing && SendBusy &&
            (StatusState==WKUI_STATE_CONNECTING || StatusState==WKUI_STATE_SCANNING)) {
            memset(&status,0,sizeof(status));
            status.state=StatusState;
            /* the list too, not marking the network last chosen either:
             * the same state again tells no balloon */
            if (NewShell) {
                WkNewLastStale();
                WkNewStatus(&status,!IsWindowVisible(Window) || IsIconic(Window));
            }
            WkUiStateText(&status,text,sizeof(text));
            SetState(text,WkUiTrayIcon(status.state));
        }
        StatusState=WKUI_STATE_UNKNOWN;
    }
    if (!Closing) Info();
}

static int Events(void)
{
    static int reading;
    char command[48], text[WKUI_TEXT_MAX], *line, *next, *p;
    unsigned long latest;
    int result=WKUI_DRAIN_FAILED, noEnabled=0, notFound, renew;
    if (Closing) return WKUI_DRAIN_SHUTDOWN;
    if (reading) return WKUI_DRAIN_BUSY;
    reading=1;
    sprintf(command,"EVENTS %lu",Sequence);
    if (!Send(command) || Closing || strncmp(Reply,"SEQ ",4)) goto done;
    /* The probe and commands dispatched during a notice can reuse Reply. */
    Copy(EventReply,Reply,sizeof(EventReply));
    line=strchr(EventReply,'\n');
    if (!line) goto done;
    *line++=0;
    if (!Decimal(EventReply+4,&latest)) goto done;
    if (EventsReady && strstr(line,"CTRL-EVENT-NETWORK-NOT-FOUND")) {
        if (Send("LIST_NETWORKS") && !Closing) {
            noEnabled=WkUiNoEnabledSaved(Reply);
            if (noEnabled) ClearNotFound();
        }
        if (Closing) goto done;
    }
    if (EventsReady) {
        while (*line) {
            next=strchr(line,'\n'); if (next) *next++=0;
            p=line;
            while (*p>='0' && *p<='9') ++p;
            if (p!=line && *p==' ') {
                ++p;
                notFound=WkUiNetworkNotFound(p);
                /* A later successful join supersedes an earlier failure. */
                if (WkUiFailureCleared(p)) PutFailure(Text[T_EMPTY]);
                else if ((!notFound || !noEnabled) &&
                         WkUiFailureText(p,Family,text,sizeof(text))) {
                    renew=strstr(p,"WKWPA-RENEW-ADVISE")!=NULL;
                    if (renew) Put(C_FOOTER,text);
                    else {
                        FailureNotFound=notFound;
                        SetWindowTextA(Control(C_FAILURE),text);
                        if (NewShell && !Closing)
                            WkNewNotice(text,!IsWindowVisible(Window) || IsIconic(Window));
                    }
                }
                if (Closing) goto done;
            }
            if (!next) break;
            line=next;
        }
    }
    Sequence=latest; EventsReady=1;
    result=WKUI_DRAIN_DONE;
done:
    reading=0;
    return result;
}

static int DrainEvents(void)
{
    int result=Events();
    return Closing ? WKUI_DRAIN_SHUTDOWN : result;
}

static void WipeJoin(void)
{
    WkUiWipe(Key,sizeof(Key));
    WkUiWipe(&Network,sizeof(Network));
    WkUiWipe(Commands,sizeof(Commands));
    WkUiWipe(Reply,sizeof(Reply));
    if (!Closing) SetWindowTextA(Control(C_KEY),Text[T_EMPTY]);
}

static void Connect(void)
{
    int saved, count, i, success, wep;
    unsigned long id, ssidLength;
    unsigned char ssid[32];
    char command[64];
    HCURSOR oldCursor;
    if (!WkUiDrainAllowsCommand(DrainEvents())) return;
    if (!Choice()) { Put(C_FAILURE,ByName ? Text[T_NAME_BAD] : Text[T_EMPTY]); WipeJoin(); return; }
    if (!AdapterOk || Network.security>WKUI_SEC_WPA2) { WipeJoin(); return; }
    Put(C_FAILURE,Text[T_EMPTY]);
    saved=SavedMatch(Network.ssid,Network.ssidLength);
    if (saved>=0) {
        sprintf(command,"SELECT_NETWORK %lu",Saved[saved].id);
        success=Ok(command);
        if (Closing) return;
        if (!success) Put(C_FAILURE,Text[T_SAVE_FAILED]);
        else {
            LastJoinedWep=Network.security==WKUI_SEC_WEP;
            LastSsidLength=Network.ssidLength;
            memcpy(LastSsid,Network.ssid,LastSsidLength);
        }
        WipeJoin(); ReadSaved(); return;
    }
    GetWindowTextA(Control(C_KEY),Key,sizeof(Key));
    SetWindowTextA(Control(C_KEY),Text[T_EMPTY]);
    if (Network.security==WKUI_SEC_WEP) {
        if (!WkUiWepKey(Key,NULL)) {
            Put(C_FAILURE,Text[T_BAD_WEP]); WipeJoin(); return;
        }
        Copy(Network.wepKey,Key,sizeof(Network.wepKey));
    } else if (Network.security==WKUI_SEC_WPA || Network.security==WKUI_SEC_WPA2) {
        if (WkUiKeyKind(Key)==WKUI_KEY_BAD) {
            Put(C_FAILURE,Text[T_BAD_PSK]); WipeJoin(); return;
        }
        oldCursor=SetCursor(LoadCursorA(NULL,IDC_WAIT));
        success=WkUiPskHex(Key,Network.ssid,Network.ssidLength,Network.psk)==WKWPA_OK;
        SetCursor(oldCursor);
        if (!success) { Put(C_FAILURE,Text[T_BAD_PSK]); WipeJoin(); return; }
    }
    WkUiWipe(Key,sizeof(Key));
    success=Send("ADD_NETWORK");
    if (Closing) return;
    if (!success || !Decimal(Reply,&id)) {
        Put(C_FAILURE,Text[T_SAVE_FAILED]); WipeJoin(); return;
    }
    count=WkUiBuildNetwork(&Network,id,Commands,8);
    wep=Network.security==WKUI_SEC_WEP;
    ssidLength=Network.ssidLength;
    memcpy(ssid,Network.ssid,ssidLength);
    WkUiWipe(&Network,sizeof(Network));
    success=count>0;
    for (i=0;i<count;++i) {
        if (success) success=Ok(Commands[i]);
        if (Closing) return;
        WkUiWipe(Commands[i],sizeof(Commands[i]));
    }
    if (success) success=Ok("SAVE_CONFIG");
    if (Closing) return;
    if (success) {
        sprintf(command,"SELECT_NETWORK %lu",id);
        success=Ok(command);
        if (Closing) return;
    }
    if (!success) {
        sprintf(command,"REMOVE_NETWORK %lu",id);
        Ok(command);
        if (Closing) return;
        Ok("SAVE_CONFIG");
        if (Closing) return;
        Put(C_FAILURE,Text[T_SAVE_FAILED]);
    } else {
        LastJoinedWep=wep;
        LastSsidLength=ssidLength;
        memcpy(LastSsid,ssid,ssidLength);
    }
    WipeJoin();
    ReadSaved();
    if (!Closing) ReadStatus();
}

static void Forget(void)
{
    int index, success;
    char command[64];
    if (Closing) return;
    index=(int)SendMessageA(Control(C_SAVED),LB_GETCURSEL,0,0);
    if (index<0 || index>=SavedCount) return;
    sprintf(command,"REMOVE_NETWORK %lu",Saved[index].id);
    if (!WkUiDrainAllowsCommand(DrainEvents())) return;
    success=Ok(command);
    if (Closing) return;
    if (success) success=Ok("SAVE_CONFIG");
    if (Closing) return;
    if (!success) Put(C_FAILURE,Text[T_SAVE_FAILED]);
    ReadSaved();
}

static void Refresh(void)
{
    if (Ok("SCAN") && !Closing) SetTimer(Window,ID_SCAN,3000,NULL);
}

static void RefreshOnOpen(void)
{
    if (!Closing && ScanCount==0 && StatusState==WKUI_STATE_NOT_CONNECTED) Refresh();
}

static void Open(void)
{
    ShowWindow(Window,IsIconic(Window) ? SW_RESTORE : SW_SHOW);
    if (Closing) return;
    SetForegroundWindow(Window);
    Tick=0;
    if (!Closing && Ready && ScanCount==0) {
        ReadStatus();
        RefreshOnOpen();
    }
}

static void ToggleName(void)
{
    int show;
    if (Closing) return;
    ByName=!ByName;
    show=ByName ? SW_SHOW : SW_HIDE;
    ShowWindow(Control(C_NAME_LABEL),show);
    ShowWindow(Control(C_NAME),show);
    ShowWindow(Control(C_SECURITY),show);
    EnableWindow(Control(C_SEEN),!ByName);
    SetWindowTextA(Control(C_KEY),Text[T_EMPTY]);
    Selection();
}

static int Make(int id, const char *cls, const char *text, DWORD style,
                int x, int y, int width, int height)
{
    HWND child;
    child=CreateWindowA(cls,text,WS_CHILD|WS_VISIBLE|style,x,y,width,height,
                        Window,(HMENU)id,Instance,NULL);
    Controls[id-C_ADAPTER]=child;
    if (!child) return 0;
    SendMessageA(child,WM_SETFONT,(WPARAM)Font,TRUE);
    return 1;
}

static int CreateControls(void)
{
    int ok;
    Font=(HFONT)GetStockObject(DEFAULT_GUI_FONT);
    if (!Font) Font=(HFONT)GetStockObject(SYSTEM_FONT);
    ok=Make(C_ADAPTER,"COMBOBOX",Text[T_EMPTY],CBS_DROPDOWNLIST|WS_TABSTOP,10,8,490,160);
    ok=Make(C_ADAPTER_TEXT,"STATIC",Text[T_EMPTY],0,10,10,490,20) && ok;
    ok=Make(C_STATE,"STATIC",Text[T_EMPTY],0,10,33,490,19) && ok;
    ok=Make(C_FAILURE,"STATIC",Text[T_EMPTY],0,10,53,490,30) && ok;
    ok=Make(C_INFO,"STATIC",Text[T_EMPTY],0,10,83,490,32) && ok;
    ok=Make(C_SEEN_LABEL,"STATIC",Text[T_SEEN],0,10,116,390,18) && ok;
    ok=Make(C_REFRESH,"BUTTON",Text[T_REFRESH],WS_TABSTOP,420,112,80,23) && ok;
    ok=Make(C_SEEN,"LISTBOX",Text[T_EMPTY],WS_BORDER|WS_TABSTOP|LBS_USETABSTOPS|LBS_NOTIFY|WS_VSCROLL,10,138,490,65) && ok;
    ok=Make(C_REASON,"STATIC",Text[T_EMPTY],0,10,204,490,18) && ok;
    ok=Make(C_KEY_LABEL,"STATIC",Text[T_KEY],0,10,227,30,20) && ok;
    ok=Make(C_KEY,"EDIT",Text[T_EMPTY],WS_BORDER|WS_TABSTOP|ES_PASSWORD|ES_AUTOHSCROLL,42,224,155,23) && ok;
    ok=Make(C_AUTO,"BUTTON",Text[T_AUTO],BS_AUTOCHECKBOX|WS_TABSTOP,205,224,205,23) && ok;
    ok=Make(C_CONNECT,"BUTTON",Text[T_CONNECT],WS_TABSTOP,420,224,80,23) && ok;
    ok=Make(C_ADD,"BUTTON",Text[T_ADD],WS_TABSTOP,10,250,200,23) && ok;
    ok=Make(C_NAME_LABEL,"STATIC",Text[T_NAME],0,10,280,40,20) && ok;
    ok=Make(C_NAME,"EDIT",Text[T_EMPTY],WS_BORDER|WS_TABSTOP|ES_AUTOHSCROLL,52,277,145,23) && ok;
    ok=Make(C_SECURITY,"COMBOBOX",Text[T_EMPTY],CBS_DROPDOWNLIST|WS_TABSTOP,205,277,295,100) && ok;
    ok=Make(C_SAVED_LABEL,"STATIC",Text[T_SAVED],0,10,303,390,18) && ok;
    ok=Make(C_SAVED,"LISTBOX",Text[T_EMPTY],WS_BORDER|LBS_NOTIFY|WS_VSCROLL|WS_TABSTOP,10,322,400,45) && ok;
    ok=Make(C_FORGET,"BUTTON",Text[T_FORGET],WS_TABSTOP,420,322,80,23) && ok;
    ok=Make(C_FOOTER,"STATIC",Text[T_EMPTY],0,10,370,490,20) && ok;
    ok=Make(C_WZC,"BUTTON",WkUiWzcText(WKUI_WZC_LABEL),WS_TABSTOP,220,250,280,23) && ok;
    if (!ok) return 0;
    ShowWindow(Control(C_WZC),SW_HIDE);
    SendMessageA(Control(C_KEY),EM_LIMITTEXT,64,0);
    SendMessageA(Control(C_NAME),EM_LIMITTEXT,32,0);
    SendMessageA(Control(C_AUTO),BM_SETCHECK,BST_CHECKED,0);
    SendMessageA(Control(C_SECURITY),CB_ADDSTRING,0,(LPARAM)Text[T_OPEN_SEC]);
    SendMessageA(Control(C_SECURITY),CB_ADDSTRING,0,(LPARAM)Text[T_WEP_SEC]);
    SendMessageA(Control(C_SECURITY),CB_ADDSTRING,0,(LPARAM)Text[T_PSK_SEC]);
    SendMessageA(Control(C_SECURITY),CB_SETCURSEL,2,0);
    ShowWindow(Control(C_ADAPTER),SW_HIDE);
    ByName=1; ToggleName();
    EnableWindow(Control(C_FORGET),FALSE);
    return 1;
}

/* RunServices can start before Explorer, and the first Windows 95 shell
 * does not broadcast TaskbarCreated. Keep the timer retry, and post retries
 * on broadcasts so Shell_NotifyIconA can finish its synchronous send. */
static void TrayDelete(void)
{
    HasTray=0;
    if (!TrayMayExist) return;
    TrayMayExist=0;
    NotifyIcon(2,&Tray);
}

/* The end of a shell call made under AddingTray (an add, a retry or a
 * modify): a shutdown during the call deletes and destroys now, and a
 * TaskbarCreated during it posts the retry. Returns 1 when either ran. */
static int TrayFinish(void)
{
    AddingTray=0;
    if (Closing) {
        TrayDelete();
        if (Closing && DestroyAfterTrayAdd) {
            DestroyAfterTrayAdd=0;
            DestroyWindow(Window);
        }
        return 1;
    }
    if (TrayRestarted) {
        PostMessageA(Window,MSG_TRY_TRAY,0,0);
        return 1;
    }
    return 0;
}

static void TrayRetry(void)
{
    int added = 0, stale, modifyTried = 0;
    if (!WantTray || (HasTray && !TrayStale) || Closing || AddingTray) return;
    AddingTray=1;
    TrayRestarted=0;
    /* A SetState during the shell calls below marks it again. */
    stale=TrayStale; TrayStale=0;
    if (FindWindowA("Shell_TrayWnd",NULL) && !Closing) {
        if (!Shell) {
            Shell=LoadLibraryA("shell32.dll");
            if (Shell) {
                NotifyIcon=(WkNotifyIcon)GetProcAddress(Shell,"Shell_NotifyIconA");
                if (!NotifyIcon) WantTray=0;
            }
        }
        if (NotifyIcon && !Closing) {
            TipText(Tray.szTip,sizeof(Tray.szTip));
            /* After a failed modify the entry may still be there: modify
             * it with the newest icon and tip first, then add it. */
            if (stale && TrayMayExist) {
                modifyTried=1;
                added=NotifyIcon(1,&Tray)!=0;
            }
            if (!added && !Closing) {
                /* A SetState during the failed modify changed the state. */
                TipText(Tray.szTip,sizeof(Tray.szTip));
                /* The add carries that state; a SetState during it marks again. */
                TrayStale=0;
                added=NotifyIcon(0,&Tray)!=0;
                /* A shell finishing its start broadcasts TaskbarCreated
                 * while it still holds the entry added before (98 SE): the
                 * add of that uID fails, so modify it. */
                if (!added && !modifyTried && TrayMayExist && !Closing && !TrayRestarted) {
                    TipText(Tray.szTip,sizeof(Tray.szTip));
                    TrayStale=0;
                    added=NotifyIcon(1,&Tray)!=0;
                }
            }
        }
    }
    /* A broadcast can invalidate the retry state after the shell accepted
     * the icon. Keep the add result for shutdown even in that case. */
    if (added) TrayMayExist=1;
    if (!added && stale) TrayStale=1;
    if (!TrayFinish()) HasTray=added;
}

/* The small image of an icon of wkwpa.rc where the system has LoadImageA
 * (every system with a tray); found at run time so that no system is asked
 * for it at load and the import list stays as it is. */
typedef HANDLE (WINAPI *WkLoadImage)(HINSTANCE, LPCSTR, UINT, int, int, UINT);
static HICON TrayImage(int id)
{
    WkLoadImage load;
    HICON icon=0;
    load=(WkLoadImage)GetProcAddress(GetModuleHandleA("USER32.DLL"),"LoadImageA");
    if (load) icon=(HICON)load(Instance,MAKEINTRESOURCEA(id),IMAGE_ICON,16,16,LR_SHARED);
    if (!icon) icon=LoadIconA(Instance,MAKEINTRESOURCEA(id));
    if (!icon) icon=LoadIconA(NULL,IDI_APPLICATION);
    return icon;
}

static void TrayStart(DWORD version)
{
    int i;
    WantTray=Is9x || LOBYTE(LOWORD(version))>=4;
    if (!WantTray || Closing) return;
    memset(&Tray,0,sizeof(Tray));
    Tray.cbSize=sizeof(Tray); Tray.hWnd=Window; Tray.uID=1;
    Tray.uFlags=1|2|4; Tray.uCallbackMessage=MSG_TRAY;
    for (i=0;i<WKUI_TRAY_COUNT;++i) TrayIcons[i]=TrayImage(ICON_TRAY+i);
    Tray.hIcon=TrayIcons[TrayIcon];
    TaskbarMessage=RegisterWindowMessageA("TaskbarCreated");
    TrayRetry();
}

static int TrayMessage(HWND hwnd, UINT message)
{
    if (TaskbarMessage && message==TaskbarMessage) {
        HasTray=0;
        if (AddingTray) TrayRestarted=1;
        else if (!Closing) PostMessageA(hwnd,MSG_TRY_TRAY,0,0);
        return 1;
    }
    if (message!=MSG_TRY_TRAY) return 0;
    TrayRetry();
    return 1;
}

/* The state line, the tray's tip and the tray's icon (WKUI_TRAY_) together. */
static void SetState(const char *text, int icon)
{
    int modified;
    if (Closing) return;
    Copy(StateText,text,sizeof(StateText));
    Put(C_STATE,StateText);
    if (icon<0 || icon>=WKUI_TRAY_COUNT) icon=WKUI_TRAY_OFF;
    TrayIcon=icon;
    if (TrayIcons[icon]) Tray.hIcon=TrayIcons[icon];
    /* No shell call while another is in the shell: the next tick modifies
     * with the newest state. */
    if (!Closing && AddingTray) TrayStale=1;
    else if (!Closing && HasTray) {
        TipText(Tray.szTip,sizeof(Tray.szTip));
        /* Under the same guard as an add. A failed modify leaves the newest
         * icon and tip in Tray for the timer's retry (TrayRetry); a state
         * set during the call keeps the mark it set. */
        AddingTray=1;
        TrayRestarted=0;
        TrayStale=0;
        modified=NotifyIcon(1,&Tray)!=0;
        if (!modified) TrayStale=1;
        TrayFinish();
    }
}

static void TrayMenu(void)
{
    HMENU menu;
    POINT point;
    int run;
    menu=CreatePopupMenu();
    if (!menu) return;
    AppendMenuA(menu,MF_STRING,ID_OPEN,Text[T_OPEN]);
    /* Only 95, 98 and ME start the window, and with it the join, with Windows. */
    if (Is9x) {
        run=RunRead(NULL);
        AppendMenuA(menu,MF_STRING|(run==WKUI_RUN_ON ? MF_CHECKED : 0)|(run==WKUI_RUN_UNKNOWN ? MF_GRAYED : 0),
                    ID_RUN,Text[T_RUN]);
    }
    AppendMenuA(menu,MF_STRING,ID_EXIT,Text[Is9x ? T_EXIT_9X : T_EXIT]);
    GetCursorPos(&point);
    SetForegroundWindow(Window);
    if (!Closing) TrackPopupMenu(menu,TPM_RIGHTBUTTON,point.x,point.y,0,Window,NULL);
    if (!Closing) PostMessageA(Window,WM_NULL,0,0);
    DestroyMenu(menu);
}

static void Shutdown(void)
{
    if (Closing) return;
    Closing=1;
    KillTimer(Window,ID_TICK); KillTimer(Window,ID_SCAN);
    WipeJoin();
    /* An in-flight add handles deletion when the shell send returns. */
    if (!AddingTray) TrayDelete();
    if (Closing && Is9x) WkHostStop();
}

static void ShutdownWindow(HWND hwnd)
{
    if (Closing) return;
    Shutdown();
    /* The shell still needs the window until the add and delete unwind. */
    if (Closing) {
        if (AddingTray) DestroyAfterTrayAdd=1;
        else DestroyWindow(hwnd);
    }
}

static void SelectAdapter(void)
{
    int index, success, count, position;
    char command[48], permanent[sizeof(Adapters[0].permanent)];
    index=(int)SendMessageA(Control(C_ADAPTER),CB_GETCURSEL,0,0);
    if (index<0 || index>=64) return;
    index=ComboMap[index];
    if (index<0 || index>=AdapterCount) return;
    /* The drain can dispatch messages that refresh the adapter list. */
    Copy(permanent,Adapters[index].permanent,sizeof(permanent));
    sprintf(command,"WKWPA_SELECT %s",permanent);
    if (!WkUiDrainAllowsCommand(DrainEvents())) {
        if (!Closing) SendMessageA(Control(C_ADAPTER),CB_SETCURSEL,AdapterPosition,0);
        return;
    }
    success=Ok(command);
    if (Closing) return;
    if (success) {
        /* A nested command may have restored the old selection during the
           drain, and the adapter refresh can fail. */
        count=(int)SendMessageA(Control(C_ADAPTER),CB_GETCOUNT,0,0);
        AdapterPosition=-1;
        for (position=0;position<count && position<64;++position) {
            index=ComboMap[position];
            if (index>=0 && index<AdapterCount &&
                !strcmp(Adapters[index].permanent,permanent)) {
                AdapterPosition=position;
                break;
            }
        }
        SendMessageA(Control(C_ADAPTER),CB_SETCURSEL,AdapterPosition,0);
        ClearNotFound();
        /* Availability stays unknown until a fresh adapter list confirms a served adapter. */
        AdapterOk=0;
        if (NewShell) { WkNewAdapter(0,0); WkNewLastStale(); }
    } else {
        Put(C_FAILURE,Text[T_SAVE_FAILED]);
        SendMessageA(Control(C_ADAPTER),CB_SETCURSEL,AdapterPosition,0);
    }
    if (!Closing) ReadAdapters();
    if (!Closing) ReadSaved();
    if (!Closing) ReadScan();
    if (!Closing) ReadStatus();
}

static void
Command(WPARAM wParam);

static LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp)
{
    int visible;
    if (TrayMessage(hwnd,message)) return 0;
    switch (message) {
    case WM_CREATE:
        Window=hwnd;
        return CreateControls() ? 0 : -1;
    case MSG_INIT:
        if (Closing) return 0;
        Ready=1;
        Events();
        if (!Closing) ReadAdapters();
        if (!Closing) ReadSaved();
        if (!Closing) ReadScan();
        if (!Closing) ReadStatus();
        if (!Closing && IsWindowVisible(hwnd)) RefreshOnOpen();
        if (!Closing) SetTimer(hwnd,ID_TICK,1000,NULL);
        return 0;
    case MSG_OPEN:
        if (!Closing) Open();
        return 0;
    case WM_COMMAND:
        if (Closing) return 0;
        if (LOWORD(wp)==ID_EXIT) ShutdownWindow(hwnd);
        else Command(wp);
        return 0;
    case WM_TIMER:
        if (Closing || !Ready) return 0;
        if (wp==ID_SCAN) {
            KillTimer(hwnd,ID_SCAN);
            if (!Closing) ReadScan();
            return 0;
        }
        TrayRetry();
        if (Closing) return 0;
        visible=IsWindowVisible(hwnd) && !IsIconic(hwnd);
        if (Closing || (!visible && !HasTray)) return 0;
        ++Tick; Events();
        if (!Closing && Tick%(visible ? 2 : 5)==0) ReadStatus();
        if (!Closing && visible && Tick%10==0) {
            ReadAdapters();
            if (!Closing) ReadSaved();
            if (!Closing) ReadScan();
        }
        return 0;
    case MSG_TRAY:
        if (Closing) return 0;
        if (lp==WM_LBUTTONDBLCLK) Open();
        else if (lp==WM_RBUTTONUP) TrayMenu();
        return 0;
    case WM_CLOSE:
        if (Closing) return 0;
        if (Is9x || HasTray) ShowWindow(hwnd,SW_HIDE);
        else ShutdownWindow(hwnd);
        return 0;
    case WM_QUERYENDSESSION: return TRUE;
    case WM_ENDSESSION:
        if (wp) ShutdownWindow(hwnd);
        return 0;
    case WM_DESTROY:
        Shutdown(); PostQuitMessage(0); return 0;
    }
    return DefWindowProcA(hwnd,message,wp,lp);
}

static void Command(WPARAM wParam)
{
    int id, notice;
    id=LOWORD(wParam); notice=HIWORD(wParam);
    if (id==ID_OPEN) Open();
    else if (id==ID_RUN) { if (Is9x) ToggleRun(); }
    else if (!Ready) return;
    else if (NewShell && WkNewCommand(id,notice)) return;
    else if (id==C_CONNECT && notice==BN_CLICKED) Connect();
    else if (id==C_REFRESH && notice==BN_CLICKED) Refresh();
    else if (id==C_FORGET && notice==BN_CLICKED) Forget();
    else if (id==C_ADD && notice==BN_CLICKED) ToggleName();
    else if (id==C_WZC && notice==BN_CLICKED) StopWzc();
    else if ((id==C_SEEN && notice==LBN_SELCHANGE) ||
             (id==C_SECURITY && notice==CBN_SELCHANGE) ||
             (id==C_NAME && notice==EN_CHANGE)) Selection();
    else if (id==C_SAVED && notice==LBN_SELCHANGE)
        EnableWindow(Control(C_FORGET),SendMessageA(Control(C_SAVED),LB_GETCURSEL,0,0)!=LB_ERR);
    else if (id==C_ADAPTER && notice==CBN_SELCHANGE) SelectAdapter();
}

/* The new-shell window's class procedure (record 0126, section 3.1): what
 * today's window handles goes to WindowProc as there, the rest to the
 * dialog manager. */
static LRESULT CALLBACK NewWindowProc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp)
{
    switch (message) {
    case WM_CREATE:
        Window=hwnd;
        break;
    case MSG_INIT: case MSG_OPEN: case MSG_TRAY: case MSG_TRY_TRAY: case WM_COMMAND:
    case WM_TIMER: case WM_CLOSE: case WM_QUERYENDSESSION: case WM_ENDSESSION:
        return WindowProc(hwnd,message,wp,lp);
    case WM_DESTROY:
        WindowProc(hwnd,message,wp,lp);
        break;
    default:
        if (TaskbarMessage && message==TaskbarMessage) return WindowProc(hwnd,message,wp,lp);
    }
    return DefDlgProcA(hwnd,message,wp,lp);
}

static int DialogSend(const char *command)
{
    return !strcmp(command,"LIST_NETWORKS") ? ReadSavedReply() : Send(command);
}

static const WkDlgIo AppIo = { DialogSend, Ok, Reply, DrainEvents, PutFailure };

void WkAppRefresh(void)
{
    if (Closing) return;
    ReadStatus();
    if (!Closing) ReadScan();
}

/* The shell 5 layout of NOTIFYICONDATAA (488 bytes), for a balloon only;
 * the tray's own data keeps the shell 4.0 layout (record 0126, section 6.3). */
typedef struct WkBalloonData {
    DWORD cbSize;
    HWND hWnd;
    UINT uID, uFlags, uCallbackMessage;
    HICON hIcon;
    char szTip[128];
    DWORD dwState, dwStateMask;
    char szInfo[256];
    UINT uTimeout;
    char szInfoTitle[64];
    DWORD dwInfoFlags;
} WkBalloonData;
typedef struct WkShellVersion {
    DWORD cbSize, dwMajorVersion, dwMinorVersion, dwBuildNumber, dwPlatformID;
} WkShellVersion;
typedef HRESULT (CALLBACK *WkGetVersion)(WkShellVersion *);
static int Balloons = -1;   /* not asked yet */

void WkAppBalloon(const char *text)
{
    WkBalloonData data;
    WkShellVersion version;
    WkGetVersion getVersion;
    if (Closing || !HasTray || AddingTray || !NotifyIcon || !Shell) return;
    if (Balloons<0) {
        Balloons=0;
        getVersion=(WkGetVersion)GetProcAddress(Shell,"DllGetVersion");
        memset(&version,0,sizeof(version));
        version.cbSize=sizeof(version);
        if (getVersion && getVersion(&version)>=0 && version.dwMajorVersion>=5) Balloons=1;
    }
    if (!Balloons) return;
    memset(&data,0,sizeof(data));
    data.cbSize=sizeof(data); data.hWnd=Window; data.uID=1;
    data.uFlags=0x10;          /* NIF_INFO */
    Copy(data.szInfo,text,sizeof(data.szInfo));
    Copy(data.szInfoTitle,WkNetText(WKNET_W_BALLOON_TITLE),sizeof(data.szInfoTitle));
    data.uTimeout=10000;
    data.dwInfoFlags=1;        /* NIIF_INFO */
    /* Under the tray's guard; a failed balloon is not retried. */
    AddingTray=1;
    TrayRestarted=0;
    NotifyIcon(1,(WkTrayData *)&data);
    TrayFinish();
}

int PASCAL WinMain(HINSTANCE instance, HINSTANCE previous, LPSTR tail, int show)
{
    WNDCLASSA wc;
    MSG msg;
    HANDLE mutex;
    HWND first;
    DWORD version, error;
    RECT rect;
    int result, background, attempt;
    (void)previous;
    Instance=instance;
    mutex=CreateMutexA(NULL,FALSE,MUTEX_NAME);
    error=GetLastError();
    if (!mutex) return 1;
    if (error==ERROR_ALREADY_EXISTS) {
        /* Keep the open request across the first process's window setup. */
        first=NULL;
        for (attempt=0;attempt<30 && !first;++attempt) {
            first=FindWindowA(CLASS_NAME,NULL);
            if (!first) Sleep(100);
        }
        if (first) {
            /* The launching process can activate the tray copy on 98 and Me. */
            ShowWindow(first,IsIconic(first) ? SW_RESTORE : SW_SHOW);
            SetForegroundWindow(first);
            PostMessageA(first,MSG_OPEN,0,0);
        }
        CloseHandle(mutex);
        return 0;
    }
    version=GetVersion(); Is9x=(version&0x80000000UL)!=0;
    Family=Is9x ? ((LOBYTE(LOWORD(version))==4 && HIBYTE(LOWORD(version))==0) ?
                   WKUI_FAMILY_95 : WKUI_FAMILY_98ME) :
                  (LOBYTE(LOWORD(version))>=5 ? WKUI_FAMILY_2000 : WKUI_FAMILY_NT);
    /* NT 5.1 and later (the XP family) and NT before 4.0 keep today's window. */
    NewShell=Is9x || LOBYTE(LOWORD(version))==4 ||
             (LOBYTE(LOWORD(version))==5 && HIBYTE(LOWORD(version))==0);
    memset(&wc,0,sizeof(wc));
    wc.lpfnWndProc=NewShell ? NewWindowProc : WindowProc; wc.hInstance=instance;
    if (NewShell) wc.cbWndExtra=DLGWINDOWEXTRA;
    wc.hIcon=LoadIconA(instance,MAKEINTRESOURCEA(ICON_PROGRAM));
    if (!wc.hIcon) wc.hIcon=LoadIconA(NULL,IDI_APPLICATION);
    wc.hCursor=LoadCursorA(NULL,IDC_ARROW);
    wc.hbrBackground=(HBRUSH)(COLOR_BTNFACE+1); wc.lpszClassName=CLASS_NAME;
    if (!RegisterClassA(&wc)) {
        if (Is9x) WkHostStop();
        CloseHandle(mutex); return 1;
    }
    if (NewShell) Window=WkNewCreate(instance,&AppIo);
    else {
        rect.left=rect.top=0; rect.right=510; rect.bottom=395;
        AdjustWindowRect(&rect,WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX,FALSE);
        Window=CreateWindowA(CLASS_NAME,Text[T_TITLE],
                             WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX,
                             CW_USEDEFAULT,CW_USEDEFAULT,rect.right-rect.left,
                             rect.bottom-rect.top,NULL,NULL,instance,NULL);
    }
    if (!Window) {
        if (Is9x) WkHostStop();
        CloseHandle(mutex); return 1;
    }
    SetWindowTextA(Window,WK_KIT_CAPTION("RDC Wireless Networks"));
    /* Publish the window before starting the host, so another launch can
     * queue its open request even while the host is still starting. */
    HostResult=Is9x ? WkHostStart() : WKWPA_OK;
    TrayStart(version);
    background=0;
    if (tail) {
        while (*tail==' ') ++tail;
        background=!strnicmp(tail,"/background",11) && (!tail[11] || tail[11]==' ');
    }
    if (!Closing && (!background || !WantTray)) {
        ShowWindow(Window,show);
        if (!Closing) UpdateWindow(Window);
    }
    if (!Closing) PostMessageA(Window,MSG_INIT,0,0);
    while ((result=GetMessageA(&msg,NULL,0,0))>0) {
        if (Closing) continue;
        if (!IsDialogMessageA(Window,&msg)) {
            TranslateMessage(&msg); DispatchMessageA(&msg);
        }
    }
    Shutdown();
    if (NewShell) WkNewEnd();
    if (Shell) FreeLibrary(Shell);
    CloseHandle(mutex);
    return result<0 ? 1 : 0;
}
