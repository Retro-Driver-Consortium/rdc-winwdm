/* install_rollback_test.c - the wizards' failure paths, run on the host.
 * install.c is compiled here against install_host/shim.h, over a fake disk,
 * so that a failure can be injected at each step: a copy, the marker, the
 * driver registration, the Program Manager group and the optional NDIS
 * component. Each case checks that the rollback removes only the files and
 * folders this run made, and never names the NDIS folder when the run did
 * not reach it or the component was unticked.
 *
 * WK_INSTALL_TEST_WIN32 selects install.c's Win32 branch, as build_gui.py's
 * wcc386 target compiles it; without it the Win16 branch is compiled, as
 * wcc does. The plain builds of both and the WK_NDIS build of the Win32
 * branch, the only one that offers the component (question 298), are each
 * built and run. With the component, the host WKNDIS.SYS goes to the
 * system's DRIVERS folder, never over a file already there, and is removed
 * by the rollback and the uninstaller only when this kit placed it
 * (questions 294 and 295).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "install_host/shim.h"

#ifdef WK_INSTALL_TEST_WIN32
#ifndef _WIN32
#define _WIN32
#endif
#endif

#ifdef _WIN32
static unsigned savedWdm, savedNdis;
static BOOL failSaveLevels;

BOOL WkSaveLevels(unsigned wdm, unsigned ndis)
{
    if (failSaveLevels) return FALSE;
    savedWdm=wdm; savedNdis=ndis;
    return TRUE;
}
BOOL WkClearPendingLevels(void)
{
    savedWdm=savedNdis=0;
    return TRUE;
}
#endif
#ifdef WK_INSTALL_MAINT_TEST
#define WK_SETUP
#define WK_KIT_VERSION 1.1
#define KEY_QUERY_VALUE 1UL
#define KEY_SET_VALUE 2UL
#define REG_DWORD 4UL
#define TEST_PENDING_LEVELS ((HKEY)5)
#define TEST_HOST_LEVELS ((HKEY)6)
typedef DWORD REGSAM;
static BOOL adapterInstalled, hostExists, failWirelessGroup;
static const char *hostServiceMark;
static DWORD pendingApproximate, hostWdm, hostNdis, hostApproximate;
static int levelChanges, hostAccesses;

LONG RegQueryValueExA(HKEY h,const char *name,DWORD *reserved,DWORD *type,BYTE *data,DWORD *size);
#include "install_maintenance_levels.h"

BOOL WkWirelessGroup(HWND w,const char *dir,BOOL install)
{
    (void)w; (void)dir; (void)install;
    return !failWirelessGroup;
}
#endif
#include "../gui/install.c"

/* The one C library function this harness prints with; stdio.h is left out
 * because FILE here is the run time's type. */
extern int printf(const char *format, ...);

#define KITDIR "C:\\WINDOWS\\WINWDM"
#define NDISDIR KITDIR "\\NDIS"
#define HOSTFILE "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\WKNDIS.SYS"
#ifdef _WIN32
#define KERNEL_NAME "WINWDM.SYS"
#else
#define KERNEL_NAME "WINWDM.386"
#endif

#define FS_FILES 24
#define FS_DIRS 8
#define FS_LOG 24
#define FS_STREAMS 4

typedef struct {
    char path[PATH_CAP];
    char data[1024];
    size_t size;
} FsFile;
typedef struct {
    char path[PATH_CAP];
} FsPath;

struct WkFile {
    int used;
    int writing;
    char path[PATH_CAP];
    size_t pos;
    int bad;
};
static struct WkFile streams[FS_STREAMS];

static FsFile fsFiles[FS_FILES];
static int fsFileCount;
static FsPath fsDirs[FS_DIRS];
static int fsDirCount;

static FsPath removed[FS_LOG];
static int removedCount;
static FsPath goneDirs[FS_LOG];
static int goneCount;
#ifdef WK_INSTALL_TRACE
static BOOL recoveredGroup;
#endif
static FsPath messages[FS_LOG];
static int messageCount;

static BOOL failGroup, failService;
static int optionSaved, optionFail, optionDeleteFail;
#ifdef _WIN32
#define TEST_ARP_KEY "SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit"
#define TEST_ARP_HANDLE ((HKEY)3)
static DWORD osVersion;
static const char *windowsDir;
static int arpExists, arpHandleOpen, arpCreates, arpWrites, arpDeletes;
static int arpCreateFails, arpFailWrite, arpDeleteFails;
static char arpDisplay[PATH_CAP], arpCommand[PATH_CAP];
#endif
BOOL WkApproximateChoice(BOOL install)
{
    if (optionFail || (!install && optionDeleteFail)) return FALSE;
    optionSaved=install; return TRUE;
}
static char failWriteName[PATH_CAP];
static char shortWriteName[PATH_CAP];   /* opened, then its write falls short */
static char failMkdirName[PATH_CAP];
static char failRemoveName[PATH_CAP];
static char failMoveName[PATH_CAP];
/* A file that appears when another is opened for writing: a host placed by
 * someone else between Setup's check and its move. */
static char appearWhen[PATH_CAP];
static char appearFile[PATH_CAP];
static int driverCalls, groupCalls;
static int failures;
/* The group items WkGroup's mock was asked for: INFO and Uninstall always,
 * the Wireless networks window only with the WPA component, and the whole
 * group's deletion on removal. */
#define GROUP_ITEMS 8
static char groupItems[GROUP_ITEMS][PATH_CAP];
static int groupItemCount;
#ifdef WK_WPA
/* The WPA component's helpers (execWait and regDeleteTree) over models: the
 * subprocess is a recorded command answering execFail, or execFailUnreg for
 * an unreg alone, and the registry is a Supplicant key tree (regPresent)
 * that a reg that ran to the end makes and regDeleteTree walks and deletes.
 * A case that needs a previous install's saved networks sets regPresent
 * itself, before the run. */
static int execFail, execFailUnreg, execCalls;
static char execCommand[PATH_CAP];
static int regPresent, regDeleteCalls, regDeleteFails;
#endif

static int foldChar(int c)
{
    return (c>='A' && c<='Z') ? c+32 : c;
}

static int samePath(const char *a,const char *b)
{
    while (*a && foldChar((unsigned char)*a)==foldChar((unsigned char)*b)) { ++a; ++b; }
    return *a==*b;
}

static void logPath(char *dst,const char *src)
{
    size_t i;
    for (i=0;i<PATH_CAP-1 && src[i];++i) dst[i]=src[i];
    dst[i]=0;
}

static int startsWithFold(const char *text,const char *prefix)
{
    while (*prefix) {
        if (foldChar((unsigned char)*text)!=foldChar((unsigned char)*prefix)) return 0;
        ++text; ++prefix;
    }
    return 1;
}

/* Whether a group item was asked for in this run. */
static int groupAsked(const char *item)
{
    int i;
    for (i=0;i<groupItemCount;++i) if (samePath(groupItems[i],item)) return 1;
    return 0;
}

#ifdef WK_NDIS
/* Whether any path this run removed or named as a folder lies in NDIS, or
 * is the host in the system's DRIVERS folder. */
static int touchedNdis(void)
{
    int i;
    for (i=0;i<goneCount;++i) if (startsWithFold(goneDirs[i].path,NDISDIR)) return 1;
    for (i=0;i<removedCount;++i) if (startsWithFold(removed[i].path,NDISDIR)) return 1;
    for (i=0;i<removedCount;++i) if (samePath(removed[i].path,HOSTFILE)) return 1;
    return 0;
}

/* Whether the host was removed by this run. */
static int removedHost(void)
{
    int i;
    for (i=0;i<removedCount;++i) if (samePath(removed[i].path,HOSTFILE)) return 1;
    return 0;
}
#endif

static void check(int ok,const char *what)
{
    if (!ok) { ++failures; printf("  FAIL: %s\n",what); }
}

static FsFile *findFile(const char *path)
{
    int i;
    for (i=0;i<fsFileCount;++i) if (samePath(fsFiles[i].path,path)) return &fsFiles[i];
    return 0;
}

static int findDir(const char *path)
{
    int i;
    for (i=0;i<fsDirCount;++i) if (samePath(fsDirs[i].path,path)) return 1;
    return 0;
}

static FsFile *createFile(const char *path)
{
    FsFile *file=findFile(path);
    if (file) { file->size=0; return file; }
    if (fsFileCount>=FS_FILES) return 0;
    file=&fsFiles[fsFileCount++];
    logPath(file->path,path);
    file->size=0;
    return file;
}

static void seedFile(const char *path)
{
    FsFile *file=createFile(path);
    if (file) { strcpy(file->data,"source file"); file->size=11; }
}

static void reset(void)
{
    int i;
    fsFileCount=0; fsDirCount=0;
    removedCount=0; goneCount=0; messageCount=0;
    failGroup=FALSE; failService=FALSE;
#ifdef WK_INSTALL_TRACE
    recoveredGroup=FALSE;
#endif
#ifdef WK_INSTALL_MAINT_TEST
    adapterInstalled=FALSE;
    levelChanges=hostAccesses=0;
    hostExists=failWirelessGroup=FALSE;
    hostServiceMark=NULL;
    pendingApproximate=hostWdm=hostNdis=hostApproximate=0;
#endif
#ifdef _WIN32
    osVersion=0x3303UL;
    windowsDir="C:\\WINDOWS";
    arpExists=0; arpHandleOpen=0; arpCreates=0; arpWrites=0; arpDeletes=0;
    arpCreateFails=0; arpFailWrite=0; arpDeleteFails=0;
    arpDisplay[0]=0; arpCommand[0]=0;
#endif
    failWriteName[0]=0; failMkdirName[0]=0; shortWriteName[0]=0;
    failRemoveName[0]=0; failMoveName[0]=0;
    appearWhen[0]=0; appearFile[0]=0;
    driverCalls=0; groupCalls=0; groupItemCount=0;
    for (i=0;i<FS_STREAMS;++i) streams[i].used=0;
    seedFile("C:\\KIT\\SETUP.EXE");
    seedFile("C:\\KIT\\WINWDM.SYS");
    seedFile("C:\\KIT\\WINWDM.386");
    seedFile("C:\\KIT\\INFO.EXE");
    seedFile("C:\\KIT\\UNINST.EXE");
    seedFile("C:\\KIT\\WKNDIS.SYS");
    seedFile("C:\\KIT\\WKNDIS3.SYS");
    seedFile("C:\\KIT\\WKNDIS31.SYS");
    seedFile("C:\\KIT\\OEMSETUP.INF");
    seedFile("C:\\KIT\\WKWPA.EXE");
    seedFile("C:\\KIT\\WKWPASVC.EXE");
#ifdef WK_WPA
    execFail=0; execFailUnreg=0; execCalls=0; execCommand[0]=0;
    regPresent=0; regDeleteCalls=0; regDeleteFails=0;
#endif
}

/* The run time's streams, on the fake disk. */
static struct WkFile *newStream(void)
{
    int i;
    for (i=0;i<FS_STREAMS;++i) if (!streams[i].used) { streams[i].used=1; return &streams[i]; }
    return 0;
}

FILE *fopen(const char *path,const char *mode)
{
    struct WkFile *s;
    if (mode[0]=='r') {
        if (!findFile(path)) return 0;
    } else {
        if (failWriteName[0] && samePath(path,failWriteName)) return 0;
        if (appearWhen[0] && samePath(path,appearWhen)) seedFile(appearFile);
        if (!createFile(path)) return 0;
    }
    s=newStream();
    if (!s) return 0;
    logPath(s->path,path);
    s->writing=mode[0]!='r';
    s->pos=0;
    s->bad=0;
    return s;
}

int fclose(FILE *s)
{
    if (s) s->used=0;
    return 0;
}

size_t fread(void *data,size_t size,size_t count,FILE *s)
{
    FsFile *file;
    size_t want, avail, n;
    if (!s || s->writing || !size) return 0;
    file=findFile(s->path);
    if (!file) return 0;
    want=size*count;
    avail=file->size-s->pos;
    n=want<avail ? want : avail;
    memcpy(data,file->data+s->pos,n);
    s->pos+=n;
    return n/size;
}

size_t fwrite(const void *data,size_t size,size_t count,FILE *s)
{
    FsFile *file;
    size_t want;
    if (!s || !s->writing || !size) return 0;
    file=findFile(s->path);
    if (!file) { s->bad=1; return 0; }
    if (shortWriteName[0] && samePath(s->path,shortWriteName)) { s->bad=1; return 0; }
    want=size*count;
    if (file->size+want>sizeof(file->data)) { s->bad=1; return 0; }
    memcpy(file->data+file->size,data,want);
    file->size+=want;
    return count;
}

int ferror(FILE *s)
{
    return s ? s->bad : 0;
}

int remove(const char *path)
{
    int i;
    if (failRemoveName[0] && samePath(path,failRemoveName) && findFile(path)) return -1;
    for (i=0;i<fsFileCount;++i) {
        if (samePath(fsFiles[i].path,path)) {
            if (removedCount<FS_LOG) logPath(removed[removedCount++].path,path);
            fsFiles[i]=fsFiles[--fsFileCount];
            return 0;
        }
    }
    return -1;
}

int access(const char *path,int mode)
{
    (void)mode;
    return findFile(path) ? 0 : -1;
}

int mkdir(const char *path)
{
    if (failMkdirName[0] && samePath(path,failMkdirName)) return -1;
    if (findDir(path)) return -1;
    if (fsDirCount>=FS_DIRS) return -1;
    logPath(fsDirs[fsDirCount++].path,path);
    return 0;
}

int rmdir(const char *path)
{
    int i, found=-1;
    char prefix[PATH_CAP+2];
    if (goneCount<FS_LOG) logPath(goneDirs[goneCount++].path,path);
    for (i=0;i<fsDirCount;++i) if (samePath(fsDirs[i].path,path)) { found=i; break; }
    if (found<0) return -1;
    logPath(prefix,path);
    strcat(prefix,"\\");
    for (i=0;i<fsFileCount;++i) if (startsWithFold(fsFiles[i].path,prefix)) return -1;
    fsDirs[found]=fsDirs[--fsDirCount];
    return 0;
}

int chdir(const char *path)
{
    (void)path;
    return 0;
}

unsigned _dos_getfileattr(const char *path,unsigned *attrib)
{
    if (findDir(path)) { *attrib=_A_SUBDIR; return 0; }
    if (findFile(path)) { *attrib=_A_NORMAL; return 0; }
    return 2;
}

unsigned _dos_findfirst(const char *pattern,unsigned attrib,struct find_t *item)
{
    char dir[PATH_CAP];
    const char *slash;
    (void)attrib; (void)item;
    slash=strrchr(pattern,'\\');
    if (!slash) return 2;
    logPath(dir,pattern);
    dir[slash-pattern]=0;
    return findDir(dir) ? 18 : 2;
}

unsigned _dos_findnext(struct find_t *item)
{
    (void)item;
    return 18;
}

unsigned _dos_findclose(struct find_t *item)
{
    (void)item;
    return 0;
}

/* The Windows names, on the fake disk. */
UINT GetWindowsDirectory(char *dir,UINT cap)
{
#ifdef _WIN32
    if (strlen(windowsDir)>=cap) return 0;
    strcpy(dir,windowsDir);
    return (UINT)strlen(dir);
#else
    if (cap<10) return 0;
    strcpy(dir,"C:\\WINDOWS");
    return 10;
#endif
}

#ifdef _WIN32
DWORD GetVersion(void)
{
    return osVersion;
}

LONG RegCreateKeyA(HKEY root,const char *key,HKEY *out)
{
    check(root==HKEY_LOCAL_MACHINE && samePath(key,TEST_ARP_KEY),"create the machine's WdmKit uninstall key");
    ++arpCreates;
    if (arpCreateFails) return ERROR_ACCESS_DENIED;
    arpExists=1; arpHandleOpen=1;
    *out=TEST_ARP_HANDLE;
    return ERROR_SUCCESS;
}

LONG RegSetValueExA(HKEY h,const char *name,DWORD reserved,DWORD type,
                    const BYTE *data,DWORD size)
{
#ifdef WK_INSTALL_MAINT_TEST
    if (type==REG_DWORD && (h==TEST_PENDING_LEVELS || h==TEST_HOST_LEVELS)) {
        unsigned int value;
        check(size==sizeof(value),"write a four-byte level");
        memcpy(&value,data,sizeof(value));
        if (!strcmp(name,"WdmMaxLevel")) {
            if (h==TEST_HOST_LEVELS) hostWdm=value;
            else savedWdm=value;
        } else if (!strcmp(name,"NdisMaxLevel")) {
            if (h==TEST_HOST_LEVELS) hostNdis=value;
            else savedNdis=value;
        } else {
            check(!strcmp(name,"WdmApproximate"),"write a recognized level");
            if (h==TEST_HOST_LEVELS) hostApproximate=value;
            else pendingApproximate=value;
        }
        ++levelChanges;
        return ERROR_SUCCESS;
    }
#endif
    check(h==TEST_ARP_HANDLE && arpHandleOpen,"write to the open uninstall key");
    check(reserved==0 && type==REG_SZ && size==strlen((const char *)data)+1,
          "write a terminated REG_SZ value");
    if (++arpWrites==arpFailWrite) return ERROR_ACCESS_DENIED;
    if (!strcmp(name,"DisplayName")) logPath(arpDisplay,(const char *)data);
    else if (!strcmp(name,"UninstallString")) logPath(arpCommand,(const char *)data);
    else if (!strcmp(name,"Publisher")) check(!strcmp((const char *)data,"Retro Driver Consortium"),"the publisher is the Retro Driver Consortium");
    else check(0,"write a recognized Add/Remove Programs value");
    return ERROR_SUCCESS;
}
#endif

DWORD GetModuleFileName(HINSTANCE app,char *file,DWORD cap)
{
    (void)app;
    if (cap<16) return 0;
    strcpy(file,"C:\\KIT\\SETUP.EXE");
    return 15;
}

int MessageBox(HWND w,const char *text,const char *title,UINT type)
{
    (void)w; (void)title; (void)type;
    if (messageCount<FS_LOG) logPath(messages[messageCount++].path,text);
    return 1;
}

int wsprintf(char *out,const char *format,...)
{
    va_list a;
    char buffer[PATH_CAP*2];
    va_start(a,format);
    vsprintf(buffer,format,a);
    va_end(a);
    logPath(out,buffer);
    return (int)strlen(out);
}

DWORD GetWinFlags(void)
{
    return WF_ENHANCED;
}

unsigned short GetWindowWord(HWND w,int index)
{
    (void)w; (void)index;
    return 0;
}

DWORD GetTempPathA(DWORD cap,char *dir)
{
    if (cap<7) return 0;
    strcpy(dir,"C:\\TEMP");
    return 6;
}

UINT GetTempFileNameA(const char *dir,const char *prefix,UINT unique,char *name)
{
    (void)dir; (void)prefix; (void)unique; (void)name;
    return 0;
}

UINT GetTempFileName(const char *dir,const char *prefix,UINT unique,char *name)
{
    (void)dir; (void)prefix; (void)unique; (void)name;
    return 0;
}

BOOL CreateProcessA(char *app,char *command,void *pa,void *ta,BOOL inherit,
                    DWORD flags,void *env,void *cwd,STARTUPINFOA *start,
                    PROCESS_INFORMATION *child)
{
    (void)app; (void)pa; (void)ta; (void)inherit; (void)flags;
    (void)env; (void)cwd; (void)start;
#ifdef WK_WPA
    logPath(execCommand,command);
    ++execCalls;
    child->hThread=(HANDLE)1;
    child->hProcess=(HANDLE)2;
    return TRUE;
#else
    (void)command; (void)child;
    return FALSE;
#endif
}

BOOL CloseHandle(HANDLE h)
{
    (void)h;
    return TRUE;
}

DWORD GetLastError(void)
{
    return ERROR_ACCESS_DENIED;
}

/* A move on the fake disk: never over a file that is there unless asked to
 * replace it (MOVEFILE_REPLACE_EXISTING, 1), as Windows has it. */
BOOL MoveFileExA(char *from,char *to,DWORD flags)
{
    FsFile *file;
    if (!from || !to) return FALSE;
    file=findFile(from);
    if (!file) return FALSE;
    if (failMoveName[0] && samePath(to,failMoveName)) return FALSE;
    if (findFile(to)) {
        if (!(flags & 1)) return FALSE;
        remove(to);
        file=findFile(from);
    }
    logPath(file->path,to);
    return TRUE;
}

UINT WinExec(const char *command,UINT show)
{
    (void)command; (void)show;
    return 0;
}

#ifdef WK_WPA
/* execWait's wait and exit code, and regDeleteTree's registry, over models:
 * a fixed Supplicant key with one subkey, so the recursion is walked. */
DWORD WaitForSingleObject(HANDLE h,DWORD ms)
{
    (void)h; (void)ms;
    return 0;   /* WAIT_OBJECT_0 */
}

BOOL GetExitCodeProcess(HANDLE h,DWORD *code)
{
    (void)h;
    *code = (execFail || (execFailUnreg && strstr(execCommand,"unreg")!=0)) ? 1 : 0;
    /* A reg that ran to the end made the Supplicant key; unreg leaves it. */
    if (*code==0 && strstr(execCommand,"unreg")==0) regPresent=1;
    return TRUE;
}

static const char *regBase(HKEY h)
{
    if (h == HKEY_LOCAL_MACHINE) return "";
    if (h == (HKEY)1) return "SOFTWARE\\WINWDM\\Supplicant";
    return "SOFTWARE\\WINWDM\\Supplicant\\configs";
}

#ifdef WK_INSTALL_MAINT_TEST
LONG RegQueryValueExA(HKEY h,const char *name,DWORD *reserved,DWORD *type,BYTE *data,DWORD *size)
{
    DWORD value;
    (void)reserved;
    check(h==TEST_PENDING_LEVELS || h==TEST_HOST_LEVELS,"query a level key");
    if (!strcmp(name,"HostService")) {
        DWORD len;
        check(h==TEST_PENDING_LEVELS,"query ownership in the uninstall key");
        if (!hostServiceMark) return ERROR_FILE_NOT_FOUND;
        len=strlen(hostServiceMark)+1;
        if (len>*size) return 234L;  /* ERROR_MORE_DATA */
        memcpy(data,hostServiceMark,len);
        *size=len;
        *type=REG_SZ;
        return ERROR_SUCCESS;
    }
    if (!strcmp(name,"WdmMaxLevel")) value=h==TEST_HOST_LEVELS ? hostWdm : savedWdm;
    else if (!strcmp(name,"NdisMaxLevel")) value=h==TEST_HOST_LEVELS ? hostNdis : savedNdis;
    else {
        check(!strcmp(name,"WdmApproximate"),"query a recognized level");
        value=h==TEST_HOST_LEVELS ? hostApproximate : pendingApproximate;
    }
    check(*size==sizeof(value),"read the level into a DWORD");
    memcpy(data,&value,sizeof(value));
    *type=REG_DWORD;
    return ERROR_SUCCESS;
}
#endif

LONG RegOpenKeyExA(HKEY root,const char *key,DWORD reserved,DWORD access,HKEY *out)
{
    char full[PATH_CAP];
    const char *base = regBase(root);
    (void)reserved; (void)access;
    if (base[0]) wsprintf(full,"%s\\%s",base,key); else logPath(full,key);
#ifdef WK_INSTALL_MAINT_TEST
    if (samePath(full,TEST_ARP_KEY)) {
        *out=TEST_PENDING_LEVELS;
        return ERROR_SUCCESS;
    }
    if (samePath(full,hostLevels)) {
        ++hostAccesses;
        if (!hostExists) return ERROR_FILE_NOT_FOUND;
        *out=TEST_HOST_LEVELS;
        return ERROR_SUCCESS;
    }
    if (adapterInstalled && samePath(full,"System\\CurrentControlSet\\Services\\WKNDIS3")) {
        *out=(HKEY)4;
        return ERROR_SUCCESS;
    }
#endif
    if (!regPresent) return ERROR_FILE_NOT_FOUND;
    if (samePath(full,"SOFTWARE\\WINWDM\\Supplicant")) { *out=(HKEY)1; return ERROR_SUCCESS; }
    if (samePath(full,"SOFTWARE\\WINWDM\\Supplicant\\configs")) { *out=(HKEY)2; return ERROR_SUCCESS; }
    return ERROR_FILE_NOT_FOUND;
}

LONG RegEnumKeyExA(HKEY h,DWORD index,char *name,DWORD *n,DWORD *res,DWORD *cls,
                   DWORD *sub,FILETIME *t)
{
    (void)res; (void)cls; (void)sub; (void)t;
    if (h==(HKEY)1 && index==0 && regPresent) { logPath(name,"configs"); if (n) *n=7; return ERROR_SUCCESS; }
    return ERROR_NO_MORE_ITEMS;
}
#endif

#ifdef _WIN32
LONG RegDeleteKeyA(HKEY root,const char *key)
{
    if (root==HKEY_LOCAL_MACHINE && samePath(key,TEST_ARP_KEY)) {
        check(!arpHandleOpen,"close the uninstall key before deleting it");
        ++arpDeletes;
        if (arpDeleteFails) return ERROR_ACCESS_DENIED;
        if (!arpExists) return ERROR_FILE_NOT_FOUND;
        arpExists=0; arpDisplay[0]=0; arpCommand[0]=0;
        return ERROR_SUCCESS;
    }
#ifdef WK_WPA
    char full[PATH_CAP];
    const char *base = regBase(root);
    (void)key;
    if (base[0]) wsprintf(full,"%s\\%s",base,key); else logPath(full,key);
    ++regDeleteCalls;
    if (regDeleteFails) return ERROR_ACCESS_DENIED;
    regPresent = 0;
    return ERROR_SUCCESS;
#else
    check(0,"delete only the WdmKit uninstall key");
    return ERROR_FILE_NOT_FOUND;
#endif
}

LONG RegCloseKey(HKEY h)
{
    if (h==TEST_ARP_HANDLE) {
        check(arpHandleOpen,"close the uninstall key once");
        arpHandleOpen=0;
    }
    return ERROR_SUCCESS;
}
#endif

static int compareFold(const char *a,const char *b)
{
    while (*a && foldChar((unsigned char)*a)==foldChar((unsigned char)*b)) { ++a; ++b; }
    return foldChar((unsigned char)*a)-foldChar((unsigned char)*b);
}

int lstrcmpi(const char *a,const char *b)
{
    return compareFold(a,b);
}

int stricmp(const char *a,const char *b)
{
    return compareFold(a,b);
}

/* The driver, service and Program Manager registrations install.c calls. */
BOOL WkService(const char *path,BOOL install)
{
    (void)path; (void)install;
    ++driverCalls;
    return failService ? FALSE : TRUE;
}

BOOL WkEditVxd(const char *path,BOOL install)
{
    (void)path; (void)install;
    ++driverCalls;
    return failService ? FALSE : TRUE;
}

BOOL WkGroup(HWND w,const char *dir,BOOL install,BOOL wpa)
{
    (void)w; (void)dir;
    ++groupCalls;
    if (install) {
#ifdef WK_INSTALL_TRACE
        if (recoveredGroup)
            WkInstallTrace("CreateGroup retry recovered","[CreateGroup(WINWDM)]",0);
#endif
        logPath(groupItems[groupItemCount++],"WINWDM Info");
        logPath(groupItems[groupItemCount++],"Uninstall WINWDM");
        if (wpa) logPath(groupItems[groupItemCount++],"Wireless networks");
    } else logPath(groupItems[groupItemCount++],"DeleteGroup(WINWDM)");
    return (install && failGroup) ? FALSE : TRUE;
}

const WK_TARGET_OPTION WkTargets[WK_TARGET_COUNT]={ { 0, "WINWDM", "WINWDM" } };

static BOOL runInstall(BOOL ndis, BOOL wpa)
{
    return WkInstall(0,0,ndis,wpa,FALSE,0,0,FALSE);
}

static int kitFilesExist(void)
{
    return findFile(KITDIR "\\KIT.ID") && findFile(KITDIR "\\" KERNEL_NAME) &&
           findFile(KITDIR "\\INFO.EXE") && findFile(KITDIR "\\UNINST.EXE");
}

#ifdef WK_INSTALL_TRACE
#define TRACE_PATH "C:\\WINDOWS\\WKINST.TXT"

static void checkTrace(const char *expected)
{
    FsFile *trace=findFile(TRACE_PATH);
    check(trace && trace->size>=strlen(expected) &&
          !memcmp(trace->data,expected,strlen(expected)),
          "the trace retains the failed call and status");
}

static void checkTraceContains(const char *expected)
{
    FsFile *trace=findFile(TRACE_PATH);
    size_t i,length=strlen(expected);
    if (trace) {
        for (i=0;i+length<=trace->size;++i)
            if (!memcmp(trace->data+i,expected,length)) return;
    }
    check(FALSE,expected);
}
#endif

static void caseKitCopyFails(void)
{
    reset();
    strcpy(failWriteName,KITDIR "\\" KERNEL_NAME);
    check(!runInstall(FALSE,FALSE),"install reports failure");
    check(messageCount==1,"one message is shown");
    check(goneCount==1 && samePath(goneDirs[0].path,KITDIR),"only the kit folder is removed");
    check(removedCount==0,"no file is removed");
#ifdef WK_INSTALL_TRACE
    checkTrace("step=copy open destination detail=" KITDIR "\\" KERNEL_NAME " status=5 ");
#endif
#ifdef WK_NDIS
    check(!touchedNdis(),"the NDIS folder is not named");
#endif
}

static void caseMarkerFails(void)
{
    reset();
    strcpy(failWriteName,KITDIR "\\KIT.ID");
    check(!runInstall(FALSE,FALSE),"install reports failure");
    check(goneCount==1 && samePath(goneDirs[0].path,KITDIR),"only the kit folder is removed");
    check(removedCount==3,"the three kit files are removed");
    check(!findFile(KITDIR "\\INFO.EXE"),"INFO.EXE is gone");
#ifdef WK_NDIS
    check(!touchedNdis(),"the NDIS folder is not named");
#endif
}

static void caseRegistrationFails(void)
{
    reset();
    failService=TRUE;
    check(!runInstall(FALSE,FALSE),"install reports failure");
    check(goneCount==1 && samePath(goneDirs[0].path,KITDIR),"only the kit folder is removed");
    check(removedCount==4,"the marker and kit files are removed");
    check(groupCalls==0,"no Program Manager group was made");
#ifdef WK_NDIS
    check(!touchedNdis(),"the NDIS folder is not named with the component unticked");
#endif
}

static void caseGroupFails(void)
{
    reset();
    failGroup=TRUE;
    check(!runInstall(FALSE,FALSE),"install reports failure");
    check(groupCalls==2,"the group is made and then removed");
    check(driverCalls==2,"the driver is registered and then unregistered");
    check(goneCount==1 && samePath(goneDirs[0].path,KITDIR),"only the kit folder is removed");
    check(removedCount==4,"the marker and kit files are removed");
#ifdef WK_NDIS
    check(!touchedNdis(),"the NDIS folder is not named with the component unticked");
#endif
}

static void caseSucceeds(void)
{
    reset();
    check(runInstall(FALSE,FALSE),"install succeeds");
    check(goneCount==0,"nothing is removed");
    check(kitFilesExist(),"the kit files and marker are in place");
    check(!findDir(NDISDIR),"no NDIS folder is made");
    check(!groupAsked("Wireless networks"),"no Wireless networks item without the component");
#ifdef WK_INSTALL_TRACE
    check(!findFile(TRACE_PATH),"a successful install writes no failure trace");
#endif
}

#ifdef WK_NDIS
static void caseKitCopyFailsNdis(void)
{
    reset();
    strcpy(failWriteName,KITDIR "\\" KERNEL_NAME);
    check(!runInstall(TRUE,FALSE),"install reports failure");
    check(goneCount==1 && samePath(goneDirs[0].path,KITDIR),"only the kit folder is removed");
    check(!touchedNdis(),"the NDIS folder is not named before it is made");
    check(removedCount==0,"no file is removed");
}

static void caseMarkerFailsNdis(void)
{
    reset();
    strcpy(failWriteName,KITDIR "\\KIT.ID");
    check(!runInstall(TRUE,FALSE),"install reports failure");
    check(goneCount==1 && samePath(goneDirs[0].path,KITDIR),"only the kit folder is removed");
    check(!touchedNdis(),"the NDIS folder is not named before it is made");
    check(removedCount==3,"the three kit files are removed");
}

static void caseRegistrationFailsNdisOn(void)
{
    reset();
    failService=TRUE;
    check(!runInstall(TRUE,FALSE),"install reports failure");
    check(goneCount==2 && samePath(goneDirs[0].path,NDISDIR) &&
          samePath(goneDirs[1].path,KITDIR),"the NDIS folder is removed before the kit folder");
    check(removedCount==8,"the marker, kit and NDIS files and the host are removed");
    check(!findFile(NDISDIR "\\OEMSETUP.INF") && !findFile(NDISDIR "\\WKNDIS31.SYS"),
          "the NDIS files are gone");
    check(!findFile(HOSTFILE) && removedHost(),"the host this run placed is removed");
}

static void caseRollbackHostInUse(void)
{
    reset();
    failService=TRUE;
    strcpy(failRemoveName,HOSTFILE);
    check(!runInstall(TRUE,FALSE),"install reports failure");
    check(findFile(HOSTFILE)!=0,"the host that could not be removed stays");
    check(findFile(KITDIR "\\KIT.ID") && findFile(KITDIR "\\UNINST.EXE"),
          "the marker and the uninstaller stay for Uninstall");
    check(findFile(NDISDIR "\\OEMSETUP.INF")!=0,"the INF, the host's mark, stays");
    failRemoveName[0]=0;
    failService=FALSE;
    check(WkUninstall(0),"Uninstall then removes the host");
    check(!findFile(HOSTFILE) && !findDir(NDISDIR) && !findDir(KITDIR),"nothing is left");
}

static void caseNdisCopyFails(void)
{
    reset();
    strcpy(failWriteName,NDISDIR "\\WKNDIS3.SYS");
    check(!runInstall(TRUE,FALSE),"install reports failure");
    check(goneCount==2 && samePath(goneDirs[0].path,NDISDIR) &&
          samePath(goneDirs[1].path,KITDIR),"the NDIS folder is removed before the kit folder");
    check(removedCount==5,"only the files written are removed");
    check(!findFile(NDISDIR "\\OEMSETUP.INF"),"the first NDIS file is removed");
    check(!findFile(NDISDIR "\\WKNDIS3.SYS"),"the failed copy left no file");
    check(!removedHost() && !findFile(HOSTFILE),"the host was not reached and is not named");
}

static void caseHostPresent(void)
{
    reset();
    seedFile(HOSTFILE);
    check(!runInstall(TRUE,FALSE),"install reports failure");
    check(findFile(HOSTFILE) && !removedHost(),"the host found in DRIVERS is kept");
    check(goneCount==2 && samePath(goneDirs[0].path,NDISDIR) &&
          samePath(goneDirs[1].path,KITDIR),"the NDIS folder is removed before the kit folder");
    check(removedCount==7,"the marker, kit and NDIS files are removed");
    check(driverCalls==0,"the driver is not registered");
    check(messageCount==1 && strstr(messages[0].path,"WKNDIS.SYS is already")!=0,
          "the message names the host already there");
}

static void caseHostCopyFails(void)
{
    reset();
    strcpy(failWriteName,NDISDIR "\\WKNDIS.TMP");
    check(!runInstall(TRUE,FALSE),"install reports failure");
    check(!findFile(HOSTFILE) && !removedHost(),"no host is left and none is removed");
    check(!findFile(NDISDIR "\\WKNDIS.TMP"),"no staged copy is left");
    check(removedCount==7,"the marker, kit and NDIS files are removed");
    check(goneCount==2,"the NDIS and kit folders are removed");
}

static void caseHostAppears(void)
{
    reset();
    strcpy(appearWhen,NDISDIR "\\WKNDIS.TMP");
    strcpy(appearFile,HOSTFILE);
    check(!runInstall(TRUE,FALSE),"install reports failure");
    check(findFile(HOSTFILE) && !removedHost(),"a host that appeared before the move is kept");
    check(!findFile(NDISDIR "\\WKNDIS.TMP"),"the staged copy is removed");
    check(removedCount==8,"the marker, kit and NDIS files and the staged copy are removed");
    check(messageCount==1 && strstr(messages[0].path,"WKNDIS.SYS is already")!=0,
          "the message names the host already there");
}

static void caseHostMoveFails(void)
{
    reset();
    strcpy(failMoveName,HOSTFILE);
    check(!runInstall(TRUE,FALSE),"install reports failure");
    check(!findFile(HOSTFILE) && !removedHost(),"no host is left and none is removed");
    check(!findFile(NDISDIR "\\WKNDIS.TMP"),"the staged copy is removed");
    check(messageCount==1 && strstr(messages[0].path,"Setup could not finish")!=0,
          "the general message is shown");
}

static void caseUninstallHostInUse(void)
{
    reset();
    check(runInstall(TRUE,FALSE),"install succeeds");
    removedCount=0; goneCount=0; messageCount=0; groupCalls=0;
    strcpy(failRemoveName,HOSTFILE);
    check(!WkUninstall(0),"uninstall reports the host in use");
    check(findFile(KITDIR "\\UNINST.EXE") && findFile(KITDIR "\\KIT.ID"),
          "the uninstaller and the marker stay for a retry");
    check(findFile(NDISDIR "\\OEMSETUP.INF")!=0,"the INF, the host's mark, stays");
    check(groupCalls==0,"the group is not removed");
    failRemoveName[0]=0;
    check(WkUninstall(0),"the retry succeeds");
    check(!findFile(HOSTFILE) && removedHost(),"the retry removes the host");
    check(!findDir(NDISDIR) && !findDir(KITDIR),"the NDIS and kit folders are removed");
}

static void caseUninstallNdis(void)
{
    reset();
    check(runInstall(TRUE,FALSE),"install succeeds");
    removedCount=0; goneCount=0; messageCount=0;
    check(WkUninstall(0),"uninstall succeeds");
    check(!findFile(HOSTFILE) && removedHost(),"the host this kit placed is removed");
    check(!findFile(NDISDIR "\\OEMSETUP.INF") && !findFile(NDISDIR "\\WKNDIS3.SYS") &&
          !findFile(NDISDIR "\\WKNDIS31.SYS"),"the NDIS files are removed");
    check(!findDir(NDISDIR) && !findDir(KITDIR),"the NDIS and kit folders are removed");
}

static void caseUninstallKeepsForeignHost(void)
{
    reset();
    check(runInstall(FALSE,FALSE),"install succeeds without the component");
    seedFile(HOSTFILE);
    removedCount=0; goneCount=0; messageCount=0;
    check(WkUninstall(0),"uninstall succeeds");
    check(findFile(HOSTFILE) && !removedHost(),"a host this kit did not place is kept");
}

static void caseNdisFolderFails(void)
{
    reset();
    strcpy(failMkdirName,NDISDIR);
    check(!runInstall(TRUE,FALSE),"install reports failure");
    check(goneCount==1 && samePath(goneDirs[0].path,KITDIR),"only the kit folder is removed");
    check(!touchedNdis(),"a folder this run did not make is not named");
    check(removedCount==4,"the marker and kit files are removed");
}

static void caseSucceedsNdis(void)
{
    reset();
    check(runInstall(TRUE,FALSE),"install succeeds");
    check(goneCount==0,"nothing is removed");
    check(kitFilesExist(),"the kit files and marker are in place");
    check(findFile(NDISDIR "\\OEMSETUP.INF") && findFile(NDISDIR "\\WKNDIS3.SYS") &&
          findFile(NDISDIR "\\WKNDIS31.SYS"),"the INF and the translators are in the NDIS folder");
    check(!findFile(NDISDIR "\\WKNDIS.SYS"),"the host is not in the NDIS folder");
    check(findFile(HOSTFILE)!=0,"the host is in the DRIVERS folder");
    check(messageCount==1 && strstr(messages[0].path,"Network")!=0,
          "one message says how to add the adapter");
    check(!groupAsked("Wireless networks"),"no Wireless networks item without the component");
}
#else
static void caseNdisFlagIgnoredFails(void)
{
    reset();
    failService=TRUE;
    check(!runInstall(TRUE,FALSE),"install reports failure");
    check(goneCount==1 && samePath(goneDirs[0].path,KITDIR),"only the kit folder is removed");
    check(!findDir(NDISDIR),"the plain build names no NDIS folder");
}

static void caseNdisFlagIgnoredOk(void)
{
    reset();
    check(runInstall(TRUE,FALSE),"install succeeds with the component flag set");
    check(!findDir(NDISDIR),"the plain build makes no NDIS folder");
}
#endif

#ifdef WK_WPA
static void caseWpaCopyFails(void)
{
    reset();
    strcpy(failWriteName,NDISDIR "\\WKWPA.EXE");
    check(!runInstall(TRUE,TRUE),"install reports failure");
    check(goneCount==2 && samePath(goneDirs[0].path,NDISDIR) &&
          samePath(goneDirs[1].path,KITDIR),"the NDIS folder is removed before the kit folder");
    check(execCalls==0,"the service was not reached and its reg was not run");
    check(removedCount==8,"the marker, kit, NDIS files and the host are removed");
    check(!findFile(NDISDIR "\\WKWPA.EXE") && !findFile(NDISDIR "\\WKWPASVC.EXE"),
          "no WPA program is left");
}

static void caseWpaRegFails(void)
{
    reset();
    execFail=1;
    check(!runInstall(TRUE,TRUE),"install reports failure");
    check(execCalls==1,"reg ran once and failed");
    check(removedCount==10,"the marker, kit, NDIS, WPA files and the host are removed");
    check(!findFile(NDISDIR "\\WKWPA.EXE") && !findFile(NDISDIR "\\WKWPASVC.EXE"),
          "the WPA programs are taken back");
}

static void caseRollbackWpaDeletesKey(void)
{
    reset();
    failGroup=TRUE;
    check(!runInstall(TRUE,TRUE),"install reports failure");
    check(execCalls==2,"reg and unreg both ran");
    check(regDeleteCalls==2 && regPresent==0,"the Supplicant key and its subkey are deleted");
    check(!findFile(NDISDIR "\\WKWPA.EXE") && !findFile(NDISDIR "\\WKWPASVC.EXE"),
          "the WPA programs are taken back");
    check(groupAsked("Wireless networks"),"the Wireless networks item was asked for with the component");
    check(groupAsked("DeleteGroup(WINWDM)"),"the group is removed on rollback");
    check(!findFile(KITDIR "\\KIT.ID"),"the marker is removed");
}

static void caseRollbackWpaUnregFails(void)
{
    reset();
    failGroup=TRUE;
    execFailUnreg=1;
    check(!runInstall(TRUE,TRUE),"install reports failure");
    check(execCalls==2,"reg and unreg both ran");
    check(findFile(KITDIR "\\KIT.ID") && findFile(NDISDIR "\\WKWPASVC.EXE"),
          "the marker and the programs stay for a retry");
    execFailUnreg=0;
    check(WkUninstall(0),"Uninstall then removes the supplicant");
    check(!findDir(NDISDIR) && !findDir(KITDIR),"nothing is left");
}

static void caseSucceedsWpa(void)
{
    reset();
    check(runInstall(TRUE,TRUE),"install succeeds");
    check(goneCount==0,"nothing is removed");
    check(execCalls==1,"reg ran once");
    check(findFile(NDISDIR "\\WKWPA.EXE") && findFile(NDISDIR "\\WKWPASVC.EXE"),
          "the WPA programs are in the NDIS folder");
    check(groupAsked("Wireless networks"),"the Wireless networks item is in the group");
}

static void caseUninstallWpa(void)
{
    reset();
    check(runInstall(TRUE,TRUE),"install succeeds");
    removedCount=0; goneCount=0; messageCount=0; execCalls=0;
    check(WkUninstall(0),"uninstall succeeds");
    check(execCalls==1,"unreg ran once");
    check(regDeleteCalls==2 && regPresent==0,"the Supplicant key and its subkey are deleted");
    check(!findFile(NDISDIR "\\WKWPA.EXE") && !findFile(NDISDIR "\\WKWPASVC.EXE"),
          "the WPA programs are removed");
    check(!findDir(NDISDIR) && !findDir(KITDIR),"the NDIS and kit folders are removed");
}

static void caseUninstallWpaRegFails(void)
{
    reset();
    check(runInstall(TRUE,TRUE),"install succeeds");
    removedCount=0; goneCount=0; messageCount=0; execCalls=0;
    execFail=1;
    check(!WkUninstall(0),"uninstall reports the service could not be removed");
    check(execCalls==1,"unreg was attempted");
    check(findFile(NDISDIR "\\WKWPASVC.EXE") && findFile(KITDIR "\\KIT.ID"),
          "the programs and the marker stay for a retry");
    execFail=0;
    removedCount=0; goneCount=0; messageCount=0; execCalls=0;
    check(WkUninstall(0),"the retry succeeds");
    check(!findDir(NDISDIR) && !findDir(KITDIR),"the NDIS and kit folders are removed");
}

static void caseUninstallKeyFails(void)
{
    reset();
    check(runInstall(TRUE,TRUE),"install succeeds");
    removedCount=0; goneCount=0; messageCount=0; execCalls=0;
    regDeleteFails=1;
    check(!WkUninstall(0),"uninstall reports the key could not be removed");
    check(execCalls==1,"unreg ran once");
    check(regDeleteCalls>=1 && regPresent==1,"the key was not removed");
    check(findFile(NDISDIR "\\WKWPASVC.EXE") && findFile(KITDIR "\\KIT.ID"),
          "the programs and the marker stay for a retry");
}

static void caseUninstallPlainKeepsWpa(void)
{
    reset();
    regPresent=1;   /* a previous install's saved networks */
    check(runInstall(TRUE,FALSE),"install succeeds without the component");
    removedCount=0; goneCount=0; messageCount=0; execCalls=0;
    check(WkUninstall(0),"uninstall succeeds");
    check(execCalls==0,"no unreg when the component was not installed");
    check(regDeleteCalls==0 && regPresent==1,"a key this kit did not make is kept");
}

static void caseWpaKeyPreexists(void)
{
    reset();
    regPresent=1;   /* a previous install's saved networks */
    check(!runInstall(TRUE,TRUE),"install reports failure");
    check(execCalls==0,"reg was not reached, so no WPA file is written");
    check(regPresent==1 && regDeleteCalls==0,"the existing key and its values remain");
    check(!findFile(NDISDIR "\\WKWPA.EXE") && !findFile(NDISDIR "\\WKWPASVC.EXE"),
          "no WPA program is left");
    check(goneCount==2 && samePath(goneDirs[0].path,NDISDIR) &&
          samePath(goneDirs[1].path,KITDIR),"the NDIS folder is removed before the kit folder");
    check(removedCount==8,"only this run's files are removed");
    check(messageCount==1 && strstr(messages[0].path,"Supplicant")!=0,
          "the message names the settings already there");
}
#endif

static void runCase(const char *name,void (*fn)(void))
{
    int before=failures;
    fn();
    printf("%-38s %s\n",name,failures==before ? "PASS" : "FAIL");
}

static void optionCases(void)
{
#ifdef _WIN32
    reset(); optionSaved=optionFail=optionDeleteFail=0;
    check(WkInstall(0,0,FALSE,FALSE,TRUE,0,0,FALSE),"opt-in install succeeds");
    check(optionSaved,"opt-in saved in kit settings");
    check(WkUninstall(0),"opt-in uninstall succeeds");
    check(!optionSaved,"uninstall removes setup choice");
    reset(); optionSaved=0; failGroup=TRUE;
    check(!WkInstall(0,0,FALSE,FALSE,TRUE,0,0,FALSE),"opt-in group failure");
    check(!optionSaved,"rollback removes setup choice");
    reset(); optionSaved=0; optionFail=1;
    check(!WkInstall(0,0,FALSE,FALSE,TRUE,0,0,FALSE),"option write failure rolls back");
    check(!findFile(KITDIR "\\KIT.ID"),"failed option write removes marker");
    optionFail=0;
    reset(); optionSaved=0;
    check(WkInstall(0,0,FALSE,FALSE,FALSE,0,0,FALSE),"unticked option install");
    check(!optionSaved,"unticked option writes nothing");
    optionSaved=1;
    check(WkUninstall(0),"unticked uninstall succeeds");
    check(optionSaved,"unticked uninstall keeps an existing choice");
    reset(); optionSaved=0;
    strcpy(failWriteName,KITDIR "\\WDM120.ID");
    check(!WkInstall(0,0,FALSE,FALSE,TRUE,0,0,FALSE),"option marker failure rolls back");
    check(!optionSaved,"marker failure removes choice");
    /* The marker is written before the choice: with the marker's write
     * failing and the choice's removal failing too, no choice is left that
     * Uninstall could not own. */
    reset(); optionSaved=0; optionDeleteFail=1;
    strcpy(failWriteName,KITDIR "\\WDM120.ID");
    check(!WkInstall(0,0,FALSE,FALSE,TRUE,0,0,FALSE),"option marker failure with a stuck choice rolls back");
    check(!optionSaved,"no choice saved before its marker");
    optionDeleteFail=0;
    /* A marker opened and then written short: the rollback removes it. */
    reset(); optionSaved=0;
    strcpy(shortWriteName,KITDIR "\\WDM120.ID");
    check(!WkInstall(0,0,FALSE,FALSE,TRUE,0,0,FALSE),"a short marker write rolls back");
    check(findFile(KITDIR "\\WDM120.ID")==0,"a short marker write leaves no marker");
    check(!optionSaved,"a short marker write saves no choice");
    reset(); optionSaved=0; failGroup=TRUE; optionDeleteFail=1;
    check(!WkInstall(0,0,FALSE,FALSE,TRUE,0,0,FALSE),"choice rollback failure is reported");
    check(findFile(KITDIR "\\KIT.ID")!=0,"failed rollback retains kit marker");
    check(findFile(KITDIR "\\WDM120.ID")!=0,"failed rollback retains choice marker");
    optionDeleteFail=0; failGroup=FALSE;
    check(WkUninstall(0),"choice cleanup can be retried");
    check(!optionSaved,"retry removes the choice");
    reset(); optionSaved=0; failGroup=TRUE;
    strcpy(failRemoveName,KITDIR "\\WDM120.ID");
    check(!WkInstall(0,0,FALSE,FALSE,TRUE,0,0,FALSE),"ownership marker rollback failure is reported");
    check(findFile(KITDIR "\\KIT.ID")!=0,"failed marker cleanup retains kit marker");
    failRemoveName[0]=0; failGroup=FALSE;
    check(WkUninstall(0),"marker cleanup can be retried");
#endif
}
#ifdef _WIN32
static void levelCases(void)
{
    reset();
    check(WkInstall(0,0,FALSE,FALSE,FALSE,0x105,0,FALSE),"WDM 1.05 install succeeds");
    check(savedWdm==0x105 && savedNdis==0,"WDM only stages no NDIS ceiling");
    check(WkUninstall(0) && !savedWdm && !savedNdis,"removal clears staged ceilings");
#ifdef WK_NDIS
    reset();
    check(WkInstall(0,0,TRUE,FALSE,FALSE,0x110,0x500,FALSE),"two ceilings install succeeds");
    check(savedWdm==0x110 && savedNdis==0x500,"both ceilings reach the storage writer");
    check(WkUninstall(0) && !savedWdm && !savedNdis,"removal clears both staged ceilings");
#endif
    reset(); osVersion=4; failSaveLevels=TRUE; savedWdm=0x105;
    check(!WkInstall(0,0,FALSE,FALSE,FALSE,0x110,0,FALSE),"ceiling write failure is reported");
    check(!findFile(KITDIR "\\KIT.ID"),"ceiling write failure rolls back the kit");
    check(savedWdm==0x105 && !arpWrites && !arpDeletes,
          "refused levels are preserved and Add/Remove Programs is untouched");
    savedWdm=0; failSaveLevels=FALSE;

    reset(); osVersion=4; arpCreateFails=1;
    check(!WkInstall(0,0,FALSE,FALSE,FALSE,0x105,0,FALSE),
          "Add/Remove Programs failure fails install with a ceiling");
    check(!savedWdm && !savedNdis && !findFile(KITDIR "\\KIT.ID"),
          "Add/Remove Programs failure rolls back the new ceiling and kit");
}

static void caseArpVersions(void)
{
    reset();
    check(runInstall(FALSE,FALSE) && WkUninstall(0),"NT 3.51 install and uninstall succeed");
    check(!arpCreates && !arpWrites && !arpDeletes,"NT 3.51 never touches the ARP entry");

    reset();
    osVersion=0xC0000004UL;
    check(runInstall(FALSE,FALSE) && WkUninstall(0),"the host cycle succeeds with a Windows 95 version");
    check(!arpCreates && !arpWrites && !arpDeletes,"Windows 95 never touches the NT wizard's ARP entry");

    reset();
    osVersion=0x00040004UL;
    windowsDir="C:\\Windows NT";
    check(runInstall(FALSE,FALSE),"NT 4.0 install succeeds");
    check(arpExists && !arpHandleOpen && arpWrites==3,"NT 4.0 publishes the entry and closes the key");
    check(!strcmp(arpDisplay,"WINWDM"),"the display name is WINWDM");
    check(!strcmp(arpCommand,"\"C:\\Windows NT\\WINWDM\\UNINST.EXE\""),
          "the command invokes the installed uninstaller with the path quoted");
    check(WkUninstall(0) && !arpExists && arpDeletes==1,"NT 4.0 uninstall removes the entry");

    reset();
    osVersion=5;
    check(runInstall(FALSE,FALSE) && arpExists,"later NT versions publish the entry");
    arpExists=0;
    check(WkUninstall(0) && arpDeletes==1,"uninstall accepts an absent entry");
}

static void caseArpRollback(void)
{
    int write;
    reset();
    osVersion=4; arpCreateFails=1;
    check(!runInstall(FALSE,FALSE),"a registry open failure fails setup");
#ifdef WK_INSTALL_TRACE
    checkTrace("step=ARP RegCreateKeyA detail=WdmKit status=5 version=0x00000004");
#endif
    check(!arpDeletes && !findDir(KITDIR) && driverCalls==2 && groupCalls==2,
          "a failed open rolls back files, service and group without deleting a key");
    for (write=1;write<=3;++write) {
        reset();
        osVersion=4; arpFailWrite=write;
        check(!runInstall(FALSE,FALSE),"a registry write failure fails setup");
#ifdef WK_INSTALL_TRACE
        checkTrace(write==1 ? "step=ARP RegSetValueExA detail=UninstallString status=5 "
                            : write==2 ? "step=ARP RegSetValueExA detail=DisplayName status=5 "
                            : "step=ARP RegSetValueExA detail=Publisher status=5 ");
#endif
        check(!arpExists && !arpHandleOpen && arpDeletes==1,"rollback deletes the incomplete key");
        check(!findDir(KITDIR) && driverCalls==2 && groupCalls==2,
              "registry failure rolls back files, service and group");
    }

    reset();
    osVersion=4; arpFailWrite=2; arpDeleteFails=1;
    check(!runInstall(FALSE,FALSE),"a failed registry rollback fails setup");
#ifdef WK_INSTALL_TRACE
    checkTrace("step=ARP RegSetValueExA detail=DisplayName status=5 ");
#endif
    check(arpExists && findFile(KITDIR "\\UNINST.EXE") && findFile(KITDIR "\\KIT.ID"),
          "a failed registry rollback retains the uninstaller and marker");
    arpDeleteFails=0;
    check(WkUninstall(0) && !arpExists,"uninstall retries registry rollback");
}

#ifdef WK_INSTALL_TRACE
static void caseInstallTrace(void)
{
    static const char retry[]="step=CreateGroup retry recovered detail=[CreateGroup(WINWDM)]";
    reset();
    osVersion=4; recoveredGroup=TRUE; arpCreateFails=1;
    check(!runInstall(FALSE,FALSE),"registry failure after retry recovery fails Setup");
    checkTrace(retry);
    checkTraceContains("\nstep=ARP RegCreateKeyA detail=WdmKit status=5 ");
    checkTraceContains("\nstep=Setup failed detail=");

    arpCreateFails=0;
    check(runInstall(FALSE,FALSE),"a second attempt succeeds after retry recovery");
    checkTrace(retry);
    checkTraceContains("\nstep=Setup succeeded detail=installation complete status=0 ");
    check(WkUninstall(0),"uninstall after traced Setup");

    recoveredGroup=FALSE;
    check(runInstall(FALSE,FALSE),"Setup succeeds without a group retry");
    check(!findFile(TRACE_PATH),"an untraced success clears the previous trace");
}
#endif

static void caseArpRemovalRetry(void)
{
    reset();
    osVersion=4;
    check(runInstall(FALSE,FALSE) && arpExists,"install publishes the entry");
    arpDeleteFails=1;
    check(!WkUninstall(0),"a registry deletion failure fails uninstall");
    check(arpExists && findFile(KITDIR "\\UNINST.EXE") && findFile(KITDIR "\\KIT.ID"),
          "a failed deletion retains the entry, uninstaller and marker");
    arpDeleteFails=0;
    check(WkUninstall(0) && !arpExists && !findDir(KITDIR),"retry completes uninstall");
}
#endif

#ifdef WK_INSTALL_MAINT_TEST
static void maintenanceCases(void)
{
    BOOL ndis,wpa;
    reset();
    check(WkInstall(0,0,FALSE,FALSE,FALSE,0x105,0,FALSE),"install the base kit with a WDM ceiling");
    check(WkInstalledComponents(&ndis,&wpa) && !ndis && !wpa,"read the version and the base selection");

    logPath(failWriteName,NDISDIR "\\WKNDIS31.SYS");
    check(!WkInstall(0,0,TRUE,TRUE,-1,0,0,FALSE),"a failing add is reported");
    check(kitFilesExist() && !findDir(NDISDIR) && !findFile(HOSTFILE),"rollback keeps the base kit");
    failWriteName[0]=0;

    messageCount=0;
    check(WkInstall(0,0,TRUE,TRUE,-1,0,0x500,FALSE),"add NDIS and WPA together");
    check(messageCount==1 && strstr(messages[0].path,"add it in Control Panel")!=0,
          "show the adapter note when maintenance adds NDIS");
    check(WkInstalledComponents(&ndis,&wpa) && ndis && wpa,"read the added components");
    check(savedWdm==0x105 && savedNdis==0x500 && levelChanges==1,"write only the changed ceiling");

    adapterInstalled=TRUE;
    check(!WkInstall(0,0,FALSE,FALSE,-1,0,0,FALSE),"refuse while a translator is registered");
    check(findFile(HOSTFILE) && regPresent && execCalls==1,"refusal keeps both components and saved networks");
    adapterInstalled=FALSE;

    logPath(failRemoveName,NDISDIR "\\WKNDIS31.SYS");
    check(!WkInstall(0,0,FALSE,FALSE,-1,0,0,FALSE),"report a locked translator");
    check(WkInstalledComponents(&ndis,&wpa) && ndis && !wpa,"ownership survives a partial removal");
    failRemoveName[0]=0;
    check(WkInstall(0,0,FALSE,FALSE,-1,0,0,FALSE),"retry component removal");
    check(kitFilesExist() && !findDir(NDISDIR),"remove the components and keep the base kit");
    check(savedWdm==0x105 && savedNdis==0x500 && levelChanges==1 && driverCalls==1,
          "removal preserves levels and the base driver registration");

    seedFile(KITDIR "\\KIT.VER");
    check(!WkInstalledComponents(&ndis,&wpa) && !runInstall(TRUE,FALSE),
          "different versions cannot enter maintenance");

    reset();
    check(WkInstall(0,0,FALSE,FALSE,FALSE,0x105,0,TRUE),"install the base kit silently");
    check(WkInstall(0,0,TRUE,TRUE,-1,0,0x500,TRUE),"add NDIS and WPA silently");
    check(!messageCount,"silent maintenance suppresses the adapter note");
    failWirelessGroup=TRUE;
    check(WkInstall(0,0,TRUE,FALSE,-1,0,0,FALSE),"remove WPA even if its shortcut remains");
    check(messageCount==1 && strstr(messages[0].path,"Wireless networks shortcut")!=0,
          "warn about the shortcut removal failure");
}
static void maintenanceOwnership(void)
{
    unsigned wdm, ndis, i;
    BOOL approximate;
    static const char *const marks[]={NULL,"0","10","1"};
    for (i=0;i<sizeof(marks)/sizeof(marks[0]);++i) {
        BOOL owned=i==3;
        reset();
        hostExists=TRUE;
        hostServiceMark=marks[i];
        hostWdm=0x100; hostNdis=0x501; hostApproximate=0;
        savedWdm=0x105; savedNdis=0x500; pendingApproximate=1;
        check(WkReadLevels(&wdm,&ndis,&approximate) &&
              wdm==(owned ? 0x100U : 0x105U) && ndis==(owned ? 0x501U : 0x500U) &&
              approximate==!owned,"read levels only from the selected key");
        check(WkChangeLevels(0x120,owned ? 0x500 : 0x501,owned),"write all three maintenance settings");
        check(hostAccesses==(owned ? 2 : 0),"access the host key only with its ownership mark");
        check(hostWdm==(owned ? 0x120U : 0x100U) && hostNdis==(owned ? 0x500U : 0x501U) && hostApproximate==(DWORD)owned,
              "preserve foreign WDMHOST settings");
        check(savedWdm==(owned ? 0x105U : 0x120U) &&
              savedNdis==(owned ? 0x500U : 0x501U) && pendingApproximate==(DWORD)owned,
              "update pending levels only for an unowned service");
    }
}
#endif

#ifdef WK_INSTALL_MAINT_TEST
static void maintenanceNt3Host(void)
{
    reset();
    check(WkInstall(0,0,FALSE,FALSE,FALSE,0x105,0,TRUE),"install base kit on NT 3.x");
    hostExists=TRUE;
    hostWdm=0x100;
    hostNdis=0x501;
    check(WkInstall(0,0,FALSE,FALSE,TRUE,0x120,0x500,FALSE),"maintain an NT3 kit with a HOSTCTL service");
    check(messageCount==1 && strstr(messages[0].path,"kept the existing WDMHOST levels") &&
          strstr(messages[0].path,"Use HOSTCTL"),"explain how to change the existing levels");
    check(!levelChanges && hostWdm==0x100 && hostNdis==0x501 &&
          savedWdm==0x105 && !savedNdis && !pendingApproximate,
          "preserve live and pending levels");
    check(WkInstall(0,0,FALSE,FALSE,TRUE,0x120,0x500,TRUE),"maintain the same kit silently");
    check(messageCount==1 && !levelChanges,"suppress the note and preserve levels in silent Setup");
}
#endif

int main(void)
{
#ifdef WK_INSTALL_MAINT_TEST
    runCase("NT 3.x maintenance with a HOSTCTL service",maintenanceNt3Host);
    runCase("same-version component maintenance",maintenanceCases);
    runCase("maintenance level ownership",maintenanceOwnership);
    return failures ? 1 : 0;
#endif
    optionCases();
#ifdef _WIN32
    levelCases();
    runCase("Add/Remove Programs by NT version",caseArpVersions);
    runCase("Add/Remove Programs install rollback",caseArpRollback);
    runCase("Add/Remove Programs removal retry",caseArpRemovalRetry);
#ifdef WK_INSTALL_TRACE
    runCase("Setup trace lifetime",caseInstallTrace);
#endif
#endif
    runCase("kit copy fails",caseKitCopyFails);
    runCase("marker fails",caseMarkerFails);
    runCase("registration fails",caseRegistrationFails);
    runCase("group fails",caseGroupFails);
    runCase("install succeeds",caseSucceeds);
#ifdef WK_NDIS
    runCase("kit copy fails, NDIS ticked",caseKitCopyFailsNdis);
    runCase("marker fails, NDIS ticked",caseMarkerFailsNdis);
    runCase("registration fails, NDIS ticked",caseRegistrationFailsNdisOn);
    runCase("rollback, host in use",caseRollbackHostInUse);
    runCase("NDIS copy fails",caseNdisCopyFails);
    runCase("NDIS folder fails",caseNdisFolderFails);
    runCase("install succeeds, NDIS ticked",caseSucceedsNdis);
    runCase("host already in DRIVERS",caseHostPresent);
    runCase("host copy fails",caseHostCopyFails);
    runCase("host appears before the move",caseHostAppears);
    runCase("host move fails",caseHostMoveFails);
    runCase("uninstall, host in use, then retry",caseUninstallHostInUse);
    runCase("uninstall with NDIS",caseUninstallNdis);
    runCase("uninstall keeps a foreign host",caseUninstallKeepsForeignHost);
#else
    runCase("NDIS flag ignored on failure",caseNdisFlagIgnoredFails);
    runCase("NDIS flag ignored on success",caseNdisFlagIgnoredOk);
#endif
#ifdef WK_WPA
    runCase("WPA copy fails",caseWpaCopyFails);
    runCase("WPA reg fails",caseWpaRegFails);
    runCase("WPA key already exists",caseWpaKeyPreexists);
    runCase("rollback, WPA deletes the key",caseRollbackWpaDeletesKey);
    runCase("rollback, WPA unreg fails",caseRollbackWpaUnregFails);
    runCase("install succeeds, WPA ticked",caseSucceedsWpa);
    runCase("uninstall with WPA",caseUninstallWpa);
    runCase("uninstall, unreg fails, then retry",caseUninstallWpaRegFails);
    runCase("uninstall, key deletion fails",caseUninstallKeyFails);
    runCase("uninstall without WPA keeps the key",caseUninstallPlainKeepsWpa);
#endif
    if (failures) {
        printf("%d failed checks\n",failures);
        return 1;
    }
    printf("all checks passed\n");
    return 0;
}
