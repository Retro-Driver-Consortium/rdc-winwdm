/* Run A:\\PMCHECK.EXE /cycle in a disposable NT Program Manager guest.
 * The test selects each release level through Setup, checks the installed image and
 * executes the PCI diagnostic. The last target remains installed for reboot. */
#include <windows.h>
#include "wkrt.h"
#include <string.h>
#include "wdm_target.h"

#define BOX_APPROXIMATE 116
#define BOX_WDM 130

typedef struct { const char *version, *file, *caption; } TARGET;
static const TARGET targets[] = {
    { "1.00", "W100", "WDM 1.00 (Windows 98)" },
    { "1.05", "W105", "WDM 1.05 (Windows Me)" },
    { "1.10", "W110", "WDM 1.10 (Windows 2000) (default)" },
    { "1.20", "W120", "WDM 1.20 (Windows XP) - approximate" }
};
#define TARGET_COUNT (sizeof(targets)/sizeof(targets[0]))
static char kit[MAX_PATH];
static FILE *logFile;

/* The QA build records the exact string passed to DrawText by Info. */
static int checkInfo(const char *version)
{
    static const char path[]="C:\\WDMQA\\INFO.TXT";
    char expected[72], actual[72];
    STARTUPINFOA startup;
    PROCESS_INFORMATION child;
    DWORD code=1;
    BOOL matched=FALSE;
    FILE *report;
    DeleteFileA(path);
    memset(&startup,0,sizeof(startup));
    startup.cb=sizeof(startup);
    if (!CreateProcessA("A:\\QAINFO.EXE",NULL,NULL,NULL,FALSE,0,NULL,NULL,&startup,&child)) return 0;
    if (WaitForSingleObject(child.hProcess,30000UL)!=WAIT_OBJECT_0) {
        TerminateProcess(child.hProcess,1);
    } else if (GetExitCodeProcess(child.hProcess,&code) && !code) {
        report=fopen(path,"rb");
        if (report) {
            size_t bytes=fread(actual,1,sizeof(actual)-1,report);
            actual[bytes]=0;
            sprintf(expected,"Active WDM target %s",version);
            matched=!strcmp(actual,expected);
            fprintf(logFile,"Info painted: %s\n",actual);
            fclose(report);
        }
    }
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
    return matched;
}

static HWND waitForButton(const char *className, const char *title, const char *caption)
{
    DWORD start=GetTickCount();
    HWND window, button;
    char text[32];
    do {
        window=FindWindowA(className,NULL);
        button=window && GetWindowTextA(window,text,sizeof(text)) && !strncmp(text,title,strlen(title))
               ? GetDlgItem(window,111) : NULL;
        if (button && GetWindowTextA(button,text,sizeof(text)) && !lstrcmpA(text,caption))
            return window;
        Sleep(100);
    } while (GetTickCount()-start<30000UL);
    return NULL;
}

static int runDiagnostic(const char *version, const char *reportName)
{
    char command[96];
    STARTUPINFOA startup;
    PROCESS_INFORMATION child;
    DWORD code=1;
    memset(&startup,0,sizeof(startup));
    startup.cb=sizeof(startup);
    sprintf(command,"C:\\WDMQA\\KITCHK.EXE /pci=%s",version);
    if (!CreateProcessA(NULL,command,NULL,NULL,FALSE,0,NULL,NULL,&startup,&child)) return 0;
    if (WaitForSingleObject(child.hProcess,30000UL)==WAIT_OBJECT_0)
        GetExitCodeProcess(child.hProcess,&code);
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
    return !code && CopyFileA("C:\\WDMQA\\KITCHK.TXT",reportName,FALSE);
}

static int sameDriver(const char *stem)
{
    char source[40], target[MAX_PATH], a[1024], b[1024];
    FILE *in, *installed;
    size_t left, right;
    int equal=0;
    sprintf(source,"A:\\NT3\\%s.SYS",stem);
    sprintf(target,"%s\\WINWDM.SYS",kit);
    in=fopen(source,"rb");
    installed=fopen(target,"rb");
    if (in && installed) {
        do {
            left=fread(a,1,sizeof(a),in);
            right=fread(b,1,sizeof(b),installed);
            if (left!=right || memcmp(a,b,left)) break;
            if (left<sizeof(a)) equal=!ferror(in) && !ferror(installed);
        } while (left==sizeof(a));
    }
    if (in) fclose(in);
    if (installed) fclose(installed);
    return equal;
}

static int removeThroughWizard(void)
{
    char exe[MAX_PATH+4];
    HWND window;
    STARTUPINFOA startup;
    PROCESS_INFORMATION process;
    memset(&startup,0,sizeof(startup));
    startup.cb=sizeof(startup);
    sprintf(exe,"%s\\UNINST.EXE",kit);
    if (!CreateProcessA(exe,NULL,NULL,NULL,FALSE,0,NULL,NULL,&startup,&process)) return 0;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    window=waitForButton("Remove WINWDM","Remove RDC WinWDM","&Remove");
    if (!window) return 0;
    PostMessageA(window,WM_COMMAND,111,0);
    window=waitForButton("Remove WINWDM","Remove RDC WinWDM","&Finish");
    if (!window) return 0;
    SendMessageA(window,WM_COMMAND,111,0);
    return 1;
}

static int installAndTest(unsigned choice)
{
    HWND window,box;
    unsigned n;
    BOOL approximate=choice==WK_INDEX_120;
    char name[40],actual[64];
    if (WinExec("A:\\NT3\\SETUP.EXE",SW_SHOW)<=31) return 0;
    window=waitForButton("WINWDM Setup","RDC WinWDM Setup","&Next >");
    if (!window) return 0;
    SendMessageA(window,WM_COMMAND,111,0);
    window=waitForButton("WINWDM Setup","RDC WinWDM Setup","&Next >");
    if (!window) return 0;
    box=GetDlgItem(window,BOX_APPROXIMATE);
    if (!box || !IsWindowVisible(box) || SendMessageA(box,BM_GETCHECK,0,0)!=BST_UNCHECKED)
        return 0;
    if (approximate) SendMessageA(box,BM_SETCHECK,BST_CHECKED,0);
    SendMessageA(window,WM_COMMAND,111,0);
    window=waitForButton("WINWDM Setup","RDC WinWDM Setup","&Install");
    if (!window || GetDlgItem(window,BOX_WDM+TARGET_COUNT)) return 0;
    for (n=0;n<TARGET_COUNT;++n) {
        box=GetDlgItem(window,BOX_WDM+n);
        if (!box || !IsWindowVisible(box) ||
            !GetWindowTextA(box,actual,sizeof(actual)) || lstrcmpA(actual,targets[n].caption) ||
            SendMessageA(box,BM_GETCHECK,0,0)!=(n==WK_INDEX_110 ? BST_CHECKED : BST_UNCHECKED) ||
            !!IsWindowEnabled(box)!=(n!=WK_INDEX_120 || approximate)) return 0;
    }
    box=GetDlgItem(window,BOX_WDM+choice);
    SendMessageA(window,WM_COMMAND,MAKEWPARAM(BOX_WDM+choice,BN_CLICKED),(LPARAM)box);
    if (SendMessageA(box,BM_GETCHECK,0,0)!=BST_CHECKED) return 0;
    fprintf(logFile,"WDM %s selected in Setup\n",targets[choice].version);
    fflush(logFile);
    PostMessageA(window,WM_COMMAND,111,0);
    window=waitForButton("WINWDM Setup","RDC WinWDM Setup","&Finish");
    if (!window || !sameDriver(targets[choice].file)) return 0;
    SendMessageA(window,WM_COMMAND,111,0);
    sprintf(name,"C:\\WDMQA\\SEL%u.TXT",choice);
    return runDiagnostic(targets[choice].version,name);
}

/* The NDIS build has a components page before the target page. A second
 * source folder omits WKNDIS.SYS to exercise the copy rollback. */
static HWND openNdisSetup(const char *exe, BOOL select)
{
    HWND window, box;
    if (WinExec(exe,SW_SHOW)<=31) return NULL;
    window=waitForButton("WINWDM Setup","RDC WinWDM Setup","&Next >");
    if (!window) return NULL;
    SendMessageA(window,WM_COMMAND,111,0);
    box=GetDlgItem(window,115);
    if (!box || !IsWindowVisible(box) || SendMessageA(box,BM_GETCHECK,0,0)!=BST_UNCHECKED)
        return NULL;
    if (select) SendMessageA(box,BM_SETCHECK,BST_CHECKED,0);
    SendMessageA(window,WM_COMMAND,111,0);
    return waitForButton("WINWDM Setup","RDC WinWDM Setup","&Install");
}

static int dismissInstallMessage(HWND setup)
{
    DWORD start=GetTickCount();
    do {
        HWND dialog=FindWindowA("#32770","RDC WinWDM");
        if (dialog && GetWindow(dialog,GW_OWNER)==setup) {
            PostMessageA(dialog,WM_COMMAND,IDOK,0);
            return 1;
        }
        Sleep(100);
    } while (GetTickCount()-start<30000UL);
    return 0;
}

static int kitFile(const char *leaf, BOOL present)
{
    char path[MAX_PATH];
    sprintf(path,"%s\\%s",kit,leaf);
    return (GetFileAttributesA(path)!=(DWORD)-1)==present;
}

static int checkNdis(BOOL present)
{
    char host[MAX_PATH];
    if (!GetSystemDirectoryA(host,sizeof(host)-25)) return 0;
    strcat(host,"\\drivers\\WKNDIS.SYS");
    return (GetFileAttributesA(host)!=(DWORD)-1)==present &&
        kitFile("NDIS\\OEMSETUP.INF",present) && kitFile("NDIS\\WKNDIS3.SYS",present) &&
        kitFile("NDIS\\WKNDIS31.SYS",present);
}

static int ndisCycle(void)
{
    int i;
    for (i=0;i<3;++i) {
        HWND setup=openNdisSetup(i==2 ? "A:\\FAIL\\SETUP.EXE" : "A:\\NT3\\SETUP.EXE",i!=0);
        if (!setup) return 0;
        PostMessageA(setup,WM_COMMAND,111,0);
        if (i && !dismissInstallMessage(setup)) return 0;
        if (i==2) {
            PostMessageA(setup,WM_CLOSE,0,0);
            if (!kitFile("WINWDM.SYS",FALSE) || !checkNdis(FALSE)) return 0;
            fputs("PASS forced NDIS copy failure rolled back the NT3 wizard\n",logFile);
        } else {
            setup=waitForButton("WINWDM Setup","RDC WinWDM Setup","&Finish");
            if (!setup || !kitFile("WINWDM.SYS",TRUE) || !checkNdis(i!=0)) return 0;
            SendMessageA(setup,WM_COMMAND,111,0);
            if (!removeThroughWizard() || !kitFile("WINWDM.SYS",FALSE) || !checkNdis(FALSE)) return 0;
            fprintf(logFile,"PASS NDIS %s files and cleanup\n",i ? "on" : "off by default");
        }
    }
    return 1;
}

int PASCAL WinMain(HINSTANCE app,HINSTANCE previous,LPSTR args,int show)
{
    char marker[MAX_PATH];
    unsigned i;
    int ok=1,info=!lstrcmpiA(args,"/infocycle"),ndis=!lstrcmpiA(args,"/ndis-cycle");
    DWORD length=GetWindowsDirectoryA(kit,sizeof(kit));
    (void)app;(void)previous;(void)show;
    if (!length || length>sizeof(kit)-26) return 2;
    strcat(kit,"\\WINWDM");
    if (!lstrcmpiA(args,"/remove")) return removeThroughWizard() ? 0 : 1;
    if (!info && !ndis && lstrcmpiA(args,"/cycle")) return 2;
    sprintf(marker,"%s\\KIT.ID",kit);
    if (GetFileAttributesA(marker)!=(DWORD)-1) return 2;
    CreateDirectoryA("C:\\WDMQA",NULL);
    if (ndis) {
        logFile=fopen("C:\\WDMQA\\NDISQA.TXT","w");
        if (!logFile) return 2;
        ok=ndisCycle();
        fprintf(logFile,"NDIS wizard cycle %s\n",ok ? "PASS" : "FAIL");
        fclose(logFile);
        return ok ? 0 : 1;
    }
    if (!CopyFileA("A:\\KITCHK.EXE","C:\\WDMQA\\KITCHK.EXE",FALSE)) return 2;
    logFile=fopen("C:\\WDMQA\\TARGETS.TXT","w");
    if (!logFile) return 2;
    for (i=0;ok && i<TARGET_COUNT;++i) {
        ok=installAndTest(i);
        if (ok && info) ok=checkInfo(targets[i].version);
        if (ok) {
            fputs("Installed kernel matches the selected image. Live PCI diagnostic passed.\n",logFile);
            if (i+1<TARGET_COUNT) ok=removeThroughWizard();
        }
        fflush(logFile);
    }
    fprintf(logFile,"Target selection cycle %s\n",ok ? "PASS" : "FAIL");
    fclose(logFile);
    return ok ? 0 : 1;
}
