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
#include "../include/wk_log.h"
#include <setjmp.h>

#ifdef WK_INSTALL_TEST_WIN32
#ifndef _WIN32
#define _WIN32
#endif
#endif

#ifdef _WIN32
static unsigned savedWdm, savedNdis;
static BOOL failSaveLevels, failClearLevels;

static BOOL WkKeepSetupRecord(BOOL *kept)
{
    *kept=FALSE;
    return TRUE;
}

BOOL WkSaveLevels(unsigned wdm, unsigned ndis)
{
    if (failSaveLevels) return FALSE;
    if (wdm) savedWdm=wdm;
    if (ndis) savedNdis=ndis;
    return TRUE;
}
BOOL WkClearPendingLevels(void)
{
    if (failClearLevels) return FALSE;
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
#define ERROR_MORE_DATA 234L
#define TEST_PENDING_LEVELS ((HKEY)5)
#define TEST_HOST_LEVELS ((HKEY)6)
typedef DWORD REGSAM;
static BOOL adapterInstalled, hostExists, failWirelessGroup, microsoftKmdf;
#ifdef WK_INSTALL_MAINT_TEST
static LONG kmdfRouteOpenError;
#endif
#define TEST_KMDF_ROUTE ((HKEY)122)
static const char *hostServiceMark;
static DWORD pendingApproximate, hostWdm, hostNdis, hostApproximate;
static DWORD pendingSetupNdis, hostSetupNdis, pendingSetupApproximate, hostSetupApproximate;
enum { LEVEL_WDM, LEVEL_NDIS, LEVEL_APPROXIMATE };
static BOOL zeroLevel[2][3];


static DWORD *setupRecord(HKEY key,const char *name)
{
    if (!strcmp(name,"SetupNdisMaxLevel"))
        return key==TEST_HOST_LEVELS ? &hostSetupNdis : &pendingSetupNdis;
    if (!strcmp(name,"SetupWdmApproximate"))
        return key==TEST_HOST_LEVELS ? &hostSetupApproximate : &pendingSetupApproximate;
    return NULL;
}
static int levelChanges, hostAccesses;
static const char *failLevelWrite, *failLevelDelete;

LONG RegDeleteValueA(HKEY h,const char *name);
LONG RegQueryValueExA(HKEY h,const char *name,DWORD *reserved,DWORD *type,BYTE *data,DWORD *size);
#include "install_maintenance_levels.h"

BOOL WkWirelessGroup(HWND w,const char *dir,BOOL install)
{
    (void)w; (void)dir; (void)install;
    return !failWirelessGroup;
}
#endif
extern int snprintf(char *out, size_t cap, const char *format, ...);
#include "../gui/install.c"

/* The one C library function this harness prints with; stdio.h is left out
 * because FILE here is the run time's type. */
extern int printf(const char *format, ...);
extern int sprintf(char *out, const char *format, ...);

#define KITDIR "C:\\WINDOWS\\WINWDM"
#define NDISDIR KITDIR "\\NDIS"
#define HOSTFILE "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\WKNDIS.SYS"
/* The NDIS 6.20 layer and its mark (design record 0117). */
#define LAYERFILE "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\WKNDIS6.SYS"
#define LAYERMARK NDISDIR "\\NDIS620.ID"
#define CNGFILE "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\RDCCNG.SYS"
#define NATIVECNG "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\CNG.SYS"
#define CNGSTAGE NDISDIR "\\RDCCNG.NEW"
#define CNGTEXT "the kit's CNG stand-in"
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
static struct { int used, doomed, wrote; char path[PATH_CAP]; size_t pos; } fakeHandles[FAKE_HANDLES];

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
/* A file that is there but cannot be opened for reading: another process
 * holds it without read sharing. */
static char failReadName[PATH_CAP];
static char shortWriteName[PATH_CAP];   /* opened, then its write falls short */
static char failMkdirName[PATH_CAP];
static char failRemoveName[PATH_CAP];
/* A file that cannot be deleted by its name (held open by another process
 * with delete sharing refused), though a move may still replace it. */
static char failUnlinkName[PATH_CAP];
/* A file replaced by another file of these bytes when the handle that
 * wrote it is closed: the staged copy changed before Setup reads it. */
static char alterCloseName[PATH_CAP];
static char failMoveName[PATH_CAP];
static int failMoveSkip;                /* moves to failMoveName that succeed first */
/* A move to this name that leaves other bytes there: the file is changed
 * between the move and Setup's check of it. */
static char alterMoveName[PATH_CAP];
/* A move from this name that carries other bytes: the file at the name was
 * replaced after Setup's last check of it, just before the move. */
static char alterFromName[PATH_CAP];
/* A file whose attributes cannot be read (access denied), as GetFileAttributes
 * answers for a file it may not query; access() then fails as well. */
static char failAttrName[PATH_CAP];
static int tempCounter;
/* A file that appears when another is opened for writing: a host placed by
 * someone else between Setup's check and its move. */
static char appearWhen[PATH_CAP];
static char appearFile[PATH_CAP];
static const char *appearText;          /* what the file holds; NULL: "source file" */
static int driverCalls, groupCalls;
static int failures;
/* The group items WkGroup's mock was asked for: INFO and Uninstall always,
 * RDC INF Converter on NT, the Wireless networks window only with the WPA
 * component, and the whole group's deletion on removal; room for the runs a
 * case makes without a reset. */
#define GROUP_ITEMS 24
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
    file->prev[0]=0;
    file->size=0;
    return file;
}

/* A run stopped part way, as a process killed there (design record 0117):
 * once stopAfter steps that touch a name of the NDIS 6.20 layer's are done
 * (a file made, written, moved or deleted: the layer, its record and every
 * scratch name of the kit's, either form, in the kit's NDIS folder or the
 * DRIVERS folder), the run is left by longjmp, its handles then closed as
 * the system closes a killed process's handles (stopCleanup). */
static jmp_buf stopJump;
static int stopAfter, stopSteps;
/* The flush of this number in the run fails (flushFailAt), as a disk that
 * cannot take it; flushCount counts the run's flushes. */
static int flushFailAt, flushCount;

static int layerName(const char *path)
{
    static const char *const dirs[]={NDISDIR,"C:\\WINDOWS\\SYSTEM32\\DRIVERS"};
    static const char *const leaves[]={"WK6","WKNDIS6.","NDIS620."};
    const char *slash=strrchr(path,'\\');
    char dir[PATH_CAP];
    int i, j;
    if (!slash || (size_t)(slash-path)>=sizeof(dir)) return 0;
    memcpy(dir,path,(size_t)(slash-path));
    dir[slash-path]=0;
    for (i=0;i<2;++i)
        if (samePath(dir,dirs[i]))
            for (j=0;j<3;++j) if (startsWithFold(slash+1,leaves[j])) return 1;
    return 0;
}

static void stepDone(const char *path)
{
    if (stopAfter && layerName(path) && ++stopSteps>=stopAfter) longjmp(stopJump,1);
}

static void seedFile(const char *path)
{
    FsFile *file=createFile(path);
    if (file) { strcpy(file->data,"source file"); file->size=11; }
}

static void seedFileWith(const char *path,const char *text)
{
    FsFile *file=createFile(path);
    if (file) { strcpy(file->data,text); file->size=strlen(text); }
}

#ifdef WK_NDIS
/* Whether a file holds exactly this text. */
static int fileHolds(const char *path,const char *text)
{
    FsFile *file=findFile(path);
    return file && file->size==strlen(text) && !memcmp(file->data,text,file->size);
}
#endif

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
    adapterInstalled=FALSE;
    levelChanges=hostAccesses=0;
    hostExists=failWirelessGroup=microsoftKmdf=FALSE;
    hostServiceMark=NULL;
    failLevelWrite=failLevelDelete=NULL;
    pendingApproximate=hostWdm=hostNdis=hostApproximate=0;
    memset(zeroLevel,0,sizeof(zeroLevel));
    pendingSetupNdis=hostSetupNdis=pendingSetupApproximate=hostSetupApproximate=0;
    optionSaved=0;
#endif
#ifdef _WIN32
    savedWdm=savedNdis=0;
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
    failWriteName[0]=0; failMkdirName[0]=0; shortWriteName[0]=0; failReadName[0]=0;
    failRemoveName[0]=0; failMoveName[0]=0; failMoveSkip=0; tempCounter=0; alterMoveName[0]=0;
    failUnlinkName[0]=0; alterCloseName[0]=0;
    flushFailAt=0; flushCount=0;
    alterFromName[0]=0; failAttrName[0]=0;
    appearWhen[0]=0; appearFile[0]=0; appearText=NULL;
    driverCalls=0; groupCalls=0; groupItemCount=0;
    for (i=0;i<FS_STREAMS;++i) streams[i].used=0;
    for (i=0;i<FAKE_HANDLES;++i) fakeHandles[i].used=0;
    seedFile("C:\\KIT\\SETUP.EXE");
    seedFile("C:\\KIT\\WINWDM.SYS");
    seedFile("C:\\KIT\\WINWDM.386");
    seedFile("C:\\KIT\\INFO.EXE");
    seedFile("C:\\KIT\\UNINST.EXE");
#ifdef _WIN32
    seedFile("C:\\KIT\\HOSTCTL.EXE");
    /* RDC INF Converter at the top of the kit, above the wizard's folder. */
    seedFile("C:\\KIT\\..\\INFCONV.EXE");
    seedFile("C:\\KIT\\..\\INFCONVC.EXE");
#endif
    seedFile("C:\\KIT\\WKNDIS.SYS");
    seedFileWith("C:\\KIT\\WKNDIS6.SYS","the kit's layer");
    seedFileWith("C:\\KIT\\RDCCNG.SYS",CNGTEXT);
    seedFile("C:\\KIT\\..\\HOST\\WDMHOST.SYS");
    seedFile("C:\\KIT\\WKNDIS3.SYS");
    seedFile("C:\\KIT\\WKNDIS31.SYS");
    seedFile("C:\\KIT\\OEMSETUP.INF");
    seedFile("C:\\KIT\\RDCWPA3.EXE");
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
        if (failReadName[0] && samePath(path,failReadName)) return 0;
    } else {
        if (failWriteName[0] && samePath(path,failWriteName)) return 0;
        if (appearWhen[0] && samePath(path,appearWhen)) {
            if (appearText) seedFileWith(appearFile,appearText);
            else seedFile(appearFile);
        }
        if (!createFile(path)) return 0;
        stepDone(path);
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
    stepDone(s->path);
    return count;
}

int ferror(FILE *s)
{
    return s ? s->bad : 0;
}

static int removeFile(const char *path,int byName)
{
    int i;
#ifdef _WIN32
    if (arpExists && (samePath(path,TEST_LOG_FILE) || samePath(path,TEST_OLD_LOG_FILE)))
        logsRemovedBeforeArp=TRUE;
#endif
    if (failRemoveName[0] && samePath(path,failRemoveName) && findFile(path)) return -1;
    if (byName && failUnlinkName[0] && samePath(path,failUnlinkName) && findFile(path)) return -1;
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
    int gone=removeFile(path,1);
    if (!gone) stepDone(path);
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
        } else if (!strcmp(name,"NdisMaxLevel")) {
            if (h==TEST_HOST_LEVELS) hostNdis=value;
            else savedNdis=value;
            zeroLevel[h==TEST_HOST_LEVELS][LEVEL_NDIS]=value==0;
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
    stepDone(made);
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

/* File handles on the fake disk, for the NDIS 6.20 layer's handle-bound
 * deletion: opened on a file that is there and readable, read from its
 * start, and, once NtSetInformationFile has marked one, its file deleted
 * when it is closed. A file in use (failRemoveName) refuses the mark, as NT
 * refuses it for a driver image that is loaded. */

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
        if (appearWhen[0] && samePath(path,appearWhen)) {
            if (appearText) seedFileWith(appearFile,appearText);
            else seedFile(appearFile);
        }
        if (findFile(path) || !createFile(path)) return INVALID_HANDLE_VALUE;
        stepDone(path);
    } else if (!findFile(path) || (failReadName[0] && samePath(path,failReadName))) return INVALID_HANDLE_VALUE;
    for (i=0;i<FAKE_HANDLES;++i) {
        if (!fakeHandles[i].used) {
            fakeHandles[i].used=1;
            fakeHandles[i].doomed=0;
            fakeHandles[i].wrote=0;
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
            fakeHandles[i].wrote=1;
            *written=1;
        }
        return FALSE;
    }
    if (fakeHandles[i].pos+size>sizeof(file->data)) return FALSE;
    fakeHandles[i].wrote=1;
    memcpy(file->data+fakeHandles[i].pos,data,size);
    fakeHandles[i].pos+=size;
    if (fakeHandles[i].pos>file->size) file->size=fakeHandles[i].pos;
    *written=size;
    stepDone(fakeHandles[i].path);
    return TRUE;
}

/* The fake disk keeps nothing in a cache: a flush of an open handle is
 * done at once, but for the one made to fail (flushFailAt). */
BOOL FlushFileBuffers(HANDLE h)
{
    if (fakeHandle(h)<0) return FALSE;
    return ++flushCount!=flushFailAt;
}

static LONG WINAPI fakeSetInformation(HANDLE h,void *status,void *information,DWORD size,int kind)
{
    int i=fakeHandle(h);
    (void)status;
    check(kind==13 && size==1 && *(unsigned char *)information==1,"mark the file for deletion");
    if (i<0) return (LONG)(int)0xC0000008U;
    if (failRemoveName[0] && samePath(fakeHandles[i].path,failRemoveName)) return (LONG)(int)0xC0000121U;
    fakeHandles[i].doomed=1;
    return 0;
}

HMODULE GetModuleHandleA(const char *name)
{
    return samePath(name,"NTDLL.DLL") ? (HMODULE)1 : NULL;
}

FARPROC GetProcAddress(HMODULE module,const char *name)
{
    if (module!=(HMODULE)1 || strcmp(name,"NtSetInformationFile")) return NULL;
    return (FARPROC)fakeSetInformation;
}

BOOL CloseHandle(HANDLE h)
{
    int i=fakeHandle(h);
    if (i>=0) {
        fakeHandles[i].used=0;
        if (fakeHandles[i].doomed && !removeFile(fakeHandles[i].path,0)) stepDone(fakeHandles[i].path);
        else if (fakeHandles[i].wrote && alterCloseName[0] && samePath(fakeHandles[i].path,alterCloseName))
            seedFileWith(fakeHandles[i].path,"replaced after the write");
    }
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
    if (failMoveName[0] && samePath(to,failMoveName)) {
        if (failMoveSkip<=0) return FALSE;
        --failMoveSkip;
    }
    if (findFile(to)) {
        /* A file that cannot be deleted (in use) cannot be replaced. */
        if (!(flags & 1) || removeFile(to,0)) return FALSE;
        file=findFile(from);
    }
    if (alterFromName[0] && samePath(from,alterFromName)) {
        strcpy(file->data,"replaced before the move");
        file->size=strlen(file->data);
    }
    logPath(file->prev,from);
    logPath(file->path,to);
    /* A file in use (failRemoveName) can be moved, as NT moves a loaded
     * driver's file, and stays in use under its new name. */
    if (failRemoveName[0] && samePath(from,failRemoveName)) logPath(failRemoveName,to);
    if (alterMoveName[0] && samePath(to,alterMoveName)) seedFileWith(to,"changed after the move");
    stepDone(layerName(from) ? from : to);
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

#endif

#ifdef _WIN32
#ifdef WK_WPA
static const char *regBase(HKEY h)
{
    if (h == HKEY_LOCAL_MACHINE) return "";
    if (h == (HKEY)1) return "SOFTWARE\\WINWDM\\Supplicant";
    return "SOFTWARE\\WINWDM\\Supplicant\\configs";
}
#endif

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
    if (!strcmp(name,"NdisMaxLevel")) {
        DWORD old=h==TEST_HOST_LEVELS ? hostNdis : savedNdis;
        if (!old && !zeroLevel[h==TEST_HOST_LEVELS][LEVEL_NDIS]) return ERROR_FILE_NOT_FOUND;
        if (h==TEST_HOST_LEVELS) hostNdis=0;
        else savedNdis=0;
        zeroLevel[h==TEST_HOST_LEVELS][LEVEL_NDIS]=FALSE;
    } else if (!strcmp(name,"WdmApproximate")) {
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
        } else if (!strcmp(name,"NdisMaxLevel")) {
            slot=LEVEL_NDIS;
            value=key ? hostNdis : savedNdis;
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
#ifdef WK_WPA
    char full[PATH_CAP];
    const char *base = regBase(root);
#endif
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
#ifdef WK_WPA
    if (base[0]) wsprintf(full,"%s\\%s",base,key); else logPath(full,key);
#ifdef WK_INSTALL_MAINT_TEST
    if (samePath(full,WK_WDF_ROOT_A) && kmdfRouteOpenError) return kmdfRouteOpenError;
    if (microsoftKmdf && samePath(full,WK_WDF_ROOT_A)) {
        *out=TEST_KMDF_ROUTE;
        return ERROR_SUCCESS;
    }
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
#ifdef WK_WPA
    if (h==(HKEY)1 && index==0 && regPresent) { logPath(name,"configs"); if (n) *n=7; return ERROR_SUCCESS; }
#endif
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
        if (wpa) logPath(groupItems[groupItemCount++],"Wireless networks");
    } else logPath(groupItems[groupItemCount++],"DeleteGroup(RDC WinWDM)");
    return (install && failGroup) ? FALSE : TRUE;
}

const WK_TARGET_OPTION WkTargets[WK_TARGET_COUNT]={ { 0, "WINWDM", "WINWDM" } };

static BOOL runInstall(BOOL ndis, BOOL wpa)
{
    return WkInstall(0,0,ndis,wpa,FALSE,0,0,FALSE,FALSE);
}

#ifdef WK_NDIS
/* With the NDIS 6.20 choice (design record 0117). */
static BOOL runInstall620(void)
{
    return WkInstall(0,0,TRUE,FALSE,FALSE,0,0x614,TRUE,FALSE);
}
#endif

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
    check(removedCount==EXPECTED_BASE_FILES,"the kit files are removed");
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
    check(removedCount==EXPECTED_BASE_FILES+1,"the marker and kit files are removed");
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
    check(removedCount==EXPECTED_BASE_FILES+1,"the marker and kit files are removed");
#ifdef WK_NDIS
    check(!touchedNdis(),"the NDIS folder is not named with the component unticked");
#endif
}

#ifdef _WIN32
static void caseUninstallOlderKit(void)
{
    reset();
    check(runInstall(FALSE,FALSE),"install succeeds");
    check(removeFile(KITDIR "\\HOSTCTL.EXE",0)==0,"simulate an older kit without the collector");
    check(removeFile(KITDIR "\\INFCONV.EXE",0)==0 && removeFile(KITDIR "\\INFCONVC.EXE",0)==0,
          "simulate an older kit without the converter");
    check(WkUninstall(0),"an older kit uninstalls");
    check(!findDir(KITDIR),"the older kit folder is removed");
}

/* RDC INF Converter (design record 0111, section 14): both programs are
 * copied from the top of the kit, the Program Manager group names the window
 * program, a failed copy takes back what was written, and Uninstall removes
 * both. */
static void caseConverter(void)
{
    FsFile *placed, *bundled;
    reset();
    check(runInstall(FALSE,FALSE),"install succeeds");
    placed=findFile(KITDIR "\\INFCONV.EXE");
    bundled=findFile("C:\\KIT\\..\\INFCONV.EXE");
    check(placed && bundled && placed->size==bundled->size &&
          !memcmp(placed->data,bundled->data,placed->size),"INFCONV.EXE is the kit's top-level copy");
    check(findFile(KITDIR "\\INFCONVC.EXE")!=NULL,"INFCONVC.EXE is placed");
    check(groupAsked("RDC INF Converter"),"the group names RDC INF Converter");
    check(WkUninstall(0),"uninstall succeeds");
    check(!findFile(KITDIR "\\INFCONV.EXE") && !findFile(KITDIR "\\INFCONVC.EXE"),
          "uninstall removes both converter programs");

    reset();
    strcpy(failWriteName,KITDIR "\\INFCONVC.EXE");
    check(!runInstall(FALSE,FALSE),"a failed converter copy fails the install");
    check(!findFile(KITDIR "\\INFCONV.EXE") && !findFile(KITDIR "\\INFO.EXE"),
          "the files written before it are taken back");
    check(goneCount==1 && samePath(goneDirs[0].path,KITDIR),"only the kit folder is removed");
    check(findFile("C:\\KIT\\..\\INFCONV.EXE")!=NULL,"the kit's own copy is kept");
}
#endif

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
    check(removedCount==EXPECTED_BASE_FILES,"the kit files are removed");
}

static void caseRegistrationFailsNdisOn(void)
{
    reset();
    failService=TRUE;
    check(!runInstall(TRUE,FALSE),"install reports failure");
    check(goneCount==2 && samePath(goneDirs[0].path,NDISDIR) &&
          samePath(goneDirs[1].path,KITDIR),"the NDIS folder is removed before the kit folder");
    check(removedCount==EXPECTED_BASE_FILES+5,"the marker, kit and NDIS files and the host are removed");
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
    check(removedCount==EXPECTED_BASE_FILES+2,"only the files written are removed");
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
    check(removedCount==EXPECTED_BASE_FILES+4,"the marker, kit and NDIS files are removed");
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
    check(removedCount==EXPECTED_BASE_FILES+4,"the marker, kit and NDIS files are removed");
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
    check(removedCount==EXPECTED_BASE_FILES+5,"the marker, kit and NDIS files and the staged copy are removed");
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
    removedCount=0; removedFromCount=0; goneCount=0; messageCount=0; groupCalls=0;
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
    removedCount=0; removedFromCount=0; goneCount=0; messageCount=0;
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
    removedCount=0; removedFromCount=0; goneCount=0; messageCount=0;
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
    check(removedCount==EXPECTED_BASE_FILES+1,"the marker and kit files are removed");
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

/* Design record 0117: the NDIS 6.20 layer beside the host. */
#define LAYERTEXT "the kit's layer"
static int removedPath(const char *path)
{
    int i;
    for (i=0;i<removedCount;++i) if (samePath(removed[i].path,path)) return 1;
    for (i=0;i<removedFromCount;++i) if (samePath(removedFrom[i].path,path)) return 1;
    return 0;
}

/* A scratch name of the layer's left in the NDIS folder: a staged copy
 * (WKNDIS6.NEW, or a temporary name of the WK6...TMP form) or the record's
 * next version (NDIS620.NEW). */
static int stagedLeft(void)
{
    int i;
    for (i=0;i<fsFileCount;++i)
        if (startsWithFold(fsFiles[i].path,NDISDIR "\\WK6") || startsWithFold(fsFiles[i].path,NDISDIR "\\WKNDIS6.") ||
            samePath(fsFiles[i].path,NDISDIR "\\NDIS620.NEW")) return 1;
    return 0;
}

/* The kit's record of the layer as a run writes it: compared with the
 * record a run wrote, and written for the cases that stand for a run that
 * was stopped part way. */
static void layerRecordText(char *text,const char *state,const char *image,const char *stage)
{
    static const char digits[]="0123456789ABCDEF";
    unsigned char digest[32];
    char sha[65];
    int i;
    WkSha256(image,strlen(image),digest);
    for (i=0;i<32;++i) { sha[2*i]=digits[digest[i]>>4]; sha[2*i+1]=digits[digest[i]&15]; }
    sha[64]=0;
    wsprintf(text,"WINWDM NDIS 6.20 layer 2\r\n%s\r\n%u\r\n%s\r\n%s\r\n",state,(unsigned)strlen(image),sha,stage);
}
#ifdef WK_INSTALL_MAINT_TEST
static void writeLayerRecord(const char *state,const char *image,const char *stage)
{
    char text[240];
    NDIS6_RECORD r;
    layerRecordText(text,state,image,stage);
    /* Change the layer's fixture state without discarding a real Setup
     * run's companion ownership. Fixtures with no record keep the old form. */
    if (ndis6ReadRecord(LAYERMARK,&r)==1 && r.cngPhase)
        wsprintf(text+strlen(text),"%c:%lu:%s\r\n",r.cngPhase,r.cngSize,r.cngSha);
    seedFileWith(LAYERMARK,text);
}
#endif
/* Whether the record names this image, placed. */
static int layerRecordNames(const char *image)
{
    char text[220];
    FsFile *file=findFile(LAYERMARK);
    size_t length;
    layerRecordText(text,"placed",image,"-");
    length=strlen(text);
    return file && file->size>=length && !memcmp(file->data,text,length);
}

/* Whether the record reads as this state (pending or placed). */
static int layerRecordIs(const char *state)
{
    FsFile *file=findFile(LAYERMARK);
    size_t head=sizeof("WINWDM NDIS 6.20 layer 2\r\n")-1, n=strlen(state);
    return file && file->size>head+n+2 && !memcmp(file->data+head,state,n) &&
           !memcmp(file->data+head+n,"\r\n",2);
}

static void caseSucceedsNdis620(void)
{
    reset();
    check(runInstall620(),"install succeeds with NDIS 6.20");
    check(findFile(HOSTFILE) && fileHolds(LAYERFILE,LAYERTEXT),"the host and the layer are in the DRIVERS folder");
    check(layerRecordIs("placed") && layerRecordNames(LAYERTEXT),
          "the layer's record says it is placed, with the layer's size and SHA-256");
    {
        NDIS6_RECORD r;
        check(ndis6ReadRecord(LAYERMARK,&r)==1 && r.cngPhase=='I' && r.cngSize==strlen(CNGTEXT),
              "the layer record names the companion's placed identity");
    }
    check(fileHolds(CNGFILE,CNGTEXT) && !findFile(CNGSTAGE),"the companion is placed with the layer");
    check(!stagedLeft(),"no staged copy or record is left");
    removedCount=0; removedFromCount=0; goneCount=0; messageCount=0;
    check(WkUninstall(0),"uninstall succeeds");
    check(!findFile(LAYERFILE) && removedPath(LAYERFILE),"the layer this kit placed is removed");
    check(!findFile(CNGFILE) && removedPath(CNGFILE),"the companion this kit placed is removed");
    check(!findFile(LAYERMARK) && !findDir(NDISDIR) && !findDir(KITDIR),"nothing is left");
}

static void caseCngCompanion(void)
{
    reset();
    seedFileWith(NATIVECNG,"system CNG");
    remove("C:\\KIT\\RDCCNG.SYS");
    seedFileWith(CNGFILE,"foreign companion");
    check(runInstall620() && fileHolds(CNGFILE,"foreign companion"),
          "native CNG skips the foreign companion collision and placement");
    check(WkUninstall(0) && fileHolds(NATIVECNG,"system CNG") &&
          fileHolds(CNGFILE,"foreign companion"),"uninstall keeps both providers");

    reset();
    strcpy(failAttrName,NATIVECNG);
    check(!runInstall620() && !findFile(LAYERFILE) && !findDir(KITDIR),
          "a denied native probe refuses before placement");

    reset();
    remove("C:\\KIT\\RDCCNG.SYS");
    check(!runInstall620() && !findFile(LAYERFILE) && !findDir(KITDIR),
          "a missing kit companion refuses before placement");

    reset();
    seedFileWith(CNGFILE,CNGTEXT);
    check(!runInstall620() && !findFile(LAYERFILE) && !findFile(LAYERMARK),
          "an identical but unowned companion refuses the level");
    check(fileHolds(CNGFILE,CNGTEXT) && messageCount==1 && strstr(messages[0].path,"RDCCNG.SYS is already"),
          "collision message names the foreign companion and Setup leaves it");

    reset();
    check(runInstall620(),"place the layer and companion");
    strcpy(failMoveName,"C:\\WINDOWS\\SYSTEM32\\DRIVERS\\WKNDIS6.OLD");
    check(!WkUninstall(0) && fileHolds(LAYERFILE,LAYERTEXT) && fileHolds(CNGFILE,CNGTEXT),
          "a layer that cannot be removed keeps its companion");
    failMoveName[0]=0;
    strcpy(failRemoveName,CNGFILE);
    check(!WkUninstall(0) && !findFile(LAYERFILE) && fileHolds(CNGFILE,CNGTEXT) && findFile(LAYERMARK),
          "a locked companion keeps the layer record after layer removal");
    failRemoveName[0]=0;
    check(WkUninstall(0) && !findFile(CNGFILE) && !findFile(LAYERMARK),"retry removes the companion");

    reset();
    check(runInstall620(),"place the companion before replacing it");
    seedFileWith(CNGFILE,"another provider");
    check(WkUninstall(0) && fileHolds(CNGFILE,"another provider") && !findFile(LAYERMARK),
          "uninstall keeps a replacement companion and forgets its receipt");

    {
        const char phases[]="SP";
        unsigned i;
        for (i=0;i<sizeof(phases)-1;++i) {
            NDIS6_RECORD r;
            reset();
            check(runInstall620() && ndis6ReadRecord(LAYERMARK,&r)==1,"place the companion");
            r.cngPhase=phases[i];
            check(ndis6WriteRecord(NDISDIR,LAYERMARK,NDIS6_PLACED,&r,NULL),"record a stopped companion");
            remove(CNGFILE);
            seedFileWith(CNGSTAGE,"another stage");
            check(WkUninstall(0) && fileHolds(CNGSTAGE,"another stage") && !findFile(LAYERMARK),
                  "uninstall forgets a stopped receipt and keeps a foreign stage");
        }
    }

    {
        char source[PATH_CAP]="C:\\KIT\\RDCCNG.SYS";
        NDIS6_RECORD r;
        BOOL started=FALSE;
        const char *why=NULL;
        reset();
        check(runInstall620() && ndis6ReadRecord(LAYERMARK,&r)==1,"place the companion");
        remove(CNGFILE);
        r.cngPhase=0;
        check(ndis6WriteRecord(NDISDIR,LAYERMARK,NDIS6_PLACED,&r,NULL),"start from a layer-only record");
        strcpy(appearWhen,CNGSTAGE);
        strcpy(appearFile,CNGSTAGE);
        appearText="stage won by another writer";
        strcpy(failMoveName,LAYERMARK);
        failMoveSkip=1;
        check(!ndis6CngPlace(source,strrchr(source,'\\'),LAYERMARK,NDISDIR,&r,&started,&why) &&
              started && why==ndis6Unsure && ndis6ReadRecord(LAYERMARK,&r)==1 && r.cngPhase=='S' &&
              fileHolds(CNGSTAGE,appearText) && !findFile(CNGFILE),
              "a failed disown write is reported and leaves the recorded stage untouched");
        failMoveName[0]=0;
        check(ndis6Undo(KITDIR,started) && fileHolds(CNGSTAGE,appearText) &&
              ndis6ReadRecord(LAYERMARK,&r)==1 && !r.cngPhase && fileHolds(LAYERFILE,LAYERTEXT),
              "rollback retry clears the companion receipt and keeps the foreign stage and earlier layer");
    }
}

static void caseCngRecovery(void)
{
    static const char phases[]="SPPII";
    char source[PATH_CAP]="C:\\KIT\\RDCCNG.SYS";
    char *leaf=strrchr(source,'\\');
    const char *why=NULL;
    NDIS6_RECORD r;
    BOOL started;
    unsigned i;

#ifdef WK_INSTALL_MAINT_TEST
    reset();
    seedFileWith(NATIVECNG,"system CNG");
    remove("C:\\KIT\\RDCCNG.SYS");
    check(runInstall620() && !findFile(CNGFILE) && fileHolds(LAYERFILE,LAYERTEXT),
          "the wizard installs the layer without a bundled companion when native CNG exists");
#endif

    /* Receipts from the old ordering also survive replacing a layer
     * stage. Exercise both sides of the companion move. */
    for (i=0;i<sizeof(phases)-1;++i) {
        reset();
        check(runInstall620() && ndis6ReadRecord(LAYERMARK,&r)==1,"make a companion receipt");
        remove(LAYERFILE);
        if (i<2) {
            remove(CNGFILE);
            seedFileWith(CNGSTAGE,CNGTEXT);
        }
        if (i==4) seedFileWith(CNGSTAGE,CNGTEXT);
        seedFileWith(NDISDIR "\\" NDIS6_STAGE_NAME,LAYERTEXT);
        r.cngPhase=phases[i];
        check(ndis6WriteRecord(NDISDIR,LAYERMARK,i==3 ? NDIS6_DISCARDING : NDIS6_PENDING,
                               &r,NDIS6_STAGE_NAME),"interrupt before moving the layer");
        started=FALSE;
#ifdef WK_INSTALL_MAINT_TEST
        check(!ndis6CngPreflight(source,leaf,KITDIR),"preflight accepts the recorded companion across the layer retry");
#endif
        check(ndis6Place(source,leaf,KITDIR,&started,&why) && started &&
              fileHolds(CNGFILE,CNGTEXT) && !findFile(CNGSTAGE) && layerRecordNames(LAYERTEXT),
              "Setup carries the companion receipt across layer restaging");
    }

    for (i=0;i<2;++i) {
        reset();
        check(runInstall620() && ndis6ReadRecord(LAYERMARK,&r)==1,"make a placed layer");
        r.cngPhase=phases[i];
        check(ndis6WriteRecord(NDISDIR,LAYERMARK,NDIS6_PENDING,&r,NDIS6_STAGE_NAME),
              "record a moved layer with an unfinished companion");
        remove(CNGFILE);
        seedFileWith(CNGSTAGE,CNGTEXT);
        check(ndis6Settle(KITDIR,&r,TRUE)==NDIS6_OWNED && layerRecordIs("pending") &&
              !WkNdis620Installed(),
              "settle does not publish the layer while the companion is unfinished");
        started=FALSE;
        check(ndis6Place(source,leaf,KITDIR,&started,&why) &&
              ndis6ReadRecord(LAYERMARK,&r)==1 && r.state==NDIS6_PLACED && r.cngPhase=='I',
              "finish the companion before publishing the recovered layer");
    }

    reset();
    check(runInstall620() && ndis6ReadRecord(LAYERMARK,&r)==1,"make a companion to recover");
    r.cngPhase='P';
    check(ndis6WriteRecord(NDISDIR,LAYERMARK,NDIS6_PLACED,&r,NULL),"record only a pending move");
    check(WkUninstall(0) && fileHolds(CNGFILE,CNGTEXT) && !findFile(LAYERMARK),
          "a missing P stage does not authorize deletion of an identical destination");

    reset();
    check(runInstall620() && ndis6ReadRecord(LAYERMARK,&r)==1,"make a placed layer and companion");
    seedFileWith(CNGSTAGE,CNGTEXT);
    started=FALSE;
#ifdef WK_INSTALL_MAINT_TEST
    check(!ndis6CngPreflight(source,leaf,KITDIR),"preflight accepts matching stage and final files");
#endif
    check(ndis6Place(source,leaf,KITDIR,&started,&why) && !started &&
          fileHolds(CNGFILE,CNGTEXT) && !findFile(CNGSTAGE),
          "the matching redundant stage is retired without re-arming rollback of the installed companion");

    reset();
    check(runInstall620() && ndis6ReadRecord(LAYERMARK,&r)==1,"make a companion receipt for stage validation");
    remove(CNGFILE);
    r.cngPhase='S';
    check(ndis6WriteRecord(NDISDIR,LAYERMARK,NDIS6_PLACED,&r,NULL),"record an interrupted companion-only addition");
    seedFileWith(CNGSTAGE,CNGTEXT);
#ifdef WK_INSTALL_MAINT_TEST
    check(!ndis6CngPreflight(source,leaf,KITDIR),"preflight accepts the matching stage");
#endif
    seedFileWith(CNGSTAGE,"the kit");
    started=FALSE;
    check(!ndis6Place(source,leaf,KITDIR,&started,&why) && !started && fileHolds(CNGSTAGE,"the kit") &&
          ndis6ReadRecord(LAYERMARK,&r)==1 && r.cngPhase=='S',
          "placement rechecks the stage and preserves its receipt if the bytes changed after preflight");
    seedFileWith(CNGSTAGE,CNGTEXT);
    check(ndis6Place(source,leaf,KITDIR,&started,&why) && started && fileHolds(CNGFILE,CNGTEXT) &&
          ndis6Undo(KITDIR,started) && !findFile(CNGFILE) && fileHolds(LAYERFILE,LAYERTEXT) &&
          ndis6ReadRecord(LAYERMARK,&r)==1 && r.state==NDIS6_PLACED && !r.cngPhase,
          "rollback after resuming a companion-only stage keeps the earlier layer");
    r.cngPhase='S';
    check(ndis6WriteRecord(NDISDIR,LAYERMARK,NDIS6_PLACED,&r,NULL),"record an empty stage reservation");
    seedFileWith(CNGSTAGE,"");
#ifdef WK_INSTALL_MAINT_TEST
    check(ndis6CngPreflight(source,leaf,KITDIR)==ndis6CngRetry,"preflight refuses a mismatched reservation");
#endif
    check(WkUninstall(0) && fileHolds(CNGSTAGE,""),
          "an empty stage has no recorded identity and stays alone");
}

static void caseCngRecordFields(void)
{
    static const char next[]=NDISDIR "\\" NDIS6_MARK_NEXT;
    NDIS6_RECORD r;
    char record[240], *field;
    size_t i, length;

    reset();
    check(runInstall620() && ndis6ReadRecord(LAYERMARK,&r)==1,"make a receipt to test its encoding");
    layerRecordText(record,"placed",LAYERTEXT,"-");
    field=record+strlen(record);
    wsprintf(field,"I:%lu:%s\r\n",r.cngSize,r.cngSha);
    length=strlen(field);
    for (i=1;i<=length;++i) {
        char tail=field[i];
        field[i]=0;
        seedFileWith(next,record);
        field[i]=tail;
        check(ndis6NextIsKits(next)==1,"a record stopped inside the companion field is a valid prefix");
    }
    wsprintf(field,"I:0%lu:%s\r\n",r.cngSize,r.cngSha);
    seedFileWith(next,record);
    seedFileWith(LAYERMARK,record);
    check(ndis6NextIsKits(next)==0 && ndis6ReadRecord(LAYERMARK,&r)==NDIS6_MALFORMED,
          "neither parser accepts a leading zero in the companion size");
    r.cngPhase='I';
    r.cngSize=1000000000UL;
    strcpy(r.cngSha,r.sha);
    remove(next);
    check(!ndis6WriteRecord(NDISDIR,LAYERMARK,NDIS6_PLACED,&r,NULL) && !findFile(next) &&
          fileHolds(LAYERMARK,record),"record writer rejects overlong fields before opening the temporary");
}

static void caseNdis620Unticked(void)
{
    reset();
    check(runInstall(TRUE,FALSE),"install succeeds with NDIS 5.x");
    check(!findFile(LAYERFILE) && !findFile(LAYERMARK),"no layer without the 6.20 choice");
    seedFile(LAYERFILE);
    removedCount=0; removedFromCount=0; goneCount=0;
    check(WkUninstall(0),"uninstall succeeds");
    check(findFile(LAYERFILE) && !removedPath(LAYERFILE),"a layer this kit did not place is kept");
}

static void caseNdis620Present(void)
{
    reset();
    seedFile(LAYERFILE);
    check(!runInstall620(),"install reports failure");
    check(findFile(LAYERFILE) && !removedPath(LAYERFILE),"the layer found in DRIVERS is kept");
    check(!findFile(LAYERMARK),"no record is left");
    check(!findFile(HOSTFILE) && removedHost(),"the host this run placed is removed");
    check(!findDir(NDISDIR) && !findDir(KITDIR),"the NDIS and kit folders are removed");
    check(messageCount==1 && strstr(messages[0].path,"WKNDIS6.SYS is already")!=0,
          "the message names the layer already there");
}

static void caseNdis620MoveFails(void)
{
    reset();
    strcpy(failMoveName,LAYERFILE);
    check(!runInstall620(),"install reports failure");
    check(!findFile(LAYERFILE) && !removedPath(LAYERFILE),"no layer is left and none is removed");
    check(!stagedLeft() && !findFile(LAYERMARK),"the staged copy and the record are removed");
    check(!findFile(HOSTFILE) && !findDir(KITDIR),"the run is taken back");
}

static void caseNdis620RollbackInUse(void)
{
    reset();
    failService=TRUE;
    strcpy(failRemoveName,LAYERFILE);
    check(!runInstall620(),"install reports failure");
    check(findFile(LAYERFILE) && findFile(LAYERMARK),"the layer in use stays with its record");
    check(findFile(KITDIR "\\KIT.ID") && findFile(KITDIR "\\UNINST.EXE") &&
          findFile(NDISDIR "\\OEMSETUP.INF"),"the marker, the uninstaller and the INF stay for Uninstall");
    failRemoveName[0]=0;
    failService=FALSE;
    check(WkUninstall(0),"Uninstall then removes the layer");
    check(!findFile(LAYERFILE) && !findFile(HOSTFILE) && !findDir(KITDIR),"nothing is left");
}

static void caseUninstallNdis620InUse(void)
{
    reset();
    check(runInstall620(),"install succeeds with NDIS 6.20");
    strcpy(failRemoveName,LAYERFILE);
    check(!WkUninstall(0),"uninstall reports the layer in use");
    check(findFile(LAYERFILE) && findFile(LAYERMARK) && findFile(KITDIR "\\UNINST.EXE") && findFile(HOSTFILE),
          "the layer, its record, the uninstaller and the host stay for a retry");
    failRemoveName[0]=0;
    check(WkUninstall(0),"the retry succeeds");
    check(!findFile(LAYERFILE) && !findDir(KITDIR),"the retry removes the layer");
}

/* A record not in the kit's form proves nothing: Uninstall deletes it and
 * keeps the layer, which it cannot prove the kit's. */
static void caseNdis620BadRecord(void)
{
    reset();
    check(runInstall620(),"install succeeds with NDIS 6.20");
    seedFileWith(LAYERMARK,"not a record");
    removedCount=0; removedFromCount=0;
    check(WkUninstall(0),"uninstall succeeds");
    check(fileHolds(LAYERFILE,LAYERTEXT) && !removedPath(LAYERFILE) && !findDir(KITDIR),
          "the layer is kept, the record and the kit go");
}

/* The digest taken in pieces equals the digest taken whole, over the
 * padding's boundaries; "abc" gives FIPS 180-4's digest, and 55, 56, 63 and
 * 64 bytes of "a", the padding's boundaries, give digests computed apart
 * (Python's hashlib.sha256), so that a fault shared by both entry points is
 * caught. */
static void caseSha256Pieces(void)
{
    static const unsigned char abc[32]={
        0xba,0x78,0x16,0xbf,0x8f,0x01,0xcf,0xea,0x41,0x41,0x40,0xde,0x5d,0xae,0x22,0x23,
        0xb0,0x03,0x61,0xa3,0x96,0x17,0x7a,0x9c,0xb4,0x10,0xff,0x61,0xf2,0x00,0x15,0xad};
    static const size_t sizes[]={0,1,55,56,63,64,65,119,120,128,1000};
    static const struct { size_t size; unsigned char digest[32]; } known[]={
        {55,{0x9f,0x43,0x90,0xf8,0xd3,0x0c,0x2d,0xd9,0x2e,0xc9,0xf0,0x95,0xb6,0x5e,0x2b,0x9a,
             0xe9,0xb0,0xa9,0x25,0xa5,0x25,0x8e,0x24,0x1c,0x9f,0x1e,0x91,0x0f,0x73,0x43,0x18}},
        {56,{0xb3,0x54,0x39,0xa4,0xac,0x6f,0x09,0x48,0xb6,0xd6,0xf9,0xe3,0xc6,0xaf,0x0f,0x5f,
             0x59,0x0c,0xe2,0x0f,0x1b,0xde,0x70,0x90,0xef,0x79,0x70,0x68,0x6e,0xc6,0x73,0x8a}},
        {63,{0x7d,0x3e,0x74,0xa0,0x5d,0x7d,0xb1,0x5b,0xce,0x4a,0xd9,0xec,0x06,0x58,0xea,0x98,
             0xe3,0xf0,0x6e,0xee,0xcf,0x16,0xb4,0xc6,0xff,0xf2,0xda,0x45,0x7d,0xdc,0x2f,0x34}},
        {64,{0xff,0xe0,0x54,0xfe,0x7a,0xe0,0xcb,0x6d,0xc6,0x5c,0x3a,0xf9,0xb6,0x1d,0x52,0x09,
             0xf4,0x39,0x85,0x1d,0xb4,0x3d,0x0b,0xa5,0x99,0x73,0x37,0xdf,0x15,0x46,0x68,0xeb}}};
    unsigned char data[1000], whole[32], pieces[32], a[64];
    WK_SHA256 sum;
    size_t i, s, at, step;
    memset(a,'a',sizeof(a));
    for (i=0;i<sizeof(known)/sizeof(known[0]);++i) {
        WkSha256(a,known[i].size,whole);
        check(!memcmp(whole,known[i].digest,32),"a run of a at a padding boundary gives the computed digest");
        WkSha256Start(&sum);
        for (at=0;at<known[i].size;++at) WkSha256Add(&sum,a+at,1);
        WkSha256End(&sum,pieces);
        check(!memcmp(pieces,known[i].digest,32),"the same a byte by byte gives the computed digest");
    }
    for (i=0;i<sizeof(data);++i) data[i]=(unsigned char)(i*7+3);
    WkSha256Start(&sum);
    WkSha256Add(&sum,"ab",2);
    WkSha256Add(&sum,"c",1);
    WkSha256End(&sum,pieces);
    check(!memcmp(pieces,abc,32),"abc in pieces gives the standard digest");
    for (s=0;s<sizeof(sizes)/sizeof(sizes[0]);++s)
        for (step=1;step<=70;step+=23) {
            WkSha256(data,sizes[s],whole);
            WkSha256Start(&sum);
            for (at=0;at<sizes[s];at+=step)
                WkSha256Add(&sum,data+at,sizes[s]-at<step ? sizes[s]-at : step);
            WkSha256End(&sum,pieces);
            check(!memcmp(whole,pieces,32),"the digest in pieces equals the digest whole");
        }
}

/* A copy of the kit's own layer that appears in the layer's place while
 * the run records its pending placement: the move fails, and the clean-up
 * keeps that file, which this run did not move there, though its bytes are
 * the ones recorded. */
static void caseNdis620SameBytesAppear(void)
{
    reset();
    strcpy(appearWhen,NDISDIR "\\NDIS620.NEW");
    strcpy(appearFile,LAYERFILE);
    appearText=LAYERTEXT;
    check(!runInstall620(),"install reports failure");
    check(fileHolds(LAYERFILE,LAYERTEXT) && !removedPath(LAYERFILE),"the copy that appeared is kept");
    check(!stagedLeft() && !findFile(LAYERMARK),"the run's staged copy and its record go");
}

/* The moved layer is checked before it is recorded as placed: a layer
 * changed between the move and the check is not recorded, and the clean-up
 * keeps it, as not the one recorded. */
static void caseNdis620ChangedAfterMove(void)
{
    reset();
    strcpy(alterMoveName,LAYERFILE);
    check(!runInstall620(),"install reports failure");
    check(fileHolds(LAYERFILE,"changed after the move") && !removedPath(LAYERFILE),"the changed file is kept");
    check(!findFile(LAYERMARK) && !stagedLeft(),"no record of it is left");
}

/* A record that is there but cannot be read (held without read sharing)
 * proves nothing either way: Uninstall keeps it and the layer, and stops. */
static void caseNdis620RecordUnreadable(void)
{
    reset();
    check(runInstall620(),"install succeeds with NDIS 6.20");
    strcpy(failReadName,LAYERMARK);
    removedCount=0; removedFromCount=0; messageCount=0;
    check(!WkUninstall(0),"uninstall reports a record it cannot read");
    check(fileHolds(LAYERFILE,LAYERTEXT) && findFile(LAYERMARK) && findFile(KITDIR "\\UNINST.EXE") &&
          !removedPath(LAYERFILE),"the layer, its record and the uninstaller stay");
    check(messageCount==1 && strstr(messages[0].path,"could not check WKNDIS6.SYS")!=0,
          "the message says the layer could not be checked");
    failReadName[0]=0;
    check(WkUninstall(0),"the retry succeeds");
    check(!findFile(LAYERFILE) && !findDir(KITDIR),"the retry removes the layer");
}

/* A replacement put in the layer's place after Uninstall checked it: the
 * layer is moved to a private name and checked there before it is
 * deleted, so the replacement is moved back and kept. */
static void caseNdis620ReplacedAfterCheck(void)
{
    reset();
    check(runInstall620(),"install succeeds with NDIS 6.20");
    strcpy(alterFromName,LAYERFILE);
    removedCount=0; removedFromCount=0;
    check(WkUninstall(0),"uninstall succeeds");
    check(fileHolds(LAYERFILE,"replaced before the move") && !removedPath(LAYERFILE),"the replacement is kept");
    check(!findFile(LAYERMARK) && !findDir(KITDIR),"the kit and its record go");
}

/* The layer in use, moved to its private name, and the move back failing:
 * the record says where the layer is, and the retry puts it back and then
 * removes it. */
static void caseNdis620MoveBackFails(void)
{
    reset();
    check(runInstall620(),"install succeeds with NDIS 6.20");
    strcpy(failRemoveName,LAYERFILE);
    strcpy(failMoveName,LAYERFILE);
    check(!WkUninstall(0),"uninstall reports the layer");
    check(!findFile(LAYERFILE) && layerRecordIs("removing") && findFile(KITDIR "\\UNINST.EXE"),
          "the layer is at its private name, which the record names");
    failRemoveName[0]=0;
    failMoveName[0]=0;
    check(WkUninstall(0),"the retry succeeds");
    check(!findFile(LAYERFILE) && !findDir(KITDIR) && !stagedLeft(),"the retry removes the layer");
}

/* The staged copy written short: it is deleted through the handle that
 * wrote it, so that the run leaves no name in the NDIS folder and the next
 * Setup, the write fault gone, finds the WINWDM folder as it was. */
static void caseNdis620StageShort(void)
{
    reset();
    strcpy(shortWriteName,NDISDIR "\\WKNDIS6.NEW");
    removedCount=0; removedFromCount=0;
    check(!runInstall620(),"install reports failure");
    check(!findFile(NDISDIR "\\WKNDIS6.NEW") && removedPath(NDISDIR "\\WKNDIS6.NEW"),
          "the short staged copy is deleted through its handle");
    check(!findFile(LAYERFILE) && !findFile(LAYERMARK) && !findDir(NDISDIR) && !findDir(KITDIR),
          "no layer, no record, and the run is taken back");
    shortWriteName[0]=0;
    messageCount=0;
    check(runInstall620(),"the next Setup succeeds");
    check(fileHolds(LAYERFILE,LAYERTEXT) && layerRecordIs("placed") && layerRecordNames(LAYERTEXT) && !stagedLeft(),
          "it places the layer and records it");
}

/* A staged copy written short whose deletion through its handle fails: it
 * stays under a discarding record in the kit's form (the identity of the
 * empty name made for it), so that the next run, Uninstall, finds it and
 * deletes it. */
static void caseNdis620StageShortKept(void)
{
    reset();
    strcpy(shortWriteName,NDISDIR "\\WKNDIS6.NEW");
    strcpy(failRemoveName,NDISDIR "\\WKNDIS6.NEW");
    check(!runInstall620(),"install reports failure");
    check(findFile(NDISDIR "\\WKNDIS6.NEW") && layerRecordIs("discarding"),
          "the short copy stays under a discarding record");
    check(!WkNdis620Installed(),"the discarding record names no layer");
    shortWriteName[0]=0;
    failRemoveName[0]=0;
    check(findFile(KITDIR "\\UNINST.EXE")!=NULL,"the kit stays for the retry");
    messageCount=0;
    check(WkUninstall(0),"Uninstall succeeds");
    check(!findFile(NDISDIR "\\WKNDIS6.NEW") && !findFile(LAYERFILE) && !findDir(KITDIR) && !stagedLeft(),
          "it deletes the short copy and the kit");
}

/* The staged copy replaced once the handle that wrote it is closed: its
 * identity is the bytes written, so the replacement is neither recorded as
 * pending nor moved; the run's own staged name is deleted with what it holds
 * (a file put there by another process is outside the design, record 0117). */
static void caseNdis620StageReplaced(void)
{
    reset();
    strcpy(alterCloseName,NDISDIR "\\WKNDIS6.NEW");
    removedCount=0; removedFromCount=0;
    check(!runInstall620(),"install reports failure");
    check(!findFile(NDISDIR "\\WKNDIS6.NEW"),"the run's staged name is deleted with what it holds");
    check(!findFile(LAYERFILE) && !findFile(LAYERMARK),"no layer and no record");
}

/* Nothing of the kit's left: no kit folder or file in it, no host, and
 * nothing in the DRIVERS folder under the layer's name or a scratch name of
 * the kit's, either form. */
static int kitLeft(void)
{
    int i;
    for (i=0;i<fsFileCount;++i)
        if (startsWithFold(fsFiles[i].path,KITDIR "\\") || layerName(fsFiles[i].path) ||
            samePath(fsFiles[i].path,CNGFILE)) return 1;
    return findDir(KITDIR) || findDir(NDISDIR) || findFile(HOSTFILE)!=NULL;
}

/* A killed process closes its handles; its streams are gone with it. */
static void stopCleanup(void)
{
    int i;
    stopAfter=0;
    for (i=0;i<FAKE_HANDLES;++i)
        if (fakeHandles[i].used) CloseHandle((HANDLE)((char *)0+0x100+i));
    for (i=0;i<FS_STREAMS;++i) streams[i].used=0;
}

/* A run stopped after each of its steps on the layer's names in turn, as a
 * process killed there (stopAfter): Setup with NDIS 6.20 (sweep 0), Setup
 * whose move of the layer fails, so that its clean-up runs (sweep 1), and
 * Uninstall of a kit with the layer (sweep 2). Whatever step it stopped
 * after, Uninstall then succeeds and removes the recorded kit files. If
 * the companion move was still pending, it preserves the final name. */
static void ndis620StopSweep(int sweep)
{
    volatile int k, stops=0, finished=0;
    char what[160];
    BOOL ok;
    for (k=1;k<80;++k) {
        reset();
        if (sweep==2) check(runInstall620(),"install succeeds with NDIS 6.20");
        if (sweep==1) strcpy(failMoveName,LAYERFILE);
        stopAfter=k;
        stopSteps=0;
        if (!setjmp(stopJump)) {
            ok=sweep==2 ? WkUninstall(0) : runInstall620();
            stopAfter=0;
            sprintf(what,"sweep %d: the run not stopped (%d steps) ends as it does unstopped",sweep,k-1);
            check(sweep==1 ? !ok : ok,what);
            if (sweep==2) check(!kitLeft(),"Uninstall leaves nothing of the kit's");
            finished=1;
            break;
        }
        stopCleanup();
        ++stops;
        failMoveName[0]=0;
        messageCount=0;
        {
            NDIS6_RECORD r;
            BOOL pendingCng=ndis6ReadRecord(LAYERMARK,&r)==1 && r.cngPhase=='P' &&
                            fileHolds(CNGFILE,CNGTEXT) && !findFile(CNGSTAGE);
            if (pendingCng)
                check(r.state==NDIS6_PENDING && !findFile(LAYERFILE),
                      "CNG can move only after the layer is pending and before it reaches the final name");
            sprintf(what,"sweep %d, stopped after step %d: Uninstall succeeds",sweep,k);
            check(WkUninstall(0),what);
            if (pendingCng) {
                check(fileHolds(CNGFILE,CNGTEXT) && !findFile(LAYERMARK),
                      "Uninstall preserves a destination the P receipt cannot prove");
                remove(CNGFILE);
            }
        }
        sprintf(what,"sweep %d, stopped after step %d: Uninstall leaves nothing of the kit's",sweep,k);
        check(!kitLeft(),what);
        sprintf(what,"sweep %d, stopped after step %d: the next Setup succeeds and places the layer",sweep,k);
        check(runInstall620() && fileHolds(LAYERFILE,LAYERTEXT) && layerRecordNames(LAYERTEXT) && !stagedLeft(),what);
    }
    /* Every step was a stop point (the run once ran to its end, after
     * stopping at each step before it), and there are as many as the run
     * has: a placement makes, writes and moves its record, its staged copy
     * and the layer. */
    check(finished && stops==k-1 && stops>=(sweep==2 ? 4 : 10),"the run is stopped after each of its steps");
}

/* The first record write's move fails and so does the deletion of the
 * record's next version it made: the clean-up reports the file it could
 * not take back and keeps the kit's marker and uninstaller, so that
 * Uninstall, the faults gone, takes it and leaves nothing. */
static void caseNdis620NextLeft(void)
{
    reset();
    strcpy(failMoveName,LAYERMARK);
    strcpy(failRemoveName,NDISDIR "\\NDIS620.NEW");
    check(!runInstall620(),"install reports failure");
    check(findFile(NDISDIR "\\NDIS620.NEW") && findFile(KITDIR "\\KIT.ID") && findFile(KITDIR "\\UNINST.EXE"),
          "the next version that could not be deleted stays with the kit's marker and uninstaller");
    failMoveName[0]=0;
    failRemoveName[0]=0;
    messageCount=0;
    check(WkUninstall(0),"Uninstall succeeds");
    check(!kitLeft(),"Uninstall leaves nothing of the kit's");
}

/* A first record write stopped before its move, its next version then
 * unreadable: whose it is cannot be told, so Uninstall stops and keeps the
 * kit; the fault gone, it settles the file and leaves nothing. */
static void caseNdis620NextUnreadable(void)
{
    reset();
    check(runInstall(TRUE,FALSE),"install succeeds with the NDIS layer, no 6.20 layer placed yet");
    seedFileWith(NDISDIR "\\NDIS620.NEW","WINWDM NDIS 6.20 layer 2\r\npla");
    strcpy(failReadName,NDISDIR "\\NDIS620.NEW");
    messageCount=0;
    check(!WkUninstall(0),"Uninstall stops on a next version it cannot read");
    check(findFile(NDISDIR "\\NDIS620.NEW") && findFile(KITDIR "\\KIT.ID") && findFile(KITDIR "\\UNINST.EXE"),
          "the file, the kit's marker and its uninstaller stay");
    failReadName[0]=0;
    check(WkUninstall(0),"the retry succeeds");
    check(!kitLeft(),"the retry leaves nothing of the kit's");
}

/* Each flush of the record and payload in turn failing (record 0117):
 * Setup with NDIS 6.20 (sweep 0) and Uninstall of a kit with the layer
 * (sweep 2). A flush that fails stops the run at the record or payload
 * write that failed: a failed Setup takes back all it made, its own clean-up settling
 * the record it left, and a failed Uninstall is finished by its retry;
 * nothing of the kit's is left, and the next Setup succeeds and places the
 * layer. */
static void ndis620FlushSweep(int sweep)
{
    int k, failed=0, finished=0;
    char what[160];
    BOOL ok;
    for (k=1;k<40;++k) {
        reset();
        if (sweep==2) check(runInstall620(),"install succeeds with NDIS 6.20");
        flushFailAt=k;
        flushCount=0;
        ok=sweep==2 ? WkUninstall(0) : runInstall620();
        flushFailAt=0;
        if (flushCount<k) {
            sprintf(what,"flush sweep %d: the run with no flush failing (%d flushes) succeeds",sweep,k-1);
            check(ok,what);
            finished=1;
            break;
        }
        ++failed;
        sprintf(what,"flush sweep %d, flush %d failing: the run fails",sweep,k);
        check(!ok,what);
        messageCount=0;
        if (sweep==2) {
            sprintf(what,"flush sweep %d, flush %d failing: the retry succeeds",sweep,k);
            check(WkUninstall(0),what);
        }
        sprintf(what,"flush sweep %d, flush %d failing: nothing of the kit's is left",sweep,k);
        check(!kitLeft(),what);
        sprintf(what,"flush sweep %d, flush %d failing: the next Setup succeeds and places the layer",sweep,k);
        check(runInstall620() && fileHolds(LAYERFILE,LAYERTEXT) && layerRecordNames(LAYERTEXT) && !stagedLeft(),what);
    }
    /* Each placement has three record writes and two payload flushes.
     * Removal writes the record once before moving the layer. */
    check(finished && failed==k-1 && failed==(sweep==2 ? 2 : 16),"each of the run's flushes failed in turn");
}

static void caseNdis620SetupFlush(void) { ndis620FlushSweep(0); }
static void caseNdis620UninstallFlush(void) { ndis620FlushSweep(2); }
static void caseNdis620SetupStopped(void) { ndis620StopSweep(0); }
static void caseNdis620CleanupStopped(void) { ndis620StopSweep(1); }
static void caseNdis620UninstallStopped(void) { ndis620StopSweep(2); }

/* A layer whose attributes cannot be read is not missing: the record stays. */
static void caseNdis620LayerDenied(void)
{
    reset();
    check(runInstall620(),"install succeeds with NDIS 6.20");
    strcpy(failReadName,LAYERFILE);
    strcpy(failAttrName,LAYERFILE);
    messageCount=0;
    check(!WkUninstall(0),"uninstall reports a layer it cannot check");
    check(findFile(LAYERFILE) && layerRecordIs("placed"),"the layer and its record stay");
    failReadName[0]=0;
    failAttrName[0]=0;
    check(WkUninstall(0),"the retry succeeds");
    check(!findFile(LAYERFILE) && !findDir(KITDIR),"the retry removes the layer");
}

/* A complete record followed by a NUL and more bytes is not the kit's. */
static void caseNdis620RecordNul(void)
{
    FsFile *file;
    size_t n;
    reset();
    check(runInstall620(),"install succeeds with NDIS 6.20");
    file=findFile(LAYERMARK);
    n=file ? file->size : 0;
    if (file && n+6<=sizeof(file->data)) { memcpy(file->data+n,"\0extra",6); file->size=n+6; }
    removedCount=0; removedFromCount=0;
    check(WkUninstall(0),"uninstall succeeds");
    check(fileHolds(LAYERFILE,LAYERTEXT) && !removedPath(LAYERFILE),"the layer is kept, as the record is not the kit's");
}

/* A layer the kit placed, then deleted and replaced by another file: the
 * record no longer names it, so the uninstaller keeps it. */
static void caseNdis620Replaced(void)
{
    reset();
    check(runInstall620(),"install succeeds with NDIS 6.20");
    remove(LAYERFILE);
    seedFileWith(LAYERFILE,"another layer");
    removedCount=0; removedFromCount=0;
    check(WkUninstall(0),"uninstall succeeds");
    check(fileHolds(LAYERFILE,"another layer") && !removedPath(LAYERFILE),"the replacement is kept");
    check(!findFile(LAYERMARK) && !findDir(KITDIR),"the kit and its record go");
}

/* The move made, the record of the placement not finished, and the layer
 * not deletable: the record stays pending with the layer's identity, so
 * that Uninstall proves the layer the kit's and removes it. */
static void caseNdis620RecordAfterMoveFails(void)
{
    reset();
    /* The layer intent, the companion's three updates and the layer's
     * pending record succeed. The layer's placed record fails. */
    strcpy(failMoveName,LAYERMARK);
    failMoveSkip=5;
    strcpy(failRemoveName,LAYERFILE);
    check(!runInstall620(),"install reports failure");
    check(fileHolds(LAYERFILE,LAYERTEXT) && layerRecordIs("pending"),
          "the layer stays with a pending record of it");
    check(findFile(KITDIR "\\KIT.ID") && findFile(KITDIR "\\UNINST.EXE"),"the kit stays for Uninstall");
    failMoveName[0]=0;
    failRemoveName[0]=0;
    check(WkUninstall(0),"Uninstall succeeds");
    check(!findFile(LAYERFILE) && removedPath(LAYERFILE) && !findDir(KITDIR),"the layer is proved and removed");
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
    strcpy(failWriteName,NDISDIR "\\RDCWPA3.EXE");
    check(!runInstall(TRUE,TRUE),"install reports failure");
    check(goneCount==2 && samePath(goneDirs[0].path,NDISDIR) &&
          samePath(goneDirs[1].path,KITDIR),"the NDIS folder is removed before the kit folder");
    check(execCalls==0,"the service was not reached and its reg was not run");
    check(removedCount==EXPECTED_BASE_FILES+5,"the marker, kit, NDIS files and the host are removed");
    check(!findFile(NDISDIR "\\RDCWPA3.EXE") && !findFile(NDISDIR "\\WKWPASVC.EXE"),
          "no WPA program is left");
}

static void caseWpaRegFails(void)
{
    reset();
    execFail=1;
    check(!runInstall(TRUE,TRUE),"install reports failure");
    check(execCalls==1,"reg ran once and failed");
    check(removedCount==EXPECTED_BASE_FILES+7,"the marker, kit, NDIS, WPA files and the host are removed");
    check(!findFile(NDISDIR "\\RDCWPA3.EXE") && !findFile(NDISDIR "\\WKWPASVC.EXE"),
          "the WPA programs are taken back");
}

static void caseRollbackWpaDeletesKey(void)
{
    reset();
    failGroup=TRUE;
    check(!runInstall(TRUE,TRUE),"install reports failure");
    check(execCalls==2,"reg and unreg both ran");
    check(regDeleteCalls==2 && regPresent==0,"the Supplicant key and its subkey are deleted");
    check(!findFile(NDISDIR "\\RDCWPA3.EXE") && !findFile(NDISDIR "\\WKWPASVC.EXE"),
          "the WPA programs are taken back");
    check(groupAsked("Wireless networks"),"the Wireless networks item was asked for with the component");
    check(groupAsked("DeleteGroup(RDC WinWDM)"),"the group is removed on rollback");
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
    check(findFile(NDISDIR "\\RDCWPA3.EXE") && findFile(NDISDIR "\\WKWPASVC.EXE"),
          "the WPA programs are in the NDIS folder");
    check(groupAsked("Wireless networks"),"the Wireless networks item is in the group");
}

static void caseUninstallWpa(void)
{
    reset();
    check(runInstall(TRUE,TRUE),"install succeeds");
    removedCount=0; removedFromCount=0; goneCount=0; messageCount=0; execCalls=0;
    check(WkUninstall(0),"uninstall succeeds");
    check(execCalls==1,"unreg ran once");
    check(regDeleteCalls==2 && regPresent==0,"the Supplicant key and its subkey are deleted");
    check(!findFile(NDISDIR "\\RDCWPA3.EXE") && !findFile(NDISDIR "\\WKWPASVC.EXE"),
          "the WPA programs are removed");
    check(!findDir(NDISDIR) && !findDir(KITDIR),"the NDIS and kit folders are removed");
}

/* An earlier kit's window, WKWPA.EXE, left in RDCWPA3.EXE's place: the
 * component's removal takes it too (design record 0126, section 9). */
static void caseUninstallWpaOldWindow(void)
{
    reset();
    check(runInstall(TRUE,TRUE),"install succeeds");
    seedFile(NDISDIR "\\WKWPA.EXE");
    removedCount=0; goneCount=0; messageCount=0; execCalls=0;
    check(WkUninstall(0),"uninstall succeeds");
    check(!findFile(NDISDIR "\\WKWPA.EXE"),"the earlier kit's window is removed");
    check(!findDir(NDISDIR) && !findDir(KITDIR),"the NDIS and kit folders are removed");
}

static void caseUninstallWpaRegFails(void)
{
    reset();
    check(runInstall(TRUE,TRUE),"install succeeds");
    removedCount=0; removedFromCount=0; goneCount=0; messageCount=0; execCalls=0;
    execFail=1;
    check(!WkUninstall(0),"uninstall reports the service could not be removed");
    check(execCalls==1,"unreg was attempted");
    check(findFile(NDISDIR "\\WKWPASVC.EXE") && findFile(KITDIR "\\KIT.ID"),
          "the programs and the marker stay for a retry");
    execFail=0;
    removedCount=0; removedFromCount=0; goneCount=0; messageCount=0; execCalls=0;
    check(WkUninstall(0),"the retry succeeds");
    check(!findDir(NDISDIR) && !findDir(KITDIR),"the NDIS and kit folders are removed");
}

static void caseUninstallKeyFails(void)
{
    reset();
    check(runInstall(TRUE,TRUE),"install succeeds");
    removedCount=0; removedFromCount=0; goneCount=0; messageCount=0; execCalls=0;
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
    removedCount=0; removedFromCount=0; goneCount=0; messageCount=0; execCalls=0;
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
    check(!findFile(NDISDIR "\\RDCWPA3.EXE") && !findFile(NDISDIR "\\WKWPASVC.EXE"),
          "no WPA program is left");
    check(goneCount==2 && samePath(goneDirs[0].path,NDISDIR) &&
          samePath(goneDirs[1].path,KITDIR),"the NDIS folder is removed before the kit folder");
    check(removedCount==EXPECTED_BASE_FILES+5,"only this run's files are removed");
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
    check(WkInstall(0,0,FALSE,FALSE,TRUE,0,0,FALSE,FALSE),"opt-in install succeeds");
    check(optionSaved,"opt-in saved in kit settings");
    check(WkUninstall(0),"opt-in uninstall succeeds");
    check(!optionSaved,"uninstall removes setup choice");
    reset(); optionSaved=0; failGroup=TRUE;
    check(!WkInstall(0,0,FALSE,FALSE,TRUE,0,0,FALSE,FALSE),"opt-in group failure");
    check(!optionSaved,"rollback removes setup choice");
    reset(); optionSaved=0; optionFail=1;
    check(!WkInstall(0,0,FALSE,FALSE,TRUE,0,0,FALSE,FALSE),"option write failure rolls back");
    check(!findFile(KITDIR "\\KIT.ID"),"failed option write removes marker");
    optionFail=0;
    reset(); optionSaved=0;
    check(WkInstall(0,0,FALSE,FALSE,FALSE,0,0,FALSE,FALSE),"unticked option install");
    check(!optionSaved,"unticked option writes nothing");
    optionSaved=1;
    check(WkUninstall(0),"unticked uninstall succeeds");
    check(optionSaved,"unticked uninstall keeps an existing choice");
#ifdef WK_SETUP
    reset(); optionSaved=0;
    strcpy(failAttrName,KITDIR "\\WDM120.ID");
    check(WkInstall(0,0,FALSE,FALSE,-1,0,0,FALSE,TRUE),"an unspecified opt-in skips the marker probe");
    check(!optionSaved && !findFile(KITDIR "\\WDM120.ID"),"an unspecified opt-in writes no marker or choice");
    reset(); optionSaved=0;
    strcpy(failAttrName,KITDIR "\\WDM120.ID");
    check(!WkInstall(0,0,FALSE,FALSE,1,0,0,FALSE,TRUE) && WkInstallExitCode()==2,
          "an explicit opt-in refuses when its marker cannot be checked");
#endif
    reset(); optionSaved=0;
    strcpy(failWriteName,KITDIR "\\WDM120.ID");
    check(!WkInstall(0,0,FALSE,FALSE,TRUE,0,0,FALSE,FALSE),"option marker failure rolls back");
    check(!optionSaved,"marker failure removes choice");
    /* The marker is written before the choice: with the marker's write
     * failing and the choice's removal failing too, no choice is left that
     * Uninstall could not own. */
    reset(); optionSaved=0; optionDeleteFail=1;
    strcpy(failWriteName,KITDIR "\\WDM120.ID");
    check(!WkInstall(0,0,FALSE,FALSE,TRUE,0,0,FALSE,FALSE),"option marker failure with a stuck choice rolls back");
    check(!optionSaved,"no choice saved before its marker");
    optionDeleteFail=0;
    /* A marker opened and then written short: the rollback removes it. */
    reset(); optionSaved=0;
    strcpy(shortWriteName,KITDIR "\\WDM120.ID");
    check(!WkInstall(0,0,FALSE,FALSE,TRUE,0,0,FALSE,FALSE),"a short marker write rolls back");
    check(findFile(KITDIR "\\WDM120.ID")==0,"a short marker write leaves no marker");
    check(!optionSaved,"a short marker write saves no choice");
    reset(); optionSaved=0; failGroup=TRUE; optionDeleteFail=1;
    check(!WkInstall(0,0,FALSE,FALSE,TRUE,0,0,FALSE,FALSE),"choice rollback failure is reported");
    check(findFile(KITDIR "\\KIT.ID")!=0,"failed rollback retains kit marker");
    check(findFile(KITDIR "\\WDM120.ID")!=0,"failed rollback retains choice marker");
    optionDeleteFail=0; failGroup=FALSE;
    check(WkUninstall(0),"choice cleanup can be retried");
    check(!optionSaved,"retry removes the choice");
    reset(); optionSaved=0; failGroup=TRUE;
    strcpy(failRemoveName,KITDIR "\\WDM120.ID");
    check(!WkInstall(0,0,FALSE,FALSE,TRUE,0,0,FALSE,FALSE),"ownership marker rollback failure is reported");
    check(findFile(KITDIR "\\KIT.ID")!=0,"failed marker cleanup retains kit marker");
    failRemoveName[0]=0; failGroup=FALSE;
    check(WkUninstall(0),"marker cleanup can be retried");
#endif
}
#ifdef _WIN32
static void levelCases(void)
{
    reset();
    check(WkInstall(0,0,FALSE,FALSE,FALSE,0x105,0,FALSE,FALSE),"WDM 1.05 install succeeds");
    check(savedWdm==0x105 && savedNdis==0,"WDM only stages no NDIS ceiling");
    check(WkUninstall(0) && !savedWdm && !savedNdis,"removal clears staged ceilings");
#ifdef WK_NDIS
    reset();
    check(WkInstall(0,0,TRUE,FALSE,FALSE,0x110,0x500,FALSE,FALSE),"two ceilings install succeeds");
    check(savedWdm==0x110 && savedNdis==0x500,"both ceilings reach the storage writer");
    check(WkUninstall(0) && !savedWdm && !savedNdis,"removal clears both staged ceilings");
#endif
    reset(); osVersion=4; failSaveLevels=TRUE; savedWdm=0x105;
    check(!WkInstall(0,0,FALSE,FALSE,FALSE,0x110,0,FALSE,FALSE),"ceiling write failure is reported");
    check(!findFile(KITDIR "\\KIT.ID"),"ceiling write failure rolls back the kit");
    check(savedWdm==0x105 && !arpWrites && !arpDeletes,
          "refused levels are preserved and Add/Remove Programs is untouched");
    savedWdm=0; failSaveLevels=FALSE;

    reset(); osVersion=4; arpCreateFails=1;
    check(!WkInstall(0,0,FALSE,FALSE,FALSE,0x105,0,FALSE,FALSE),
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
    check(!runInstall(FALSE,FALSE),"the NT wizard refuses to install on Windows 95");
    check(!arpCreates && !arpWrites && !driverCalls && !findDir(KITDIR),
          "a refused install changes nothing");
    /* The NT service's removal; Windows 95, 98 and Me remove through DESKTOP,
     * whose removal retires the 9x log first (record 0093). */
    reset();
    check(runInstall(FALSE,FALSE),"an NT 3.51 install to remove under a Windows 95 version");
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
    check(runInstall(FALSE,FALSE),"NT 4.0 install succeeds");
    check(arpExists && !arpHandleOpen && arpWrites==3,"NT 4.0 publishes the entry and closes the key");
    check(!strcmp(arpDisplay,"RDC WinWDM"),"the display name is RDC WinWDM");
    check(!strcmp(arpCommand,"\"C:\\Windows NT\\WINWDM\\UNINST.EXE\""),
          "the command invokes the installed uninstaller with the path quoted");
    check(WkUninstall(0) && !arpExists && arpDeletes==1,"NT 4.0 uninstall removes the entry");

    reset();
    osVersion=5;
    check(runInstall(FALSE,FALSE) && arpExists,"later NT versions publish the entry");
    arpExists=0;
    check(WkUninstall(0) && arpDeletes==1,"uninstall accepts an absent entry");
}

static void caseDiagnosticsUninstall(void)
{
    reset();
    osVersion=4;
    check(runInstall(FALSE,FALSE),"install before removing Diagnostics");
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
    check(!runInstall(FALSE,FALSE),"a registry write failure fails the upgrade");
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
    check(!runInstall(FALSE,FALSE),"a late registry write failure fails the upgrade");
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
    check(!runInstall(FALSE,FALSE),"a write failure fails the upgrade over an empty value");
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
        check(!runInstall(FALSE,FALSE),"a write failure fails the upgrade over a wide value");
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
        check(!runInstall(FALSE,FALSE),"an unterminated uninstall string fails the upgrade");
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
    check(!runInstall(FALSE,FALSE),"a late write failure fails the upgrade over an empty name");
    check(arpRawSet[1] && !arpRawSize[1] && arpRawType[1]==REG_SZ && !strcmp(arpCommand,"old"),
          "rollback restores a present empty DisplayName");

    /* A cleanup failure before the entry's turn does not skip the entry. */
    reset();
    osVersion=4;
    arpExists=TRUE;
    strcpy(arpCommand,"\"D:\\OLDKIT\\UNINST.EXE\"");
    arpFailWrite=3;
    failClearLevels=TRUE;
    check(!WkInstall(0,0,FALSE,FALSE,FALSE,0x105,0,FALSE,FALSE),"a late failure with levels fails setup");
    check(!strcmp(arpCommand,"\"D:\\OLDKIT\\UNINST.EXE\"") && !arpDisplay[0],
          "the entry is restored even though clearing the levels failed");
    failClearLevels=FALSE;

    /* A value that cannot be read back stops before anything is written. */
    reset();
    osVersion=4;
    arpExists=TRUE;
    strcpy(arpCommand,"\"D:\\OLDKIT\\UNINST.EXE\"");
    arpQueryFails=1;
    check(!runInstall(FALSE,FALSE),"an unreadable entry fails the upgrade");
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
    static const char retry[]="step=CreateGroup retry recovered detail=[CreateGroup(RDC WinWDM)]";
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
    check(WkInstall(0,0,FALSE,FALSE,FALSE,0x105,0,FALSE,FALSE),"install the base kit with a WDM ceiling");
    check(WkInstalledComponents(&ndis,&wpa) && !ndis && !wpa,"read the version and the base selection");

    logPath(failWriteName,NDISDIR "\\WKNDIS31.SYS");
    check(!WkInstall(0,0,TRUE,TRUE,-1,0,0,FALSE,FALSE),"a failing add is reported");
    check(kitFilesExist() && !findDir(NDISDIR) && !findFile(HOSTFILE),"rollback keeps the base kit");
    failWriteName[0]=0;

    messageCount=0;
    check(WkInstall(0,0,TRUE,TRUE,-1,0,0x500,FALSE,FALSE),"add NDIS and WPA together");
    check(messageCount==1 && strstr(messages[0].path,"add it in Control Panel")!=0,
          "show the adapter note when maintenance adds NDIS");
    check(WkInstalledComponents(&ndis,&wpa) && ndis && wpa,"read the added components");
    check(savedWdm==0x105 && savedNdis==0x500 && levelChanges==1,"write only the changed ceiling");

    adapterInstalled=TRUE;
    check(!WkInstall(0,0,FALSE,FALSE,-1,0,0,FALSE,FALSE),"refuse while a translator is registered");
    check(findFile(HOSTFILE) && regPresent && execCalls==1,"refusal keeps both components and saved networks");
    adapterInstalled=FALSE;

    logPath(failRemoveName,NDISDIR "\\WKNDIS31.SYS");
    check(!WkInstall(0,0,FALSE,FALSE,-1,0,0,FALSE,FALSE),"report a locked translator");
    check(WkInstalledComponents(&ndis,&wpa) && ndis && !wpa,"ownership survives a partial removal");
    failRemoveName[0]=0;
    check(WkInstall(0,0,FALSE,FALSE,-1,0,0,FALSE,FALSE),"retry component removal");
    check(kitFilesExist() && !findDir(NDISDIR),"remove the components and keep the base kit");
    check(savedWdm==0x105 && savedNdis==0x500 && levelChanges==1 && driverCalls==1,
          "removal preserves levels and the base driver registration");

    check(findFile(KITDIR "\\KIT.VER") && findFile(KITDIR "\\KIT.VER")->size==15 &&
          !memcmp(findFile(KITDIR "\\KIT.VER")->data,"1.1\r\nRDC WinWDM",15),
          "the version file carries the product name");
    {
        FsFile *stamp=findFile(KITDIR "\\KIT.VER");
        check(!WkUnsupportedKit(),"a current kit is supported");
        memcpy(stamp->data,"1.1",3); stamp->size=3;
        check(WkUnsupportedKit(),"a version-only stamp is an unsupported kit, so the removal switches never reach validation");
        messageCount=0;
        check(!WkInstalledComponents(&ndis,&wpa) && !runInstall(TRUE,FALSE),
              "a kit written before the rename is refused");
        check(messageCount==1 && strstr(messages[0].path,"original uninstaller")!=0 &&
              kitFilesExist() && !findDir(NDISDIR),
              "the refusal names the original uninstaller and changes nothing");
    }
    seedFile(KITDIR "\\KIT.VER");
    check(!WkInstalledComponents(&ndis,&wpa) && !runInstall(TRUE,FALSE),
          "different versions cannot enter maintenance");

    reset();
    check(WkInstall(0,0,FALSE,FALSE,FALSE,0x105,0,FALSE,TRUE),"install the base kit silently");
    check(WkInstall(0,0,TRUE,TRUE,-1,0,0x500,FALSE,TRUE),"add NDIS and WPA silently");
    check(!messageCount,"silent maintenance suppresses the adapter note");
    failWirelessGroup=TRUE;
    check(WkInstall(0,0,TRUE,FALSE,-1,0,0,FALSE,FALSE),"remove WPA even if its shortcut remains");
    check(messageCount==1 && strstr(messages[0].path,"Wireless networks shortcut")!=0,
          "warn about the shortcut removal failure");
}
static void windows7Levels(void)
{
    BOOL ndis,wpa;
    reset();
    check(WkInstall(0,0,TRUE,FALSE,2,0x600,0x614,TRUE,TRUE),"install both Windows 7 levels");
    check(optionSaved==2 && !savedWdm && savedNdis==0x614,"stage value 2 and NDIS 6.20 without a WDM cap");
    check(findFile(LAYERFILE) && findFile(LAYERMARK) &&
          !findFile(NDISDIR "\\WKNDIS6.NEW"),"move the whole NDIS 6 image and record ownership");
    check(WkInstalledComponents(&ndis,&wpa) && ndis && !wpa && WkNdis620Installed(),"detect the installed NDIS 6 layer");
    check(WkInstall(0,0,TRUE,FALSE,-1,0,0,FALSE,TRUE),"remove just NDIS 6 in maintenance");
    check(findFile(HOSTFILE) && !findFile(LAYERFILE) && savedNdis==0x501,"remove the 6.20 cap and keep the NDIS 5 host");
    check(WkInstall(0,0,TRUE,FALSE,-1,0,0x614,TRUE,TRUE),"add NDIS 6 back in maintenance");
    check(findFile(LAYERFILE) && savedNdis==0x614,"restore the image and staged level");
    check(WkUninstall(0) && !findFile(LAYERFILE) && !findFile(HOSTFILE),"uninstall both owned NDIS hosts");

    reset();
    check(WkInstall(0,0,TRUE,FALSE,0,0x110,0x500,FALSE,TRUE),"install a kit with NDIS 5");
    seedFile("C:\\WINDOWS\\SYSTEM32\\DRIVERS\\WDMHOST.SYS");
    strcpy(findFile("C:\\WINDOWS\\SYSTEM32\\DRIVERS\\WDMHOST.SYS")->data,"earlier");
    check(!WkInstall(0,0,FALSE,FALSE,2,0x600,0,FALSE,TRUE) && WkInstallExitCode()==2,
          "refuse an unverified earlier WDMHOST");
    check(findFile(HOSTFILE) && savedNdis==0x500,"refuse before removing existing components");
    remove("C:\\KIT\\WKNDIS6.SYS");
    check(!WkInstall(0,0,TRUE,FALSE,-1,0,0x614,TRUE,TRUE) && WkInstallExitCode()==2,
          "refuse a source kit without the NDIS 6 image");
    check(findFile(HOSTFILE) && !findFile(LAYERFILE) && savedNdis==0x500,"the existing NDIS 5 layer is kept");
}

static void wdm600Maintenance(void)
{
    int owned;
    for (owned=0;owned<=1;++owned) {
        reset();
        check(WkInstall(0,0,FALSE,FALSE,0,0x110,0,FALSE,TRUE),"install with the original WDM cap");
        if (owned) {
            FsFile *hostImage=createFile("C:\\WINDOWS\\SYSTEM32\\DRIVERS\\WDMHOST.SYS");
            FsFile *sourceImage=findFile("C:\\KIT\\..\\HOST\\WDMHOST.SYS");
            if (!hostImage || !sourceImage) { check(0,"seed the bundled WDMHOST"); return; }
            strcpy(hostImage->data,sourceImage->data);
            hostImage->size=sourceImage->size;
            hostExists=TRUE; hostServiceMark="1"; hostWdm=0x120;
        }
        failLevelDelete="WdmMaxLevel";
        check(!WkInstall(0,0,FALSE,FALSE,2,0x600,0,FALSE,TRUE),"refuse when WDM cap deletion fails");
        check((owned ? hostWdm==0x120 : savedWdm==0x110),"failed deletion preserves the previous cap");
        failLevelDelete=NULL;
        failLevelWrite="WdmApproximate";
        check(!WkInstall(0,0,FALSE,FALSE,2,0x600,0,FALSE,TRUE),"refuse when the opt-in write fails");
        check((owned ? hostWdm==0x120 : savedWdm==0x110),"failed opt-in restores the previous cap");
        failLevelWrite=NULL;
        check(WkInstall(0,0,FALSE,FALSE,2,0x600,0,FALSE,TRUE),"maintenance changes WDM to 6.00");
        check(owned ? hostApproximate==2 && !hostWdm : pendingApproximate==2 && !savedWdm,
              "6.00 clears the old WDM cap");
        strcpy(failWriteName,KITDIR "\\WDM600.ID");
        if (owned) hostWdm=0x120; else savedWdm=0x110;
        check(WkInstall(0,0,FALSE,FALSE,2,0x600,0,FALSE,TRUE),"explicit 6.00 reuses its marker without opening it for writing");
        check(owned ? hostApproximate==2 && !hostWdm : pendingApproximate==2 && !savedWdm,
              "the remaining ceiling is cleared");
        seedFile("C:\\WINDOWS\\SYSTEM32\\DRIVERS\\WDMHOST.SYS");
        check(WkInstall(0,0,FALSE,FALSE,-1,0x600,0,FALSE,TRUE),
              "unchanged WDM 6.00 does not recheck the host image");
    }
}

static void caseNdis620Preflight(void)
{
    int maintenance, layer;
    for (maintenance=0;maintenance<=1;++maintenance) {
        for (layer=0;layer<=1;++layer) {
            reset();
            if (maintenance)
                check(WkInstall(0,0,TRUE,FALSE,0,0x110,0x500,FALSE,TRUE),"install the base NDIS payload");
            hostExists=TRUE;
            check(!WkInstall(0,0,layer,FALSE,layer ? -1 : 2,layer ? 0 : 0x600,layer ? 0x614 : 0,layer,TRUE) &&
                  WkInstallExitCode()==2,"refuse an independent host");
            check(driverCalls==maintenance && !removedCount && !levelChanges && !findFile(LAYERFILE),
                  "host refusal precedes changes");
        }
    }

    reset();
    check(!WkInstall(0,0,FALSE,FALSE,1,0x600,0,FALSE,TRUE) &&
          !driverCalls && !findDir(KITDIR),"the WDM 6.00 level requires opt-in 2");
    check(!WkInstall(0,0,TRUE,FALSE,0,0x110,0x614,FALSE,TRUE) &&
          !driverCalls && !findDir(KITDIR),"a 6.20 cap without the layer is refused");
    check(!WkInstall(0,0,TRUE,FALSE,0,0x110,0x501,TRUE,TRUE) &&
          !driverCalls && !findDir(KITDIR),"a 6.20 layer with a contradictory cap is refused");

    reset();
    osVersion=5;
    check(!WkInstall(0,0,FALSE,FALSE,2,0x600,0,FALSE,TRUE) && WkInstallExitCode()==2 &&
          !driverCalls && !findDir(KITDIR),"Windows 2000 refuses WDM 6.00 before setup writes");

    reset();
    remove("C:\\KIT\\WKNDIS.SYS");
    check(!WkInstall(0,0,TRUE,FALSE,0,0x110,0x614,TRUE,TRUE) && WkInstallExitCode()==2,
          "missing source NDIS host is refused before installing");
    check(!findDir(KITDIR) && removedCount==1,"missing payload causes no installation writes");

    reset();
    seedFile(LAYERFILE);
    check(!WkInstall(0,0,TRUE,FALSE,0,0x110,0x614,TRUE,TRUE) && WkInstallExitCode()==2,
          "a foreign final image is refused before a fresh install");
    check(!findDir(KITDIR) && !removedCount && findFile(LAYERFILE),"fresh refusal makes no changes");

    reset();
    check(WkInstall(0,0,TRUE,TRUE,0,0x110,0x500,FALSE,TRUE),"install NDIS and WPA before a collision");
    seedFile(NDISDIR "\\WKNDIS6.NEW");
    check(!WkInstall(0,0,TRUE,FALSE,-1,0,0x614,TRUE,TRUE) && WkInstallExitCode()==2,
          "a foreign stage is refused before maintenance");
    check(!removedCount && findFile(NDISDIR "\\WKWPASVC.EXE") && savedNdis==0x500,
          "staging collision leaves WPA and reporting levels intact");

    reset();
    check(WkInstall(0,0,TRUE,TRUE,0,0x110,0x500,FALSE,TRUE),"install NDIS and WPA before a malformed record");
    seedFileWith(LAYERMARK,"foreign record");
    seedFileWith(LAYERFILE,"foreign layer");
    check(!WkInstall(0,0,TRUE,FALSE,-1,0,0x614,TRUE,TRUE) && WkInstallExitCode()==2,
          "a malformed record cannot mask a final-name collision");
    check(!removedCount && findFile(NDISDIR "\\WKWPASVC.EXE") && fileHolds(LAYERMARK,"foreign record"),
          "the read-only refusal keeps WPA and the malformed record");

    reset();
    check(WkInstall(0,0,TRUE,FALSE,0,0x110,0x500,FALSE,TRUE),"install the base NDIS payload");
    strcpy(findFile(HOSTFILE)->data,"older");
    check(!WkInstall(0,0,TRUE,FALSE,-1,0,0x614,TRUE,TRUE) && WkInstallExitCode()==2,
          "the kit version cannot establish installed NDIS capability");
    check(!findFile(LAYERFILE) && savedNdis==0x500,"earlier image refusal preserves NDIS");
}

static void ndis6Transactions(void)
{
    reset();
    check(WkInstall(0,0,TRUE,FALSE,0,0x110,0x500,FALSE,TRUE),"install the base NDIS payload");
    failLevelWrite="NdisMaxLevel";
    logPath(failRemoveName,LAYERFILE);
    check(!WkInstall(0,0,TRUE,FALSE,-1,0,0x614,TRUE,TRUE),"failed cap write fails maintenance add");
    check(findFile(LAYERFILE) && findFile(LAYERMARK) && savedNdis==0x500,
          "failed file rollback keeps ownership and the prior cap");
    failLevelWrite=NULL;
    failRemoveName[0]=0;
    check(WkInstall(0,0,TRUE,FALSE,-1,0,0,FALSE,TRUE),"retry cleanup in maintenance");

    check(WkInstall(0,0,TRUE,FALSE,-1,0,0x614,TRUE,TRUE),"add NDIS 6 over an existing cap");
    failLevelWrite="WdmApproximate";
    check(!WkInstall(0,0,TRUE,FALSE,2,0x600,0,FALSE,TRUE),
          "failure to change WDM aborts the combined layer removal");
    check(findFile(LAYERFILE) && findFile(LAYERMARK) && savedNdis==0x614 &&
          savedWdm==0x110,"the failed combined removal leaves the layer and both caps");
    failLevelWrite=NULL;
    logPath(failRemoveName,LAYERFILE);
    check(!WkInstall(0,0,TRUE,FALSE,-1,0,0,FALSE,TRUE),"a locked final image fails removal");
    check(savedNdis==0x614 && findFile(LAYERFILE) && findFile(LAYERMARK),
          "a locked image leaves its reported level and placed record intact");
    failRemoveName[0]=0;
    failLevelWrite="NdisMaxLevel";
    failLevelDelete="NdisMaxLevel";
    check(!WkInstall(0,0,TRUE,FALSE,-1,0,0,FALSE,TRUE),"failed cap restoration fails maintenance removal");
    check(findFile(LAYERMARK) && savedNdis==0x614,"failed settings cleanup retains the record");
    failLevelWrite=failLevelDelete=NULL;
    check(WkInstall(0,0,TRUE,FALSE,-1,0,0,FALSE,TRUE) && savedNdis==0x500,
          "retry restores the previous NDIS cap");

    check(WkInstall(0,0,TRUE,FALSE,-1,0,0x614,TRUE,TRUE),"add NDIS 6 again");
    savedNdis=0x501;
    check(WkInstall(0,0,TRUE,FALSE,-1,0,0,FALSE,TRUE) && savedNdis==0x501,
          "implicit layer removal preserves the administrator's cap");
    check(WkInstall(0,0,FALSE,FALSE,-1,0,0,FALSE,TRUE) && savedNdis==0x501,
          "parent removal preserves the administrator's cap");

}

static void ndis6ParentRemoval(void)
{
    reset();
    check(WkInstall(0,0,TRUE,TRUE,0,0x110,0x500,FALSE,TRUE),"install NDIS and WPA");
    check(WkInstall(0,0,TRUE,TRUE,-1,0,0x614,TRUE,TRUE),"add the layer");
    logPath(failRemoveName,LAYERFILE);
    check(!WkInstall(0,0,FALSE,FALSE,-1,0,0,FALSE,TRUE),"a locked layer fails parent removal");
    check(findFile(HOSTFILE) && findFile(NDISDIR "\\OEMSETUP.INF") &&
          findFile(NDISDIR "\\WKWPASVC.EXE") && findFile(LAYERFILE) &&
          findFile(LAYERMARK) && savedNdis==0x500,"the components survive and the previous cap is restored");
    failRemoveName[0]=0;
    check(WkInstall(0,0,FALSE,FALSE,-1,0,0,FALSE,TRUE),"the retry removes both layers");
    check(!findFile(HOSTFILE) && !findFile(LAYERFILE) && !findFile(LAYERMARK) &&
          savedNdis==0x500,"the parent goes after the layer and the old cap returns");

    reset();
    check(WkInstall(0,0,TRUE,TRUE,0,0x110,0x500,FALSE,TRUE),"install NDIS and WPA");
    check(WkInstall(0,0,TRUE,TRUE,-1,0,0x614,TRUE,TRUE),"add the layer");
    logPath(failUnlinkName,LAYERMARK);
    check(!WkInstall(0,0,FALSE,FALSE,2,0x600,0,FALSE,TRUE),"report a failed removal record cleanup");
    check(!findFile(LAYERFILE) && findFile(LAYERMARK) && findFile(HOSTFILE) &&
          savedNdis==0x500 && pendingApproximate==2 && !savedWdm,
          "record cleanup failure keeps the restored NDIS cap and the applied WDM choice");
    failUnlinkName[0]=0;
    check(WkInstall(0,0,FALSE,FALSE,-1,0,0,FALSE,TRUE),"retry removes the record and parent");

    reset();
    check(WkInstall(0,0,TRUE,TRUE,0,0x110,0x500,FALSE,TRUE),"install NDIS and WPA");
    check(WkInstall(0,0,TRUE,TRUE,-1,0,0x614,TRUE,TRUE),"add the layer");
    logPath(failReadName,LAYERMARK);
    check(!WkInstall(0,0,FALSE,FALSE,-1,0,0,FALSE,TRUE),"an unreadable record blocks parent removal");
    check(findFile(NDISDIR "\\WKWPASVC.EXE") && !regDeleteCalls && findFile(HOSTFILE) &&
          findFile(LAYERFILE) && savedNdis==0x614,"the record check precedes any component removal");

    reset();
    check(WkInstall(0,0,TRUE,TRUE,0,0x110,0x500,FALSE,TRUE),"install NDIS and WPA");
    check(WkInstall(0,0,TRUE,TRUE,-1,0,0x614,TRUE,TRUE),"add the layer");
    writeLayerRecord("pending",LAYERTEXT,"WKNDIS6.NEW");
    seedFileWith(NDISDIR "\\WKNDIS6.NEW","a foreign staged file");
    check(!WkInstall(0,0,FALSE,FALSE,2,0x600,0,FALSE,TRUE),"a foreign stage blocks combined maintenance");
    check(findFile(NDISDIR "\\WKNDIS6.NEW") && findFile(NDISDIR "\\WKWPASVC.EXE") &&
          findFile(HOSTFILE) && findFile(LAYERFILE) && savedNdis==0x614 &&
          !pendingApproximate && savedWdm==0x110,
          "the rollback keeps both network components and restores the WDM ceiling");
}

static void ndis6HostHandoff(void)
{
    int preserve;
    for (preserve=0;preserve<=2;++preserve) {
        reset();
        check(WkInstall(0,0,TRUE,FALSE,2,0x600,0x614,TRUE,TRUE),"stage the two levels before HOSTCTL");
        hostExists=TRUE;
        hostNdis=preserve==1 ? 0x600 : 0x614;
        hostApproximate=preserve==1 ? 1 : 2;
        if (preserve!=2) {
            hostSetupNdis=0x501;
            hostSetupApproximate=2;
        }
        if (!preserve) {
            failLevelWrite="NdisMaxLevel";
            check(!WkInstall(0,0,FALSE,FALSE,-1,0,0,FALSE,TRUE),
                  "parent removal reports denied live cap restoration");
            check(findFile(LAYERFILE) && findFile(LAYERMARK) && savedNdis==0x614 &&
                  hostSetupNdis==0x501 && hostSetupApproximate==2,
                  "denied live cap restoration keeps the image, record, staged setting and host ownership");
            failLevelWrite=NULL;
            failLevelDelete="SetupNdisMaxLevel";
            check(!WkInstall(0,0,FALSE,FALSE,-1,0,0,FALSE,TRUE),
                  "denied ownership-record deletion is reported after taking the layer");
            check(!findFile(LAYERFILE) && !findFile(LAYERMARK) && findFile(HOSTFILE) &&
                  hostNdis==0x500 && hostSetupNdis==0x501,
                  "a registry cleanup failure keeps the restored level and the retry record");
            failLevelDelete=NULL;
        }
        check(WkInstall(0,0,FALSE,FALSE,-1,0,0,FALSE,TRUE),"remove the parent without owning WDMHOST");
        check(!findFile(LAYERFILE) && savedNdis==0x501 && !hostSetupNdis &&
              hostNdis==(preserve==1 ? 0x600U : preserve==2 ? 0x614U : 0x500U),
              "only a matching live cap supplied by Setup is restored");
        check(WkUninstall(0) && !hostSetupApproximate &&
              hostApproximate==(preserve==1 ? 1U : preserve==2 ? 2U : 0U),
              "only a matching live WDM opt-in supplied by Setup is removed");
    }
}

static void maintenanceOwnership(void)
{
    unsigned wdm, ndis, i;
    unsigned approximate;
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
              approximate==(unsigned)!owned,"read levels only from the selected key");
        check(WkChangeLevels(0x120,owned ? 0x500 : 0x501,owned,FALSE,FALSE,NULL,NULL),"write all three maintenance settings");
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
/* Design record 0117: 6.20 chosen and given up again on an installed NDIS
 * layer places and takes back the layer, the level saved with it: a failed
 * save takes the change back in both directions and a retry completes it;
 * a layer in use is kept, recorded, for a retry; another file at the
 * layer's place, or a pending record whose layer is not there, is never
 * taken for the kit's; removing the NDIS layer resets a 6.20 level. */
static void maintenanceNdis620(void)
{
    BOOL ndis,wpa;
    reset();
    check(WkInstall(0,0,TRUE,FALSE,FALSE,0x105,0x501,FALSE,TRUE),"install with NDIS 5.1");
    check(!findFile(LAYERFILE),"no layer with 5.1");
    check(WkInstall(0,0,TRUE,FALSE,-1,0,0x614,TRUE,TRUE),"choose 6.20 in maintenance");
    check(fileHolds(LAYERFILE,LAYERTEXT) && layerRecordIs("placed"),"the layer and its record are placed");
    check(savedNdis==0x614 && !stagedLeft(),"the 6.20 level is saved and nothing is staged");
    check(WkNdis620Installed(),"the placed layer reads as the kit's");
    levelChanges=0;
    check(WkInstall(0,0,TRUE,FALSE,-1,0,0,TRUE,TRUE),"keep 6.20 in maintenance");
    check(fileHolds(LAYERFILE,LAYERTEXT) && savedNdis==0x614 && levelChanges==1,
          "the layer stays and its level is written again");

    /* 6.20 back to 5.1, the save failing, then retried. */
    failLevelWrite="NdisMaxLevel"; messageCount=0;
    check(!WkInstall(0,0,TRUE,FALSE,-1,0,0x501,FALSE,FALSE),"a failed save of 5.1 is reported");
    check(fileHolds(LAYERFILE,LAYERTEXT) && layerRecordIs("placed") && savedNdis==0x614,
          "the layer, its record and 6.20 stay");
    check(messageCount==1 && strstr(messages[0].path,"could not save the reported levels")!=0,
          "one message says the levels were not saved");
    failLevelWrite=NULL;
    /* Saved, then the layer in use: 5.1 stays saved, the layer recorded. */
    strcpy(failRemoveName,LAYERFILE); messageCount=0;
    check(!WkInstall(0,0,TRUE,FALSE,-1,0,0x501,FALSE,FALSE),"a layer in use is reported");
    check(findFile(LAYERFILE) && layerRecordIs("placed") && savedNdis==0x501,
          "5.1 is saved and the layer stays recorded for a retry");
    check(messageCount==1 && strstr(messages[0].path,"WKNDIS6.SYS")!=0 && strstr(messages[0].path,"in use")!=0,
          "the message names the layer in use");
    failRemoveName[0]=0;
    check(WkInstall(0,0,TRUE,FALSE,-1,0,0,FALSE,TRUE),"keep 5.1: the retry");
    check(!findFile(LAYERFILE) && !findFile(LAYERMARK) && savedNdis==0x501,"the layer is taken back");
    check(!findFile(CNGFILE),"maintenance removes the companion after the layer");
    check(!WkNdis620Installed(),"no layer reads as the kit's");
    check(WkInstalledComponents(&ndis,&wpa) && ndis,"the NDIS layer stays installed");

    /* An older installation has the layer and a layer-only record. */
    seedFileWith(LAYERFILE,LAYERTEXT);
    writeLayerRecord("placed",LAYERTEXT,"-");
    failLevelWrite="NdisMaxLevel";
    check(!WkInstall(0,0,TRUE,FALSE,-1,0,0x614,TRUE,TRUE) && !findFile(CNGFILE) &&
          fileHolds(LAYERFILE,LAYERTEXT) && layerRecordNames(LAYERTEXT),
          "failed save rolls back the new companion and keeps the earlier layer receipt");
    failLevelWrite=NULL;
    check(WkInstall(0,0,TRUE,FALSE,-1,0,0x614,TRUE,TRUE) && fileHolds(CNGFILE,CNGTEXT),
          "maintenance adds the companion to an older layer-only placement");
    check(WkInstall(0,0,TRUE,FALSE,-1,0,0x501,FALSE,TRUE) && !findFile(CNGFILE),
          "giving up 6.20 also takes back the companion added in maintenance");

    /* 5.1 to 6.20, the save failing: the placement is taken back. */
    failLevelWrite="NdisMaxLevel";
    check(!WkInstall(0,0,TRUE,FALSE,-1,0,0x614,TRUE,TRUE),"a failed save of 6.20 is reported");
    check(!findFile(LAYERFILE) && !findFile(LAYERMARK) && savedNdis==0x501 && !stagedLeft(),
          "the layer placed in the run is taken back and 5.1 stays");
    /* The NDIS level is written last: a failed write of the approximate
     * choice before it leaves 5.1 saved, in step with the layer taken back. */
    failLevelWrite=NULL; failLevelWrite="WdmApproximate";
    check(!WkInstall(0,0,TRUE,FALSE,2,0x600,0x614,TRUE,TRUE),"a failed save of the WDM 6.00 choice with 6.20");
    check(!findFile(LAYERFILE) && !findFile(LAYERMARK) && savedNdis==0x501 && !stagedLeft(),
          "5.1 stays saved and the layer is taken back");
    failLevelWrite="NdisMaxLevel";
    /* The same with the layer in use: it stays recorded, 5.1 saved. */
    strcpy(failRemoveName,LAYERFILE);
    check(!WkInstall(0,0,TRUE,FALSE,-1,0,0x614,TRUE,TRUE),"a failed save with the layer in use");
    check(fileHolds(LAYERFILE,LAYERTEXT) && layerRecordIs("placed") && savedNdis==0x501,
          "the layer stays recorded and 5.1 stays saved");
    failRemoveName[0]=0; failLevelWrite=NULL;
    check(WkInstall(0,0,TRUE,FALSE,-1,0,0x614,TRUE,TRUE),"the retry of 6.20");
    check(fileHolds(LAYERFILE,LAYERTEXT) && savedNdis==0x614,"the recorded layer is kept and 6.20 saved");

    /* Another file in the layer's place is not the kit's. */
    remove(LAYERFILE);
    seedFileWith(LAYERFILE,"another layer");
    messageCount=0;
    check(!WkInstall(0,0,TRUE,FALSE,-1,0,0,TRUE,FALSE),"a replaced layer refuses 6.20");
    check(fileHolds(LAYERFILE,"another layer") && !findFile(LAYERMARK),"the replacement is kept, the record dropped");
    check(messageCount==1 && strstr(messages[0].path,"WKNDIS6.SYS is already")!=0,"the message names it");
    check(WkInstall(0,0,TRUE,FALSE,-1,0,0x501,FALSE,TRUE),"choose 5.1 with the replacement there");
    check(fileHolds(LAYERFILE,"another layer") && savedNdis==0x501,"the replacement is kept and 5.1 saved");
    remove(LAYERFILE);

    /* A run stopped after its pending record, before the move: the staged
     * copy goes and the layer is placed again. */
    seedFileWith(NDISDIR "\\WKNDIS6.NEW",LAYERTEXT);
    writeLayerRecord("pending",LAYERTEXT,"WKNDIS6.NEW");
    check(WkInstall(0,0,TRUE,FALSE,-1,0,0x614,TRUE,TRUE),"6.20 after a stopped run");
    check(!findFile(NDISDIR "\\WKNDIS6.NEW") && fileHolds(LAYERFILE,LAYERTEXT) && layerRecordIs("placed") &&
          !stagedLeft(),"the stopped run's copy goes and the layer is placed");
    /* A pending record whose move was made: the layer is proved the kit's. */
    writeLayerRecord("pending",LAYERTEXT,"WKNDIS6.NEW");
    check(WkInstall(0,0,TRUE,FALSE,-1,0,0x501,FALSE,TRUE),"5.1 after a pending record of a moved layer");
    check(!findFile(LAYERFILE) && removedPath(LAYERFILE) && !findFile(LAYERMARK),"the proved layer is taken back");
    /* A pending record and another file in the layer's place. */
    seedFileWith(LAYERFILE,"another layer");
    writeLayerRecord("pending",LAYERTEXT,"WKNDIS6.NEW");
    check(!WkInstall(0,0,TRUE,FALSE,-1,0,0x614,TRUE,TRUE),"6.20 refused over another file");
    check(fileHolds(LAYERFILE,"another layer") && !findFile(LAYERMARK),"the other file is kept, the record dropped");
    remove(LAYERFILE);
    /* A run stopped after its pending record, before the move, and a copy
     * of the same bytes put in the layer's place since: the staged copy,
     * still there as recorded, proves the move was not made, so that copy
     * is not the kit's and is kept; the staged copy and the record go. */
    seedFileWith(NDISDIR "\\WKNDIS6.NEW",LAYERTEXT);
    writeLayerRecord("pending",LAYERTEXT,"WKNDIS6.NEW");
    seedFileWith(LAYERFILE,LAYERTEXT);
    removedCount=0; removedFromCount=0; messageCount=0;
    check(!WkInstall(0,0,TRUE,FALSE,-1,0,0x614,TRUE,FALSE),"6.20 refused over a copy the kit did not move");
    check(fileHolds(LAYERFILE,LAYERTEXT) && !removedPath(LAYERFILE) && !findFile(LAYERMARK) &&
          !findFile(NDISDIR "\\WKNDIS6.NEW"),"the copy is kept, the staged copy and the record go");
    check(messageCount==1 && strstr(messages[0].path,"WKNDIS6.SYS is already")!=0,"the message names it");
    /* The same, the record not deletable: the staged copy, its proof, stays
     * with it, so that no later run claims the copy in the layer's place. */
    seedFileWith(NDISDIR "\\WKNDIS6.NEW",LAYERTEXT);
    writeLayerRecord("pending",LAYERTEXT,"WKNDIS6.NEW");
    strcpy(failRemoveName,LAYERMARK);
    check(!WkInstall(0,0,TRUE,FALSE,-1,0,0x614,TRUE,TRUE),"6.20 refused with the record not deletable");
    check(fileHolds(NDISDIR "\\WKNDIS6.NEW",LAYERTEXT) && layerRecordIs("pending") && fileHolds(LAYERFILE,LAYERTEXT),
          "the record keeps its staged copy and the copy in the layer's place stays");
    failRemoveName[0]=0;
    check(!WkInstall(0,0,TRUE,FALSE,-1,0,0x614,TRUE,TRUE),"the retry refuses the copy the kit did not move");
    check(!findFile(NDISDIR "\\WKNDIS6.NEW") && !findFile(LAYERMARK) && fileHolds(LAYERFILE,LAYERTEXT),
          "the staged copy and the record go, the copy stays");
    /* The staged copy that cannot be deleted: the record, marked as a
     * placement whose move was not made, stays naming it, so that the next
     * run finds it, and never proves the copy in the layer's place. */
    seedFileWith(NDISDIR "\\WKNDIS6.NEW",LAYERTEXT);
    writeLayerRecord("pending",LAYERTEXT,"WKNDIS6.NEW");
    strcpy(failRemoveName,NDISDIR "\\WKNDIS6.NEW");
    check(!WkInstall(0,0,TRUE,FALSE,-1,0,0x614,TRUE,TRUE),"a staged copy that cannot be deleted is reported");
    check(fileHolds(NDISDIR "\\WKNDIS6.NEW",LAYERTEXT) && layerRecordIs("discarding") && fileHolds(LAYERFILE,LAYERTEXT),
          "the copy stays recorded as discarded, and the copy in the layer's place stays");
    check(!WkNdis620Installed(),"a discarding record names no layer");
    failRemoveName[0]=0;
    removedCount=0; removedFromCount=0;
    check(!WkInstall(0,0,TRUE,FALSE,-1,0,0x614,TRUE,TRUE),"the retry refuses the copy the kit did not move");
    check(!findFile(NDISDIR "\\WKNDIS6.NEW") && !findFile(LAYERMARK) && fileHolds(LAYERFILE,LAYERTEXT) &&
          !removedPath(LAYERFILE),"the staged copy and then the record go, the copy in the layer's place stays");
    /* A discarding record whose staged name holds a copy part-written by a
     * run stopped while it wrote: the run's name, deleted whatever it holds,
     * then the record; the layer's place is not claimed. */
    seedFileWith(NDISDIR "\\WKNDIS6.NEW","part of the la");
    writeLayerRecord("discarding",LAYERTEXT,"WKNDIS6.NEW");
    removedCount=0; removedFromCount=0;
    check(!WkInstall(0,0,TRUE,FALSE,-1,0,0x614,TRUE,TRUE),"6.20 still refused over the copy in the layer's place");
    check(!findFile(NDISDIR "\\WKNDIS6.NEW") && !findFile(LAYERMARK) && fileHolds(LAYERFILE,LAYERTEXT) &&
          !removedPath(LAYERFILE),"the part-written copy and then the record go, the copy in the layer's place stays");
    /* The staged copy deleted and the record not: the discarding record
     * names a copy that is gone, and still proves nothing in the layer's
     * place. */
    seedFileWith(NDISDIR "\\WKNDIS6.NEW",LAYERTEXT);
    writeLayerRecord("pending",LAYERTEXT,"WKNDIS6.NEW");
    strcpy(failUnlinkName,LAYERMARK);
    check(!WkInstall(0,0,TRUE,FALSE,-1,0,0x614,TRUE,TRUE),"a record that cannot be deleted after its copy is reported");
    check(!findFile(NDISDIR "\\WKNDIS6.NEW") && layerRecordIs("discarding") && fileHolds(LAYERFILE,LAYERTEXT),
          "the copy goes, the record stays as discarding");
    failUnlinkName[0]=0;
    removedCount=0; removedFromCount=0;
    check(!WkInstall(0,0,TRUE,FALSE,-1,0,0x614,TRUE,TRUE),"the retry still refuses the copy in the layer's place");
    check(!findFile(LAYERMARK) && fileHolds(LAYERFILE,LAYERTEXT) && !removedPath(LAYERFILE),
          "the record goes and the copy in the layer's place stays");
    remove(LAYERFILE);
    /* A removal stopped with the layer at its private name: put back. */
    seedFileWith("C:\\WINDOWS\\SYSTEM32\\DRIVERS\\WKNDIS6.OLD",LAYERTEXT);
    writeLayerRecord("removing",LAYERTEXT,"WKNDIS6.OLD");
    check(WkInstall(0,0,TRUE,FALSE,-1,0,0x614,TRUE,TRUE),"6.20 after a stopped removal");
    check(fileHolds(LAYERFILE,LAYERTEXT) && layerRecordIs("placed") &&
          !findFile("C:\\WINDOWS\\SYSTEM32\\DRIVERS\\WKNDIS6.OLD"),"the layer is put back and recorded as placed");
    check(WkInstall(0,0,TRUE,FALSE,-1,0,0x501,FALSE,TRUE),"5.1 takes it away");
    check(!findFile(LAYERFILE) && !findFile(LAYERMARK),"the layer and its record go");
    /* A removing record whose private name is gone, the layer moved back
     * before the record was set back: the layer's path tells. */
    seedFileWith(LAYERFILE,LAYERTEXT);
    writeLayerRecord("removing",LAYERTEXT,"WKNDIS6.OLD");
    check(WkInstall(0,0,TRUE,FALSE,-1,0,0x614,TRUE,TRUE),"6.20 after a removal stopped once its layer was moved back");
    check(fileHolds(LAYERFILE,LAYERTEXT) && layerRecordIs("placed"),"the layer is the kit's again");
    remove(LAYERFILE);
    /* A removal stopped with the layer at its private name, and that file
     * replaced before it is put back: the file put back is checked, found
     * not the kit's, kept and not recorded. */
    seedFileWith("C:\\WINDOWS\\SYSTEM32\\DRIVERS\\WKNDIS6.OLD",LAYERTEXT);
    writeLayerRecord("removing",LAYERTEXT,"WKNDIS6.OLD");
    strcpy(alterFromName,"C:\\WINDOWS\\SYSTEM32\\DRIVERS\\WKNDIS6.OLD");
    removedCount=0; removedFromCount=0;
    check(!WkInstall(0,0,TRUE,FALSE,-1,0,0x614,TRUE,TRUE),"6.20 refused over the file put back");
    check(fileHolds(LAYERFILE,"replaced before the move") && !findFile(LAYERMARK) && !removedPath(LAYERFILE),
          "the file put back is kept and not recorded");
    alterFromName[0]=0;
    remove(LAYERFILE);
    seedFileWith(LAYERFILE,LAYERTEXT);
    writeLayerRecord("placed",LAYERTEXT,"-");
    /* A private name holding another file: a file moved away whose move back
     * failed; nothing is decided while it is there. */
    seedFileWith("C:\\WINDOWS\\SYSTEM32\\DRIVERS\\WKNDIS6.OLD","another file");
    writeLayerRecord("removing",LAYERTEXT,"WKNDIS6.OLD");
    check(!WkInstall(0,0,TRUE,FALSE,-1,0,0x501,FALSE,TRUE),"5.1 with another file at the private name is reported");
    check(layerRecordIs("removing") && fileHolds("C:\\WINDOWS\\SYSTEM32\\DRIVERS\\WKNDIS6.OLD","another file") &&
          fileHolds(LAYERFILE,LAYERTEXT),"the record, the file at the private name and the layer stay");
    remove("C:\\WINDOWS\\SYSTEM32\\DRIVERS\\WKNDIS6.OLD");
    check(WkInstall(0,0,TRUE,FALSE,-1,0,0x501,FALSE,TRUE),"5.1 then takes the layer away");
    check(!findFile(LAYERFILE) && !findFile(LAYERMARK),"the layer and its record go");
    /* A staged name that now holds another file is not the run's copy: it
     * is kept, the record forgotten, and 6.20 refused while it is there,
     * the staged name being made new. */
    seedFileWith(NDISDIR "\\WKNDIS6.NEW","someone's file");
    writeLayerRecord("pending",LAYERTEXT,"WKNDIS6.NEW");
    messageCount=0;
    check(!WkInstall(0,0,TRUE,FALSE,-1,0,0x614,TRUE,FALSE),"6.20 refused beside a reused staged name");
    check(fileHolds(NDISDIR "\\WKNDIS6.NEW","someone's file") && !findFile(LAYERFILE) && !findFile(LAYERMARK),
          "the other file is kept, the record forgotten, no layer placed");
    check(messageCount==1 && strstr(messages[0].path,"WKNDIS6.NEW")!=0,"the message names the staged name");
    remove(NDISDIR "\\WKNDIS6.NEW");
    check(WkInstall(0,0,TRUE,FALSE,-1,0,0x614,TRUE,TRUE),"6.20 once it is gone");
    check(fileHolds(LAYERFILE,LAYERTEXT) && layerRecordIs("placed"),"the layer is placed");
    /* A file at the private name that no record names is not the kit's: the
     * removal is refused while it is there, the layer and its record kept. */
    seedFileWith("C:\\WINDOWS\\SYSTEM32\\DRIVERS\\WKNDIS6.OLD","someone's file");
    check(!WkInstall(0,0,TRUE,FALSE,-1,0,0x501,FALSE,TRUE),"5.1 refused beside a file at the private name");
    check(fileHolds("C:\\WINDOWS\\SYSTEM32\\DRIVERS\\WKNDIS6.OLD","someone's file") &&
          fileHolds(LAYERFILE,LAYERTEXT) && layerRecordIs("placed"),"the file, the layer and its record stay");
    remove("C:\\WINDOWS\\SYSTEM32\\DRIVERS\\WKNDIS6.OLD");
    check(WkInstall(0,0,TRUE,FALSE,-1,0,0x501,FALSE,TRUE),"5.1 takes the layer back");
    /* A record naming a scratch name of another form, or the other state's,
     * is not in the kit's form: the record goes and no file is deleted. */
    seedFileWith(NDISDIR "\\WK6F4.TMP",LAYERTEXT);
    writeLayerRecord("pending",LAYERTEXT,"WK6F4.TMP");
    removedCount=0; removedFromCount=0;
    check(WkInstall(0,0,TRUE,FALSE,-1,0,0x501,FALSE,TRUE),"5.1 with a record naming a temporary name");
    check(fileHolds(NDISDIR "\\WK6F4.TMP",LAYERTEXT) && removedCount==1 && removedPath(LAYERMARK),
          "only the record is deleted");
    remove(NDISDIR "\\WK6F4.TMP");
    seedFileWith(NDISDIR "\\WKNDIS6.OLD",LAYERTEXT);
    writeLayerRecord("discarding",LAYERTEXT,"WKNDIS6.OLD");
    removedCount=0; removedFromCount=0;
    check(WkInstall(0,0,TRUE,FALSE,-1,0,0x501,FALSE,TRUE),"5.1 with a discarding record naming the private name");
    check(fileHolds(NDISDIR "\\WKNDIS6.OLD",LAYERTEXT) && removedCount==1 && removedPath(LAYERMARK),
          "only the record is deleted");
    remove(NDISDIR "\\WKNDIS6.OLD");
    /* A pending record naming a kit file, or a pattern, as its staged copy
     * is not in the kit's form: the record goes and no file is deleted. */
    /* The record names the kit file's own bytes, so that only the name's
     * form keeps it. */
    writeLayerRecord("pending","source file","OEMSETUP.INF");
    removedCount=0; removedFromCount=0;
    check(WkInstall(0,0,TRUE,FALSE,-1,0,0x501,FALSE,TRUE),"5.1 with a record naming a kit file");
    check(findFile(NDISDIR "\\OEMSETUP.INF") && !removedPath(NDISDIR "\\OEMSETUP.INF") && !findFile(LAYERMARK),
          "the kit file is kept and the record dropped");
    seedFileWith(NDISDIR "\\WK6A.TMP",LAYERTEXT);
    writeLayerRecord("pending",LAYERTEXT,"WK6*.TMP");
    removedCount=0; removedFromCount=0;
    check(WkInstall(0,0,TRUE,FALSE,-1,0,0x501,FALSE,TRUE),"5.1 with a record naming a pattern");
    check(fileHolds(NDISDIR "\\WK6A.TMP",LAYERTEXT) && removedCount==1 && removedPath(LAYERMARK),
          "only the record is deleted");
    remove(NDISDIR "\\WK6A.TMP");

    /* A file of the old fixed staging name is not the run's. */
    seedFileWith(NDISDIR "\\WKNDIS6.TMP","someone's file");
    check(WkInstall(0,0,TRUE,FALSE,-1,0,0x614,TRUE,TRUE),"6.20 beside a WKNDIS6.TMP");
    check(fileHolds(NDISDIR "\\WKNDIS6.TMP","someone's file") && fileHolds(LAYERFILE,LAYERTEXT),
          "the file is kept and the layer placed through the staged name");
    remove(NDISDIR "\\WKNDIS6.TMP");
    /* The record's next version a stopped run left is deleted when the
     * next run settles, whatever it holds; the record stands. */
    seedFileWith(NDISDIR "\\NDIS620.NEW","WINWDM NDIS 6.20 layer 2\r\npla");
    check(WkInstall(0,0,TRUE,FALSE,-1,0,0x614,TRUE,TRUE),"6.20 again beside a record's next version");
    check(!findFile(NDISDIR "\\NDIS620.NEW") && fileHolds(LAYERFILE,LAYERTEXT) && layerRecordNames(LAYERTEXT),
          "the next version goes and the layer stays the kit's");
    /* A file at the record's next version that is not a part of a record
     * of the kit's form is not the kit's: it is kept, no record is written
     * over it, and the removal stops while it is there, the layer and its
     * record kept. */
    {
        /* Text no record holds, and the record's head followed by
         * characters no record holds after it. */
        static const char *const others[]={"someone's notes","WINWDM NDIS 6.20 layer 2\r\nhq","WINWDM NDIS 6.20 layer 2\r\nxyz",
            "WINWDM NDIS 6.20 layer 2\r\n123","WINWDM NDIS 6.20 layer 2\r\nplaced\r\nAB",
            "WINWDM NDIS 6.20 layer 2\r\nremoving\r\n9\r\nA\r\n","WINWDM NDIS 6.20 layer 2\r\nplaced\r\n9\r\n0\r\n",
            "WINWDM NDIS 6.20 layer 2\r\nplaced\r\n01\r\n"};
        int o;
        for (o=0;o<8;++o) {
            seedFileWith(NDISDIR "\\NDIS620.NEW",others[o]);
            check(!WkInstall(0,0,TRUE,FALSE,-1,0,0x501,FALSE,TRUE),"5.1 stops beside another file at the record's next version");
            check(fileHolds(NDISDIR "\\NDIS620.NEW",others[o]) && fileHolds(LAYERFILE,LAYERTEXT) &&
                  layerRecordNames(LAYERTEXT),"the other file, the layer and its record are kept");
            remove(NDISDIR "\\NDIS620.NEW");
        }
    }
    check(WkInstall(0,0,TRUE,FALSE,-1,0,0x614,TRUE,TRUE),"6.20 again once it is gone");
    check(fileHolds(LAYERFILE,LAYERTEXT) && layerRecordNames(LAYERTEXT),"the layer stays the kit's");

    /* Removing the NDIS layer takes the layer and resets 6.20, the level
     * first, so that a layer in use stays recorded with 5.1 saved; adding
     * the NDIS layer again with no level chosen places no layer. */
    strcpy(failRemoveName,LAYERFILE);
    check(!WkInstall(0,0,FALSE,FALSE,-1,0,0,FALSE,TRUE),"removing the NDIS layer with the layer in use is reported");
    check(findFile(LAYERFILE) && layerRecordIs("placed") && savedNdis==0x501,
          "5.1 is saved first and the layer stays recorded");
    failRemoveName[0]=0;
    check(WkInstall(0,0,FALSE,FALSE,-1,0,0,FALSE,TRUE),"remove the NDIS layer");
    check(!findFile(LAYERFILE) && !findDir(NDISDIR),"the layer goes with the NDIS layer");
    check(savedNdis==0x501 && savedWdm==0x105,"the 6.20 level is reset to 5.1, the WDM level kept");
    check(WkInstall(0,0,TRUE,FALSE,-1,0,0,FALSE,TRUE),"add the NDIS layer again");
    check(!findFile(LAYERFILE) && savedNdis==0x501,"no layer and no 6.20 without the choice");
}

static void maintenanceNt3Kmdf(void)
{
    reset();
    check(WkInstall(0,0,FALSE,FALSE,2,0x600,0,FALSE,TRUE),"install at WDM 6.00");
    microsoftKmdf=TRUE;
    levelChanges=0;
    check(!WkInstall(0,0,FALSE,FALSE,0,0x110,0,FALSE,FALSE),"Microsoft KMDF refuses lowering");
    check(WkInstallExitCode()==2 && !levelChanges && pendingApproximate==2,
          "refuse before writing the NT 3.x WDM level");
    check(messageCount==1 && strstr(messages[0].path,"Remove Microsoft's KMDF"),
          "explain the Microsoft KMDF requirement");
    check(WkInstall(0,0,FALSE,FALSE,-1,0x600,0,FALSE,TRUE),"keep WDM 6.00");
    microsoftKmdf=FALSE;
    messageCount=0;
    kmdfRouteOpenError=5;
    check(!WkInstall(0,0,FALSE,FALSE,0,0x110,0,FALSE,FALSE),"a route read error refuses lowering");
    check(WkInstallExitCode()==2 && !levelChanges && pendingApproximate==2,
          "the route read error leaves the NT 3.x WDM level in place");
    check(messageCount==1 &&
          !strcmp(messages[0].path,"Could not check the KMDF route (error 5). The WDM level was not changed."),
          "report the registry error code");
    kmdfRouteOpenError=0;
    check(WkInstall(0,0,FALSE,FALSE,0,0x110,0,FALSE,TRUE),"lower the level after removal");
}

static void maintenanceNt3Host(void)
{
    reset();
    check(WkInstall(0,0,FALSE,FALSE,FALSE,0x105,0,FALSE,TRUE),"install base kit on NT 3.x");
    hostExists=TRUE;
    hostWdm=0x100;
    hostNdis=0x501;
    check(WkInstall(0,0,FALSE,FALSE,TRUE,0x120,0x500,FALSE,FALSE),"maintain an NT3 kit with a HOSTCTL service");
    check(messageCount==1 && strstr(messages[0].path,"kept the existing WDMHOST levels") &&
          strstr(messages[0].path,"Use HOSTCTL"),"explain how to change the existing levels");
    check(!levelChanges && hostWdm==0x100 && hostNdis==0x501 &&
          savedWdm==0x105 && !savedNdis && !pendingApproximate,
          "preserve live and pending levels");
    check(WkInstall(0,0,FALSE,FALSE,TRUE,0x120,0x500,FALSE,TRUE),"maintain the same kit silently");
    check(messageCount==1 && !levelChanges,"suppress the note and preserve levels in silent Setup");
}
#endif

int main(void)
{
#ifdef WK_INSTALL_MAINT_TEST
    runCase("NT 3.x maintenance with a HOSTCTL service",maintenanceNt3Host);
    runCase("NT 3.x Microsoft KMDF WDM floor",maintenanceNt3Kmdf);
    runCase("same-version component maintenance",maintenanceCases);
    runCase("NDIS 6.20 in maintenance",maintenanceNdis620);
    runCase("maintenance level ownership",maintenanceOwnership);
    runCase("Windows 7 install and maintenance",windows7Levels);
    runCase("WDM 6.00 cap transition",wdm600Maintenance);
    runCase("NDIS 6.20 read-only preflight",caseNdis620Preflight);
    runCase("NDIS 6.20 companion recovery",caseCngRecovery);
    runCase("NDIS 6.20 rollback and removal",ndis6Transactions);
    runCase("HOSTCTL level provenance on removal",ndis6HostHandoff);
    runCase("NDIS parent removal under the 6.20 layer",ndis6ParentRemoval);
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
    runCase("NDIS 6.20 install and uninstall",caseSucceedsNdis620);
    runCase("NDIS 6.20 CNG ownership and retry",caseCngCompanion);
    runCase("NDIS 6.20 companion recovery",caseCngRecovery);
    runCase("NDIS 6.20 companion record fields",caseCngRecordFields);
    runCase("NDIS 6.20 not chosen",caseNdis620Unticked);
    runCase("NDIS 6.20 layer already in DRIVERS",caseNdis620Present);
    runCase("NDIS 6.20 layer move fails",caseNdis620MoveFails);
    runCase("NDIS 6.20 rollback, layer in use",caseNdis620RollbackInUse);
    runCase("NDIS 6.20 uninstall, layer in use, then retry",caseUninstallNdis620InUse);
    runCase("NDIS 6.20 layer replaced, then uninstall",caseNdis620Replaced);
    runCase("NDIS 6.20 record after the move fails",caseNdis620RecordAfterMoveFails);
    runCase("NDIS 6.20 record not in the kit's form",caseNdis620BadRecord);
    runCase("NDIS 6.20 same bytes appear before the move",caseNdis620SameBytesAppear);
    runCase("NDIS 6.20 layer changed after the move",caseNdis620ChangedAfterMove);
    runCase("NDIS 6.20 record cannot be read",caseNdis620RecordUnreadable);
    runCase("NDIS 6.20 layer replaced after its check",caseNdis620ReplacedAfterCheck);
    runCase("NDIS 6.20 layer in use, its move back fails",caseNdis620MoveBackFails);
    runCase("NDIS 6.20 layer attributes denied",caseNdis620LayerDenied);
    runCase("NDIS 6.20 record with a NUL",caseNdis620RecordNul);
    runCase("NDIS 6.20 staged copy written short",caseNdis620StageShort);
    runCase("NDIS 6.20 staged copy written short and kept",caseNdis620StageShortKept);
    runCase("NDIS 6.20 staged copy replaced after its write",caseNdis620StageReplaced);
    runCase("NDIS 6.20 record's next version left by a failed clean-up",caseNdis620NextLeft);
    runCase("NDIS 6.20 record's next version unreadable",caseNdis620NextUnreadable);
    runCase("NDIS 6.20 Setup with each flush failing",caseNdis620SetupFlush);
    runCase("NDIS 6.20 Uninstall with each flush failing",caseNdis620UninstallFlush);
    runCase("NDIS 6.20 Setup stopped after each step",caseNdis620SetupStopped);
    runCase("NDIS 6.20 clean-up stopped after each step",caseNdis620CleanupStopped);
    runCase("NDIS 6.20 Uninstall stopped after each step",caseNdis620UninstallStopped);
    runCase("SHA-256 in pieces",caseSha256Pieces);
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
    runCase("uninstall removes an earlier kit's WKWPA.EXE",caseUninstallWpaOldWindow);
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
