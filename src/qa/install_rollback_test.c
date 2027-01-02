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

/* The kit volume's flush handle (kmdfReady): opened when volumeOpens, its
 * flushes and KIT.VER's counted for the KMDF step's order. */
static int volumeOpens=1;

#ifdef _WIN32
static int volumeFlushes, kitVersionFlushes;
#ifndef FILE_SHARE_WRITE
#define FILE_SHARE_WRITE 2UL
#endif
#define TEST_SYSTEM_HIVE ((HKEY)123)
/* What a step added to the SYSTEM hive: 1 not flushed, 2 the hive flushed and
 * its volume not yet, 0 settled. A step that finds the one before it unsettled
 * left Windows without a start after a power cut (settleSystemHive). */
static int hiveOwed, hiveSteps, hiveSettled;
static void check(BOOL ok,const char *what);
static void hiveWritten(void)
{
    check(!hiveOwed,"the step before is on the disk, the hive and its volume");
    hiveOwed=1;
    ++hiveSteps;
}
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
#ifdef _WIN32
/* The audio settings (record 0181, section 10); gui/service.c's own. */
static unsigned audioSaves, audioRestores, audioClears, waveRefreshes;
static BOOL failAudio, failWave, audioNeedsRestart;
static char waveTool[260];
BOOL WkClearPendingAudio(void) { ++audioClears; return TRUE; }
#endif
#ifdef WK_INSTALL_MAINT_TEST
#define WK_SETUP
DWORD WkAudioChoice[3];
BOOL WkSaveAudio(const DWORD values[3],BOOL *restart)
{
    (void)values;
    *restart=audioNeedsRestart;
    hiveWritten();                     /* a save that fails may have made the key */
    if (failAudio) return FALSE;
    ++audioSaves;
    return TRUE;
}
BOOL WkRestoreAudio(void) { ++audioRestores; hiveWritten(); return TRUE; }
static unsigned soundConnects;
BOOL WkConnectSound(const char *hostctl)
{
    ++soundConnects;
    hiveWritten();
    check(!strcmp(hostctl,"C:\\KIT\\host\\HOSTCTL.EXE"),"the HOSTCTL beside Setup connects the sound");
    return FALSE;                      /* which stops no Setup */
}
BOOL WkRefreshWave(const char *hostctl)
{
    ++waveRefreshes;
    hiveWritten();                     /* a WDMWAVE.DLL in use is deleted at the next start */
    strcpy(waveTool,hostctl);
    return !failWave;
}
/* The two system files as an earlier kit placed them: "old host", "old stream". */
#define WK_RELEASED_RDCCNG "3:68B076BE5BA974795F927BF1AA53B0DC2991B90D8D535A9DBAF33BAD74A2D3A3"
#define WK_RELEASED_WDMHOST "8:E697A66E7B046610C14543C2A9DCDE5347D4AAB8F197CAD25F8C1D76838855D4"
#define WK_RELEASED_WDMHOST_17 "11:403758524945FADA314371E187D56667B6BE11421A931637F9012B6357659B79"
#define WK_RELEASED_WDMHOST_18 "11:1F20FAF724C9C95BD5A16FE43AA8071FA6DBB63F67F6B8D5B8C4B34F9246EC0D"
#define WK_RELEASED_WDMHOST_19 "11:68F5F805A3784C9774C7420DBEDD1EFF15E15E70AE9F802B0F21B294CF1A08ED"
#define WK_RELEASED_WDMHOST_110 "12:A249B089A8EC04206F9712A07DCFA547F9BABC4F7EA040CFCF7AC3ADDFF2F431"
#define WK_RELEASED_STREAM "10:3CCE5A79D6C4F26075EBD9213884F806D67CD051FEB0F917D8AAFA85EE8A67C5"
#define WK_NOTICE_CAP 80 /* gui/kit.h */
#define WK_RELEASED_SIZE 6UL /* a small image with its two level bytes */
#define WK_RELEASED_LEVEL1 2UL
#define WK_RELEASED_LEVEL2 4UL
#ifndef WK_KIT_VERSION
#error WK_KIT_VERSION is required (installer/kit_version.nsh)
#endif
#define SEEK_END 2
static DWORD spaceClusters;
#define REG_MULTI_SZ 7UL
#define TEST_WDMKIT_SERVICE ((HKEY)7)
#define TEST_SESSION_MANAGER ((HKEY)8)
static const char *serviceImage, *busyProgram, *hostService;
#define HOST_LIVE_FILE "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\WDMHOST.SYS"
#define HOST_SIDE_FILE "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\RDCWDMH.SYS"
#ifdef WK_INSTALL_MAINT_TEST
static BOOL hasBytes(const char *path,const char *data,size_t size);
#endif
static DWORD hostStart;
static int hostNamings, failNaming, hostFlushes, failHostFlush;
static const char *failHostRead;
#ifdef WK_INSTALL_MAINT_TEST
static BOOL serviceGone;
#endif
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
#define REG_OPTION_VOLATILE 1UL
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

LONG RegCreateKeyExA(HKEY root,const char *key,DWORD reserved,char *cls,DWORD options,DWORD access,
                     void *security,HKEY *out,DWORD *made);
LONG RegDeleteValueA(HKEY h,const char *name);
LONG RegQueryValueExA(HKEY h,const char *name,DWORD *reserved,DWORD *type,BYTE *data,DWORD *size);
#include "install_maintenance_levels.h"


#endif
extern int snprintf(char *out, size_t cap, const char *format, ...);
/* What install.c asks of KERNEL32 besides the run time's declarations. */
BOOL GetVolumeInformationA(const char *root,char *label,DWORD labelSize,DWORD *serial,
                           DWORD *longest,DWORD *flags,char *system,DWORD size);
int lstrcmpiA(const char *a,const char *b);
#include "../gui/install.c"

/* The one C library function this harness prints with; stdio.h is left out
 * because FILE here is the run time's type. */
extern int printf(const char *format, ...);
extern int sprintf(char *out, const char *format, ...);

#define KITDIR "C:\\WINDOWS\\WINWDM"
static int flushedPrograms __attribute__((unused));
/* The uninstaller's temporary copy: written to the disk, refused, started. */
static int tempFlushed __attribute__((unused)), failTempFlush __attribute__((unused));
static int tempLaunched __attribute__((unused));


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
    char data[2048];
    size_t size;
    int unflushed;          /* its bytes may be lost at a power cut */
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
/* HOSTCTL early of the installed kit: which was asked, when, and what it
 * answers. No other program starts. */
static char hostAsked[PATH_CAP];
static int hostAsks, hostRemovedBefore, hostWaitFails;
static int soundRemovals, soundAsked, failSound;      /* HOSTCTL winmm remove */
#ifdef _WIN32
#define TEST_SOUND_HOST ((HKEY)20)
static int soundHost, soundReadFails;                  /* the host's key, there or not */
static DWORD soundParts;                               /* its WinMMAuto */
#endif
static DWORD hostExit;
/* The driver host's commands of design record 0201: what was asked, in order,
 * the kit's HostService mark and what host register answers. */
static char hostSteps[200];
#if !defined(WK_INSTALL_MAINT_TEST) && defined(WK_INSTALL_TEST_WIN32)
static int hostctlVanishes;   /* HOSTCTL.EXE goes once Uninstall has looked for it */
#endif
#if !defined(WK_INSTALL_MAINT_TEST) && defined(WK_INSTALL_TEST_WIN32)
/* The maintenance test has these beside its fake host. */
static const char *hostServiceMark;
static DWORD hostStart;
static BOOL hostExists;
#ifndef REG_DWORD
#define REG_DWORD 4UL
#endif
#endif
static int markAsked, registerExit, stepFails, stepAsked, hostDrivers, registerMade;
#define TEST_HOST_DRIVERS ((HKEY)30)
static int optionSaved, optionFail, optionDeleteFail;
#ifdef _WIN32
#define TEST_ARP_KEY "SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit"
#define TEST_ARP_HANDLE ((HKEY)3)
#define TEST_DIAG_KEY TEST_ARP_KEY "\\Diagnostics"
#define TEST_DIAG_HANDLE ((HKEY)7)
#define TEST_DIAG_CHILD_HANDLE ((HKEY)8)
#define TEST_HOST_MUTEX ((HANDLE)0x4444)
static int hostLocked;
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
/* HOSTCTL.N16 is made once for the kit's own HOSTCTL.EXE, and twice for each
 * file of the HOST folder: with faultAt only that time fails. */
#define SHARED_STAGE KITDIR "\\HOSTCTL.N16"
static int stageMade, faultAt;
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

static BOOL faulty(const char *name,const char *path)
{
    return name && name[0] && samePath(path,name) && (!faultAt || !samePath(path,SHARED_STAGE) || stageMade==faultAt);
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
    file->unflushed=0;
    return file;
}

static void seedFile(const char *path)
{
    FsFile *file=createFile(path);
    if (file) { strcpy(file->data,"source file"); file->size=11; }
}

/* The power goes at the cutIn-th step that writes: everything after it in
 * that run does not happen (firstInstallCuts). */
static int cutIn;
static void *cutTo[5];
static BOOL serviceTracked;             /* serviceGone follows WkService */
static __attribute__((noinline)) void power(void)
{
    if (cutIn && !--cutIn) __builtin_longjmp(cutTo,1);
}

#ifdef _WIN32
static int kmdfReceipt;
#endif
static void reset(void)
{
    int i;
    cutIn=0;
    serviceTracked=FALSE;
#ifdef _WIN32
    kmdfReceipt=WK_KMDF_RECEIPT_NONE;
#endif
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
    hostService=NULL;
    hostStart=2;
    hostNamings=failNaming=hostFlushes=failHostFlush=hostLocked=0;
    failHostRead=NULL;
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
    audioSaves=audioRestores=audioClears=waveRefreshes=0;
#ifdef WK_INSTALL_MAINT_TEST
    soundConnects=0;
#endif
    failAudio=failWave=audioNeedsRestart=FALSE;
    waveTool[0]=0;
    logsRemovedBeforeArp=FALSE;
#endif
    stageMade=faultAt=0;
    failWriteName[0]=0; failMkdirName[0]=0; shortWriteName[0]=0; wrongWriteName[0]=0;
    failRemoveName[0]=0; tempCounter=0; lastError=ERROR_ACCESS_DENIED; failAttrName[0]=0;
    driverCalls=0; groupCalls=0; groupItemCount=0;
    hostAsked[0]=0; hostAsks=hostRemovedBefore=hostWaitFails=0; hostExit=0;
    hostSteps[0]=0; markAsked=stepFails=stepAsked=hostDrivers=registerMade=0;
    /* As over a system where the command makes nothing: the cases of the
     * host set 0. */
    registerExit=1;
    soundRemovals=soundAsked=failSound=0;
#ifdef _WIN32
    soundHost=soundReadFails=0;
    soundParts=0;
#endif
#ifdef WK_INSTALL_MAINT_TEST
    serviceGone=FALSE;
#endif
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
    seedFile("C:\\KIT\\host\\STREAM.SYS");
    seedFile("C:\\KIT\\host\\WDMWAVE.DLL");
#if defined(_WIN32)
    seedFile("C:\\KIT\\host\\HOSTCTL.EXE");     /* Setup runs it, whatever the HOST folder's switch says */
#endif
}

/* The run time's streams, on the fake disk. */
/* A file another program holds without sharing. */
static const char *failReadName;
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
        if (!findFile(path) || (failReadName && samePath(path,failReadName))) return 0;
    } else {
        power();
        if (samePath(path,SHARED_STAGE)) ++stageMade;
        if (faulty(failWriteName,path)) return 0;
#if defined(WK_DRIVER_SETUP) && defined(_WIN32)
        if (!strncmp(path,KITDIR "\\HOST\\",strlen(KITDIR "\\HOST\\")) && !findDir(KITDIR "\\HOST")) return 0;
#endif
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
    file->unflushed=1;
    if (faulty(shortWriteName,s->path)) {
        if (faultAt) { memcpy(file->data,data,4); file->size=4; }       /* part of it is on the disk */
        s->bad=1;
        return 0;
    }
    want=size*count;
    if (file->size+want>sizeof(file->data)) { s->bad=1; return 0; }
    memcpy(file->data+file->size,data,want);
    if (want && faulty(wrongWriteName,s->path)) file->data[file->size]^=1;
    file->size+=want;
    power();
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
    int gone;
    if (findFile(path)) power();
    gone=removeFile(path);
    return gone;
}

int access(const char *path,int mode)
{
    (void)mode;
    if (failAttrName[0] && samePath(path,failAttrName)) return -1;
    return findFile(path) || findDir(path) ? 0 : -1;
}

int mkdir(const char *path)
{
    if (failMkdirName[0] && samePath(path,failMkdirName)) return -1;
    if (findDir(path)) return -1;
    if (fsDirCount>=FS_DIRS) return -1;
    power();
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
    power();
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

/* What a folder holds: ".", "..", then its files and folders. */
static char listed[PATH_CAP];
unsigned _dos_findnext(struct find_t *item)
{
    size_t length=strlen(listed);
    for (;;) {
        unsigned at=item->want++;
        const char *path;
        if (at<2) {
            strcpy(item->name,at ? ".." : ".");
            return 0;
        }
        at-=2;
        if (at<(unsigned)fsFileCount) path=fsFiles[at].path;
        else if ((at-=fsFileCount)<(unsigned)fsDirCount) path=fsDirs[at].path;
        else return 18;
        if (!startsWithFold(path,listed) || path[length]!='\\' || strchr(path+length+1,'\\')) continue;
        strcpy(item->name,path+length+1);
        return 0;
    }
}

unsigned _dos_findfirst(const char *pattern,unsigned attrib,struct find_t *item)
{
    const char *slash;
    (void)attrib;
    slash=strrchr(pattern,'\\');
    if (!slash) return 2;
    logPath(listed,pattern);
    listed[slash-pattern]=0;
    item->want=0;
    return findDir(listed) ? _dos_findnext(item) : 2;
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

#ifdef WK_INSTALL_MAINT_TEST
/* The key that says a restart of Windows is outstanding (record 0220). */
#define TEST_RESTART ((HKEY)124)
static int restartMarks, restartMarkFails;
LONG RegCreateKeyExA(HKEY root,const char *key,DWORD reserved,char *cls,DWORD options,DWORD access,
                     void *security,HKEY *out,DWORD *made)
{
    (void)cls; (void)security; (void)made;
    check(root==HKEY_LOCAL_MACHINE && samePath(key,"SOFTWARE\\WINWDM-Restart") && !reserved &&
          options==REG_OPTION_VOLATILE && access==KEY_SET_VALUE,"a key that Windows never writes to the disk");
    if (restartMarkFails) return ERROR_ACCESS_DENIED;
    ++restartMarks;
    *out=TEST_RESTART;
    return ERROR_SUCCESS;
}
#endif

LONG RegSetValueExA(HKEY h,const char *name,DWORD reserved,DWORD type,
                    const BYTE *data,DWORD size)
{
#ifdef WK_INSTALL_MAINT_TEST
    if (h==TEST_HOST_LEVELS && !strcmp(name,"ImagePath")) {
        const char *file=!strcmp((const char *)data,hostSide) ? HOST_SIDE_FILE : HOST_LIVE_FILE;
        check(type==REG_EXPAND_SZ && size==strlen((const char *)data)+1,"name the host as the manager does");
        check(hasBytes(file,"source file",11) || (strcmp((const char *)data,hostSide) && hasBytes(file,"old host",8)),
              "the service is given a whole file");
        check(hostLocked || hostStart,"a service with Start 0 is named under the mutex of its start");
        if (++hostNamings==failNaming) return ERROR_ACCESS_DENIED;
        /* NT stops with 0x7B when a boot driver has HOSTCTL's name. */
        check(strcmp((const char *)data,hostImage) || hostStart,"a host with Start 0 keeps the name NT starts it by");
        hostService=!strcmp((const char *)data,hostSide) ? hostSide : !strcmp((const char *)data,hostBoot) ? hostBoot : hostImage;
        return ERROR_SUCCESS;
    }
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
#ifdef WK_INSTALL_MAINT_TEST
    if (!strcmp(name,"HostService")) {
        check((h==TEST_ARP_HANDLE || h==TEST_PENDING_LEVELS) && type==REG_SZ && size==2 && !strcmp((const char *)data,"1"),
              "mark the kit's host as Explorer Setup does");
        hostServiceMark="1";
        hiveWritten();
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
#ifdef _WIN32
    stepAsked=0;
    if (strstr(command,"\" /cleanup")) {
        tempLaunched=tempFlushed ? 1 : -1;
        child->hProcess=child->hThread=NULL;
        return TRUE;
    }
    if (strstr(command,"HOSTCTL.EXE\" host register /setup") || strstr(command,"HOSTCTL.EXE\" midi remove") ||
        strstr(command,"HOSTCTL.EXE\" wave remove") || strstr(command,"HOSTCTL.EXE\" host unregister")) {
        const char *what=strstr(command,"EXE\" ")+5;
        if (!findFile(app)) return FALSE;
        if (strlen(hostSteps)+strlen(what)+2<sizeof(hostSteps)) {
            strcat(hostSteps,what);
            strcat(hostSteps,";");
        }
        stepAsked=1;
        if (strstr(what,"host register")) {
            check(samePath(app,"C:\\KIT\\host\\HOSTCTL.EXE"),"the HOSTCTL beside Setup has WDMHOST.SYS beside it");
            markAsked=hostServiceMark!=NULL;
            /* A service that is there is answered 1, as HOSTCTL does. */
            stepAsked=hostExists ? 3 : 2;
            if (!registerExit || registerMade) hostExists=TRUE;
        } else if (strstr(what,"unregister") && !stepFails) hostExists=FALSE;
        hiveWritten();
        child->hProcess=child->hThread=NULL;
        return TRUE;
    }
#endif
    if ((!strstr(command,"HOSTCTL.EXE\" early ") && !strstr(command,"HOSTCTL.EXE\" winmm remove")) || !findFile(app) ||
        (failAttrName[0] && samePath(app,failAttrName))) return FALSE;
    if (strstr(command,"winmm")) {
        check(removedCount==hostRemovedBefore,"the sound entries after the start, before anything is removed");
        ++soundRemovals;
#ifdef _WIN32
        hiveWritten();
#endif
        soundAsked=1;
        child->hProcess=child->hThread=NULL;
        return TRUE;
    }
    soundAsked=0;
    logPath(hostAsked,command);
    ++hostAsks;
#ifdef _WIN32
    hiveWritten();
#endif
    hostRemovedBefore=removedCount;
    child->hProcess=child->hThread=NULL;
    return TRUE;
}

#ifdef _WIN32
DWORD WaitForSingleObject(HANDLE h,DWORD ms)
{
    (void)ms;
    if (h==TEST_HOST_MUTEX && !hostWaitFails) hostLocked=1;
    return hostWaitFails ? 258 : WAIT_OBJECT_0;
}

HANDLE CreateMutexA(void *security,BOOL owned,const char *name)
{
    check(!security && !owned && !strcmp(name,"RDC-WDMHOST-Start"),"the mutex HOSTCTL has");
    return TEST_HOST_MUTEX;
}

BOOL ReleaseMutex(HANDLE h)
{
    check(h==TEST_HOST_MUTEX && hostLocked,"release the mutex this run has");
    hostLocked=0;
    return TRUE;
}

BOOL GetExitCodeProcess(HANDLE h,DWORD *code)
{
    (void)h;
    *code=stepAsked ? (DWORD)(stepAsked==2 ? registerExit : stepAsked==3 ? 1 : stepFails) : soundAsked ? (DWORD)failSound : hostExit;
    return TRUE;
}
#endif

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
    if (!strncmp(path,"\\\\.\\",4)) {
        if (!volumeOpens || disposition!=OPEN_EXISTING) {
#ifdef _WIN32
            if (hiveOwed==2) hiveOwed=0;   /* tried: refused, and Setup goes on */
#endif
            return INVALID_HANDLE_VALUE;
        }
    } else if (disposition==CREATE_NEW) {
        /* Made new, never a file that is there, in a folder that is (the
         * DRIVERS folder always is). */
        char dir[PATH_CAP];
        const char *slash=strrchr(path,'\\');
        if (findFile(path) || !slash) return INVALID_HANDLE_VALUE;
        logPath(dir,path);
        dir[slash-path]=0;
        if (!findDir(dir) && !samePath(dir,"C:\\WINDOWS\\SYSTEM32\\DRIVERS")) return INVALID_HANDLE_VALUE;
        power();
        if (samePath(path,SHARED_STAGE)) ++stageMade;
        if (faulty(failWriteName,path)) return INVALID_HANDLE_VALUE;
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
static BOOL ntfsKit;

BOOL GetVolumeInformationA(const char *root,char *label,DWORD labelSize,DWORD *serial,
                           DWORD *longest,DWORD *flags,char *system,DWORD size)
{
    (void)label; (void)labelSize; (void)serial; (void)longest; (void)flags;
    check(samePath(root,"C:\\") && size>4,"ask the file system of the kit volume");
    strcpy(system,ntfsKit ? "NTFS" : "FAT");
    return TRUE;
}

int lstrcmpiA(const char *a,const char *b)
{
    return lstrcmpi(a,b);
}

static BOOL diskSpace(const char *root,DWORD *sectors,DWORD *bytes,DWORD *available,DWORD *total)
{
    check(samePath(root,"C:\\"),"check space on the kit volume");
    *sectors=1;
    *bytes=512;
    *available=spaceClusters;
    *total=1000;
    return TRUE;
}

#endif
#ifdef _WIN32
static BOOL flushFile(HANDLE h)
{
    int i=fakeHandle(h);
    if (i>=0 && !strncmp(fakeHandles[i].path,"C:\\TEMP\\",8)) {
        if (failTempFlush) return FALSE;
        tempFlushed=1;
    }
    /* The kit's programs, as they reach the disk. */
    if (i>=0 && samePath(fakeHandles[i].path,KITDIR "\\UNINST.EXE")) flushedPrograms|=1;
    if (i>=0 && samePath(fakeHandles[i].path,KITDIR "\\HOSTCTL.EXE")) flushedPrograms|=2;
    if (i>=0 && samePath(fakeHandles[i].path,"\\\\.\\C:")) {
        if (hiveOwed==2) {
            BOOL ok=TRUE;
            hiveOwed=0;            /* tried; a refusal fails nothing */
#ifdef WK_INSTALL_MAINT_TEST
            ok=!failFlush || !samePath(fakeHandles[i].path,failFlush);
#endif
            if (ok) ++hiveSettled;
        } else ++volumeFlushes;
    }
    if (i>=0 && samePath(fakeHandles[i].path,KITDIR "\\KIT.VER")) ++kitVersionFlushes;
#ifdef WK_INSTALL_MAINT_TEST
    if (i>=0 && faulty(failFlush,fakeHandles[i].path)) return FALSE;
#endif
    if (i>=0) {
        FsFile *file=findFile(fakeHandles[i].path);
        if (file) file->unflushed=0;
        power();
    }
    return i>=0;
}
#endif

HANDLE GetModuleHandleA(const char *name)
{
#ifdef WK_INSTALL_MAINT_TEST
#endif
#ifdef _WIN32
    if (!strcmp(name,"KERNEL32.DLL")) return (HANDLE)2;
#endif
    return !strcmp(name,"NTDLL.DLL") ? (HANDLE)1 : NULL;
}

FARPROC GetProcAddress(HANDLE module,const char *name)
{
#ifdef _WIN32
    if (module==(HANDLE)2 && !strcmp(name,"FlushFileBuffers"))
        return (FARPROC)(void (*)(void))flushFile;
#endif
#ifdef WK_INSTALL_MAINT_TEST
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
    if (faulty(shortWriteName,fakeHandles[i].path)) {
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
    file->unflushed=1;
    *written=size;
    power();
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
    if ((flags & MOVEFILE_REPLACE_EXISTING) && !strstr(from,".IDN")) ++upgradeMoves;
    if (retryMove && samePath(from,retryMove)) {
        if (flags & MOVEFILE_WRITE_THROUGH) {
            lastError=retryError;
            return FALSE;
        }
        check(flags==(findFile(to) || !samePath(from,SHARED_STAGE) || !strstr(to,"\\HOST\\") ? MOVEFILE_REPLACE_EXISTING : 0),
              "fallback only drops write-through");
        ++retryMoves;
    }
    if (!hostStart && samePath(to,HOST_LIVE_FILE))
        check(hostService==hostSide || hostService==hostImage,"a host Windows starts through is replaced while the service names the copy");
    if (faulty(failMove,from)) {
        lastError=ERROR_ACCESS_DENIED;
        return FALSE;
    }
#endif
    file=findFile(from);
    if (!file) return FALSE;
    power();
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
    DWORD *record;
    if (!strcmp(name,"HostService")) {
        if (!hostServiceMark) return ERROR_FILE_NOT_FOUND;
        hostServiceMark=NULL;
        hiveWritten();
        return ERROR_SUCCESS;
    }
    record=setupRecord(h,name);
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
    if (h==TEST_HOST_LEVELS && failHostRead && !strcmp(name,failHostRead)) return ERROR_ACCESS_DENIED;
    if (h==TEST_HOST_LEVELS && !strcmp(name,"ImagePath")) {
        size_t n=hostService ? strlen(hostService)+1 : 0;
        if (!n) return ERROR_FILE_NOT_FOUND;
        memcpy(data,hostService,n);
        *size=n;
        *type=REG_EXPAND_SZ;
        return ERROR_SUCCESS;
    }
    if (h==TEST_HOST_LEVELS && !strcmp(name,"Start")) {
        memcpy(data,&hostStart,sizeof(hostStart));
        *size=sizeof(hostStart);
        *type=REG_DWORD;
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
    if (h==TEST_SOUND_HOST && !strcmp(name,"Start")) {
#ifndef WK_INSTALL_MAINT_TEST
        if (hostctlVanishes) remove(KITDIR "\\HOSTCTL.EXE");
#endif
        memcpy(data,&hostStart,sizeof(hostStart));
        *size=sizeof(hostStart);
        *type=REG_DWORD;
        return ERROR_SUCCESS;
    }
    if (h==TEST_ARP_HANDLE && !strcmp(name,"HostService")) {
        if (!hostServiceMark) return ERROR_FILE_NOT_FOUND;
        memcpy(data,"1",2);
        *size=2;
        *type=REG_SZ;
        return ERROR_SUCCESS;
    }
    if (h==TEST_SOUND_HOST) {
        if (soundReadFails) return ERROR_ACCESS_DENIED;
        if (strcmp(name,"WinMMAuto") || !soundParts) return ERROR_FILE_NOT_FOUND;
        *type=4;                                       /* REG_DWORD */
        *size=sizeof(DWORD);
        memcpy(data,&soundParts,sizeof(DWORD));
        return ERROR_SUCCESS;
    }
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
    if (!strcmp(name,"HostService")) {
        if (!hostServiceMark) return ERROR_FILE_NOT_FOUND;
        hostServiceMark=NULL;
        return ERROR_SUCCESS;
    }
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
    if (root==HKEY_LOCAL_MACHINE && samePath(key,"System")) {
        *out=TEST_SYSTEM_HIVE;
        return ERROR_SUCCESS;
    }
#ifndef WK_INSTALL_MAINT_TEST
    if (root==HKEY_LOCAL_MACHINE && soundHost && samePath(key,"System\\CurrentControlSet\\Services\\WDMHOST")) {
        *out=TEST_SOUND_HOST;
        return ERROR_SUCCESS;
    }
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
    if (hostExists && hostDrivers && samePath(key,"System\\CurrentControlSet\\Services\\WDMHOST\\Drivers")) {
        *out=TEST_HOST_DRIVERS;
        return ERROR_SUCCESS;
    }
#ifdef WK_INSTALL_MAINT_TEST
    if (samePath(key,"System\\CurrentControlSet\\Services\\WdmKit")) {
        if (serviceGone) return ERROR_FILE_NOT_FOUND;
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
    if (h==TEST_HOST_DRIVERS && !index) {
        logPath(name,"usbkbd");
        *n=6;
        return ERROR_SUCCESS;
    }
    if (h==TEST_DIAG_HANDLE && index==0 && diagChildExists) {
        logPath(name,"Child");
        *n=5;
        return ERROR_SUCCESS;
    }
    return ERROR_NO_MORE_ITEMS;
}
#endif

#ifdef _WIN32
static int restartUnmarks;
LONG RegDeleteKeyA(HKEY root,const char *key)
{
    if (root==HKEY_LOCAL_MACHINE && samePath(key,"SOFTWARE\\WINWDM-Restart")) {
        ++restartUnmarks;
        return ERROR_FILE_NOT_FOUND;
    }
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

#ifdef _WIN32
LONG RegFlushKey(HKEY h)
{
    if (h==TEST_SYSTEM_HIVE) {
        if (hiveOwed==1) hiveOwed=2;
        return ERROR_SUCCESS;
    }
#ifdef WK_INSTALL_MAINT_TEST
    if (h==TEST_ARP_HANDLE || h==TEST_PENDING_LEVELS) return ERROR_SUCCESS;     /* the HostService mark */
    check(h==TEST_HOST_LEVELS,"flush the host's key");
    return ++hostFlushes==failHostFlush ? ERROR_ACCESS_DENIED : ERROR_SUCCESS;
#else
    if (h==TEST_ARP_HANDLE) return ERROR_SUCCESS;    /* the HostService mark */
    check(0,"no host is named here");
    return ERROR_ACCESS_DENIED;
#endif
}
#endif

LONG RegCloseKey(HKEY h)
{
#ifdef WK_INSTALL_MAINT_TEST
    if (h==TEST_RESTART) return ERROR_SUCCESS;
#endif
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

#ifdef _WIN32
/* The KMDF component on NT 3.x (kmdfnt3w.c, its own host test
 * kmdfnt3_wizard_test.c): offered nowhere here unless a case says so, and
 * Uninstall's call recorded against the driver's. */
static int kmdfResult=WK_KMDF_DONE, kmdfCalls, kmdfDriverCallsBefore=-1, kmdfOffered;
static int kmdfHostAsksBefore=-1, kmdfKeepAsked=-1;
static int kmdfVolumeFlushesBefore=-1, kmdfKitVersionFlushesBefore=-1;
int WkKmdfReceipt(void) { return kmdfReceipt; }
const char *WkKmdfUnavailableText(int reason) { (void)reason; return "KMDF unavailable"; }
/* Setup's mark, made before the kit's version is committed. */
static int kmdfMarks, kmdfMarkFails, kmdfMarkAfterId;
#ifdef WK_INSTALL_MAINT_TEST
static int kmdfMarkCommitted;
static BOOL commitKitVersionSeen(void);
#endif
int WkKmdfMark(void)
{
    ++kmdfMarks;
    kmdfMarkAfterId=findFile(KITDIR "\\KIT.ID")!=NULL;
#ifdef WK_INSTALL_MAINT_TEST
    kmdfMarkCommitted+=commitKitVersionSeen();
#endif
    if (kmdfMarkFails) return WK_KMDF_FAIL;
    if (kmdfReceipt==WK_KMDF_RECEIPT_NONE) kmdfReceipt=WK_KMDF_RECEIPT_WANTED;
    return WK_KMDF_OK;
}
static int kmdfRemovalMarks;
#ifdef WK_INSTALL_MAINT_TEST
static int kmdfRemovalMarkCommitted;
#endif
int WkKmdfReceiptKeeps(int receipt)
{
    return receipt!=WK_KMDF_RECEIPT_NONE && receipt!=WK_KMDF_RECEIPT_REMOVING && receipt!=WK_KMDF_RECEIPT_RESTART;
}
int WkKmdfMarkRemoving(void)
{
    ++kmdfRemovalMarks;
#ifdef WK_INSTALL_MAINT_TEST
    kmdfRemovalMarkCommitted+=commitKitVersionSeen();
#endif
    if (kmdfReceipt==WK_KMDF_RECEIPT_INSTALLED) kmdfReceipt=WK_KMDF_RECEIPT_REMOVING;
    return kmdfMarkFails ? WK_KMDF_FAIL : WK_KMDF_OK;
}
/* kmdfOffered 2: refused by the host for this start's processors. */
int WkKmdfAvailable(void)
{
    return kmdfOffered==2 ? WK_KMDF_PROCESSORS : kmdfOffered ? WK_KMDF_OFFERED : WK_KMDF_NOT_NT3;
}
int WkKmdfApply(HWND owner,int keep,int upgrade,int silent,BOOL *restart)
{
    (void)owner; (void)upgrade; (void)silent;
    kmdfKeepAsked=keep;
    ++kmdfCalls;
    kmdfDriverCallsBefore=driverCalls;
    kmdfHostAsksBefore=hostAsks;
    kmdfVolumeFlushesBefore=volumeFlushes;
    kmdfKitVersionFlushesBefore=kitVersionFlushes;
    hiveWritten();
    *restart=kmdfResult==WK_KMDF_RESTART;
    return kmdfResult;
}
#endif

/* The driver, service and Program Manager registrations install.c calls. */
BOOL WkService(const char *path,BOOL install)
{
    (void)path; (void)install;
    power();
    ++driverCalls;
#ifdef _WIN32
    hiveWritten();
#endif
#ifdef WK_INSTALL_MAINT_TEST
    if (serviceTracked && !failService) serviceGone=!install;
#endif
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
    power();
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
#if defined(WK_DRIVER_SETUP) && defined(_WIN32)
#define EXPECTED_BASE_FILES 15          /* with the four receipts of the HOST folder */
#define HOST_FOLDER 1           /* the kit's HOST folder goes before the kit's */
#else
#define EXPECTED_BASE_FILES 7
#define HOST_FOLDER 0
#endif
#else
#define EXPECTED_BASE_FILES 3
#define HOST_FOLDER 0
#endif

static int kitFilesExist(void)
{
#ifdef _WIN32
    if (!findFile(KITDIR "\\HOSTCTL.EXE") || !findFile(KITDIR "\\INFCONV.EXE") ||
        !findFile(KITDIR "\\INFCONVC.EXE") || !findFile(KITDIR "\\WDMWAVE.DLL")) return 0;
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
    check(goneCount==1+HOST_FOLDER && samePath(goneDirs[HOST_FOLDER].path,KITDIR),"only the kit folder is removed");
    check(removedCount==0,"no file is removed");
#ifdef WK_INSTALL_TRACE
    checkTrace("step=copy open destination detail=" KITDIR "\\" KERNEL_NAME " status=5 ");
#endif
}

#if defined(WK_DRIVER_SETUP) && defined(_WIN32)
static void caseHostFolderFails(void)
{
    static const char *const names[]={"HOSTCTL.EXE","WDMHOST.SYS","WDMWAVE.DLL","STREAM.SYS"};
    unsigned i;
    reset();
    strcpy(failMkdirName,KITDIR "\\HOST");
    check(!runInstall() && !findDir(KITDIR),"no HOST folder: the kit is taken back");
    for (i=0;i<4;++i) {
        reset();
        wsprintf(failWriteName,"%s\\HOST\\%s",KITDIR,names[i]);
        check(!runInstall() && !findDir(KITDIR "\\HOST") && !findDir(KITDIR),"a file of it fails: the kit is taken back");
    }
}
#endif

static void caseMarkerFails(void)
{
    reset();
    strcpy(failWriteName,KITDIR "\\KIT.ID");
    check(!runInstall(),"install reports failure");
    check(goneCount==1+HOST_FOLDER && samePath(goneDirs[HOST_FOLDER].path,KITDIR),"only the kit folder is removed");
    check(removedCount==EXPECTED_BASE_FILES,"the kit files are removed");
    check(!findFile(KITDIR "\\INFO.EXE"),"INFO.EXE is gone");
}

static void caseRegistrationFails(void)
{
    reset();
    failService=TRUE;
    check(!runInstall(),"install reports failure");
    check(goneCount==1+HOST_FOLDER && samePath(goneDirs[HOST_FOLDER].path,KITDIR),"only the kit folder is removed");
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
    check(goneCount==1+HOST_FOLDER && samePath(goneDirs[HOST_FOLDER].path,KITDIR),"only the kit folder is removed");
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

#ifndef WK_INSTALL_MAINT_TEST
/* UNINST.EXE is built without WK_SETUP, as this program is: the kit's own
 * driver host goes with the kit (design record 0201). */
static void caseUninstallerHost(void)
{
    reset();
    check(runInstall(),"install succeeds");
    hostServiceMark="1"; arpExists=1; soundHost=1; hostStart=3; hostExists=TRUE;
    hostSteps[0]=0;
    check(WkUninstall(0) && !strcmp(hostSteps,"midi remove;wave remove;host unregister;") && !hostServiceMark,
          "the uninstaller removes the kit's host");
    reset();
    check(runInstall(),"install succeeds");
    hostServiceMark="1"; arpExists=1; soundHost=1; hostStart=0;
    hostSteps[0]=0; hostAsks=0;
    check(!WkUninstall(0) && !hostSteps[0] && !hostAsks && kitFilesExist(),"not while Windows starts through it");
    hostStart=3;
    check(!removeFile(KITDIR "\\HOSTCTL.EXE") && !WkUninstall(0) && findFile(KITDIR "\\KIT.ID") && hostServiceMark,
          "the kit's host is not left behind without HOSTCTL.EXE");
    reset();
    check(runInstall(),"install succeeds");
    hostServiceMark="1"; arpExists=1; soundHost=1; hostStart=3; hostExists=TRUE;
    hostSteps[0]=0; hostctlVanishes=1;
    check(!WkUninstall(0) && findFile(KITDIR "\\KIT.ID") && hostServiceMark,"nor when it goes during Uninstall");
    hostctlVanishes=0;
    hostServiceMark=NULL;
    check(WkUninstall(0) && !hostSteps[0],"another's host stays");
    reset();
    check(runInstall(),"install succeeds");
    hostServiceMark="1"; arpExists=1; soundHost=1; hostStart=3; hostExists=TRUE; hostDrivers=1;
    hostSteps[0]=0; messageCount=0;
    check(WkUninstall(0) && !hostSteps[0] && !findFile(KITDIR "\\KIT.ID") && messageCount==1 &&
          strstr(messages[0].path,"drivers are registered in it"),"a host with drivers stays, and Uninstall says so");
    reset();
    check(runInstall(),"install succeeds");
    hostServiceMark="1"; arpExists=1; soundHost=1; hostStart=0; hostExists=TRUE; hostDrivers=1;
    check(!WkUninstall(0) && kitFilesExist(),"a host with drivers that Windows starts through keeps the kit");
    hostServiceMark=NULL; hostDrivers=0; hostStart=3;
}
#endif

/* HOSTCTL early (design record 0190): asked at the end of an installation,
 * whose result it does not change, and before anything is removed. */
static void caseHostStart(void)
{
    static const DWORD answers[]={ 0,3,1,2 };
    unsigned i;
#ifdef WK_SETUP
    for (i=0;i<4;++i) {
        reset();
        hostExit=answers[i];
        check(WkInstall(0,0,-1,0,FALSE) && hostAsks==1 &&
              !strcmp(hostAsked,"\"" KITDIR "\\HOSTCTL.EXE\" early auto"),"Setup asks for early start");
        check(messageCount==(i>1) && (i<2 || strstr(messages[0].path,"HOSTCTL early on")),
              "Setup says when it could not be set");
    }
    reset();
    hostExit=1;
    check(WkInstall(0,0,-1,0,TRUE) && hostAsks==1 && !messageCount,"a silent Setup says nothing");
    reset();
    failGroup=TRUE;
    check(!WkInstall(0,0,-1,0,TRUE) && !hostAsks,"a failed Setup asks for nothing");
#endif
#ifdef _WIN32
    reset();
    flushedPrograms=0;
    check(runInstall() && flushedPrograms==3,"the copied programs are written to the disk, not left in the cache");
    check(!mkdir("C:\\TEMP"),"a temporary folder");
    seedFile("C:\\KIT\\SETUP.EXE");
    tempFlushed=tempLaunched=0;
    check(!WkRemoveLauncher(NULL,"") && tempLaunched==1,"the temporary uninstaller is on the disk when it starts");
    tempFlushed=tempLaunched=0; failTempFlush=1;
    check(WkRemoveLauncher(NULL,"")==1 && !tempLaunched,"one that cannot be written there is not started");
    failTempFlush=0;
#endif
    for (i=0;i<5;++i) {
        int kept=i>1, removedAt;
        reset();
        check(runInstall(),"install succeeds");
        hostAsks=0;
        hostExit=i<4 ? answers[i] : 0;
        hostWaitFails=i==4;
        removedAt=removedCount;
        check(WkUninstall(0)==!kept,"Uninstall goes on only when the start is back");
        check(hostAsks==1 && hostRemovedBefore==removedAt &&
              !strcmp(hostAsked,"\"" KITDIR "\\HOSTCTL.EXE\" early restore"),"and asks before it removes anything");
        if (kept) check(removedCount==removedAt && kitFilesExist() && messageCount==1,"or nothing is removed");
        hostExit=0; hostWaitFails=0;
        if (kept) check(WkUninstall(0),"a retry removes the kit");
    }
    reset();
    check(runInstall(),"install succeeds");
    strcpy(failAttrName,KITDIR "\\HOSTCTL.EXE");
    i=(unsigned)removedCount;
    check(!WkUninstall(0) && removedCount==(int)i,"a HOSTCTL that cannot be read is not taken for one that is gone");
    reset();
    check(runInstall(),"install succeeds");
    hostAsks=0; failSound=1;
    i=(unsigned)removedCount;
    check(!WkUninstall(0) && soundRemovals==1 && removedCount==(int)i && kitFilesExist() &&
          strstr(messages[messageCount-1].path,"sound driver entries"),"sound entries not put back keep the kit");
    hostAsks=0; failSound=0;
    check(WkUninstall(0) && soundRemovals==2,"and a retry removes it");
    reset();
    check(runInstall() && removeFile(KITDIR "\\HOSTCTL.EXE")==0,"a kit without HOSTCTL");
    hostAsks=0;
    check(WkUninstall(0) && !hostAsks,"can still be removed");
    for (i=0;i<3;++i) {
        int removedAt;
        reset();
        check(runInstall() && removeFile(KITDIR "\\HOSTCTL.EXE")==0,"a kit without HOSTCTL");
        soundHost=1;
        soundParts=i==1 ? 3 : 0;
        soundReadFails=i==2;
        removedAt=removedCount;
        kmdfCalls=0;
        check(WkUninstall(0)==!i,"is kept while sound entries that only HOSTCTL puts back are left");
        if (i) check(!kmdfCalls && removedCount==removedAt && findFile(KITDIR "\\KIT.ID") &&
                     strstr(messages[messageCount-1].path,"HOSTCTL.EXE is missing"),"with nothing removed and the reason told");
        soundParts=0;
        soundReadFails=0;
        if (i) check(WkUninstall(0),"and goes once they are back");
    }
}

/* Uninstall removes the KMDF framework first on NT 3.x and stops there,
 * with the driver, the group and the kit kept, on a restart answer or a
 * failure (record 0101, "Removal"). */
static void caseKmdfUninstallFirst(void)
{
    static const int stops[]={WK_KMDF_FAILED,WK_KMDF_RESTART,WK_KMDF_UNAVAILABLE};
    unsigned i;
    for (i=0;i<sizeof(stops)/sizeof(stops[0]);++i) {
        reset();
        check(runInstall(),"install succeeds");
        kmdfResult=stops[i];
        kmdfCalls=driverCalls=hostAsks=0;
        check(!WkUninstall(0),"a KMDF removal that did not finish stops Uninstall");
        check(kmdfCalls==1 && !driverCalls && !hostAsks && findFile(KITDIR "\\KIT.ID") &&
              findFile(KITDIR "\\UNINST.EXE"),"the driver, the host's start, the kit and Uninstall stay for the retry");
    }
    kmdfResult=WK_KMDF_DONE;
    kmdfCalls=driverCalls=0;
    check(WkUninstall(0) && kmdfCalls==1 && kmdfDriverCallsBefore==0 && driverCalls==1,
          "the KMDF removal comes before the driver's");
    reset();
    osVersion=4;
    check(runInstall(),"NT 4.0 install succeeds");
    kmdfCalls=0;
    check(WkUninstall(0) && !kmdfCalls,"NT 4.0's KMDF framework is Explorer Setup's");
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
    check(goneCount==1+HOST_FOLDER && samePath(goneDirs[HOST_FOLDER].path,KITDIR),"only the kit folder is removed");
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
#ifdef _WIN32
    check(!hiveOwed,"the last step is on the disk, the hive and its volume");
    hiveOwed=0;
#endif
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
    KITDIR "\\WDMWAVE.N16",
#if defined(WK_DRIVER_SETUP) && defined(_WIN32)
    KITDIR "\\HOST\\HOSTCTL.N16", KITDIR "\\HOST\\WDMHOST.N16", KITDIR "\\HOST\\WDMWAVE.N16", KITDIR "\\HOST\\STREAM.N16",
#endif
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

/* The earlier kit the upgrade tests start from. */
static const char *previousStamp;
#ifdef FIRST_HOST_FILE
static const char oldFileId[]="8:2CFEE9E1BFB795D2924EA11B501A61405629B3FA090C8FDD293219FAE664322B";
#endif

static void seedUpgrade(void)
{
    int i;
    char target[PATH_CAP];
    reset();
    check(WkInstall(0,0,0,0x110,TRUE),"install the base kit");
    seedBytes(KITDIR "\\KIT.VER",previousStamp,strlen(previousStamp));
    for (i=0;i<KIT_FILE_COUNT;++i) {
        wsprintf(target,"%s\\%s",KITDIR,files[i]);
        seedBytes(target,"old file",8);
#ifdef FIRST_HOST_FILE
        if (i>=FIRST_HOST_FILE) {
            strcpy(strrchr(target,'.'),".ID");
            seedBytes(target,oldFileId,sizeof(oldFileId)-1);
        }
#endif
    }
}

#ifdef FIRST_HOST_FILE
/* A name in the HOST folder does not say whose the file is. */
static void hostFilesOfOthers(void)
{
    static const char *const names[]={KITDIR "\\HOST\\WDMWAVE.DLL",KITDIR "\\HOST\\WDMWAVE.N16",KITDIR "\\HOST\\WDMWAVE.ID"};
    /* What a receipt cut short would hold does not make it one. */
    static const struct { const char *name, *text; } sides[]={
        {KITDIR "\\HOST\\WDMWAVE.IDN",""},{KITDIR "\\HOST\\WDMWAVE.IDN","8:2CFEE9"},{KITDIR "\\HOST\\WDMWAVE.N16","source"}
    };
    unsigned i, n;
    int j;
    char path[PATH_CAP];
    for (i=0;i<3;++i) {
        seedUpgrade();
        seedBytes(names[i],"theirs",6);
        if (!i) removeFile(names[2]);
        check(!runUpgrade() && WkInstallExitCode()==2 && hasBytes(names[i],"theirs",6) && !upgradeMoves &&
              hasBytes(KITDIR "\\INFO.EXE","old file",8),"an upgrade refuses before it changes anything");
        reset();
        check(WkInstall(0,0,-1,0,TRUE),"install");
        seedBytes(names[i],"theirs",6);
        check(WkUninstall(0) && hasBytes(names[i],"theirs",6) && messageCount==1 &&
              strstr(messages[0].path,"that Setup did not put there"),"Uninstall leaves it and says so");
        for (j=0;j<KIT_FILE_COUNT;++j) {
            wsprintf(path,"%s\\%s",KITDIR,files[j]);
            check(!findFile(path) || samePath(path,names[i]) || (i==2 && samePath(path,names[0])),"the kit's own files are gone");
        }
    }
    for (i=0;i<3;++i) {
        n=strlen(sides[i].text);
        for (j=0;j<2;++j) {
            /* With a receipt of Setup's beside it too (j), for the stage. */
            seedUpgrade();
            if (j) seedBytes(KITDIR "\\HOST\\WDMWAVE.IDN",oldFileId,sizeof(oldFileId)-1);
            seedBytes(sides[i].name,sides[i].text,n);
            check(!runUpgrade() && WkInstallExitCode()==2 && hasBytes(sides[i].name,sides[i].text,n) && !upgradeMoves &&
                  hasBytes(KITDIR "\\INFO.EXE","old file",8),"an upgrade refuses a side name that has another's file");
            check(WkUninstall(0) && hasBytes(sides[i].name,sides[i].text,n) && messageCount==1 &&
                  strstr(messages[0].path,"that Setup did not put there"),"Uninstall leaves that too");
        }
    }
    /* A receipt that cannot be read says nothing: Uninstall waits. */
    reset();
    check(WkInstall(0,0,-1,0,TRUE),"install");
    failReadName=KITDIR "\\HOST\\WDMWAVE.ID";
    check(!WkUninstall(0) && findFile(names[0]) && findFile(names[2]) && findFile(KITDIR "\\UNINST.EXE"),"Uninstall stops at it");
    failReadName=NULL;
    check(WkUninstall(0) && !findDir(KITDIR),"and goes on once it can be read");
    /* The same of an upgrade that was cut: the receipt is not written over. */
    seedUpgrade();
    failMove=KITDIR "\\HOST\\WDMWAVE.IDN";
    check(!runUpgrade(),"cut before the receipt");
    failMove=NULL;
    failReadName=KITDIR "\\HOST\\WDMWAVE.IDN";
    check(!runUpgrade() && findFile(KITDIR "\\HOST\\WDMWAVE.IDN"),"a receipt that cannot be read stays");
    failReadName=NULL;
    check(runUpgrade() && WkUninstall(0) && !findDir(KITDIR),"and the next run goes on");
    /* A cut between the new file and its receipt, then a failure of the next. */
    seedUpgrade();
    failMove=KITDIR "\\HOST\\WDMWAVE.IDN";
    check(!runUpgrade() && hasBytes(names[0],"source file",11),"the file is new, its receipt not yet the first one");
    failMove=NULL;
    failMove=KITDIR "\\HOST\\STREAM.N16";
    check(!runUpgrade(),"the next run fails later");
    failMove=NULL;
    check(WkUninstall(0) && !findDir(KITDIR),"each file is still known");
    /* A kit before the HOST folder. */
    seedUpgrade();
    for (j=FIRST_HOST_FILE;j<KIT_FILE_COUNT;++j) {
        wsprintf(path,"%s\\%s",KITDIR,files[j]);
        removeFile(path);
        strcpy(strrchr(path,'.'),".ID");
        removeFile(path);
    }
    check(!rmdir(KITDIR "\\HOST") && runUpgrade() && WkUninstall(0) && !findDir(KITDIR),"an older kit gets the folder, and it goes again");
}
#endif

static void checkUpgradeFiles(BOOL finished);
static void checkUpgradeRemoval(void);
#ifdef FIRST_HOST_FILE
/* Each new file and each receipt of the HOST folder fails, and is also left
 * cut short: only a whole one ever has a name there, and the next run and
 * Uninstall go on. */
static void hostStageFaults(void)
{
    static const char *const names[]={"HOSTCTL","WDMHOST","WDMWAVE","STREAM"};
    char path[PATH_CAP], id[CNG_ID_CAP];
    int fault, cut, after, n;
    for (n=2;n<=9;++n)
        for (fault=0;fault<5;++fault)
            for (cut=0;cut<2;++cut)
                for (after=0;after<2;++after) {
                    int i;
                    if (fault==4 && !(n&1)) continue;          /* a receipt is not read back */
                    seedUpgrade();
                    stageMade=0;
                    faultAt=n;
                    if (fault==0) strcpy(failWriteName,SHARED_STAGE);
                    if (fault==1) strcpy(shortWriteName,SHARED_STAGE);
                    if (fault==2) failFlush=SHARED_STAGE;
                    if (fault==3) failMove=SHARED_STAGE;
                    if (fault==4) strcpy(wrongWriteName,SHARED_STAGE);
                    if (cut && fault!=3) strcpy(failRemoveName,SHARED_STAGE);
                    check(!runUpgrade() && WkInstallExitCode()==2,"report the failure");
                    checkUpgradeFiles(FALSE);
                    for (i=0;i<4;++i) {
                        wsprintf(path,KITDIR "\\HOST\\%s.IDN",names[i]);
                        check(!findFile(path) || readCngId(path,id),"a receipt in the folder is whole");
                        wsprintf(path,KITDIR "\\HOST\\%s.N16",names[i]);
                        check(!findFile(path) || hasBytes(path,"source file",11),"so is a new file");
                    }
                    faultAt=0;
                    failWriteName[0]=shortWriteName[0]=wrongWriteName[0]=failRemoveName[0]=0;
                    failFlush=failMove=NULL;
                    if (after) checkUpgradeRemoval();
                    else {
                        check(runUpgrade(),"the next run goes on");
                        checkUpgradeFiles(TRUE);
                        checkUpgradeRemoval();
                    }
                }
}
#endif

static void checkUpgradeFiles(BOOL finished)
{
    char target[PATH_CAP];
    int i;
    for (i=0;i<KIT_FILE_COUNT;++i) {
        wsprintf(target,"%s\\%s",KITDIR,files[i]);
        check(hasBytes(target,"source file",11) || (!finished && hasBytes(target,"old file",8)),
              "installed file has a whole old or new payload");
    }
    check(hasBytes(KITDIR "\\KIT.VER",finished ? kitStamp : previousStamp,
                   finished ? sizeof(kitStamp)-1 : strlen(previousStamp)),
          "version is published only after success");
    check(savedWdm==0x110 && !levelChanges && driverCalls==1 && groupCalls==1,
          "leave the service, group and recorded level in place");
}

static void checkUpgradeRemoval(void)
{
    unsigned i;
    audioClears=0;
    check(WkUninstall(0) && audioClears==1,"remove an interrupted upgrade and the pending audio settings");
    check(!findDir(KITDIR),"remove the kit folder");
    for (i=0;i<sizeof(stageNames)/sizeof(*stageNames);++i)
        check(!findFile(stageNames[i]),"remove the staged file");
}

/* An earlier kit's companion, by its receipt ("xyz"), also after a cut
 * between its two removals. */
static void upgradeCng(void)
{
    static const char earlier[]="3:3608BCA1E44EA6C4D268EB6DB02260269892C0B42B86BBF1E77A6FA16C3C9282";
    int cut;
    for (cut=0;cut<3;++cut) {
        reset();
        seedCng();
        check(WkInstall(0,0,2,0x600,TRUE),"install the kit an upgrade starts from");
        seedBytes(CNG_RECEIPT,earlier,sizeof(earlier)-1);
        seedBytes(CNG_TARGET,cut==2 ? "zyx" : "xyz",3);
        if (cut==1) removeFile(CNG_TARGET);
        seedBytes(KITDIR "\\KIT.VER",previousStamps[1],strlen(previousStamps[1]));
        if (cut==2) {
            check(!runUpgrade() && hasBytes(CNG_TARGET,"zyx",3) && installedKit()==WK_KIT_UPGRADE,
                  "keep a companion changed since");
            continue;
        }
        check(runUpgrade() && hasBytes(CNG_TARGET,"abc",3),"replace an earlier kit's companion");
        check(installedKit()==WK_KIT_CURRENT && !hasBytes(CNG_RECEIPT,earlier,sizeof(earlier)-1),
              "record the new companion before the version");
    }
    /* The receipt is lost or torn and the file is whole: this kit's, a released one's. */
    for (cut=0;cut<6;++cut) {
        static const char *const bytes[]={"abc","rel","zyx"};
        reset();
        seedCng();
        check(WkInstall(0,0,2,0x600,TRUE),"install the kit an upgrade starts from");
        seedBytes(CNG_TARGET,bytes[cut/2],3);
        removeFile(CNG_RECEIPT);
        if (cut%2) seedBytes(CNG_RECEIPT,"3:BA78",6);
        seedBytes(KITDIR "\\KIT.VER",previousStamps[1],strlen(previousStamps[1]));
        if (cut/2==2) check(!runUpgrade() && hasBytes(CNG_TARGET,"zyx",3),"keep a companion that is not the kit's");
        else check(runUpgrade() && hasBytes(CNG_TARGET,"abc",3) && findFile(CNG_RECEIPT) && WkUninstall(0) &&
                   !findFile(CNG_TARGET),"take a companion whose receipt a power cut lost");
    }
    /* Neither is published before it is on the disk. */
    for (cut=0;cut<2;++cut) {
        reset();
        seedCng();
        failFlush=cut ? CNG_RECEIPT : KITDIR "\\RDCCNG.NEW";
        check(!WkInstall(0,0,2,0x600,TRUE) && !findFile(CNG_TARGET) && !findFile(CNG_RECEIPT),
              "a flush that fails publishes nothing");
        failFlush=NULL;
    }
    /* Cut while the new one is placed: its staged copy, then a torn receipt too. */
    for (cut=0;cut<3;++cut) {
        reset();
        seedCng();
        check(WkInstall(0,0,2,0x600,TRUE),"install the kit an upgrade starts from");
        removeFile(CNG_TARGET);
        removeFile(CNG_RECEIPT);
        seedBytes(KITDIR "\\RDCCNG.NEW","ab",2);
        if (cut) seedBytes(CNG_RECEIPT,"3:BA78",6);
        seedBytes(KITDIR "\\KIT.VER",previousStamps[1],strlen(previousStamps[1]));
        if (cut==2) {
            check(WkUninstall(0) && !findDir(KITDIR),"remove the kit with a torn receipt and a staged copy");
            continue;
        }
        check(runUpgrade() && hasBytes(CNG_TARGET,"abc",3) && !findFile(KITDIR "\\RDCCNG.NEW"),
              "a retry places the companion after a cut");
    }
}

/* A first installation cut after its version and before its registration. */
static void firstCut(void)
{
    int cut;
    reset();
    seedCng();
    check(WkInstall(0,0,2,0x600,TRUE),"install WDM 6.00");
    removeFile(CNG_TARGET);
    removeFile(CNG_RECEIPT);
    seedBytes(KITDIR "\\RDCCNG.NEW","ab",2);
    driverCalls=groupCalls=0;
    serviceGone=TRUE;
    check(WkInstall(0,0,2,0x600,TRUE) && driverCalls==1 && groupCalls==2 && hasBytes(CNG_TARGET,"abc",3),
          "the next run registers the service and the group and places the companion");
    serviceGone=FALSE;
    check(WkInstall(0,0,2,0x600,TRUE) && driverCalls==1 && groupCalls==2,"a complete one is left registered");
    /* The service was made, the rest was not. */
    seedFile(KITDIR "\\KIT.NEW");
    check(WkInstall(0,0,2,0x600,TRUE) && driverCalls==1 && groupCalls==4 && !findFile(KITDIR "\\KIT.NEW"),
          "the next run finishes the group and the uninstall entry");
    /* Its version was not written, or not whole. */
    for (cut=0;cut<2;++cut) {
        seedFile(KITDIR "\\KIT.NEW");
        removeFile(KITDIR "\\KIT.VER");
        if (cut) seedBytes(KITDIR "\\KIT.VER",kitStamp,2);
        check(installedKit()==WK_KIT_CURRENT && WkInstall(0,0,2,0x600,TRUE) && !findFile(KITDIR "\\KIT.NEW") &&
              hasBytes(KITDIR "\\KIT.VER",kitStamp,sizeof(kitStamp)-1),"the next run writes the version whole");
    }
}

/* A run, until it ends or the power goes: 1 or 0 as Setup answers, -1. */
static __attribute__((noinline)) int runUntil(int step)
{
    if (__builtin_setjmp(cutTo)) return -1;
    cutIn=step;
    return WkInstall(0,0,2,0x600,TRUE) ? 1 : 0;
}

static __attribute__((noinline)) int powerRun(int step,int loss)
{
    int i, answer=runUntil(step);
    cutIn=0;
    if (answer>=0) return answer;
    /* The machine starts again. What was not flushed is there, or empty, or
     * zeros in its whole length, or there in half. */
    for (i=0;i<FS_STREAMS;++i) streams[i].used=0;
    for (i=0;i<FAKE_HANDLES;++i) fakeHandles[i].used=0;
    for (i=0;i<fsFileCount;++i) {
        FsFile *f=&fsFiles[i];
        if (!f->unflushed) continue;
        if (loss==1) f->size=0;
        if (loss==2) memset(f->data,0,f->size);
        if (loss==3) f->size/=2;
        f->unflushed=0;
    }
    traceLog=NULL;
    arpHandleOpen=hiveOwed=groupItemCount=0;
    return -1;
}

static void firstReady(void)
{
    reset();
    seedCng();
    osVersion=0x3303UL;
    serviceGone=serviceTracked=TRUE;
}

static BOOL firstWhole(void)
{
    int i;
    char path[PATH_CAP];
    for (i=0;i<KIT_FILE_COUNT;++i) {
        wsprintf(path,"%s\\%s",KITDIR,files[i]);
        if (!hasBytes(path,"source file",11)) return FALSE;
#ifdef FIRST_HOST_FILE
        if (i>=FIRST_HOST_FILE) {
            char id[CNG_ID_CAP];
            hostReceipt(path,path,FALSE);
            if (!readCngId(path,id)) return FALSE;
        }
#endif
    }
    return !serviceGone && !findFile(KITDIR "\\KIT.NEW") && installedKit()==WK_KIT_CURRENT &&
           hasBytes(KITDIR "\\KIT.ID",marker,sizeof(marker)-1) &&
           hasBytes(KITDIR "\\WDM600.ID",marker,sizeof(marker)-1);
}

/* A first installation cut at each step that writes, whatever the disk had
 * by then, and again in the run after it: the next run finishes it. */
static void firstInstallCuts(void)
{
    int step, loss, again, steps=0;
    char what[80];
    for (loss=0;loss<4;++loss) {
        for (step=1;;++step) {
            firstReady();
            if (powerRun(step,loss)>=0) break;
            if (powerRun(0,0)!=1 || !firstWhole()) {
                sprintf(what,"finish after a cut at step %d, loss %d",step,loss);
                check(FALSE,what);
            }
            for (again=1;;again+=7) {
                int answer;
                firstReady();
                powerRun(step,loss);
                answer=powerRun(again,loss);
                if (answer<0) answer=powerRun(0,0);
                else again=1000;                /* that run was not cut */
                if (answer!=1 || !firstWhole()) {
                    sprintf(what,"finish after cuts at steps %d and %d, loss %d",step,again,loss);
                    check(FALSE,what);
                }
                if (again>=1000) break;
            }
        }
        steps=step-1;
        check(firstWhole(),"a run that is not cut");
    }
    check(steps>40,"the cuts reach every file of the kit");
}

/* A folder of someone else is left as it is, also one with files of Setup's
 * names or a mark that is not Setup's; in Setup's own one, others' files. */
static void firstInstallOthers(void)
{
    static const struct { const char *name, *data, *beside; } held[]={
        {"NOTES.TXT","mine",NULL},
        {"WINWDM.SYS","source file",NULL},
        {"KIT.NEW","someone's",NULL},
        {"KIT.NEW","","WINWDM.SYS"},            /* an earlier Setup's, cut */
        {"KIT.NEW","RDC WinWDM","WINWDM.SYS"},  /* in part, and not alone */
        {"KIT.ID","someone's","KIT.NEW"},
    };
    unsigned i;
    int before, file;
    char path[PATH_CAP], what[80];
    for (i=0;i<sizeof(held)/sizeof(*held);++i) {
        firstReady();
        mkdir(KITDIR);
        wsprintf(path,"%s\\%s",KITDIR,held[i].name);
        seedBytes(path,held[i].data,strlen(held[i].data));
        if (held[i].beside) {
            wsprintf(path,"%s\\%s",KITDIR,held[i].beside);
            if (!strcmp(held[i].beside,"KIT.NEW")) seedBytes(path,newMark,sizeof(newMark)-1);
            else seedFile(path);
        }
        before=fsFileCount;
        sprintf(what,"folder %u of someone else",i);
        check(!WkInstall(0,0,2,0x600,FALSE) && messageCount==1 && serviceGone,what);
        wsprintf(path,"%s\\%s",KITDIR,held[i].name);
        check(hasBytes(path,held[i].data,strlen(held[i].data)),"its file is as it was");
        for (file=before=0;file<fsFileCount;++file) before+=startsWithFold(fsFiles[file].path,KITDIR "\\");
        check(before==1+(held[i].beside!=NULL),"and nothing came to it");
    }
    firstReady();
    powerRun(12,0);
    seedBytes(KITDIR "\\NOTES.TXT","mine",4);
    check(powerRun(0,0)==1 && firstWhole() && hasBytes(KITDIR "\\NOTES.TXT","mine",4),
          "another file in Setup's own folder stays");
    /* One of Setup's files cannot be taken back: the mark tells the next run. */
    firstReady();
    strcpy(failWriteName,KITDIR "\\UNINST.EXE");
    strcpy(failRemoveName,KITDIR "\\INFO.EXE");
    check(!WkInstall(0,0,2,0x600,TRUE) && findFile(KITDIR "\\INFO.EXE") && newMarkWhole(KITDIR),"a rollback that leaves a file");
    failWriteName[0]=failRemoveName[0]=0;
    check(WkInstall(0,0,2,0x600,TRUE) && firstWhole(),"and the run after it");
    /* The mark does not reach the disk: no file is brought. */
    firstReady();
    failFlush=KITDIR "\\KIT.NEW";
    check(!WkInstall(0,0,2,0x600,TRUE) && !findDir(KITDIR),"no mark, no installation");
}

static void upgradeFailures(void)
{
    unsigned i, fault, removeAfter;
    for (i=0;i<sizeof(stageNames)/sizeof(*stageNames);++i) {
        for (fault=0;fault<5;++fault) {
            for (removeAfter=0;removeAfter<2;++removeAfter) {
                /* Those of the HOST folder come there whole (hostStageFaults). */
                if (fault!=3 && !strncmp(stageNames[i],KITDIR "\\HOST\\",strlen(KITDIR "\\HOST\\"))) continue;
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
    /* The audio settings and the system's WDMWAVE.DLL, both before the
     * version. */
    seedUpgrade();
    failAudio=TRUE;
    check(!runUpgrade() && WkInstallExitCode()==2 && !waveRefreshes,"a failed audio write keeps the old version");
    checkUpgradeFiles(FALSE);
    failAudio=FALSE; failWave=TRUE;
    check(!runUpgrade() && WkInstallExitCode()==2,"so does a wave driver that is not refreshed");
    check(waveRefreshes==1 && !strcmp(waveTool,"C:\\KIT\\host\\HOSTCTL.EXE"),"by the HOSTCTL beside the new WDMWAVE.DLL");
    checkUpgradeFiles(FALSE);
    failWave=FALSE;
    check(runUpgrade() && waveRefreshes==2,"the next run finishes");
    checkUpgradeFiles(TRUE);
}

#ifdef FIRST_HOST_FILE
#define HOST_STAGES 1
#else
#define HOST_STAGES 0
#endif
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
        failFlush=i&1 ? "\\\\.\\C:" : i==7 ? KITDIR "\\KIT.VER" : KITDIR "\\UNINST.EXE";
        check(runUpgrade() && retryMoves==(HOST_STAGES && samePath(stageNames[i],SHARED_STAGE) ? 9 : 1),"finish without write-through");
        checkUpgradeFiles(TRUE);
    }
}

#if defined(WK_DRIVER_SETUP) && defined(_WIN32)
/* The kits before Info installed drivers have no HOST folder. */
static void upgradeWithoutHost(void)
{
    static const char *const names[]={"HOSTCTL.EXE","WDMHOST.SYS","WDMWAVE.DLL","STREAM.SYS"};
    char path[PATH_CAP];
    unsigned i;
    seedUpgrade();
    for (i=0;i<4;++i) {
        wsprintf(path,"%s\\HOST\\%s",KITDIR,names[i]);
        remove(path);
        strcpy(strrchr(path,'.'),".ID");
        remove(path);
    }
    rmdir(KITDIR "\\HOST");
    check(!findDir(KITDIR "\\HOST"),"an earlier kit has no HOST folder");
    check(runUpgrade() && findDir(KITDIR "\\HOST"),"the upgrade makes it");
    checkUpgradeFiles(TRUE);
    checkUpgradeRemoval();
    check(!findDir(KITDIR "\\HOST"),"and Uninstall removes it");
    seedUpgrade();
    for (i=0;i<4;++i) {
        wsprintf(path,"%s\\HOST\\%s",KITDIR,names[i]);
        remove(path);
        strcpy(strrchr(path,'.'),".ID");
        remove(path);
    }
    rmdir(KITDIR "\\HOST");
    failMove=stageNames[0];
    check(!runUpgrade() && !findDir(KITDIR "\\HOST"),"no HOST folder while the old Uninstall is there");
    failMove=NULL;
    strcpy(failMkdirName,KITDIR "\\HOST");
    check(!runUpgrade() && !findDir(KITDIR "\\HOST"),"an upgrade that cannot make it fails");
    failMkdirName[0]=0;
    check(runUpgrade(),"and goes on at the next run");
    checkUpgradeFiles(TRUE);
    strcpy(failRemoveName,KITDIR "\\HOST\\STREAM.SYS");
    check(!WkUninstall(0) && findFile(KITDIR "\\UNINST.EXE") && findFile(KITDIR "\\KIT.ID"),
          "a file of it in use leaves Uninstall for the retry");
    failRemoveName[0]=0;
    check(WkUninstall(0) && !findDir(KITDIR),"which removes the rest");
}
#endif

static void upgradePreservesImages(void)
{
    const char *host="C:\\WINDOWS\\SYSTEM32\\DRIVERS\\WDMHOST.SYS";
    seedUpgrade();
    savedWdm=0x105;
    seedBytes(KITDIR "\\WINWDM.SYS","source file",11);
    seedBytes(host,"different host",14);
    seedFile(stageNames[1]);
    check(runUpgrade(),"upgrade with a recognized driver and a different host");
    check(upgradeMoves==KIT_FILE_COUNT && !findFile(stageNames[1]),"keep the recognized driver and remove its stale stage");
    check(savedWdm==0x105 && !levelChanges,"preserve the recorded ceiling");
    check(hasBytes(host,"different host",14),"preserve the existing host");
    checkTraceContains("upgrade left differing host");
}

/* The drivers HOSTCTL put in the system's folder: an earlier kit's are
 * replaced, also after a cut on either side of their move; another's stay. */
static void upgradeSystemDrivers(void)
{
    static const struct { const char *path, *stage, *old; unsigned size; } files[]={
        {"C:\\WINDOWS\\SYSTEM32\\DRIVERS\\WDMHOST.SYS","C:\\WINDOWS\\SYSTEM32\\DRIVERS\\RDCWDMH.N16","old host",8},
        {"C:\\WINDOWS\\SYSTEM32\\DRIVERS\\STREAM.SYS","C:\\WINDOWS\\SYSTEM32\\DRIVERS\\RDCSTRM.N16","old stream",10}
    };
    unsigned i;
    for (i=0;i<2;++i) {
        seedUpgrade();
        seedBytes(files[i].path,files[i].old,files[i].size);
        check(runUpgrade(),"upgrade with an earlier kit's system driver");
        check(hasBytes(files[i].path,"source file",11) && !findFile(files[i].stage),"replace the system driver");
        checkTraceContains("upgrade restart required");
        checkUpgradeFiles(TRUE);

        seedUpgrade();
        seedBytes(files[i].path,files[i].old,files[i].size);
        failMove=files[i].stage;
        check(!runUpgrade() && WkInstallExitCode()==2,"report the driver's failed move");
        check(hasBytes(files[i].path,files[i].old,files[i].size),"keep the earlier driver whole");
        check(installedKit()==WK_KIT_UPGRADE,"a driver that was not replaced holds the version back");
        failMove=NULL;
        check(runUpgrade() && hasBytes(files[i].path,"source file",11),"finish the replacement in the next run");
        checkUpgradeFiles(TRUE);

        seedUpgrade();
        seedBytes(files[i].path,"source file",11);
        seedBytes(files[i].stage,"source file",11);
        check(runUpgrade() && !findFile(files[i].stage),"clear the stage of a cut run");
        checkUpgradeFiles(TRUE);

        seedUpgrade();
        seedBytes(files[i].path,"another's file",14);
        check(runUpgrade() && hasBytes(files[i].path,"another's file",14),"keep another's driver");
        checkTraceContains("upgrade left differing host");
    }
    /* A release that changed the host is known by its own identity. */
    seedUpgrade();
    seedBytes(files[0].path,"host of 1.7",11);
    check(runUpgrade() && hasBytes(files[0].path,"source file",11),"replace the host of 1.7");
    seedUpgrade();
    seedBytes(files[0].path,"host of 1.8",11);
    check(runUpgrade() && hasBytes(files[0].path,"source file",11),"replace the host of 1.8");
    seedUpgrade();
    seedBytes(files[0].path,"host of 1.9",11);
    check(runUpgrade() && hasBytes(files[0].path,"source file",11),"replace the host of 1.9");
    seedUpgrade();
    seedBytes(files[0].path,"host of 1.10",12);
    check(runUpgrade() && hasBytes(files[0].path,"source file",11),"replace the host of 1.10");
    /* A move that was cut lost the name: the staged copy, or for the host the
     * service that names it, says whose it is. */
    for (i=0;i<2;++i) {
        seedUpgrade();
        if (i) seedBytes(files[i].stage,"source file",11);
        else seedBytes(files[i].stage,"host of 1.7",11);
        check(runUpgrade() && hasBytes(files[i].path,"source file",11) && !findFile(files[i].stage),
              "put back a lost system driver from its staged copy");
        checkUpgradeFiles(TRUE);
        seedUpgrade();
        hostExists=TRUE;
        hostService=hostImage;
        check(runUpgrade() && hasBytes(files[0].path,"source file",11) && !findFile(files[1].path),
              "put back a lost host the service names");
        removeFile(files[0].path);
        check(runUpgrade() && hasBytes(files[0].path,"source file",11),"and in a run of the same version");
        seedUpgrade();
        hostExists=TRUE;
        hostService="\\??\\C:\\OTHER\\WDMHOST.SYS";
        check(runUpgrade() && !findFile(files[0].path),"leave another host's service alone");
    }
    /* Another program's staged file of the plain name is not the kit's. */
    seedUpgrade();
    seedBytes(files[1].path,files[1].old,files[1].size);
    seedBytes("C:\\WINDOWS\\SYSTEM32\\DRIVERS\\STREAM.N16","another's",9);
    check(runUpgrade() && hasBytes("C:\\WINDOWS\\SYSTEM32\\DRIVERS\\STREAM.N16","another's",9),
          "keep a foreign staged name");
    /* A driver that cannot be read is not taken for another's. */
    seedUpgrade();
    seedBytes(files[1].path,files[1].old,files[1].size);
    failReadName=files[1].path;
    check(!runUpgrade() && WkInstallExitCode()==2 && installedKit()==WK_KIT_UPGRADE,"stop at an unreadable driver");
    failReadName=NULL;
    check(runUpgrade() && hasBytes(files[1].path,"source file",11),"replace it once it can be read");
    seedUpgrade();
    seedBytes(files[0].stage,files[0].old,files[0].size);
    checkUpgradeRemoval();
    check(!findFile(files[0].stage),"a removal takes the staged system driver");
}

/* A host with Start 0: every cut leaves the service naming a whole file, and
 * the next run ends with its own name and no copy. */
static void upgradeBootHost(void)
{
    int cut;
    for (cut=0;cut<8;++cut) {
        seedUpgrade();
        seedFile("\\\\.\\C:");
        hostExists=TRUE;
        hostService=hostBoot;
        hostStart=0;
        seedBytes(HOST_LIVE_FILE,"old host",8);
        if (cut==1) failNaming=1;       /* the copy cannot be named */
        if (cut==2) failMove="C:\\WINDOWS\\SYSTEM32\\DRIVERS\\RDCWDMH.N16";
        if (cut==3) failNaming=2;       /* the name cannot be given back */
        if (cut==4) {                   /* cut in the move, which lost the name on FAT */
            hostService=hostSide;
            seedBytes(HOST_SIDE_FILE,"source file",11);
            removeFile(HOST_LIVE_FILE);
        }
        if (cut==5 || cut==6) failHostFlush=cut-4;  /* written, and not flushed */
        if (cut==7) failFlush="\\\\.\\C:";
        check(runUpgrade()==(cut==0 || cut==4),"replace a host with Start 0");
        if (cut && cut!=4) {
            check(WkInstallExitCode()==2 && installedKit()==WK_KIT_UPGRADE,"a failure holds the version back");
            check(hostService==hostBoot ? hasBytes(HOST_LIVE_FILE,cut==6 ? "source file" : "old host",cut==6 ? 11 : 8) :
                                           hasBytes(HOST_SIDE_FILE,"source file",11),"the service names a whole file");
            check(findFile(HOST_SIDE_FILE)!=NULL,"the copy stays until the name is back on the disk");
            failNaming=hostFlushes=failHostFlush=0;
            failMove=failFlush=NULL;
            check(runUpgrade(),"the next run finishes");
            check(cut<5 || cut==7 || hostFlushes==(cut==5 ? 2 : 1),"a name whose flush failed is written again");
        }
        check(hostService==hostBoot && hasBytes(HOST_LIVE_FILE,"source file",11),"the service has its own file back");
        /* Last Known Good may name a copy that Windows started from. */
        check(hasBytes(HOST_SIDE_FILE,"source file",11)==(cut>=2 && cut<=5),"a copy the last run found named is kept");
        check(runUpgrade() && hostService==hostBoot && !findFile(HOST_SIDE_FILE),"the run after it deletes the copy");
        check(!hostLocked,"the mutex is free again");
        checkUpgradeFiles(TRUE);
    }
    /* What Start or the name is cannot be read, or another program changes
     * it, or there is no room for the second copy: nothing of it is moved. */
    for (cut=0;cut<4;++cut) {
        seedUpgrade();
        seedFile("\\\\.\\C:");
        hostExists=TRUE;
        hostService=hostBoot;
        hostStart=0;
        seedBytes(HOST_LIVE_FILE,"old host",8);
        if (cut<2) failHostRead=cut ? "ImagePath" : "Start";
        if (cut==2) hostWaitFails=1;
        if (cut==3) spaceClusters=1;
        check(!runUpgrade() && installedKit()==WK_KIT_UPGRADE,"a host with Start 0 is left in doubt");
        check(hostService==hostBoot && hasBytes(HOST_LIVE_FILE,"old host",8),"the old host stays whole");
        failHostRead=NULL;
        hostWaitFails=0;
        spaceClusters=2;
        check(runUpgrade() && hasBytes(HOST_LIVE_FILE,"source file",11),"room for two copies is enough");
        spaceClusters=500;
    }
    /* An older copy the disk may still name: the name is on the disk before
     * the copy is written over, and the old host is not touched without it. */
    seedUpgrade();
    seedFile("\\\\.\\C:");
    hostExists=TRUE;
    hostService=hostBoot;
    hostStart=0;
    seedBytes(HOST_LIVE_FILE,"old host",8);
    seedBytes(HOST_SIDE_FILE,"host of 1.7",11);
    failHostFlush=1;
    check(!runUpgrade() && hasBytes(HOST_SIDE_FILE,"host of 1.7",11) && hasBytes(HOST_LIVE_FILE,"old host",8),
          "an older copy stays until the name is on the disk");
    failHostFlush=0;
    check(runUpgrade() && !findFile(HOST_SIDE_FILE),"the next run replaces the older copy");
    /* Cut between the name's flush and the copy's removal: Windows runs from
     * the new file, which cannot be opened for writing. */
    seedUpgrade();
    seedFile("\\\\.\\C:");
    hostExists=TRUE;
    hostService=hostBoot;
    hostStart=0;
    seedBytes(HOST_LIVE_FILE,"source file",11);
    seedBytes(HOST_SIDE_FILE,"source file",11);
    failFlush=HOST_LIVE_FILE;
    check(runUpgrade() && !findFile(HOST_SIDE_FILE),"go on while Windows runs from the new host");
    failFlush=NULL;
    /* Both copies are there after a cut: no room for a third is asked for. */
    seedUpgrade();
    seedFile("\\\\.\\C:");
    hostExists=TRUE;
    hostService=hostSide;
    hostStart=0;
    seedBytes(HOST_SIDE_FILE,"source file",11);
    seedBytes("C:\\WINDOWS\\SYSTEM32\\DRIVERS\\RDCWDMH.N16","source file",11);
    removeFile(HOST_LIVE_FILE);
    spaceClusters=1+HOST_FOLDER;                /* and a receipt */
    check(runUpgrade() && hostService==hostBoot && hasBytes(HOST_LIVE_FILE,"source file",11),"go on without more room");
    spaceClusters=500;
    /* Uninstall right after the run that kept the copy; the service stays, or
     * is gone. */
    for (cut=0;cut<2;++cut) {
        seedUpgrade();
        seedFile("\\\\.\\C:");
        hostExists=TRUE;
        hostService=hostSide;
        hostStart=0;
        seedBytes(HOST_SIDE_FILE,"source file",11);
        removeFile(HOST_LIVE_FILE);
        check(runUpgrade() && findFile(HOST_SIDE_FILE),"the copy is kept");
        hostStart=3;
        hostSideKept=FALSE;             /* Uninstall is a program of its own */
        if (cut) hostExists=FALSE;
        /* Without the HOST folder nothing tells Uninstall whose it is. */
        check(WkUninstall(0) && (findFile(HOST_SIDE_FILE)==NULL)==HOST_STAGES,"Uninstall leaves no copy");
    }
    /* Start 0 by HOSTCTL's name: Windows did not start through it, so the file
     * is replaced alone and the name stays. A copy left from before goes. */
    for (cut=0;cut<2;++cut) {
        seedUpgrade();
        seedFile("\\\\.\\C:");
        hostExists=TRUE;
        hostService=hostImage;
        hostStart=cut;
        seedBytes(HOST_LIVE_FILE,"old host",8);
        if (cut) seedBytes(HOST_SIDE_FILE,"host of 1.7",11);
        check(runUpgrade() && hostService==hostImage && hostNamings==cut && hasBytes(HOST_LIVE_FILE,"source file",11) &&
              !findFile(HOST_SIDE_FILE),"HOSTCTL's name is not taken for a boot driver's");
    }
}

/* The three names Setup takes in the system's DRIVERS folder do not say whose a
 * file there is. Where Setup needs one that another program has, it refuses
 * before it changes anything; where it does not, the file stays. */
#define HOST_STAGE_FILE "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\RDCWDMH.N16"
#define STREAM_LIVE_FILE "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\STREAM.SYS"
#define STREAM_STAGE_FILE "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\RDCSTRM.N16"
static void seedBootHost(void)
{
    seedUpgrade();
    seedFile("\\\\.\\C:");
    hostExists=TRUE;
    hostService=hostBoot;
    hostStart=0;
    seedBytes(HOST_LIVE_FILE,"old host",8);
}

static void systemNamesOfOthers(void)
{
    static const struct { const char *name, *live, *old; unsigned size; } names[]={
        {HOST_STAGE_FILE,HOST_LIVE_FILE,"old host",8},
        {STREAM_STAGE_FILE,STREAM_LIVE_FILE,"old stream",10},
        {HOST_SIDE_FILE,HOST_LIVE_FILE,"old host",8}
    };
    /* Another's, an empty one, and what a copy cut short would hold. */
    static const char *const texts[]={"theirs","","source"};
    static const struct { const char *text; unsigned size; } hosts[]={{"old host",8},{"host of 1.7",11},{"source file",11}};
    unsigned i, j, n;
    for (i=0;i<3;++i) {
        for (j=0;j<3;++j) {
            n=strlen(texts[j]);
            seedBootHost();
            seedBytes(names[i].live,names[i].old,names[i].size);
            seedBytes(names[i].name,texts[j],n);
            check(!runUpgrade() && WkInstallExitCode()==2 && !upgradeMoves && hasBytes(KITDIR "\\INFO.EXE","old file",8),
                  "an upgrade refuses a name it needs before it changes anything");
            check(hasBytes(names[i].name,texts[j],n) && hasBytes(names[i].live,names[i].old,names[i].size) &&
                  hostService==hostBoot && !hostNamings,"and leaves the file, the driver and the service");
            checkTraceContains("upgrade found another program's file");
            removeFile(names[i].name);
            check(runUpgrade() && hasBytes(names[i].live,"source file",11),"it goes on once the name is free");
            /* The driver is this kit's already: the name is not needed. */
            seedBootHost();
            seedBytes(HOST_LIVE_FILE,"source file",11);
            seedBytes(names[i].live,"source file",11);
            seedBytes(names[i].name,texts[j],n);
            check(runUpgrade() && hasBytes(names[i].name,texts[j],n),"an upgrade leaves a name it does not need");
            check(runUpgrade() && hasBytes(names[i].name,texts[j],n),"so does the same version again");
            hostStart=3;
            hostSideKept=FALSE;
            check(WkUninstall(0) && hasBytes(names[i].name,texts[j],n) && !findDir(KITDIR),"and Uninstall");
        }
        /* The kit's own goes, whichever release it is from. */
        for (j=0;j<3;++j) {
            if (i==1 && j==1) continue;                 /* no release changed STREAM.SYS */
#ifndef FIRST_HOST_FILE
            if (j==2) continue;                         /* nothing tells Uninstall */
#endif
            seedUpgrade();
            hostExists=j==1;
            hostService=hostExists ? hostImage : NULL;
            check(runUpgrade(),"upgrade");
            seedBytes(names[i].name,i==1 && !j ? "old stream" : hosts[j].text,i==1 && !j ? 10 : hosts[j].size);
            seedFile(HOST_LIVE_FILE);
            check(WkUninstall(0) && !findFile(names[i].name),"Uninstall removes one of the kit's");
        }
    }
    /* The kit's own in use: Uninstall waits for it. */
    seedUpgrade();
    seedBytes(STREAM_STAGE_FILE,"old stream",10);
    strcpy(failRemoveName,STREAM_STAGE_FILE);
    check(!WkUninstall(0) && findFile(KITDIR "\\UNINST.EXE") && findFile(KITDIR "\\KIT.ID"),"Uninstall stops at one in use");
    failRemoveName[0]=0;
    check(WkUninstall(0) && !findFile(STREAM_STAGE_FILE) && !findDir(KITDIR),"and goes on after it");
    /* A file that is not whole does not say that the driver was lost. */
    for (i=0;i<2;++i) {
        seedUpgrade();
        seedBytes(names[i].name,"source",6);
        check(runUpgrade() && hasBytes(names[i].name,"source",6) && !findFile(names[i].live),"put nothing back for another's file");
    }
}

/* Each file Setup brings into the system's folder fails, and is also left cut
 * short: only a whole one ever has a name there, and nothing is lost. */
#ifdef FIRST_HOST_FILE
#define SYSTEM_MADE 10          /* the first after HOSTCTL.EXE and the HOST folder's */
#else
#define SYSTEM_MADE 2
#endif
static void systemStageFaults(void)
{
    static const char *const names[]={HOST_STAGE_FILE,STREAM_STAGE_FILE,HOST_SIDE_FILE};
    int fault, cut, n, i, lost;
    /* The stage has its name and cannot be read again, flushed or moved: it is
     * not written again there, and stays whole. */
    for (n=0;n<2;++n)
        for (fault=0;fault<3;++fault)
            for (cut=0;cut<2;++cut) {                   /* there from an earlier run */
                if (cut && !fault) continue;            /* then the space check stops */
                seedUpgrade();
                seedBytes(n ? STREAM_LIVE_FILE : HOST_LIVE_FILE,n ? "old stream" : "old host",n ? 10 : 8);
                if (cut) seedBytes(names[n],"source file",11);
                if (fault==0) failReadName=names[n];
                if (fault==1) failFlush=names[n];
                if (fault==2) failMove=names[n];
                check(!runUpgrade() && WkInstallExitCode()==2 && hasBytes(names[n],"source file",11),"the whole stage stays");
                failReadName=NULL;
                failFlush=failMove=NULL;
                check(runUpgrade() && !findFile(names[n]) &&
                      hasBytes(n ? STREAM_LIVE_FILE : HOST_LIVE_FILE,"source file",11),"and the next run uses it");
            }
    for (n=0;n<3;++n)                                   /* the second copy, the host, STREAM.SYS */
        for (fault=0;fault<5;++fault)
            for (cut=0;cut<2;++cut)
                for (lost=0;lost<2;++lost) {
                    seedBootHost();
                    seedBytes(STREAM_LIVE_FILE,"old stream",10);
                    if (lost) {                         /* a cut move lost it: it goes back first */
                        removeFile(STREAM_LIVE_FILE);
                        seedBytes(STREAM_STAGE_FILE,"old stream",10);
                    }
                    stageMade=0;
                    faultAt=SYSTEM_MADE+n;
                    if (fault==0) strcpy(failWriteName,SHARED_STAGE);
                    if (fault==1) strcpy(shortWriteName,SHARED_STAGE);
                    if (fault==2) failFlush=SHARED_STAGE;
                    if (fault==3) failMove=SHARED_STAGE;
                    if (fault==4) strcpy(wrongWriteName,SHARED_STAGE);
                    if (cut && fault!=3) strcpy(failRemoveName,SHARED_STAGE);
                    check(!runUpgrade() && WkInstallExitCode()==2 && installedKit()==WK_KIT_UPGRADE,"report the failure");
                    for (i=0;i<3;++i)
                        check(!findFile(names[i]) || hasBytes(names[i],"source file",11) ||
                              (lost && n<2 && i==1 && hasBytes(names[i],"old stream",10)),"a file in the system's folder is whole");
                    check(hasBytes(hostService==hostSide ? HOST_SIDE_FILE : HOST_LIVE_FILE,
                                   n ? "source file" : "old host",n ? 11 : 8),"the service names a whole file");
                    check(hasBytes(STREAM_LIVE_FILE,"old stream",10) || (lost && n<2 && hasBytes(STREAM_STAGE_FILE,"old stream",10)),
                          "STREAM.SYS is on the disk under one of its names");
                    faultAt=0;
                    failWriteName[0]=shortWriteName[0]=wrongWriteName[0]=failRemoveName[0]=0;
                    failFlush=failMove=NULL;
                    check(runUpgrade() && hasBytes(HOST_LIVE_FILE,"source file",11) && hasBytes(STREAM_LIVE_FILE,"source file",11) &&
                          hostService==hostBoot,"the next run goes on");
                    check(runUpgrade() && !findFile(names[0]) && !findFile(names[1]) && !findFile(names[2]),"nothing is left");
                    checkUpgradeFiles(TRUE);
                }
}

/* What a released image, another Setup's cut upgrade, a run after the last
 * move and a second run of the same version need. */
static void upgradeStates(void)
{
    static const char w110[]={1,1,(char)152,1,8,1};
    char part[32];
    size_t n;
    int copies;
    const char *earlier;
    unsigned i;
    /* The installed level decides, not a ceiling set by hand. */
    seedUpgrade();
    seedBytes(KITDIR "\\WINWDM.SYS",w110,sizeof(w110));
    seedBytes("C:\\KIT\\W110.SYS","level 1.10",10);
    savedWdm=0x100;
    check(runUpgrade(),"upgrade a released image");
    check(hasBytes(KITDIR "\\WINWDM.SYS","level 1.10",10),"keep the installed image's level");
    /* An upgrade between two earlier kits, cut in its version. */
    for (i=0;i<sizeof(previousStamps)/sizeof(*previousStamps);++i) {
        earlier=previousStamps[i];
        for (n=0;n<strlen(earlier);++n) {
            seedUpgrade();
            memcpy(part,earlier,n);
            seedBytes(KITDIR "\\KIT.VER",part,n);
            check(installedKit()==WK_KIT_UNSUPPORTED,"a cut stamp alone is no proof");
            seedBytes(KITDIR "\\KIT.N16",earlier,strlen(earlier));
            check(runUpgrade() && installedKit()==WK_KIT_CURRENT,"go on from another Setup's cut upgrade");
            checkUpgradeFiles(TRUE);
        }
    }
    /* Every file in place, the version not: the restart is still asked for. */
    seedUpgrade();
    failMove=KITDIR "\\KIT.N16";
    check(!runUpgrade(),"stop before the version");
    failMove=NULL;
    messageCount=0;
    check(WkInstall(0,0,-1,0,FALSE) && messageCount==1 && strstr(messages[0].path,"Restart Windows"),
          "ask for the restart in the run that finishes");
    /* The same version again puts back what is missing or altered. */
    for (copies=0;copies<KIT_FILE_COUNT;++copies) {
        char target[PATH_CAP];
        wsprintf(target,"%s\\%s",KITDIR,files[copies]);
        remove(target);
        check(runUpgrade(),"repair a missing file");
        checkUpgradeFiles(TRUE);
        seedBytes(target,"altered",7);
        check(runUpgrade(),"repair an altered file");
        checkUpgradeFiles(TRUE);
    }
}

/* WDMWAVE.DLL is kept beside HOSTCTL.EXE, which takes it from its own
 * folder; the system's copy is HOSTCTL's to place (wave install). */
static void waveBesideHostctl(void)
{
    const char *mine=KITDIR "\\WDMWAVE.DLL", *system="C:\\WINDOWS\\SYSTEM32\\WDMWAVE.DLL";
    reset();
    seedBytes(system,"another's wave",14);
    check(WkInstall(0,0,0,0x110,TRUE) && hasBytes(mine,"source file",11),"place it beside HOSTCTL.EXE");
    seedUpgrade();
    remove(mine);                       /* no earlier kit placed one there */
    seedBytes(system,"another's wave",14);
    check(runUpgrade() && hasBytes(mine,"source file",11),"an upgrade places it");
    check(hasBytes(system,"another's wave",14),"the system's copy is not Setup's");
    check(WkUninstall(0) && !findFile(mine) && !findDir(KITDIR),"Uninstall takes it");
    check(hasBytes(system,"another's wave",14),"and leaves the system's");
}

/* NT 3.1 to 4.0: every run that ends with an installed kit has the driver
 * host, and only a host the kit made goes with it (design record 0201). */
static void driverHost(void)
{
    static const char both[]="midi remove;wave remove;host unregister;";
    /* A first installation makes it, marked before it is made. */
    reset();
    registerExit=0;
    check(WkInstall(0,0,0,0x110,TRUE) && !strcmp(hostSteps,"host register /setup;") && markAsked && hostServiceMark,
          "install the driver host");
    check(!strcmp(hostAsked,"\"" KITDIR "\\HOSTCTL.EXE\" early auto"),"and set its start after it");
    hostSteps[0]=0;
    check(WkUninstall(0) && !strcmp(hostSteps,both) && !hostServiceMark,"a host of the kit's goes with it");
    /* One that was there stays, unmarked, at install and at uninstall. */
    reset();
    hostExists=TRUE;
    check(WkInstall(0,0,0,0x110,TRUE) && !hostServiceMark,"leave another's host its own");
    hostSteps[0]=0;
    check(WkUninstall(0) && !hostSteps[0],"and leave it at uninstall");
    /* The command fails and makes nothing: said, the kit kept, the mark gone. */
    reset();
    registerExit=2;
    messageCount=0;
    check(!WkInstall(0,0,0,0x110,FALSE) && WkInstallExitCode()==1 && !hostServiceMark && kitFilesExist() &&
          messageCount && strstr(messages[messageCount-1].path,"could not install the driver host"),
          "a host that cannot be made fails Setup");
    registerExit=0;
    hostSteps[0]=0;
    check(WkInstall(0,0,-1,0,TRUE) && hostServiceMark && !strcmp(hostSteps,"host register /setup;"),"and the next run makes it");
    /* It fails after it made the service: the service is the kit's. */
    reset();
    registerExit=2; registerMade=1;
    check(!WkInstall(0,0,0,0x110,TRUE) && hostServiceMark,"a failure after the service keeps the mark");
    check(WkInstall(0,0,-1,0,TRUE) && hostServiceMark,"and so does the next run");
    /* A cut left the mark and no service. */
    reset();
    registerExit=0;
    hostServiceMark="1";
    check(WkInstall(0,0,0,0x110,TRUE) && hostServiceMark && hostExists,"a cut before the service is finished");
    /* Another program's drivers in it: it stays, with them. */
    hostSteps[0]=0;
    hostDrivers=1;
    check(WkUninstall(0) && !hostSteps[0],"a host with drivers is left");
    /* Windows starts from USB through it: nothing is removed. */
    reset();
    registerExit=0;
    check(WkInstall(0,0,0,0x110,FALSE),"install again");
    check(hostServiceMark && hostExists,"the host is the kit's here");
    hostStart=0;
    hostSteps[0]=0; hostAsks=0; messageCount=0;
    check(!WkUninstall(0) && !hostSteps[0] && !hostAsks && kitFilesExist() && messageCount &&
          strstr(messages[messageCount-1].path,"USB disk"),"refused under USB boot before anything");
    hostStart=3;
    stepFails=1;
    check(!WkUninstall(0) && findFile(KITDIR "\\KIT.ID") && hostServiceMark,"a removal that fails keeps the kit");
    stepFails=0;
    check(WkUninstall(0) && !hostServiceMark,"and the next one finishes it");
    /* An upgrade from an earlier kit without a host makes it. */
    seedUpgrade();
    registerExit=0;
    hostExists=FALSE; hostServiceMark=NULL; hostSteps[0]=0;
    check(runUpgrade() && hostServiceMark && !strcmp(hostSteps,"host register /setup;"),"an upgrade installs the host");
}

/* The first page's text: none on a first installation, the installed version
 * and the new one in an upgrade, and neither guessed after a cut. */
static void firstPageNotice(void)
{
    char line[WK_NOTICE_CAP], detail[WK_NOTICE_CAP], version[16], text[WK_NOTICE_CAP];
    size_t n=strcspn(kitStamp,"\r");
    memcpy(version,kitStamp,n);
    version[n]=0;
    reset();
    check(!WkInstalledNotice(line,detail),"no notice without a kit");
    seedUpgrade();
    sprintf(text,"RDC WinWDM %.*s is installed.",(int)strcspn(previousStamp,"\r"),previousStamp);
    check(WkInstalledNotice(line,detail) && !strcmp(line,text),"name the installed version");
    sprintf(text,"Setup upgrades it to %s and keeps its settings.",version);
    check(!strcmp(detail,text),"name the new version");
    remove(KITDIR "\\KIT.VER");
    seedBytes(KITDIR "\\KIT.N16",kitStamp,3);
    sprintf(text,"The upgrade to RDC WinWDM %s is not finished.",version);
    check(WkInstalledNotice(line,detail) && !strcmp(line,text),"an unknown earlier version is not named");
    check(runUpgrade(),"finish the upgrade");
    sprintf(text,"RDC WinWDM %s is already installed.",version);
    check(WkInstalledNotice(line,detail) && !strcmp(line,text),"the same version is no upgrade");
    seedBytes(KITDIR "\\KIT.VER","1.4\r\nRDC WinWDM",15);
    check(!WkInstalledNotice(line,detail),"no notice for a refused kit");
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

static BOOL commitKitVersionSeen(void)
{
    return installedKit()!=WK_KIT_UPGRADE;
}

/* The receipt says that the framework's build is to come before the kit
 * says that it is current (record 0101, "The wizard's steps"). */
static void upgradeMarksKmdf(void)
{
    seedUpgrade();
    kmdfOffered=1;
    WkSetKmdfChoice(1);
    kmdfMarks=kmdfMarkCommitted=kmdfCalls=0;
    check(runUpgrade() && kmdfMarks==1 && !kmdfMarkCommitted && kmdfCalls==1,
          "mark the framework's upgrade before the kit's version");
    check(installedKit()==WK_KIT_CURRENT,"then commit the kit's version");
    seedUpgrade();
    kmdfMarkFails=1;
    kmdfCalls=0;
    check(!runUpgrade() && installedKit()==WK_KIT_UPGRADE && !kmdfCalls,"a mark not written stops before the version");
    kmdfMarkFails=0;
    kmdfMarks=0;
    check(runUpgrade() && kmdfMarks==1 && kmdfCalls==1,"and the next run finishes");
    seedUpgrade();
    WkSetKmdfChoice(0);
    kmdfMarks=0;
    check(runUpgrade() && !kmdfMarks,"no mark for a framework left out");
    seedUpgrade();
    kmdfReceipt=WK_KMDF_RECEIPT_INSTALLED;
    kmdfRemovalMarks=kmdfRemovalMarkCommitted=0;
    kmdfKeepAsked=-1;
    check(runUpgrade() && kmdfRemovalMarks==1 && !kmdfRemovalMarkCommitted && kmdfKeepAsked==0,
          "a removal is recorded before the kit's version, then made");
    seedUpgrade();
    kmdfReceipt=WK_KMDF_RECEIPT_INSTALLED;
    kmdfMarkFails=1;
    kmdfCalls=0;
    check(!runUpgrade() && installedKit()==WK_KIT_UPGRADE && !kmdfCalls,"or the version is not committed");
    kmdfMarkFails=0;
    /* The run after the restart, told nothing. */
    WkSetKmdfChoice(-1);
    seedUpgrade();
    kmdfReceipt=WK_KMDF_RECEIPT_RESTART;
    kmdfMarks=kmdfCalls=0;
    kmdfKeepAsked=-1;
    check(runUpgrade() && !kmdfMarks && kmdfCalls==1 && kmdfKeepAsked==0,"a removal begun is finished, not undone");
    kmdfReceipt=WK_KMDF_RECEIPT_NONE;
    seedUpgrade();
    WkSetKmdfChoice(1);
    kmdfOffered=2;
    kmdfMarks=kmdfCalls=0;
    check(!runUpgrade() && kmdfMarks==2 && !kmdfCalls && WkInstallExitCode()==1,
          "a framework chosen and then not available is said, and marked");
    WkSetKmdfChoice(-1);
    seedUpgrade();
    kmdfReceipt=WK_KMDF_RECEIPT_INSTALLED;
    kmdfMarks=kmdfCalls=0;
    check(runUpgrade() && kmdfMarks==1 && !kmdfCalls,
          "the mark, without the step, where the host refused the processors at this start");
    kmdfReceipt=WK_KMDF_RECEIPT_NONE;
    kmdfOffered=0;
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
    static const char system[]="\\??\\C:\\WINDOWS\\SYSTEM32\\DRIVERS\\STREAM.SYS\0\0";
    static const char companion[]="\\??\\C:\\WINDOWS\\SYSTEM32\\DRIVERS\\RDCCNG.SYS\0\0";
    seedUpgrade();
    serviceImage=NULL;
    check(!runUpgrade() && WkInstallExitCode()==2 && !upgradeMoves,"refuse a missing service path");
    serviceImage="C:\\other.sys";
    check(!runUpgrade() && WkInstallExitCode()==2 && !upgradeMoves,"refuse a different service path");
    serviceImage="\\SystemRoot\\WINWDM\\WINWDM.SYS";
    pendingRename=pending;
    pendingRenameSize=sizeof(pending);
    check(!runUpgrade() && WkInstallExitCode()==2 && !upgradeMoves,"check past queued deletions");
    pendingRename=system;
    pendingRenameSize=sizeof(system);
    check(!runUpgrade() && WkInstallExitCode()==2 && !upgradeMoves,"a queued change of a system driver waits for the restart");
    pendingRename=companion;
    pendingRenameSize=sizeof(companion);
    check(!runUpgrade() && WkInstallExitCode()==2 && !upgradeMoves,"and one of the companion");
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

/* What SETUP.EXE /REDIST is told, and the mark every run leaves that needs a
 * restart (record 0220). */
static int restartOf(BOOL done,int code)
{
    int marks=restartMarks;
    restartMarks=0;
    check(WkInstallDoneCode()==(done && marks && redistRun ? 10 : 0) || !done,"the end's code follows the mark");
    check(done ? !code : WkInstallExitCode()==code,"the code of this run");
    restartNoted=FALSE;
    return marks;
}

static void restartIsNoted(void)
{
    static const char pending[]="\\??\\" KITDIR "\\INFO.EXE\0\0";
    int redist;
    previousStamp=previousStamps[0];
    for (redist=0;redist<2;++redist) {
        redistRun=redist;
        restartMarks=0; restartNoted=FALSE;
        reset();
        check(!restartOf(WkInstall(0,0,0,0x110,TRUE),0),"a first installation needs no restart");
        check(!restartOf(WkInstall(0,0,-1,0,TRUE),0),"nor does a repair with nothing to put back");
        check(restartOf(WkInstall(0,0,-1,0x105,TRUE),0)==1,"another level does");
        check(!restartOf(WkInstall(0,0,-1,0x105,TRUE),0),"the same one again does not");
        seedBytes(KITDIR "\\WINWDM.SYS","altered",7);
        check(restartOf(WkInstall(0,0,-1,0,TRUE),0)==1,"a driver put back does");
        seedBytes(KITDIR "\\INFO.EXE","altered",7);
        failMove=KITDIR "\\INFO.N16";
        check(!restartOf(WkInstall(0,0,-1,0,TRUE),2),"a repair that fails");
        busyProgram=KITDIR "\\INFO.EXE";
        check(!restartOf(WkInstall(0,0,-1,0,TRUE),redist ? 5 : 2),"and one that an open program stops");
        busyProgram=NULL;
        failMove=NULL;
        check(!restartOf(WkInstall(0,0,-1,0,TRUE),0),"are finished by the next run");
        audioNeedsRestart=TRUE;
        check(restartOf(WkInstall(0,0,-1,0,TRUE),0)==1,"the audio settings do");
        audioNeedsRestart=FALSE;
        restartMarkFails=1;
        check(WkInstall(0,0,-1,0x120,TRUE) && WkInstallDoneCode()==(redist ? 10 : 0) && !restartMarks,
              "a mark that cannot be made changes nothing else");
        restartMarkFails=0; restartNoted=FALSE;
        seedUpgrade();
        restartMarks=0; restartNoted=FALSE;
        pendingRename=pending;
        pendingRenameSize=sizeof(pending);
        check(!restartOf(runUpgrade(),redist ? 5 : 2),"a restart first");
        pendingRename=NULL;
        busyProgram=KITDIR "\\INFO.EXE";
        check(!restartOf(runUpgrade(),redist ? 5 : 2),"a program to close first");
        busyProgram=NULL;
        serviceImage="C:\\other.sys";
        check(!restartOf(runUpgrade(),2),"a stop of any other kind keeps its code");
        serviceImage="\\SystemRoot\\WINWDM\\WINWDM.SYS";
        check(restartOf(runUpgrade(),0)==1,"an upgrade needs a restart");
        reset();
        kmdfOffered=1;
        WkSetKmdfChoice(1);
        kmdfResult=WK_KMDF_RESTART;
        check(restartOf(WkInstall(0,0,2,0x600,TRUE),0)==1,"a framework that waits for the restart");
        kmdfResult=WK_KMDF_DONE;
        check(!restartOf(WkInstall(0,0,-1,0,TRUE),0),"and one that does not");
        kmdfOffered=0;
        WkSetKmdfChoice(-1);
        restartUnmarks=0;
        check(WkUninstall(0) && restartUnmarks==1,"Uninstall takes the mark with the kit");
        reset();
        registerExit=2;
        check(restartOf(WkInstall(0,0,0,0x110,TRUE),redist ? 5 : 1)==1,"a driver host that is to be made after the restart");
        registerExit=0;
    }
    redistRun=FALSE;
}

/* A marker in part says nothing about a choice that is there: it is the
 * user's, and stays at Uninstall (issue 0039). */
static void tornMarkerNoClaim(void)
{
    static const char *const parts[]={"","WINWDM soft"};
    unsigned i;
    for (i=0;i<2;++i) {
        reset();
        check(WkInstall(0,0,0,0x110,TRUE),"install the base kit");
        pendingApproximate=1;
        seedBytes(KITDIR "\\WDM120.ID",parts[i],strlen(parts[i]));
        check(WkInstall(0,0,-1,0,TRUE) && !findFile(KITDIR "\\WDM120.ID") && pendingApproximate==1,
              "a repair takes a marker in part for no claim");
        check(WkUninstall(0) && pendingApproximate==1,"and Uninstall keeps the choice");
    }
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
static void audioSettings(void)
{
    reset();
    failAudio=TRUE;
    check(!WkInstall(0,0,FALSE,0x105,FALSE) && WkInstallExitCode()==1,"an audio write that fails stops a fresh Setup");
    check(messageCount==1 && strstr(messages[0].path,"audio settings") && !findFile(KITDIR "\\KIT.ID"),
          "and takes the kit back");
    reset();
    failGroup=TRUE;
    check(!WkInstall(0,0,FALSE,0x105,TRUE) && !audioSaves,"no audio value before the program group");
    reset();
    check(WkInstall(0,0,FALSE,0x105,FALSE) && audioSaves==1 && !waveRefreshes && !soundConnects,"a fresh Setup saves the audio settings and connects nothing");
    check(!messageCount,"without a word about a restart");
    audioNeedsRestart=TRUE;
    check(WkInstall(0,0,-1,0,FALSE) && audioSaves==2 && !waveRefreshes && soundConnects==1,"maintenance saves them and connects a marked sound driver");
    check(messageCount==1 && strstr(messages[0].path,"next start"),"and says when they are used");
    check(WkInstall(0,0,-1,0,TRUE) && messageCount==1,"silent maintenance says nothing");
    failAudio=TRUE;
    check(!WkInstall(0,0,-1,0,TRUE) && findFile(KITDIR "\\KIT.ID"),"a failure there keeps the kit");
}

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

/* Setup's KMDF step comes only after KIT.VER and the kit's volume are
 * flushed and UNINST.EXE is read back (record 0101, "Upgrade"); a volume
 * that cannot be flushed stops Setup before the framework is touched. */
static void maintenanceNt3KmdfAfterFlush(void)
{
    reset();
    kmdfOffered=1;
    WkSetKmdfChoice(1);
    kmdfResult=WK_KMDF_DONE;
    kmdfCalls=volumeFlushes=kitVersionFlushes=0;
    hiveSteps=hiveSettled=0;
    check(WkInstall(0,0,2,0x600,TRUE),"install with the KMDF framework");
    check(hiveSteps==7 && hiveSettled==7,"the service, the audio settings, the framework, the driver host and its mark, and the early start each reach the disk");
    check(kmdfCalls==1 && kmdfVolumeFlushesBefore==1 && kmdfKitVersionFlushesBefore==2,
          "the KMDF step follows a KIT.VER flush of its own and the volume flush");
    check(kmdfHostAsksBefore==0 && hostAsks==1,"the driver host's start is set after it");
    reset();
    kmdfResult=WK_KMDF_FAILED;
    check(!WkInstall(0,0,2,0x600,TRUE) && hostAsks==1 && WkInstallExitCode()==1,"also when it fails");
    check(kmdfReceipt==WK_KMDF_RECEIPT_WANTED,"and the user's choice is kept");
    kmdfResult=WK_KMDF_DONE;
    reset();
    kmdfMarkFails=1;
    kmdfMarks=kmdfCalls=0;
    check(!WkInstall(0,0,2,0x600,TRUE) && kmdfMarks==1 && !kmdfCalls && !findFile(KITDIR "\\KIT.VER"),
          "a first installation that cannot record the choice is taken back");
    kmdfMarkFails=0;
    reset();
    check(WkInstall(0,0,2,0x600,TRUE) && !kmdfMarkAfterId,"the choice is on record before the kit can be recognised");
    kmdfReceipt=WK_KMDF_RECEIPT_NONE;
    kmdfMarkFails=1;
    kmdfCalls=messageCount=0;
    check(!WkInstall(0,0,2,0x600,FALSE) && !kmdfCalls && WkInstallExitCode()==1 && messageCount==1 &&
          strstr(messages[0].path,"record could not be"),"a maintenance run that cannot record it says so");
    kmdfOffered=2;
    messageCount=0;
    check(!WkInstall(0,0,2,0x600,FALSE) && WkInstallExitCode()==1 && messageCount==1 &&
          strstr(messages[0].path,"record could not be"),"also when the framework is not available then");
    kmdfOffered=1;
    kmdfMarkFails=0;
    reset();
    volumeOpens=0;
    kmdfCalls=0;
    messageCount=0;
    check(!WkInstall(0,0,2,0x600,FALSE),"a volume that cannot be flushed stops Setup");
    check(!kmdfCalls && WkInstallExitCode()==1 && messageCount==1 &&
          !strcmp(messages[0].path,"Setup could not confirm the kit's files on the disk, so the KMDF framework was not changed. Run Setup again to retry."),
          "the KMDF framework is not touched");
    check(kmdfReceipt==WK_KMDF_RECEIPT_WANTED,"and the choice waits for the next run");
    kmdfReceipt=WK_KMDF_RECEIPT_NONE;
    check(!WkInstall(0,0,2,0x600,TRUE) && kmdfReceipt==WK_KMDF_RECEIPT_WANTED,"a maintenance run keeps it too");
    volumeOpens=1;
    kmdfOffered=0;
    WkSetKmdfChoice(-1);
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
    runCase("NT 3.x KMDF step after the volume flush",maintenanceNt3KmdfAfterFlush);
    runCase("hosted audio settings",audioSettings);
    runCase("maintenance refuses an older kit",maintenanceVersion);
    {
        unsigned kit;
        for (kit=0;kit<sizeof(previousStamps)/sizeof(*previousStamps);++kit) {
            previousStamp=previousStamps[kit];
            if (!strcmp(previousStamp,kitStamp)) continue;
            printf("from kit %.*s\n",(int)strcspn(previousStamp,"\r"),previousStamp);
            runCase("upgrade preserves whole files on failure",upgradeFailures);
#ifdef FIRST_HOST_FILE
            runCase("other programs' files in the HOST folder",hostFilesOfOthers);
            runCase("a file of the HOST folder fails or is cut",hostStageFaults);
#endif
            runCase("upgrade retries the replacing move",upgradeMoveRetry);
            runCase("upgrade accepts interrupted version writes",upgradeVersionCuts);
            runCase("upgrade finishes from a cut version stage",upgradeStageCuts);
            runCase("upgrade marks the KMDF framework before the version",upgradeMarksKmdf);
            runCase("upgrade retains the sole recovery marker",upgradeVersionMoveFailure);
            runCase("upgrade preserves driver and host images",upgradePreservesImages);
#if defined(WK_DRIVER_SETUP) && defined(_WIN32)
            runCase("upgrade from a kit with no HOST folder",upgradeWithoutHost);
#endif
            runCase("upgrade replaces the kit's system drivers",upgradeSystemDrivers);
            runCase("upgrade goes on from every earlier state",upgradeStates);
            runCase("the first page names the installed kit",firstPageNotice);
            runCase("WDMWAVE.DLL beside HOSTCTL.EXE",waveBesideHostctl);
            runCase("the driver host is installed and removed",driverHost);
            runCase("upgrade checks service, queue and programs",upgradePreflight);
            runCase("a first installation cut before its registration",firstCut);
            runCase("a host with Start 0 keeps a whole file at every cut",upgradeBootHost);
            runCase("other programs' files under Setup's names in DRIVERS",systemNamesOfOthers);
            runCase("a file for the system's folder fails or is cut",systemStageFaults);
        }
    }
    runCase("a first installation cut at every step",firstInstallCuts);
    runCase("a WINWDM folder of someone else",firstInstallOthers);
    runCase("a marker in part claims nothing",tornMarkerNoClaim);
    runCase("a restart is noted, and told to a starter",restartIsNoted);
    runCase("NT 4.0 Explorer kit refusal",upgradeDesktopRefusal);
    runCase("upgrade replaces an earlier companion",upgradeCng);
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
#ifndef WK_INSTALL_MAINT_TEST
    runCase("the uninstaller and the driver host",caseUninstallerHost);
#endif
    runCase("driver host early start",caseHostStart);
    runCase("RDC INF Converter placed, named and removed",caseConverter);
    runCase("NT 3.x Uninstall removes the KMDF framework first",caseKmdfUninstallFirst);
    runCase("upgrade rollback preserves Diagnostics",caseDiagnosticsRollback);
    runCase("Add/Remove Programs removal retry",caseArpRemovalRetry);
#ifdef WK_INSTALL_TRACE
    runCase("Setup trace lifetime",caseInstallTrace);
#endif
#endif
    runCase("kit copy fails",caseKitCopyFails);
#if defined(WK_DRIVER_SETUP) && defined(_WIN32)
    runCase("HOST folder fails",caseHostFolderFails);
#endif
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
