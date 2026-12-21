/* install_rollback_test.c - the wizards' failure paths, run on the host.
 * install.c is compiled here against install_host/shim.h, over a fake disk,
 * so that a failure can be injected at each step: a copy, the marker, the
 * driver registration and the Program Manager group.
 *
 * WK_INSTALL_TEST_WIN32 selects install.c's Win32 branch, as build_gui.py's
 * wcc386 target compiles it; without it the Win16 branch is compiled, as
 * wcc does. The maintenance build still exercises the Win32 wizard's
 * optional components.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "install_host/shim.h"
#include "../include/wk_log.h"

#ifdef WK_INSTALL_TEST_WIN32
#ifndef _WIN32
#define _WIN32
#endif
#endif

#ifdef _WIN32
static unsigned savedWdm;
static BOOL failSaveLevels, failClearLevels;

static BOOL WkKeepSetupRecord(BOOL *kept)
{
    *kept=FALSE;
    return TRUE;
}

BOOL WkSaveLevels(unsigned wdm)
{
    if (failSaveLevels) return FALSE;
    if (wdm) savedWdm=wdm;
    return TRUE;
}
BOOL WkClearPendingLevels(void)
{
    if (failClearLevels) return FALSE;
    savedWdm=0;
    return TRUE;
}
#endif
#ifdef WK_INSTALL_MAINT_TEST
#define WK_SETUP
#define WK_KIT_VERSION 1.6
#define FILE_SHARE_WRITE 2UL
#define SEEK_END 2
static DWORD spaceClusters;
#define REG_EXPAND_SZ 2UL
#define REG_MULTI_SZ 7UL
#define TEST_WDMKIT_SERVICE ((HKEY)7)
#define TEST_SESSION_MANAGER ((HKEY)8)
static const char *serviceImage, *busyProgram;
static const char *pendingRename;
int strnicmp(const char *a,const char *b,size_t n);
int fseek(FILE *stream,long offset,int origin);
long ftell(FILE *stream);
typedef const char *LPCSTR;
static size_t pendingRenameSize;
#define MOVEFILE_WRITE_THROUGH 8UL
#define ERROR_NOT_SUPPORTED 50UL
#define ERROR_INVALID_PARAMETER 87UL
#define ERROR_CALL_NOT_IMPLEMENTED 120UL
static const char *failFlush, *failMove, *retryMove;
static DWORD retryError;
static int upgradeMoves, retryMoves;
#define KEY_QUERY_VALUE 1UL
#define KEY_SET_VALUE 2UL
#define REG_DWORD 4UL
#define ERROR_MORE_DATA 234L
#define TEST_PENDING_LEVELS ((HKEY)5)
#define TEST_HOST_LEVELS ((HKEY)6)
typedef DWORD REGSAM;
static BOOL hostExists, microsoftKmdf;
#ifdef WK_INSTALL_MAINT_TEST
static LONG kmdfRouteOpenError;
#endif
#define TEST_KMDF_ROUTE ((HKEY)122)
static const char *hostServiceMark;
static DWORD pendingApproximate, hostWdm, hostApproximate;
static DWORD pendingSetupApproximate, hostSetupApproximate;
enum { LEVEL_WDM, LEVEL_APPROXIMATE };
static BOOL zeroLevel[2][2];


static DWORD *setupRecord(HKEY key,const char *name)
{
    if (!strcmp(name,"SetupWdmApproximate"))
        return key==TEST_HOST_LEVELS ? &hostSetupApproximate : &pendingSetupApproximate;
    return NULL;
}
static int levelChanges, hostAccesses;
static const char *failLevelWrite, *failLevelDelete;

LONG RegDeleteValueA(HKEY h,const char *name);
LONG RegQueryValueExA(HKEY h,const char *name,DWORD *reserved,DWORD *type,BYTE *data,DWORD *size);
#include "install_maintenance_levels.h"


#endif
extern int snprintf(char *out, size_t cap, const char *format, ...);
#include "../gui/install.c"

/* The one C library function this harness prints with; stdio.h is left out
 * because FILE here is the run time's type. */
extern int printf(const char *format, ...);
extern int sprintf(char *out, const char *format, ...);

#define KITDIR "C:\\WINDOWS\\WINWDM"


#ifdef _WIN32
#define KERNEL_NAME "WINWDM.SYS"
#else
#define KERNEL_NAME "WINWDM.386"
#endif

#define FS_FILES 40
#define FS_DIRS 8
#define FS_LOG 64
#define FS_STREAMS 4

typedef struct {
    char path[PATH_CAP];
    char prev[PATH_CAP];    /* the path before its last move, logged with its removal */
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
/* The file handles CreateFileA gives on the fake disk. */
#define FAKE_HANDLES 4
static struct { int used; char path[PATH_CAP]; size_t pos; } fakeHandles[FAKE_HANDLES];

static FsFile fsFiles[FS_FILES];
static int fsFileCount;
static FsPath fsDirs[FS_DIRS];
static int fsDirCount;

static FsPath removed[FS_LOG];
static int removedCount;
/* The earlier path of each removed file that had been moved: a layer is
 * deleted at a private name it was moved to. */
static FsPath removedFrom[FS_LOG];
static int removedFromCount;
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
#define TEST_DIAG_KEY TEST_ARP_KEY "\\Diagnostics"
#define TEST_DIAG_HANDLE ((HKEY)7)
#define TEST_DIAG_CHILD_HANDLE ((HKEY)8)
#define TEST_LOG_FILE "C:\\WINDOWS\\WINWDM.LOG"
#define TEST_OLD_LOG_FILE "C:\\WINDOWS\\WINWDM.OLD"
static BOOL diagExists, diagChildExists;
static DWORD diagTrace;
static BOOL logsRemovedBeforeArp;
static DWORD osVersion;
static const char *windowsDir;
static int arpExists, arpHandleOpen, arpCreates, arpWrites, arpDeletes;
static int arpCreateFails, arpFailWrite, arpDeleteFails;
static char arpDisplay[PATH_CAP], arpCommand[PATH_CAP], arpPublisher[PATH_CAP];
static int arpQueryFails;
/* A value as the NT registry holds it (UTF-16), when it is not plain ASCII. */
static BYTE arpRaw[3][PATH_CAP*2];
static DWORD arpRawSize[3], arpRawType[3];
static int arpRawSet[3];
/* A present UninstallString of no bytes, and its type. */
static int arpCommandEmpty;
static DWORD arpCommandType;
#define TEST_NEW_LOG_FILE "C:\\WINDOWS\\WINWDM.NEW"
#define TEST_BAK_LOG_FILE "C:\\WINDOWS\\WINWDM.BAK"
#endif
#if defined(_WIN32) && !defined(WK_INSTALL_MAINT_TEST)
BOOL WkClearSetupChoice(void)
{
    if (optionSaved!=2) return TRUE;
    return WkApproximateChoice(FALSE,2);
}
#endif
BOOL WkApproximateChoice(BOOL install, unsigned choice)
{
    if (optionFail || (!install && optionDeleteFail)) return FALSE;
    if (install) optionSaved=(int)choice;
    else if (optionSaved==(int)(choice ? choice : 1)) optionSaved=0;
#ifdef WK_INSTALL_MAINT_TEST
    pendingApproximate=optionSaved;
#endif
    return TRUE;
}
static char failWriteName[PATH_CAP];
static char wrongWriteName[PATH_CAP];   /* takes every byte and stores another first one */
static char shortWriteName[PATH_CAP];   /* opened, then its write falls short */
static char failMkdirName[PATH_CAP];
static char failRemoveName[PATH_CAP];
/* A file whose attributes cannot be read (access denied), as GetFileAttributes
 * answers for a file it may not query; access() then fails as well. */
static char failAttrName[PATH_CAP];
static int tempCounter;
static DWORD lastError;
static int driverCalls, groupCalls;
static int failures;
/* Program Manager items requested across the runs in a test case. */
#define GROUP_ITEMS 24
static char groupItems[GROUP_ITEMS][PATH_CAP];
static int groupItemCount;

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
    file->prev[0]=0;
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
    removedCount=0; removedFromCount=0; goneCount=0; messageCount=0;
    failGroup=FALSE; failService=FALSE;
#ifdef WK_INSTALL_TRACE
    recoveredGroup=FALSE;
#endif
#ifdef WK_INSTALL_MAINT_TEST
    levelChanges=hostAccesses=0;
    failFlush=failMove=retryMove=NULL;
    serviceImage="\\SystemRoot\\WINWDM\\WINWDM.SYS";
    busyProgram=pendingRename=NULL;
    spaceClusters=500;
    pendingRenameSize=0;
    retryError=0;
    upgradeMoves=retryMoves=0;
    hostExists=microsoftKmdf=FALSE;
    hostServiceMark=NULL;
    failLevelWrite=failLevelDelete=NULL;
    pendingApproximate=hostWdm=hostApproximate=0;
    memset(zeroLevel,0,sizeof(zeroLevel));
    pendingSetupApproximate=hostSetupApproximate=0;
    optionSaved=0;
#endif
#ifdef _WIN32
    savedWdm=0;
    failSaveLevels=FALSE;
    osVersion=0x3303UL;
    windowsDir="C:\\WINDOWS";
    arpExists=0; arpHandleOpen=0; arpCreates=0; arpWrites=0; arpDeletes=0;
    arpCreateFails=0; arpFailWrite=0; arpDeleteFails=0;
    arpDisplay[0]=0; arpCommand[0]=0; arpPublisher[0]=0; arpQueryFails=0;
    arpCommandEmpty=0; arpCommandType=REG_SZ; failClearLevels=FALSE;
    memset(arpRawSet,0,sizeof(arpRawSet));
    diagExists=diagChildExists=FALSE;
    diagTrace=0;
    logsRemovedBeforeArp=FALSE;
#endif
    failWriteName[0]=0; failMkdirName[0]=0; shortWriteName[0]=0; wrongWriteName[0]=0;
    failRemoveName[0]=0; tempCounter=0; lastError=ERROR_ACCESS_DENIED; failAttrName[0]=0;
    driverCalls=0; groupCalls=0; groupItemCount=0;
    for (i=0;i<FS_STREAMS;++i) streams[i].used=0;
    for (i=0;i<FAKE_HANDLES;++i) fakeHandles[i].used=0;
    seedFile("C:\\KIT\\SETUP.EXE");
    seedFile("C:\\KIT\\WINWDM.SYS");
#ifdef WK_INSTALL_MAINT_TEST
    seedFile("C:\\KIT\\W110.SYS");
#endif
    seedFile("C:\\KIT\\WINWDM.386");
    seedFile("C:\\KIT\\INFO.EXE");
    seedFile("C:\\KIT\\UNINST.EXE");
#ifdef _WIN32
    seedFile("C:\\KIT\\HOSTCTL.EXE");
    /* RDC INF Converter beside the wizard in the kit. */
    seedFile("C:\\KIT\\INFCONV.EXE");
    seedFile("C:\\KIT\\INFCONVC.EXE");
#endif
    seedFile("C:\\KIT\\host\\WDMHOST.SYS");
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

#ifdef WK_INSTALL_MAINT_TEST
int fseek(FILE *stream,long offset,int origin)
{
    FsFile *file=findFile(stream->path);
    if (!file || offset || origin!=SEEK_END) return -1;
    stream->pos=file->size;
    return 0;
}

long ftell(FILE *stream)
{
    return (long)stream->pos;
}
#endif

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
    if (want && wrongWriteName[0] && samePath(s->path,wrongWriteName)) file->data[file->size]^=1;
    file->size+=want;
    return count;
}

int ferror(FILE *s)
{
    return s ? s->bad : 0;
}

static int removeFile(const char *path)
{
    int i;
#ifdef _WIN32
    if (arpExists && (samePath(path,TEST_LOG_FILE) || samePath(path,TEST_OLD_LOG_FILE)))
        logsRemovedBeforeArp=TRUE;
#endif
    if (failRemoveName[0] && samePath(path,failRemoveName) && findFile(path)) return -1;
    for (i=0;i<fsFileCount;++i) {
        if (samePath(fsFiles[i].path,path)) {
            if (removedCount<FS_LOG) logPath(removed[removedCount++].path,path);
            if (fsFiles[i].prev[0] && removedFromCount<FS_LOG) logPath(removedFrom[removedFromCount++].path,fsFiles[i].prev);
            fsFiles[i]=fsFiles[--fsFileCount];
            return 0;
        }
    }
    return -1;
}

int remove(const char *path)
{
    int gone=removeFile(path);
    return gone;
}

int access(const char *path,int mode)
{
    (void)mode;
    if (failAttrName[0] && samePath(path,failAttrName)) return -1;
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
    if (failAttrName[0] && samePath(path,failAttrName)) return 5;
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
    /* As the system does when the buffer is too small: the size needed. */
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
UINT GetSystemDirectory(char *dir,UINT cap)
{
    static const char system[]="C:\\WINDOWS\\SYSTEM32";
    if (cap<sizeof(system)) return sizeof(system);
    strcpy(dir,system);
    return sizeof(system)-1;
}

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
        DWORD *record=setupRecord(h,name);
        if (failLevelWrite && !strcmp(name,failLevelWrite)) return ERROR_ACCESS_DENIED;
        check(size==sizeof(value),"write a four-byte level");
        memcpy(&value,data,sizeof(value));
        if (record) { *record=value; return ERROR_SUCCESS; }
        if (!strcmp(name,"WdmMaxLevel")) {
            if (h==TEST_HOST_LEVELS) hostWdm=value;
            else savedWdm=value;
            zeroLevel[h==TEST_HOST_LEVELS][LEVEL_WDM]=value==0;
        } else if (!strcmp(name,"WdmApproximate")) {
            if (h==TEST_HOST_LEVELS) hostApproximate=value;
            else pendingApproximate=value;
            zeroLevel[h==TEST_HOST_LEVELS][LEVEL_APPROXIMATE]=value==0;
        } else {
            check(0,"write a recognized level");
            return ERROR_ACCESS_DENIED;
        }
        ++levelChanges;
        return ERROR_SUCCESS;
    }
#endif
    check(h==TEST_ARP_HANDLE && arpHandleOpen,"write to the open uninstall key");
    if (!strcmp(name,"UninstallString") && !size) {
        /* Only a rollback restores a value of no bytes. */
        check(reserved==0,"restore a value of no bytes");
        if (++arpWrites==arpFailWrite) return ERROR_ACCESS_DENIED;
        arpCommand[0]=0; arpCommandEmpty=1; arpCommandType=type;
        return ERROR_SUCCESS;
    }
    check(reserved==0 && type==REG_SZ && size==strlen((const char *)data)+1,
          "write a terminated REG_SZ value");
    if (!strcmp(name,"UninstallString")) { arpCommandEmpty=0; arpRawSet[0]=0; }
    if (!strcmp(name,"DisplayName")) arpRawSet[1]=0;
    if (!strcmp(name,"Publisher")) arpRawSet[2]=0;
    if (++arpWrites==arpFailWrite) return ERROR_ACCESS_DENIED;
    if (!strcmp(name,"DisplayName")) logPath(arpDisplay,(const char *)data);
    else if (!strcmp(name,"UninstallString")) logPath(arpCommand,(const char *)data);
    else if (!strcmp(name,"Publisher")) logPath(arpPublisher,(const char *)data);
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

/* A name made new in a folder of the fake disk, as Windows makes it with
 * unique 0: the file is created, never one that is there. Elsewhere (the
 * system's temporary folder, which the fake disk has not) it fails. */
UINT GetTempFileNameA(const char *dir,const char *prefix,UINT unique,char *name)
{
    char made[PATH_CAP];
    (void)unique;
    /* The system's DRIVERS folder is always there; the fake disk keeps no
     * folder for it. */
    if (!findDir(dir) && !samePath(dir,"C:\\WINDOWS\\SYSTEM32\\DRIVERS")) return 0;
    do {
        ++tempCounter;
        wsprintf(made,"%s\\%.3s%X.TMP",dir,prefix,(unsigned)tempCounter);
    } while (findFile(made));
    if (!createFile(made)) return 0;
    logPath(name,made);
    return (UINT)tempCounter;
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
    (void)command; (void)child;
    return FALSE;
}

/* File handles on the fake disk let Setup verify the installed host image. */

static int fakeHandle(HANDLE h)
{
    long i=(long)((char *)h-(char *)0)-0x100;
    return i>=0 && i<FAKE_HANDLES && fakeHandles[i].used ? (int)i : -1;
}

HANDLE CreateFileA(const char *path,DWORD access,DWORD share,void *security,DWORD disposition,
                   DWORD flags,HANDLE templ)
{
    int i;
    (void)access; (void)share; (void)security; (void)flags; (void)templ;
    lastError=ERROR_ACCESS_DENIED;
#ifdef WK_INSTALL_MAINT_TEST
    if ((access & GENERIC_WRITE) && busyProgram && samePath(path,busyProgram))
        return INVALID_HANDLE_VALUE;
#endif
    if (disposition==CREATE_NEW) {
        /* Made new, never a file that is there, in a folder that is (the
         * DRIVERS folder always is). */
        char dir[PATH_CAP];
        const char *slash=strrchr(path,'\\');
        if (findFile(path) || !slash) return INVALID_HANDLE_VALUE;
        logPath(dir,path);
        dir[slash-path]=0;
        if (!findDir(dir) && !samePath(dir,"C:\\WINDOWS\\SYSTEM32\\DRIVERS")) return INVALID_HANDLE_VALUE;
        if (failWriteName[0] && samePath(path,failWriteName)) return INVALID_HANDLE_VALUE;
        if (findFile(path) || !createFile(path)) return INVALID_HANDLE_VALUE;
    } else if (disposition==OPEN_EXISTING) {
        if (!findFile(path)) {
            lastError=ERROR_FILE_NOT_FOUND;
            return INVALID_HANDLE_VALUE;
        }
    } else return INVALID_HANDLE_VALUE;
    for (i=0;i<FAKE_HANDLES;++i) {
        if (!fakeHandles[i].used) {
            fakeHandles[i].used=1;
            fakeHandles[i].pos=0;
            logPath(fakeHandles[i].path,path);
            return (HANDLE)((char *)0+0x100+i);
        }
    }
    return INVALID_HANDLE_VALUE;
}

BOOL ReadFile(HANDLE h,void *data,DWORD size,DWORD *read,void *overlapped)
{
    int i=fakeHandle(h);
    FsFile *file;
    size_t n;
    (void)overlapped;
    if (i<0 || !(file=findFile(fakeHandles[i].path))) return FALSE;
    n=file->size-fakeHandles[i].pos;
    if (n>size) n=size;
    memcpy(data,file->data+fakeHandles[i].pos,n);
    fakeHandles[i].pos+=n;
    *read=(DWORD)n;
    return TRUE;
}

static LONG setFileDisposition(HANDLE h,void *status,void *data,DWORD size,DWORD kind)
{
    int i=fakeHandle(h);
    (void)status;
    if (i<0 || size!=1 || kind!=13 || *(BYTE *)data!=1) return -1;
    return removeFile(fakeHandles[i].path) ? -1 : 0;
}

#ifdef WK_INSTALL_MAINT_TEST
static BOOL diskSpace(const char *root,DWORD *sectors,DWORD *bytes,DWORD *available,DWORD *total)
{
    check(samePath(root,"C:\\"),"check space on the kit volume");
    *sectors=1;
    *bytes=512;
    *available=spaceClusters;
    *total=1000;
    return TRUE;
}

static BOOL flushFile(HANDLE h)
{
    int i=fakeHandle(h);
    return i>=0 && (!failFlush || !samePath(fakeHandles[i].path,failFlush));
}
#endif

HANDLE GetModuleHandleA(const char *name)
{
#ifdef WK_INSTALL_MAINT_TEST
    if (!strcmp(name,"KERNEL32.DLL")) return (HANDLE)2;
#endif
    return !strcmp(name,"NTDLL.DLL") ? (HANDLE)1 : NULL;
}

FARPROC GetProcAddress(HANDLE module,const char *name)
{
#ifdef WK_INSTALL_MAINT_TEST
    if (module==(HANDLE)2 && !strcmp(name,"FlushFileBuffers"))
        return (FARPROC)(void (*)(void))flushFile;
    if (module==(HANDLE)2 && !strcmp(name,"GetDiskFreeSpaceA"))
        return (FARPROC)(void (*)(void))diskSpace;
#endif
    return module && !strcmp(name,"NtSetInformationFile") ? setFileDisposition : NULL;
}

/* Written at the handle's place; a write to shortWriteName fails part way. */
BOOL WriteFile(HANDLE h,const void *data,DWORD size,DWORD *written,void *overlapped)
{
    int i=fakeHandle(h);
    FsFile *file;
    (void)overlapped;
    *written=0;
    if (i<0 || !(file=findFile(fakeHandles[i].path))) return FALSE;
    if (shortWriteName[0] && samePath(fakeHandles[i].path,shortWriteName)) {
        /* One byte written at the handle's place, then the failure. */
        if (size>1 && fakeHandles[i].pos+1<=sizeof(file->data)) {
            file->data[fakeHandles[i].pos++]='x';
            if (fakeHandles[i].pos>file->size) file->size=fakeHandles[i].pos;
            *written=1;
        }
        return FALSE;
    }
    if (fakeHandles[i].pos+size>sizeof(file->data)) return FALSE;
    memcpy(file->data+fakeHandles[i].pos,data,size);
    fakeHandles[i].pos+=size;
    if (fakeHandles[i].pos>file->size) file->size=fakeHandles[i].pos;
    *written=size;
    return TRUE;
}

BOOL CloseHandle(HANDLE h)
{
    int i=fakeHandle(h);
    if (i>=0) fakeHandles[i].used=0;
    return TRUE;
}

DWORD GetLastError(void)
{
    return lastError;
}

/* A move on the fake disk: never over a file that is there unless asked to
 * replace it (MOVEFILE_REPLACE_EXISTING, 1), as Windows has it. */
BOOL MoveFileExA(char *from,char *to,DWORD flags)
{
    FsFile *file;
    if (!from || !to) return FALSE;
#ifdef WK_INSTALL_MAINT_TEST
    if (flags & MOVEFILE_REPLACE_EXISTING) ++upgradeMoves;
    if (retryMove && samePath(from,retryMove)) {
        if (flags==(MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) {
            lastError=retryError;
            return FALSE;
        }
        check(flags==MOVEFILE_REPLACE_EXISTING,"fallback only drops write-through");
        ++retryMoves;
    }
    if (failMove && samePath(from,failMove)) {
        lastError=ERROR_ACCESS_DENIED;
        return FALSE;
    }
#endif
    file=findFile(from);
    if (!file) return FALSE;
    if (findFile(to)) {
        /* A file that cannot be deleted (in use) cannot be replaced. */
        if (!(flags & 1) || removeFile(to)) return FALSE;
        file=findFile(from);
    }
    logPath(file->prev,from);
    logPath(file->path,to);
    return TRUE;
}

UINT WinExec(const char *command,UINT show)
{
    (void)command; (void)show;
    return 0;
}


#ifdef _WIN32

#ifdef WK_INSTALL_MAINT_TEST
LONG RegDeleteValueA(HKEY h,const char *name)
{
    DWORD *record=setupRecord(h,name);
    if (failLevelDelete && !strcmp(name,failLevelDelete)) return ERROR_ACCESS_DENIED;
    if (record) {
        if (!*record) return ERROR_FILE_NOT_FOUND;
        *record=0;
        return ERROR_SUCCESS;
    }
    if (!strcmp(name,"WdmMaxLevel")) {
        DWORD old=h==TEST_HOST_LEVELS ? hostWdm : savedWdm;
        if (!old && !zeroLevel[h==TEST_HOST_LEVELS][LEVEL_WDM]) return ERROR_FILE_NOT_FOUND;
        if (h==TEST_HOST_LEVELS) hostWdm=0;
        else savedWdm=0;
        zeroLevel[h==TEST_HOST_LEVELS][LEVEL_WDM]=FALSE;
        return ERROR_SUCCESS;
    }
    if (!strcmp(name,"WdmApproximate")) {
        unsigned key=h==TEST_HOST_LEVELS;
        if (!(key ? hostApproximate : pendingApproximate) && !zeroLevel[key][LEVEL_APPROXIMATE])
            return ERROR_FILE_NOT_FOUND;
        if (key) hostApproximate=0;
        else pendingApproximate=0;
        zeroLevel[key][LEVEL_APPROXIMATE]=FALSE;
    } else return ERROR_FILE_NOT_FOUND;
    return ERROR_SUCCESS;
}

LONG RegQueryValueExA(HKEY h,const char *name,DWORD *reserved,DWORD *type,BYTE *data,DWORD *size)
{
    DWORD value, *record;
    (void)reserved;
    if (h==TEST_WDMKIT_SERVICE || h==TEST_SESSION_MANAGER) {
        const char *text=h==TEST_WDMKIT_SERVICE ? serviceImage : pendingRename;
        size_t n;
        if (!text) return ERROR_FILE_NOT_FOUND;
        n=h==TEST_WDMKIT_SERVICE ? strlen(text)+1 : pendingRenameSize;
        if (*size<n) return ERROR_MORE_DATA;
        memcpy(data,text,n);
        *size=n;
        *type=h==TEST_WDMKIT_SERVICE ? REG_EXPAND_SZ : REG_MULTI_SZ;
        return ERROR_SUCCESS;
    }
    if (h==TEST_KMDF_ROUTE) {
        if (strcmp(name,"Route")) return ERROR_FILE_NOT_FOUND;
        check(*size>=10,"Microsoft route fits the registry buffer");
        memcpy(data,"microsoft",10);
        *type=REG_SZ;
        *size=10;
        return ERROR_SUCCESS;
    }

    record=setupRecord(h,name);
    check(h==TEST_PENDING_LEVELS || h==TEST_HOST_LEVELS,"query a level key");
    if (!strcmp(name,"UninstallString") || !strcmp(name,"DisplayName") ||
        !strcmp(name,"Publisher")) return ERROR_FILE_NOT_FOUND;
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
    if (record) {
        if (!*record) return ERROR_FILE_NOT_FOUND;
        value=*record;
    } else {
        unsigned key=h==TEST_HOST_LEVELS, slot;
        if (!strcmp(name,"WdmMaxLevel")) {
            slot=LEVEL_WDM;
            value=key ? hostWdm : savedWdm;
        } else if (!strcmp(name,"WdmApproximate")) {
            slot=LEVEL_APPROXIMATE;
            value=key ? hostApproximate : pendingApproximate;
        } else return ERROR_FILE_NOT_FOUND;
        if (!value && !zeroLevel[key][slot]) return ERROR_FILE_NOT_FOUND;
    }
    if (type) *type=REG_DWORD;
    if (data && *size<sizeof(value)) {
        *size=sizeof(value);
        return ERROR_MORE_DATA;
    }
    if (data) memcpy(data,&value,sizeof(value));
    *size=sizeof(value);
    return ERROR_SUCCESS;
}

LONG RegQueryValueExW(HKEY h,const WCHAR *name,DWORD *reserved,DWORD *type,BYTE *data,DWORD *size)
{
    (void)name; (void)reserved; (void)type; (void)data; (void)size;
    check(h==TEST_PENDING_LEVELS,"query the uninstall key");
    return ERROR_FILE_NOT_FOUND;
}

LONG RegSetValueExW(HKEY h,const WCHAR *name,DWORD reserved,DWORD type,const BYTE *data,DWORD size)
{
    (void)h; (void)name; (void)reserved; (void)type; (void)data; (void)size;
    check(0,"no earlier value to restore in maintenance");
    return ERROR_ACCESS_DENIED;
}
#elif defined(_WIN32)
static char *arpValue(const char *name)
{
    if (!strcmp(name,"UninstallString")) return arpCommand;
    if (!strcmp(name,"DisplayName")) return arpDisplay;
    check(!strcmp(name,"Publisher"),"name a recognized Add/Remove Programs value");
    return arpPublisher;
}

LONG RegQueryValueExA(HKEY h,const char *name,DWORD *reserved,DWORD *type,BYTE *data,DWORD *size)
{
    const char *value;
    DWORD len;
    (void)reserved;
    check(h==TEST_ARP_HANDLE && arpHandleOpen,"query the open uninstall key");
    if (arpQueryFails) return ERROR_ACCESS_DENIED;
    if (!strcmp(name,"UninstallString") && arpCommandEmpty) {
        *size=0;
        *type=arpCommandType;
        return ERROR_SUCCESS;
    }
    value=arpValue(name);
    if (!value[0]) return ERROR_FILE_NOT_FOUND;
    len=strlen(value)+1;
    if (len>*size) return 234L;  /* ERROR_MORE_DATA */
    memcpy(data,value,len);
    *size=len;
    *type=REG_SZ;
    return ERROR_SUCCESS;
}

LONG RegDeleteValueA(HKEY h,const char *name)
{
    char *value;
    check(h==TEST_ARP_HANDLE && arpHandleOpen,"delete a value of the open uninstall key");
    value=arpValue(name);
    if (!strcmp(name,"UninstallString") && arpRawSet[0]) { arpRawSet[0]=0; return ERROR_SUCCESS; }
    if (!strcmp(name,"DisplayName") && arpRawSet[1]) { arpRawSet[1]=0; return ERROR_SUCCESS; }
    if (!strcmp(name,"Publisher") && arpRawSet[2]) { arpRawSet[2]=0; return ERROR_SUCCESS; }
    if (!strcmp(name,"UninstallString") && arpCommandEmpty) {
        arpCommandEmpty=0;
        return ERROR_SUCCESS;
    }
    if (!value[0]) return ERROR_FILE_NOT_FOUND;
    value[0]=0;
    return ERROR_SUCCESS;
}

static int arpIndexW(const WCHAR *name)
{
    char ascii[32];
    int i;
    for (i=0;i<31 && name[i];++i) ascii[i]=(char)name[i];
    ascii[i]=0;
    if (!strcmp(ascii,"UninstallString")) return 0;
    if (!strcmp(ascii,"DisplayName")) return 1;
    check(!strcmp(ascii,"Publisher"),"name a recognized Add/Remove Programs value");
    return 2;
}

static char *arpString(int i)
{
    return i==0 ? arpCommand : i==1 ? arpDisplay : arpPublisher;
}

LONG RegQueryValueExW(HKEY h,const WCHAR *name,DWORD *reserved,DWORD *type,BYTE *data,DWORD *size)
{
    int i=arpIndexW(name);
    const char *value=arpString(i);
    DWORD len,k;
    (void)reserved;
    check(h==TEST_ARP_HANDLE && arpHandleOpen,"query the open uninstall key");
    if (arpQueryFails) return ERROR_ACCESS_DENIED;
    if (arpRawSet[i]) {
        if (arpRawSize[i]>*size) return 234L;  /* ERROR_MORE_DATA */
        memcpy(data,arpRaw[i],arpRawSize[i]);
        *size=arpRawSize[i];
        *type=arpRawType[i];
        return ERROR_SUCCESS;
    }
    if (i==0 && arpCommandEmpty) {
        *size=0;
        *type=arpCommandType;
        return ERROR_SUCCESS;
    }
    if (!value[0]) return ERROR_FILE_NOT_FOUND;
    len=(strlen(value)+1)*2;
    if (len>*size) return 234L;
    for (k=0;k<len/2;++k) { data[2*k]=(BYTE)value[k]; data[2*k+1]=0; }
    *size=len;
    *type=REG_SZ;
    return ERROR_SUCCESS;
}

LONG RegSetValueExW(HKEY h,const WCHAR *name,DWORD reserved,DWORD type,const BYTE *data,DWORD size)
{
    int i=arpIndexW(name);
    char *value=arpString(i);
    DWORD k;
    int ascii=size%2==0;
    check(h==TEST_ARP_HANDLE && arpHandleOpen && reserved==0,"restore into the open uninstall key");
    check(size<=sizeof(arpRaw[i]),"restore at most what was read");
    if (++arpWrites==arpFailWrite) return ERROR_ACCESS_DENIED;
    memcpy(arpRaw[i],data,size);
    arpRawSize[i]=size;
    arpRawType[i]=type;
    for (k=1;k<size;k+=2) if (data[k] || data[k-1]>=0x80) ascii=0;
    if (i==0) { arpCommandEmpty=!size; arpCommandType=type; }
    if (size && ascii && type==REG_SZ && data[size-2]==0) {
        for (k=0;k<size/2;++k) value[k]=(char)data[2*k];
        arpRawSet[i]=0;
    } else {
        value[0]=0;
        arpRawSet[i]=1;            /* other bytes, or a present empty value */
    }
    return ERROR_SUCCESS;
}
#endif

LONG RegOpenKeyExA(HKEY root,const char *key,DWORD reserved,DWORD access,HKEY *out)
{
    (void)reserved; (void)access;
#ifndef WK_INSTALL_MAINT_TEST
    if (root==HKEY_LOCAL_MACHINE && samePath(key,TEST_ARP_KEY)) {
        check(!arpHandleOpen,"open the uninstall key once");
        if (!arpExists) return ERROR_FILE_NOT_FOUND;
        arpHandleOpen=1;
        *out=TEST_ARP_HANDLE;
        return ERROR_SUCCESS;
    }
#endif
    if (root==HKEY_LOCAL_MACHINE && samePath(key,TEST_DIAG_KEY)) {
        if (!diagExists) return ERROR_FILE_NOT_FOUND;
        *out=TEST_DIAG_HANDLE;
        return ERROR_SUCCESS;
    }
    if (root==TEST_DIAG_HANDLE && samePath(key,"Child")) {
        if (!diagChildExists) return ERROR_FILE_NOT_FOUND;
        *out=TEST_DIAG_CHILD_HANDLE;
        return ERROR_SUCCESS;
    }
#ifdef WK_INSTALL_MAINT_TEST
    if (samePath(key,"System\\CurrentControlSet\\Services\\WdmKit")) {
        *out=TEST_WDMKIT_SERVICE;
        return ERROR_SUCCESS;
    }
    if (samePath(key,"System\\CurrentControlSet\\Control\\Session Manager")) {
        *out=TEST_SESSION_MANAGER;
        return ERROR_SUCCESS;
    }
    if (samePath(key,WK_WDF_ROOT_A) && kmdfRouteOpenError) return kmdfRouteOpenError;
    if (microsoftKmdf && samePath(key,WK_WDF_ROOT_A)) {
        *out=TEST_KMDF_ROUTE;
        return ERROR_SUCCESS;
    }
    if (samePath(key,TEST_ARP_KEY)) {
        *out=TEST_PENDING_LEVELS;
        return ERROR_SUCCESS;
    }
    if (samePath(key,hostLevels)) {
        ++hostAccesses;
        if (!hostExists) return ERROR_FILE_NOT_FOUND;
        *out=TEST_HOST_LEVELS;
        return ERROR_SUCCESS;
    }
#endif
    return ERROR_FILE_NOT_FOUND;
}

LONG RegEnumKeyExA(HKEY h,DWORD index,char *name,DWORD *n,DWORD *res,DWORD *cls,
                   DWORD *sub,FILETIME *t)
{
    (void)res; (void)cls; (void)sub; (void)t;
    if (h==TEST_DIAG_HANDLE && index==0 && diagChildExists) {
        logPath(name,"Child");
        *n=5;
        return ERROR_SUCCESS;
    }
    return ERROR_NO_MORE_ITEMS;
}
#endif

#ifdef _WIN32
LONG RegDeleteKeyA(HKEY root,const char *key)
{
    if (root==HKEY_LOCAL_MACHINE && samePath(key,TEST_DIAG_KEY)) {
        if (!diagExists) return ERROR_FILE_NOT_FOUND;
        if (diagChildExists) return ERROR_ACCESS_DENIED;
        diagExists=FALSE;
        diagTrace=0;
        return ERROR_SUCCESS;
    }
    if (root==TEST_DIAG_HANDLE && samePath(key,"Child")) {
        if (!diagChildExists) return ERROR_FILE_NOT_FOUND;
        diagChildExists=FALSE;
        return ERROR_SUCCESS;
    }
    if (root==HKEY_LOCAL_MACHINE && samePath(key,TEST_ARP_KEY)) {
        check(!arpHandleOpen,"close the uninstall key before deleting it");
        ++arpDeletes;
        if (arpDeleteFails || diagExists) return ERROR_ACCESS_DENIED;
        if (!arpExists) return ERROR_FILE_NOT_FOUND;
        arpExists=0; arpDisplay[0]=0; arpCommand[0]=0;
        return ERROR_SUCCESS;
    }
    check(0,"delete only the WdmKit uninstall key");
    return ERROR_FILE_NOT_FOUND;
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

#ifdef WK_INSTALL_MAINT_TEST
int strnicmp(const char *a,const char *b,size_t n)
{
    while (n && *a && foldChar(*a)==foldChar(*b)) { --n; ++a; ++b; }
    return n ? foldChar(*a)-foldChar(*b) : 0;
}
#endif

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

BOOL WkGroup(HWND w,const char *dir,BOOL install)
{
    (void)w; (void)dir;
    ++groupCalls;
    if (groupItemCount+4>GROUP_ITEMS) { ++failures; return FALSE; }
    if (install) {
#ifdef WK_INSTALL_TRACE
        if (recoveredGroup)
            WkInstallTrace("CreateGroup retry recovered","[CreateGroup(RDC WinWDM)]",0);
#endif
        logPath(groupItems[groupItemCount++],"RDC WinWDM Info");
        logPath(groupItems[groupItemCount++],"Uninstall RDC WinWDM");
#ifdef _WIN32
        logPath(groupItems[groupItemCount++],"RDC INF Converter");
#endif
    } else logPath(groupItems[groupItemCount++],"DeleteGroup(RDC WinWDM)");
    return (install && failGroup) ? FALSE : TRUE;
}

#ifdef WK_INSTALL_MAINT_TEST
const WK_TARGET_OPTION WkTargets[WK_TARGET_COUNT]={ { 0x110, "1.10", "W110" } };
#else
const WK_TARGET_OPTION WkTargets[WK_TARGET_COUNT]={ { 0, "WINWDM", "WINWDM" } };
#endif

static BOOL runInstall(void)
{
    return WkInstall(0,0,FALSE,0,FALSE);
}


#ifdef _WIN32
#define EXPECTED_BASE_FILES 6
#else
#define EXPECTED_BASE_FILES 3
#endif

static int kitFilesExist(void)
{
#ifdef _WIN32
    if (!findFile(KITDIR "\\HOSTCTL.EXE") || !findFile(KITDIR "\\INFCONV.EXE") ||
        !findFile(KITDIR "\\INFCONVC.EXE")) return 0;
#endif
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
    check(!runInstall(),"install reports failure");
    check(messageCount==1,"one message is shown");
    check(goneCount==1 && samePath(goneDirs[0].path,KITDIR),"only the kit folder is removed");
    check(removedCount==0,"no file is removed");
#ifdef WK_INSTALL_TRACE
    checkTrace("step=copy open destination detail=" KITDIR "\\" KERNEL_NAME " status=5 ");
#endif
}

static void caseMarkerFails(void)
{
    reset();
    strcpy(failWriteName,KITDIR "\\KIT.ID");
    check(!runInstall(),"install reports failure");
    check(goneCount==1 && samePath(goneDirs[0].path,KITDIR),"only the kit folder is removed");
    check(removedCount==EXPECTED_BASE_FILES,"the kit files are removed");
    check(!findFile(KITDIR "\\INFO.EXE"),"INFO.EXE is gone");
}

static void caseRegistrationFails(void)
{
    reset();
    failService=TRUE;
    check(!runInstall(),"install reports failure");
    check(goneCount==1 && samePath(goneDirs[0].path,KITDIR),"only the kit folder is removed");
    check(removedCount==EXPECTED_BASE_FILES+1,"the marker and kit files are removed");
    check(groupCalls==0,"no Program Manager group was made");
}

static void caseGroupFails(void)
{
    reset();
    failGroup=TRUE;
    check(!runInstall(),"install reports failure");
    check(groupCalls==2,"the group is made and then removed");
    check(driverCalls==2,"the driver is registered and then unregistered");
    check(goneCount==1 && samePath(goneDirs[0].path,KITDIR),"only the kit folder is removed");
    check(removedCount==EXPECTED_BASE_FILES+1,"the marker and kit files are removed");
}

#ifdef _WIN32
static void caseUninstallOlderKit(void)
{
    reset();
    check(runInstall(),"install succeeds");
    check(removeFile(KITDIR "\\HOSTCTL.EXE")==0,"simulate an older kit without the collector");
    check(removeFile(KITDIR "\\INFCONV.EXE")==0 && removeFile(KITDIR "\\INFCONVC.EXE")==0,
          "simulate an older kit without the converter");
    check(WkUninstall(0),"an older kit uninstalls");
    check(!findDir(KITDIR),"the older kit folder is removed");
}

/* RDC INF Converter (design record 0111, section 14): both programs are
 * copied from beside the wizard, the Program Manager group names the window
 * program, a failed copy takes back what was written, and Uninstall removes
 * both. */
static void caseConverter(void)
{
    FsFile *placed, *bundled;
    reset();
    check(runInstall(),"install succeeds");
    placed=findFile(KITDIR "\\INFCONV.EXE");
    bundled=findFile("C:\\KIT\\INFCONV.EXE");
    check(placed && bundled && placed->size==bundled->size &&
          !memcmp(placed->data,bundled->data,placed->size),"INFCONV.EXE is the wizard's sibling copy");
    check(findFile(KITDIR "\\INFCONVC.EXE")!=NULL,"INFCONVC.EXE is placed");
    check(groupAsked("RDC INF Converter"),"the group names RDC INF Converter");
    check(WkUninstall(0),"uninstall succeeds");
    check(!findFile(KITDIR "\\INFCONV.EXE") && !findFile(KITDIR "\\INFCONVC.EXE"),
          "uninstall removes both converter programs");

    reset();
    strcpy(failWriteName,KITDIR "\\INFCONVC.EXE");
    check(!runInstall(),"a failed converter copy fails the install");
    check(!findFile(KITDIR "\\INFCONV.EXE") && !findFile(KITDIR "\\INFO.EXE"),
          "the files written before it are taken back");
    check(goneCount==1 && samePath(goneDirs[0].path,KITDIR),"only the kit folder is removed");
    check(findFile("C:\\KIT\\INFCONV.EXE")!=NULL,"the kit's own copy is kept");
}
#endif

static void caseSucceeds(void)
{
    reset();
    check(runInstall(),"install succeeds");
    check(goneCount==0,"nothing is removed");
    check(kitFilesExist(),"the kit files and marker are in place");
#ifdef WK_INSTALL_TRACE
    check(!findFile(TRACE_PATH),"a successful install writes no failure trace");
#endif
    check(groupAsked("RDC WinWDM Info") && groupAsked("Uninstall RDC WinWDM"),
          "the group contains Info and Uninstall");
}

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
    check(WkInstall(0,0,TRUE,0,FALSE),"opt-in install succeeds");
    check(optionSaved,"opt-in saved in kit settings");
    check(WkUninstall(0),"opt-in uninstall succeeds");
    check(!optionSaved,"uninstall removes setup choice");
    reset(); optionSaved=0; failGroup=TRUE;
    check(!WkInstall(0,0,TRUE,0,FALSE),"opt-in group failure");
    check(!optionSaved,"rollback removes setup choice");
    reset(); optionSaved=0; optionFail=1;
    check(!WkInstall(0,0,TRUE,0,FALSE),"option write failure rolls back");
    check(!findFile(KITDIR "\\KIT.ID"),"failed option write removes marker");
    optionFail=0;
    reset(); optionSaved=0;
    check(WkInstall(0,0,FALSE,0,FALSE),"unticked option install");
    check(!optionSaved,"unticked option writes nothing");
    optionSaved=1;
    check(WkUninstall(0),"unticked uninstall succeeds");
    check(optionSaved,"unticked uninstall keeps an existing choice");
#ifdef WK_SETUP
    reset(); optionSaved=0;
    strcpy(failAttrName,KITDIR "\\WDM120.ID");
    check(WkInstall(0,0,-1,0,TRUE),"an unspecified opt-in skips the marker probe");
    check(!optionSaved && !findFile(KITDIR "\\WDM120.ID"),"an unspecified opt-in writes no marker or choice");
    reset(); optionSaved=0;
    strcpy(failAttrName,KITDIR "\\WDM120.ID");
    check(!WkInstall(0,0,1,0,TRUE) && WkInstallExitCode()==2,
          "an explicit opt-in refuses when its marker cannot be checked");
#endif
    reset(); optionSaved=0;
    strcpy(failWriteName,KITDIR "\\WDM120.ID");
    check(!WkInstall(0,0,TRUE,0,FALSE),"option marker failure rolls back");
    check(!optionSaved,"marker failure removes choice");
    /* The marker is written before the choice: with the marker's write
     * failing and the choice's removal failing too, no choice is left that
     * Uninstall could not own. */
    reset(); optionSaved=0; optionDeleteFail=1;
    strcpy(failWriteName,KITDIR "\\WDM120.ID");
    check(!WkInstall(0,0,TRUE,0,FALSE),"option marker failure with a stuck choice rolls back");
    check(!optionSaved,"no choice saved before its marker");
    optionDeleteFail=0;
    /* A marker opened and then written short: the rollback removes it. */
    reset(); optionSaved=0;
    strcpy(shortWriteName,KITDIR "\\WDM120.ID");
    check(!WkInstall(0,0,TRUE,0,FALSE),"a short marker write rolls back");
    check(findFile(KITDIR "\\WDM120.ID")==0,"a short marker write leaves no marker");
    check(!optionSaved,"a short marker write saves no choice");
    reset(); optionSaved=0; failGroup=TRUE; optionDeleteFail=1;
    check(!WkInstall(0,0,TRUE,0,FALSE),"choice rollback failure is reported");
    check(findFile(KITDIR "\\KIT.ID")!=0,"failed rollback retains kit marker");
    check(findFile(KITDIR "\\WDM120.ID")!=0,"failed rollback retains choice marker");
    optionDeleteFail=0; failGroup=FALSE;
    check(WkUninstall(0),"choice cleanup can be retried");
    check(!optionSaved,"retry removes the choice");
    reset(); optionSaved=0; failGroup=TRUE;
    strcpy(failRemoveName,KITDIR "\\WDM120.ID");
    check(!WkInstall(0,0,TRUE,0,FALSE),"ownership marker rollback failure is reported");
    check(findFile(KITDIR "\\KIT.ID")!=0,"failed marker cleanup retains kit marker");
    failRemoveName[0]=0; failGroup=FALSE;
    check(WkUninstall(0),"marker cleanup can be retried");
#endif
}
#ifdef _WIN32
static void levelCases(void)
{
    reset();
    check(WkInstall(0,0,FALSE,0x105,FALSE),"WDM 1.05 install succeeds");
    check(WkUninstall(0) && !savedWdm,"removal clears staged ceilings");
    reset(); osVersion=4; failSaveLevels=TRUE; savedWdm=0x105;
    check(!WkInstall(0,0,FALSE,0x110,FALSE),"ceiling write failure is reported");
    check(!findFile(KITDIR "\\KIT.ID"),"ceiling write failure rolls back the kit");
    check(savedWdm==0x105 && !arpWrites && !arpDeletes,
          "refused levels are preserved and Add/Remove Programs is untouched");
    savedWdm=0; failSaveLevels=FALSE;

    reset(); osVersion=4; arpCreateFails=1;
    check(!WkInstall(0,0,FALSE,0x105,FALSE),
          "Add/Remove Programs failure fails install with a ceiling");
    check(!savedWdm && !findFile(KITDIR "\\KIT.ID"),
          "Add/Remove Programs failure rolls back the new ceiling and kit");
}

static void caseArpVersions(void)
{
    reset();
    check(runInstall() && WkUninstall(0),"NT 3.51 install and uninstall succeed");
    check(!arpCreates && !arpWrites && !arpDeletes,"NT 3.51 never touches the ARP entry");

    reset();
    osVersion=0xC0000004UL;
    check(!runInstall(),"the NT wizard refuses to install on Windows 95");
    check(!arpCreates && !arpWrites && !driverCalls && !findDir(KITDIR),
          "a refused install changes nothing");
    /* The NT service's removal; Windows 95, 98 and Me remove through DESKTOP,
     * whose removal retires the 9x log first (record 0093). */
    reset();
    check(runInstall(),"an NT 3.51 install to remove under a Windows 95 version");
    osVersion=0xC0000004UL;
    {
        int calls=driverCalls;
        check(!WkUninstall(0),"the NT wizard refuses removal on Windows 95");
        check(driverCalls==calls && findFile(KITDIR "\\KIT.ID") && findFile(KITDIR "\\" KERNEL_NAME),
              "a refused removal changes nothing");
    }

    reset();
    osVersion=0x00040004UL;
    windowsDir="C:\\Windows NT";
    check(runInstall(),"NT 4.0 install succeeds");
    check(arpExists && !arpHandleOpen && arpWrites==3,"NT 4.0 publishes the entry and closes the key");
    check(!strcmp(arpDisplay,"RDC WinWDM"),"the display name is RDC WinWDM");
    check(!strcmp(arpCommand,"\"C:\\Windows NT\\WINWDM\\UNINST.EXE\""),
          "the command invokes the installed uninstaller with the path quoted");
    check(WkUninstall(0) && !arpExists && arpDeletes==1,"NT 4.0 uninstall removes the entry");

    reset();
    osVersion=5;
    check(!runInstall() && !arpExists && !driverCalls,
          "the NT wizard refuses a later NT install before changing the kit");
    check(WkInstallExitCode()==2,"the NT wizard reports an unavailable system");

    reset();
    osVersion=5;
    installExitCode=1;
    check(!WkCheckSetupSystem(0,TRUE) && WkInstallExitCode()==2,
          "the early wizard guard sets the unavailable exit code");

    reset();
    osVersion=4;
    check(runInstall() && arpExists,"NT 4.0 publishes the entry");
    arpExists=0;
    check(WkUninstall(0) && arpDeletes==1,"uninstall accepts an absent entry");
}

static void caseDiagnosticsUninstall(void)
{
    reset();
    osVersion=4;
    check(runInstall(),"install before removing Diagnostics");
    diagExists=diagChildExists=TRUE;
    diagTrace=7;
    check(WkUninstall(0),"uninstall succeeds with a Diagnostics tree");
    check(!diagExists && !diagChildExists && !diagTrace && !arpExists,
          "uninstall removes Diagnostics, its child, its Trace value and the kit key");
}

static void caseDiagnosticsRollback(void)
{
    reset();
    osVersion=4;
    arpExists=diagExists=TRUE;
    diagTrace=5;
    strcpy(arpCommand,"\"D:\\OLDKIT\\UNINST.EXE\"");
    arpFailWrite=2;
    check(!runInstall(),"a registry write failure fails the upgrade");
    check(arpExists && diagExists && diagTrace==5 && !arpDeletes,
          "rollback preserves the existing Diagnostics Trace value and kit key");
    check(!strcmp(arpCommand,"\"D:\\OLDKIT\\UNINST.EXE\"") && !arpDisplay[0] && !arpPublisher[0],
          "rollback restores the earlier UninstallString and removes the values it added");

    /* The same with no Diagnostics: the earlier entry is kept, not deleted. */
    reset();
    osVersion=4;
    arpExists=TRUE;
    strcpy(arpCommand,"\"D:\\OLDKIT\\UNINST.EXE\"");
    strcpy(arpDisplay,"Old kit");
    arpFailWrite=3;
    check(!runInstall(),"a late registry write failure fails the upgrade");
    check(arpExists && !arpDeletes && !strcmp(arpCommand,"\"D:\\OLDKIT\\UNINST.EXE\"") &&
          !strcmp(arpDisplay,"Old kit") && !arpPublisher[0],
          "rollback gives the earlier entry its values back");
    check(!findDir(KITDIR),"the upgrade's files are rolled back");

    /* A present value of no bytes comes back with no bytes and its type. */
    reset();
    osVersion=4;
    arpExists=TRUE;
    arpCommandEmpty=1;
    arpCommandType=2;              /* REG_EXPAND_SZ */
    arpFailWrite=2;
    check(!runInstall(),"a write failure fails the upgrade over an empty value");
    check(arpExists && arpCommandEmpty && arpCommandType==2 && !arpCommand[0] && !arpDisplay[0],
          "rollback restores a present empty value exactly");

    /* A value outside the ANSI code page comes back with its exact type,
     * byte count and bytes (UTF-16 as the NT registry holds it). */
    {
        static const BYTE wide[]={'D',0,':',0,'\\',0,0x2D,0x4E,0x87,0x65,'\\',0,'U',0,0,0};
        reset();
        osVersion=4;
        arpExists=TRUE;
        memcpy(arpRaw[0],wide,sizeof(wide));
        arpRawSize[0]=sizeof(wide);
        arpRawType[0]=REG_SZ;
        arpRawSet[0]=1;
        arpFailWrite=2;
        check(!runInstall(),"a write failure fails the upgrade over a wide value");
        check(arpRawSet[0] && arpRawSize[0]==sizeof(wide) && arpRawType[0]==REG_SZ &&
              !memcmp(arpRaw[0],wide,sizeof(wide)) && !arpDisplay[0],
              "rollback restores a value outside the ANSI code page exactly");
    }

    /* A string without its terminator could come back longer: the entry
     * is left untouched and nothing is written. */
    {
        static const BYTE unterminated[]={'A',0,'B',0};
        reset();
        osVersion=4;
        arpExists=TRUE;
        memcpy(arpRaw[0],unterminated,sizeof(unterminated));
        arpRawSize[0]=sizeof(unterminated);
        arpRawType[0]=REG_SZ;
        arpRawSet[0]=1;
        check(!runInstall(),"an unterminated uninstall string fails the upgrade");
        check(!arpWrites && arpRawSet[0] && arpRawSize[0]==sizeof(unterminated) &&
              !memcmp(arpRaw[0],unterminated,sizeof(unterminated)),
              "an unterminated value is left untouched");
    }

    /* A present empty DisplayName stays present and empty. */
    reset();
    osVersion=4;
    arpExists=TRUE;
    strcpy(arpCommand,"old");
    arpRawSet[1]=1; arpRawSize[1]=0; arpRawType[1]=REG_SZ;
    arpFailWrite=3;
    check(!runInstall(),"a late write failure fails the upgrade over an empty name");
    check(arpRawSet[1] && !arpRawSize[1] && arpRawType[1]==REG_SZ && !strcmp(arpCommand,"old"),
          "rollback restores a present empty DisplayName");

    /* A cleanup failure before the entry's turn does not skip the entry. */
    reset();
    osVersion=4;
    arpExists=TRUE;
    strcpy(arpCommand,"\"D:\\OLDKIT\\UNINST.EXE\"");
    arpFailWrite=3;
    failClearLevels=TRUE;
    check(!WkInstall(0,0,FALSE,0x105,FALSE),"a late failure with levels fails setup");
    check(!strcmp(arpCommand,"\"D:\\OLDKIT\\UNINST.EXE\"") && !arpDisplay[0],
          "the entry is restored even though clearing the levels failed");
    failClearLevels=FALSE;

    /* A value that cannot be read back stops before anything is written. */
    reset();
    osVersion=4;
    arpExists=TRUE;
    strcpy(arpCommand,"\"D:\\OLDKIT\\UNINST.EXE\"");
    arpQueryFails=1;
    check(!runInstall(),"an unreadable entry fails the upgrade");
    check(arpExists && !arpWrites && !arpDeletes &&
          !strcmp(arpCommand,"\"D:\\OLDKIT\\UNINST.EXE\""),
          "an unreadable entry is left as it was");
    check(!findDir(KITDIR) && driverCalls==2 && groupCalls==2,
          "upgrade failure rolls back the new files, service and group");
}

static void caseArpRollback(void)
{
    int write;
    reset();
    osVersion=4; arpCreateFails=1;
    check(!runInstall(),"a registry open failure fails setup");
#ifdef WK_INSTALL_TRACE
    checkTrace("step=ARP RegCreateKeyA detail=WdmKit status=5 version=0x00000004");
#endif
    check(!arpDeletes && !findDir(KITDIR) && driverCalls==2 && groupCalls==2,
          "a failed open rolls back files, service and group without deleting a key");
    for (write=1;write<=3;++write) {
        reset();
        osVersion=4; arpFailWrite=write;
        check(!runInstall(),"a registry write failure fails setup");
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
    check(!runInstall(),"a failed registry rollback fails setup");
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
    static const char retry[]="step=CreateGroup retry recovered detail=[CreateGroup(RDC WinWDM)]";
    reset();
    osVersion=4; recoveredGroup=TRUE; arpCreateFails=1;
    check(!runInstall(),"registry failure after retry recovery fails Setup");
    checkTrace(retry);
    checkTraceContains("\nstep=ARP RegCreateKeyA detail=WdmKit status=5 ");
    checkTraceContains("\nstep=Setup failed detail=");

    arpCreateFails=0;
    check(runInstall(),"a second attempt succeeds after retry recovery");
    checkTrace(retry);
    checkTraceContains("\nstep=Setup succeeded detail=installation complete status=0 ");
    check(WkUninstall(0),"uninstall after traced Setup");

    recoveredGroup=FALSE;
    check(runInstall(),"Setup succeeds without a group retry");
    check(!findFile(TRACE_PATH),"an untraced success clears the previous trace");
}
#endif

static void caseArpRemovalRetry(void)
{
    reset();
    osVersion=4;
    check(runInstall() && arpExists,"install publishes the entry");
    arpDeleteFails=1;
    check(!WkUninstall(0),"a registry deletion failure fails uninstall");
    check(arpExists && findFile(KITDIR "\\UNINST.EXE") && findFile(KITDIR "\\KIT.ID"),
          "a failed deletion retains the entry, uninstaller and marker");
    arpDeleteFails=0;
    check(WkUninstall(0) && !arpExists && !findDir(KITDIR),"retry completes uninstall");
}
#endif

#ifdef WK_INSTALL_MAINT_TEST
static void wdm600Maintenance(void)
{
    int owned;
    for (owned=0;owned<=1;++owned) {
        reset();
        check(WkInstall(0,0,0,0x110,TRUE),"install with the original WDM cap");
        if (owned) {
            FsFile *hostImage=createFile("C:\\WINDOWS\\SYSTEM32\\DRIVERS\\WDMHOST.SYS");
            FsFile *sourceImage=findFile("C:\\KIT\\host\\WDMHOST.SYS");
            if (!hostImage || !sourceImage) { check(0,"seed the bundled WDMHOST"); return; }
            strcpy(hostImage->data,sourceImage->data);
            hostImage->size=sourceImage->size;
            hostExists=TRUE; hostServiceMark="1"; hostWdm=0x120;
        }
        failLevelDelete="WdmMaxLevel";
        check(!WkInstall(0,0,2,0x600,TRUE),"refuse when WDM cap deletion fails");
        check((owned ? hostWdm==0x120 : savedWdm==0x110),"failed deletion preserves the previous cap");
        failLevelDelete=NULL;
        failLevelWrite="WdmApproximate";
        check(!WkInstall(0,0,2,0x600,TRUE),"refuse when the opt-in write fails");
        check((owned ? hostWdm==0x120 : savedWdm==0x110),"failed opt-in restores the previous cap");
        failLevelWrite=NULL;
        check(WkInstall(0,0,2,0x600,TRUE),"maintenance changes WDM to 6.00");
        check(owned ? hostApproximate==2 && !hostWdm : pendingApproximate==2 && !savedWdm,
              "6.00 clears the old WDM cap");
        strcpy(failWriteName,KITDIR "\\WDM600.ID");
        if (owned) hostWdm=0x120; else savedWdm=0x110;
        check(WkInstall(0,0,2,0x600,TRUE),"explicit 6.00 reuses its marker without opening it for writing");
        check(owned ? hostApproximate==2 && !hostWdm : pendingApproximate==2 && !savedWdm,
              "the remaining ceiling is cleared");
        seedFile("C:\\WINDOWS\\SYSTEM32\\DRIVERS\\WDMHOST.SYS");
        check(WkInstall(0,0,-1,0x600,TRUE),
              "unchanged WDM 6.00 does not recheck the host image");
    }
}

#define CNG_TARGET "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\RDCCNG.SYS"
#define CNG_RECEIPT KITDIR "\\RDCCNG.ID"

static void seedCng(void)
{
    /* SHA-256 of "abc", expressed in the packager's receipt format. */
    static const char identity[]=
        "3:BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD";
    FsFile *image=createFile("C:\\KIT\\RDCCNG.SYS");
    FsFile *receipt=createFile("C:\\KIT\\RDCCNG.ID");
    memcpy(image->data,"abc",3);
    image->size=3;
    memcpy(receipt->data,identity,sizeof(identity)-1);
    receipt->size=sizeof(identity)-1;
    osVersion=4;
}

static void wdm600Cng(void)
{
    FsFile *target;
    reset();
    seedCng();
    check(WkInstall(0,0,2,0x600,TRUE),"install WDM 6.00 on NT 4.0");
    target=findFile(CNG_TARGET);
    check(target && target->size==3 && !memcmp(target->data,"abc",3) && findFile(CNG_RECEIPT),
          "place the exact companion in the system drivers directory and record its identity");
    logPath(failWriteName,KITDIR "\\RDCCNG.NEW");
    check(WkInstall(0,0,-1,0,TRUE) && findFile(CNG_TARGET)==target,
          "reinstall keeps the verified companion without copying again");
    logPath(failRemoveName,CNG_TARGET);
    check(!WkInstall(0,0,0,0x110,TRUE) && findFile(CNG_RECEIPT),
          "a blocked removal leaves the receipt for retry");
    failRemoveName[0]=0;
    check(WkInstall(0,0,-1,0,TRUE) && !findFile(CNG_TARGET) && !findFile(CNG_RECEIPT) &&
          savedWdm==0x110 && pendingApproximate==0,
          "retrying the lowered level removes the companion and its receipt");
    check(!WkInstall(0,0,2,0x600,TRUE) && !findFile(CNG_TARGET),
          "a failed stage copy does not publish the companion");
    failWriteName[0]=0;
    check(WkInstall(0,0,2,0x600,TRUE),"raise the reported level again");
    check(WkUninstall(0) && !findFile(CNG_TARGET) && !findFile(CNG_RECEIPT),
          "uninstall removes the companion and receipt");

    reset();
    seedCng();
    target=createFile(CNG_TARGET);
    memcpy(target->data,"abc",3);
    target->size=3;
    check(!WkInstall(0,0,2,0x600,TRUE) && findFile(CNG_TARGET)==target &&
          !findFile(CNG_RECEIPT) && !findFile(KITDIR "\\KIT.ID"),
          "refuse an unowned companion even when it has the expected identity");
    check(!removeFile(CNG_TARGET),"clear the fixture's unowned file");
    check(WkInstall(0,0,2,0x600,TRUE),"place the companion after clearing the collision");
    target=findFile(CNG_TARGET);
    if (!target) return;
    memcpy(target->data,"xyz",3);
    check(!WkInstall(0,0,-1,0,TRUE),"refuse a different SHA-256 at the same size on reinstall");
    check(WkUninstall(0),"uninstall succeeds with a foreign replacement");
    target=findFile(CNG_TARGET);
    check(target && target->size==3 && !memcmp(target->data,"xyz",3),
          "uninstall keeps a foreign replacement");
}

static void wdm600CngRollback(void)
{
    reset();
    seedCng();
    findFile("C:\\KIT\\RDCCNG.SYS")->size=2;
    check(!WkInstall(0,0,2,0x600,TRUE) && !findFile(CNG_TARGET) && !findFile(CNG_RECEIPT),
          "refuse payload whose size differs from RDCCNG.ID");

    reset();
    seedCng();
    findFile("C:\\KIT\\RDCCNG.SYS")->data[0]='x';
    check(!WkInstall(0,0,2,0x600,TRUE) && !findFile(CNG_TARGET) && !findFile(CNG_RECEIPT),
          "refuse payload whose SHA-256 differs from RDCCNG.ID");

    reset();
    seedCng();
    failGroup=TRUE;
    check(!WkInstall(0,0,2,0x600,TRUE) && !findFile(CNG_TARGET) && !findFile(CNG_RECEIPT),
          "install rollback removes the newly placed companion");

    reset();
    seedCng();
    check(WkInstall(0,0,0,0x110,TRUE),"install the lower level first");
    failLevelWrite="WdmApproximate";
    check(!WkInstall(0,0,2,0x600,TRUE) && !findFile(CNG_TARGET) && !findFile(CNG_RECEIPT) &&
          savedWdm==0x110 && !pendingApproximate,
          "a rejected level change rolls back placement");
}

static void maintenanceVersion(void)
{
    FsFile *stamp;
    reset();
    check(WkInstall(0,0,0,0x105,TRUE),"install a kit with a WDM ceiling");
    stamp=findFile(KITDIR "\\KIT.VER");
    if (!stamp) { check(0,"write the kit version stamp"); return; }
    check(WkInstalledComponents() && !WkUnsupportedKit(),"recognize the current kit");
    memcpy(stamp->data,"1.4\r\nRDC WinWDM",15);
    stamp->size=15;
    seedFile(KITDIR "\\KIT.N16");
    check(WkUnsupportedKit() && !WkInstalledComponents(),"recognize the older kit");
    check(!WkInstall(0,0,0,0x110,TRUE) && WkInstallExitCode()==2,
          "refuse maintenance of an older kit");
    check(kitFilesExist() && savedWdm==0x105 && !levelChanges,
          "refusal preserves the installation and WDM ceiling");
}

static const char *const stageNames[]={
    KITDIR "\\UNINST.N16", KITDIR "\\WINWDM.N16", KITDIR "\\INFO.N16",
    KITDIR "\\HOSTCTL.N16", KITDIR "\\INFCONV.N16", KITDIR "\\INFCONVC.N16",
    KITDIR "\\KIT.N16"
};

static void seedBytes(const char *path,const char *data,size_t bytes)
{
    FsFile *f=createFile(path);
    check(f!=NULL,"seed file");
    if (f) {
        memcpy(f->data,data,bytes);
        f->size=bytes;
    }
}

static BOOL hasBytes(const char *path,const char *data,size_t bytes)
{
    FsFile *f=findFile(path);
    return f && f->size==bytes && !memcmp(f->data,data,bytes);
}

static BOOL runUpgrade(void)
{
    return WkInstall(0,0,-1,0,TRUE);
}

static void seedUpgrade(void)
{
    int i;
    char target[PATH_CAP];
    reset();
    check(WkInstall(0,0,0,0x110,TRUE),"install the base kit");
    seedBytes(KITDIR "\\KIT.VER",previousStamp,sizeof(previousStamp)-1);
    for (i=0;i<KIT_FILE_COUNT;++i) {
        wsprintf(target,"%s\\%s",KITDIR,files[i]);
        seedBytes(target,"old file",8);
    }
}

static void checkUpgradeFiles(BOOL finished)
{
    char target[PATH_CAP];
    int i;
    for (i=0;i<KIT_FILE_COUNT;++i) {
        wsprintf(target,"%s\\%s",KITDIR,files[i]);
        check(hasBytes(target,"source file",11) || (!finished && hasBytes(target,"old file",8)),
              "installed file has a whole old or new payload");
    }
    check(hasBytes(KITDIR "\\KIT.VER",finished ? kitStamp : previousStamp,sizeof(kitStamp)-1),
          "version is published only after success");
    check(savedWdm==0x110 && !levelChanges && driverCalls==1 && groupCalls==1,
          "leave the service, group and recorded level in place");
}

static void checkUpgradeRemoval(void)
{
    unsigned i;
    check(WkUninstall(0),"remove an interrupted upgrade");
    check(!findDir(KITDIR),"remove the kit folder");
    for (i=0;i<sizeof(stageNames)/sizeof(*stageNames);++i)
        check(!findFile(stageNames[i]),"remove the staged file");
}

static void upgradeFailures(void)
{
    unsigned i, fault, removeAfter;
    for (i=0;i<sizeof(stageNames)/sizeof(*stageNames);++i) {
        for (fault=0;fault<5;++fault) {
            for (removeAfter=0;removeAfter<2;++removeAfter) {
                seedUpgrade();
                if (fault==0) logPath(failWriteName,stageNames[i]);
                if (fault==1) logPath(shortWriteName,stageNames[i]);
                if (fault==2) failFlush=stageNames[i];
                if (fault==3) failMove=stageNames[i];
                if (fault==4) logPath(wrongWriteName,stageNames[i]);
                check(!runUpgrade() && WkInstallExitCode()==2,"report the staged operation failure");
                checkUpgradeFiles(FALSE);
                check(upgradeMoves==(int)i+(fault==3),"replace the uninstaller first and publish the version last");
                check(!findFile(stageNames[i]),"remove only the failed stage");
                failWriteName[0]=shortWriteName[0]=wrongWriteName[0]=0;
                failFlush=failMove=NULL;
                if (removeAfter) checkUpgradeRemoval();
                else {
                    check(runUpgrade(),"retry the interrupted upgrade");
                    checkUpgradeFiles(TRUE);
                    upgradeMoves=0;
                    check(runUpgrade() && !upgradeMoves,"same-version run issues no moves");
                    checkUpgradeFiles(TRUE);
                }
            }
        }
    }
    seedUpgrade();
    failLevelWrite="WdmMaxLevel";
    check(!WkInstall(0,0,-1,0x105,TRUE) && WkInstallExitCode()==2,
          "a failed level write keeps the old version");
    checkUpgradeFiles(FALSE);
    failLevelWrite=NULL;
    check(WkInstall(0,0,-1,0x105,TRUE) && savedWdm==0x105,
          "retry the level change before publishing the version");
}

static void upgradeMoveRetry(void)
{
    static const DWORD errors[]={ERROR_INVALID_PARAMETER,ERROR_NOT_SUPPORTED,ERROR_CALL_NOT_IMPLEMENTED};
    unsigned i;
    for (i=0;i<sizeof(errors)/sizeof(*errors);++i) {
        seedUpgrade();
        retryMove=stageNames[0];
        retryError=errors[i];
        check(runUpgrade() && retryMoves==1,"retry a move without write-through");
        checkUpgradeFiles(TRUE);
    }
    /* The version too, and a flush after the move does not undo it. */
    for (i=0;i<sizeof(stageNames)/sizeof(*stageNames);++i) {
        seedUpgrade();
        seedFile("\\\\.\\C:");
        retryMove=stageNames[i];
        retryError=ERROR_INVALID_PARAMETER;
        failFlush=i&1 ? "\\\\.\\C:" : i==6 ? KITDIR "\\KIT.VER" : KITDIR "\\UNINST.EXE";
        check(runUpgrade() && retryMoves==1,"finish without write-through");
        checkUpgradeFiles(TRUE);
    }
}

static void upgradePreservesImages(void)
{
    const char *host="C:\\WINDOWS\\SYSTEM32\\DRIVERS\\WDMHOST.SYS";
    seedUpgrade();
    savedWdm=0x105;
    seedBytes(KITDIR "\\WINWDM.SYS","source file",11);
    seedBytes(host,"different host",14);
    seedFile(stageNames[1]);
    check(runUpgrade(),"upgrade with a recognized driver and a different host");
    check(upgradeMoves==6 && !findFile(stageNames[1]),"keep the recognized driver and remove its stale stage");
    check(savedWdm==0x105 && !levelChanges,"preserve the recorded ceiling");
    check(hasBytes(host,"different host",14),"preserve the existing host");
    checkTraceContains("upgrade left differing host");
}

static void upgradeVersionCuts(void)
{
    const char *path=KITDIR "\\KIT.VER";
    const char *stage=KITDIR "\\KIT.N16";
    int cut, staged, removeAfter;
    for (cut=-1;cut<=(int)sizeof(kitStamp)-1;++cut) {
        for (staged=0;staged<2;++staged) {
            for (removeAfter=0;removeAfter<2;++removeAfter) {
                seedUpgrade();
                if (cut<0) remove(path);
                else seedBytes(path,kitStamp,cut);
                if (staged) seedBytes(stage,kitStamp,sizeof(kitStamp)-1);
                if (cut==(int)sizeof(kitStamp)-1)
                    check(installedKit()==WK_KIT_CURRENT,"a complete stamp always means maintenance");
                else {
                    check(installedKit()==(staged ? WK_KIT_UPGRADE : WK_KIT_UNSUPPORTED),
                          "a missing or cut stamp needs KIT.N16");
                    if (staged && !removeAfter)
                        check(runUpgrade() && installedKit()==WK_KIT_CURRENT,
                              "finish the upgrade after a version cut");
                }
                if (removeAfter) checkUpgradeRemoval();
            }
        }
    }
}

/* A second cut while the version is staged again: whatever part of KIT.N16
 * is there, the next run finishes. */
static void upgradeStageCuts(void)
{
    int cut, live;
    for (live=-1;live<(int)sizeof(kitStamp)-1;++live)
        for (cut=0;cut<=(int)sizeof(kitStamp)-1;++cut) {
            seedUpgrade();
            if (live<0) remove(KITDIR "\\KIT.VER");
            else seedBytes(KITDIR "\\KIT.VER",kitStamp,live);
            seedBytes(KITDIR "\\KIT.N16",kitStamp,cut);
            check(runUpgrade() && installedKit()==WK_KIT_CURRENT,"finish from a cut stage");
            checkUpgradeFiles(TRUE);
        }
}

static void upgradeVersionMoveFailure(void)
{
    const char *path=KITDIR "\\KIT.VER";
    const char *stage=KITDIR "\\KIT.N16";
    seedUpgrade();
    seedBytes(path,kitStamp,3);
    seedBytes(stage,kitStamp,sizeof(kitStamp)-1);
    failMove=stage;
    check(!runUpgrade() && WkInstallExitCode()==2,"report the interrupted version move");
    check(installedKit()==WK_KIT_UPGRADE,"keep the sole recovery marker after a failed move");
    failMove=NULL;
    check(runUpgrade(),"retry the previously interrupted version move");
    checkUpgradeFiles(TRUE);
}

static void upgradePreflight(void)
{
    static const char pending[]="\\??\\C:\\other.exe\0\0!\\??\\" KITDIR "\\INFO.EXE\0\0";
    seedUpgrade();
    serviceImage=NULL;
    check(!runUpgrade() && WkInstallExitCode()==2 && !upgradeMoves,"refuse a missing service path");
    serviceImage="C:\\other.sys";
    check(!runUpgrade() && WkInstallExitCode()==2 && !upgradeMoves,"refuse a different service path");
    serviceImage="\\SystemRoot\\WINWDM\\WINWDM.SYS";
    pendingRename=pending;
    pendingRenameSize=sizeof(pending);
    check(!runUpgrade() && WkInstallExitCode()==2 && !upgradeMoves,"check past queued deletions");
    pendingRename=NULL;
    busyProgram=KITDIR "\\INFO.EXE";
    check(!runUpgrade() && WkInstallExitCode()==2 && !upgradeMoves,"refuse a running program");
    busyProgram=NULL;
    spaceClusters=0;
    check(!runUpgrade() && WkInstallExitCode()==2 && !upgradeMoves,"refuse before staging on a full volume");
    spaceClusters=500;
    check(runUpgrade(),"upgrade once preflight passes");
    checkUpgradeFiles(TRUE);
}

static void upgradeDesktopRefusal(void)
{
    reset();
    osVersion=4;
    check(!mkdir(KITDIR),"create the Explorer kit folder");
    seedFile(KITDIR "\\DESKTOP.VER");
    check(installedKit()==WK_KIT_DESKTOP,"identify Explorer Setup on NT 4.0");
    check(!WkInstall(0,0,-1,0,FALSE) && WkInstallExitCode()==2,
          "refuse upgrading the Explorer kit");
    check(messageCount==1 && strstr(messages[0].path,"nt3-4\\nt4\\SETUP.EXE"),
          "name the Explorer installer");
    check(!driverCalls && !groupCalls,"leave the Explorer kit alone");
    osVersion=0x3303UL;
    check(installedKit()==WK_KIT_ABSENT,"the Explorer check is specific to NT 4.0");
}

static void maintenanceOwnership(void)
{
    unsigned wdm, i;
    unsigned approximate;
    static const char *const marks[]={NULL,"0","10","1"};
    for (i=0;i<sizeof(marks)/sizeof(marks[0]);++i) {
        BOOL owned=i==3;
        reset();
        hostExists=TRUE;
        hostServiceMark=marks[i];
        hostWdm=0x100; hostApproximate=0;
        savedWdm=0x105; pendingApproximate=1;
        check(WkReadLevels(&wdm,&approximate) &&
              wdm==(owned ? 0x100U : 0x105U) &&
              approximate==(unsigned)!owned,"read levels only from the selected key");
        check(WkChangeLevels(0x120,owned,FALSE,FALSE),"write both maintenance settings");
        check(hostAccesses==(owned ? 2 : 0),"access the host key only with its ownership mark");
        check(hostWdm==(owned ? 0x120U : 0x100U) && hostApproximate==(DWORD)owned,
              "preserve foreign WDMHOST settings");
        check(savedWdm==(owned ? 0x105U : 0x120U) &&
              pendingApproximate==(DWORD)owned,
              "update pending levels only for an unowned service");
    }
}
#endif

#ifdef WK_INSTALL_MAINT_TEST
static void maintenanceNt3Kmdf(void)
{
    reset();
    check(WkInstall(0,0,2,0x600,TRUE),"install at WDM 6.00");
    microsoftKmdf=TRUE;
    levelChanges=0;
    check(!WkInstall(0,0,0,0x110,FALSE),"Microsoft KMDF refuses lowering");
    check(WkInstallExitCode()==2 && !levelChanges && pendingApproximate==2,
          "refuse before writing the NT 3.x WDM level");
    check(messageCount==1 && strstr(messages[0].path,"Remove Microsoft's KMDF"),
          "explain the Microsoft KMDF requirement");
    check(WkInstall(0,0,-1,0x600,TRUE),"keep WDM 6.00");
    microsoftKmdf=FALSE;
    messageCount=0;
    kmdfRouteOpenError=5;
    check(!WkInstall(0,0,0,0x110,FALSE),"a route read error refuses lowering");
    check(WkInstallExitCode()==2 && !levelChanges && pendingApproximate==2,
          "the route read error leaves the NT 3.x WDM level in place");
    check(messageCount==1 &&
          !strcmp(messages[0].path,"Could not check the KMDF route (error 5). The WDM level was not changed."),
          "report the registry error code");
    kmdfRouteOpenError=0;
    check(WkInstall(0,0,0,0x110,TRUE),"lower the level after removal");
}

static void maintenanceNt3Host(void)
{
    reset();
    check(WkInstall(0,0,FALSE,0x105,TRUE),"install base kit on NT 3.x");
    hostExists=TRUE;
    hostWdm=0x100;

    check(WkInstall(0,0,TRUE,0x120,FALSE),"maintain an NT3 kit with a HOSTCTL service");
    check(messageCount==1 && strstr(messages[0].path,"kept the existing WDMHOST levels") &&
          strstr(messages[0].path,"Use HOSTCTL"),"explain how to change the existing levels");
    check(!levelChanges && hostWdm==0x100 &&
          savedWdm==0x105 && !pendingApproximate,
          "preserve live and pending levels");
    check(WkInstall(0,0,TRUE,0x120,TRUE),"maintain the same kit silently");
    check(messageCount==1 && !levelChanges,"suppress the note and preserve levels in silent Setup");
}
#endif

int main(void)
{
#ifdef WK_INSTALL_MAINT_TEST
    runCase("NT 3.x maintenance with a HOSTCTL service",maintenanceNt3Host);
    runCase("NT 3.x Microsoft KMDF WDM floor",maintenanceNt3Kmdf);
    runCase("maintenance refuses an older kit",maintenanceVersion);
    runCase("upgrade preserves whole files on failure",upgradeFailures);
    runCase("upgrade retries the replacing move",upgradeMoveRetry);
    runCase("upgrade accepts interrupted version writes",upgradeVersionCuts);
    runCase("upgrade finishes from a cut version stage",upgradeStageCuts);
    runCase("upgrade retains the sole recovery marker",upgradeVersionMoveFailure);
    runCase("upgrade preserves driver and host images",upgradePreservesImages);
    runCase("upgrade checks service, queue and programs",upgradePreflight);
    runCase("NT 4.0 Explorer kit refusal",upgradeDesktopRefusal);
    runCase("maintenance level ownership",maintenanceOwnership);
    runCase("WDM 6.00 cap transition",wdm600Maintenance);
    runCase("NT 4.0 WDM 6.00 CNG companion",wdm600Cng);
    runCase("NT 4.0 WDM 6.00 CNG rollback",wdm600CngRollback);
    return failures ? 1 : 0;
#endif
    optionCases();
#ifdef _WIN32
    levelCases();
    runCase("Add/Remove Programs by NT version",caseArpVersions);
    runCase("Add/Remove Programs install rollback",caseArpRollback);
    runCase("uninstall with Diagnostics and logs",caseDiagnosticsUninstall);
    runCase("uninstall older kit without collector",caseUninstallOlderKit);
    runCase("RDC INF Converter placed, named and removed",caseConverter);
    runCase("upgrade rollback preserves Diagnostics",caseDiagnosticsRollback);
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
    if (failures) {
        printf("%d failed checks\n",failures);
        return 1;
    }
    printf("all checks passed\n");
    return 0;
}
