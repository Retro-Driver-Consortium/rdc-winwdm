#include "kit.h"
#ifdef _WIN32
#include "setup_levels.h"
#endif
#include "wkrt.h"
#include <string.h>
#ifdef _WIN32
#include "rtsha256.h"
#endif
#if defined(_WIN32) && defined(WK_SETUP)
#include "../include/wkwdfroute_reg.h"
#endif
#ifdef _WIN32
#include "kmdfnt3w.h"
#endif

#include "../include/wkdrvset.h"
extern BOOL WkGroup(HWND,const char *,BOOL);
#ifdef _WIN32
#define KERNEL_FILE "WINWDM.SYS"
#else
#define KERNEL_FILE "WINWDM.386"
#endif
static const char *files[]={KERNEL_FILE,"INFO.EXE","UNINST.EXE"
#ifdef _WIN32
    ,"HOSTCTL.EXE"
    /* RDC INF Converter, copied from this wizard's folder
     * (design record 0153, section 2). It is a Win32
     * program: the Windows 3.x wizard does not place it. */
    ,"INFCONV.EXE","INFCONVC.EXE"
    /* For HOSTCTL.EXE, which takes it from its own folder to connect the
     * sound (wave install). The system's copy is HOSTCTL's to place. */
    ,"WDMWAVE.DLL"
#ifdef WK_DRIVER_SETUP
    /* What Info installs a driver with (design record 0197): HOSTCTL takes
     * the host and its companions from its own folder. */
    ,"HOST\\HOSTCTL.EXE","HOST\\WDMHOST.SYS","HOST\\WDMWAVE.DLL","HOST\\STREAM.SYS"
#endif
#endif
};
#if defined(_WIN32) && defined(WK_DRIVER_SETUP)
#define FIRST_HOST_FILE 7
/* The folder of the last four, made before them and gone after them. FALSE
 * when it is not there to be written to. */
static BOOL hostFolder(const char *dir,BOOL make)
{
    char path[PATH_CAP];
    unsigned attributes;
    wsprintf(path,"%s\\HOST",dir);
    if (!make) return !rmdir(path);         /* only an empty one goes */
    return !mkdir(path) || (!_dos_getfileattr(path,&attributes) && (attributes & _A_SUBDIR));
}
#endif
#define KIT_FILE_COUNT ((int)(sizeof(files)/sizeof(*files)))
/* Those that go by their name; the HOST folder's by their content. */
#ifdef FIRST_HOST_FILE
#define KIT_NAMED_COUNT FIRST_HOST_FILE
#else
#define KIT_NAMED_COUNT KIT_FILE_COUNT
#endif

/* Where a file of the kit is, under the folder of this program. */
static const char *sourceName(const char *file)
{
#ifdef _WIN32
    if (!strcmp(file,"WDMWAVE.DLL")) return "host\\WDMWAVE.DLL";
#endif
    return file;
}

#ifdef _WIN32
static void stagedPath(char *stage,const char *target)
{
    strcpy(stage,target);
    strcpy(strrchr(stage,'.')+1,"N16");
}
#endif

#ifdef _WIN32
static BOOL systemDriverPath(char *path,const char *name)
{
    int n=GetSystemDirectory(path,PATH_CAP);
    if (!n || n>PATH_CAP-32) return FALSE;
    strcat(path,"\\DRIVERS\\");
    strcat(path,name);
    return TRUE;
}
#endif

#ifdef _WIN32
/* On NT, RegDeleteKeyA removes a key and its values only after its
 * subkeys are gone. A missing key is already gone. */
static BOOL regDeleteTree(HKEY root,const char *key)
{
    HKEY h;
    char name[PATH_CAP];
    DWORD n;
    LONG r;
    r=RegOpenKeyExA(root,key,0,KEY_READ|KEY_ENUMERATE_SUB_KEYS|DELETE,&h);
    if (r!=ERROR_SUCCESS) return r==ERROR_FILE_NOT_FOUND;
    for (;;) {
        n=sizeof(name);
        r=RegEnumKeyExA(h,0,name,&n,NULL,NULL,NULL,NULL);
        if (r!=ERROR_SUCCESS) break;
        if (!regDeleteTree(h,name)) { RegCloseKey(h); return FALSE; }
    }
    RegCloseKey(h);
    return RegDeleteKeyA(root,key)==ERROR_SUCCESS;
}
#endif

static const char marker[]="WINWDM software driver 1\r\n";

static BOOL silentInstall;
#ifdef _WIN32
static const char restartKey[]="SOFTWARE\\WINWDM-Restart";
#endif
#if defined(_WIN32) && (defined(WK_SETUP) || defined(WK_INSTALL_TEST_WIN32))
static int installExitCode=1;

int WkInstallExitCode(void)
{
    return installExitCode;
}
#endif
#if defined(_WIN32) && defined(WK_SETUP)
/* Setup that another program runs through SETUP.EXE /REDIST (record 0220):
 * its starter tells a restart, and a stop the user can end, from the rest. */
static BOOL redistRun, restartNoted;

void WkSetRedist(void)
{
    redistRun=TRUE;
}

/* After an installation that ended well. */
int WkInstallDoneCode(void)
{
    return redistRun && restartNoted ? 10 : 0;
}
#endif
#if defined(_WIN32) && defined(WK_SETUP) && !defined(WK_INSTALL_TRACE)
#define WK_UPGRADE_TRACE
#undef WK_TRACE
#define WK_TRACE(step, detail, status) WkInstallTrace(step, detail, status)
#endif
#if defined(WK_INSTALL_TRACE) || defined(WK_UPGRADE_TRACE)
/* Keep the trace outside the kit folder that rollback removes. */
static char tracePath[PATH_CAP];
static FILE *traceLog;

#ifdef WK_INSTALL_TRACE
static void startInstallTrace(void)
{
    UINT n=GetWindowsDirectory(tracePath,sizeof(tracePath));
    if (!n || n>=sizeof(tracePath)-sizeof("\\WKINST.TXT")+1) {
        tracePath[0]=0;
        return;
    }
    strcat(tracePath,"\\WKINST.TXT");
    remove(tracePath);
}
#endif

#ifdef WK_UPGRADE_TRACE
static void startUpgradeTrace(void)
{
    /* WWSETUP.LOG on NT 3.x, whose FAT has no long names (kmdfnt3.h). */
    const char *leaf=(GetVersion()&0x800000ffUL)<4 ? "WWSETUP.LOG" : "WINWDM-SETUP.LOG";
    DWORD n=GetTempPathA(sizeof(tracePath),tracePath);
    if (!n || n+strlen(leaf)+1>sizeof(tracePath)) {
        tracePath[0]=0;
        return;
    }
    strcat(tracePath,leaf);
}
#endif

void WkInstallTrace(const char *step,const char *detail,DWORD status)
{
    char line[2*PATH_CAP+200];
    UINT n;
    if (!tracePath[0]) return;
#ifdef WK_UPGRADE_TRACE
    /* Explorer Setup writes to the same log. */
    if (!traceLog) traceLog=fopen(tracePath,"at");
#else
    if (!traceLog) traceLog=fopen(tracePath,"wt");
#endif
    if (!traceLog) return;
    n=wsprintf(line,"step=%s detail=%s status=%lu version=0x%08lX\n",
               step,detail,status,GetVersion());
    fwrite(line,1,n,traceLog);
}

static void finishInstallTrace(const char *failure)
{
    if (failure) WK_TRACE("Setup failed",failure,1);
    else if (traceLog) WK_TRACE("Setup succeeded","installation complete",0);
    if (traceLog) fclose(traceLog);
    traceLog=NULL;
    tracePath[0]=0;
}
#endif

#ifdef _WIN32
static BOOL flushHandle(HANDLE file,const char *path)
{
    typedef BOOL (WINAPI *FLUSH_FILE)(HANDLE);
    FLUSH_FILE flush=(FLUSH_FILE)(void (*)(void))GetProcAddress(
        GetModuleHandleA("KERNEL32.DLL"),"FlushFileBuffers");
    if (flush && flush(file)) return TRUE;
    WK_TRACE("upgrade flush",path,GetLastError());
    (void)path;
    return FALSE;
}

/* After each step that adds to the SYSTEM hive. A hive that grew has its new
 * length on the disk only once the file system writes the file's record,
 * seconds later when left to itself, and the OS loader of NT 3.1 to 4.0 reads
 * the volume without its log: until then a power cut leaves SYSTEM and
 * SYSTEM.ALT cut short and Windows does not start. The hive first, so that
 * nothing is left for Windows to write later, then Windows' volume. A volume
 * that cannot be flushed fails nothing; a run that keeps a log says so there. */
static void settleSystemHive(void)
{
    char volume[PATH_CAP];
    HKEY key;
    HANDLE h;
    UINT n;
    LONG status=RegOpenKeyExA(HKEY_LOCAL_MACHINE,"System",0,KEY_QUERY_VALUE,&key);
    if (status==ERROR_SUCCESS) {
        status=RegFlushKey(key);
        RegCloseKey(key);
    }
    if (status!=ERROR_SUCCESS) WK_TRACE("upgrade flush","System",status);
    n=GetWindowsDirectory(volume+4,sizeof(volume)-4);
    if (!n || n>=sizeof(volume)-4 || volume[5]!=':') return;
    memcpy(volume,"\\\\.\\",4);
    volume[6]=0;
    h=CreateFileA(volume,GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_EXISTING,0,NULL);
    if (h==INVALID_HANDLE_VALUE) {
        WK_TRACE("upgrade open for flush",volume,GetLastError());
        return;
    }
    flushHandle(h,volume);
    CloseHandle(h);
}
#endif

static BOOL error(HWND w,const char *msg)
{
#if defined(WK_INSTALL_TRACE) || defined(WK_UPGRADE_TRACE)
    finishInstallTrace(msg);
#endif
    if (!silentInstall) MessageBox(w,msg,KIT_TITLE,MB_ICONEXCLAMATION|MB_OK);
    return FALSE;
}

#ifdef _WIN32
BOOL WkCheckSetupSystem(HWND w, BOOL quiet)
{
    DWORD version=GetVersion();
    if (WkSetupNtWizardSupported(version)) return TRUE;
#if defined(WK_SETUP) || defined(WK_INSTALL_TEST_WIN32)
    installExitCode=2;
#endif
    if (!quiet) {
        const char *message;
        if (version & 0x80000000UL)
            message="This Setup is for Windows NT. Run SETUP.EXE from the kit's 95 folder on Windows 95 "
                    "or from the kit's 98-me folder on Windows 98 and Me.";
        else
            message="This Setup is for Windows NT 3.1, 3.50, 3.51 and 4.0. "
                    "On later Windows NT systems use nt-x86\\SETUP.EXE"
#ifndef KIT_NO_AMD64
                    " or nt-x64\\SETUP.EXE"
#endif
                    ".";
        MessageBox(w,message,KIT_TITLE,MB_ICONEXCLAMATION|MB_OK);
    }
    return FALSE;
}
#endif

#ifdef _WIN32
/* The KMDF component on NT 3.x (kmdfnt3w.c): -1 as it is (keep a recorded
 * framework, take none), 0 remove, 1 keep or install. */
static int kmdfChoice=-1;

void WkSetKmdfChoice(int choice)
{
    kmdfChoice=choice;
}
#endif

#if defined(_WIN32) && defined(WK_SETUP)
static BOOL unavailable(HWND w,const char *message)
{
    installExitCode=2;
    return error(w,message);
}

/* A program to close, or a restart, and then the same run again. */
static BOOL busy(HWND w,const char *message)
{
    installExitCode=redistRun ? 5 : 2;
    return error(w,message);
}

/* What is running does not see what this run changed: a key that lives until
 * Windows ends says so to a later run (record 0220, section 4). */
static void noteRestart(void)
{
    HKEY key;
    DWORD made;
    LONG result;
    restartNoted=TRUE;
    result=RegCreateKeyExA(HKEY_LOCAL_MACHINE,restartKey,0,NULL,REG_OPTION_VOLATILE,
                           KEY_SET_VALUE,NULL,&key,&made);
    if (result==ERROR_SUCCESS) RegCloseKey(key);
    else WK_TRACE("note the restart","WINWDM-Restart",(unsigned long)result);
}
#endif

static BOOL paths(char *dir,char *driver,char *manifest)
{
    int n=GetWindowsDirectory(dir,PATH_CAP);
    if (!n || n>PATH_CAP-32) return FALSE;
    strcat(dir,"\\WINWDM");
    strcpy(driver,dir); strcat(driver,"\\" KERNEL_FILE);
    strcpy(manifest,dir); strcat(manifest,"\\KIT.ID");
    return TRUE;
}
static BOOL copy(const char *source,const char *target)
{
    FILE *in=fopen(source,"rb"), *out;
    char data[2048]; size_t count; BOOL ok=TRUE;
    if (!in) {
        WK_TRACE("copy open source",source,GetLastError());
        return FALSE;
    }
    out=fopen(target,"wb");
    if (!out) {
        WK_TRACE("copy open destination",target,GetLastError());
        fclose(in);
        return FALSE;
    }
    while ((count=fread(data,1,sizeof(data),in))>0) {
#ifdef WK_INSTALL_TRACE
        /* fread can return a partial buffer and still have a read error. */
        if (ferror(in)) {
            WK_TRACE("copy read",source,GetLastError());
            ok=FALSE;
            break;
        }
#endif
        if (fwrite(data,1,count,out)!=count) {
            WK_TRACE("copy write",target,GetLastError());
            ok=FALSE;
            break;
        }
    }
    if (ferror(in)) {
        if (ok) WK_TRACE("copy read",source,GetLastError());
        ok=FALSE;
    }
    fclose(in);
    if (fclose(out)) {
        if (ok) WK_TRACE("copy close",target,GetLastError());
        ok=FALSE;
    }
#ifdef _WIN32
    /* NT 3.5x reads a program's pages from the disk, not from the cache: one
     * started or loaded before the copy is written there runs with whatever
     * the sectors held (record 0201). A copy that cannot be written there
     * is a copy that failed. */
    if (ok) {
        HANDLE written=CreateFileA(target,GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                                   NULL,OPEN_EXISTING,0,NULL);
        ok=written!=INVALID_HANDLE_VALUE && flushHandle(written,target);
        if (written!=INVALID_HANDLE_VALUE && !CloseHandle(written)) ok=FALSE;
    }
#endif
    if (!ok) remove(target);
    return ok;
}
static BOOL owned(const char *manifest)
{
    FILE *f=fopen(manifest,"rb"); char buffer[sizeof(marker)];
    size_t n;
    if (!f) return FALSE;
    n=fread(buffer,1,sizeof(buffer),f); fclose(f);
    return n==sizeof(marker)-1 && !memcmp(buffer,marker,n);
}
/* BUT, when it is not NULL, is a file that does not count. */
static BOOL emptyFolder(const char *dir,const char *but)
{
    char pattern[PATH_CAP];
    struct find_t item;
    unsigned attr, result;
    if (_dos_getfileattr(dir,&attr) || !(attr & _A_SUBDIR)) return FALSE;
    wsprintf(pattern,"%s\\*.*",dir);
    result=_dos_findfirst(pattern,_A_RDONLY|_A_HIDDEN|_A_SYSTEM|_A_SUBDIR|_A_ARCH,&item);
    if (result) return result==18 || result==2;
    do {
        if (strcmp(item.name,".") && strcmp(item.name,"..") && (!but || stricmp(item.name,but))) {
            _dos_findclose(&item); return FALSE;
        }
        result=_dos_findnext(&item);
    } while (!result);
    _dos_findclose(&item);
    return result==18;
}
#ifdef _WIN32
static BOOL writeOptionMarker(const char *path,BOOL *created)
{
    DWORD written;
    BOOL ok;
    HANDLE file=CreateFileA(path,GENERIC_WRITE,0,NULL,CREATE_NEW,0,NULL);
    *created=file!=INVALID_HANDLE_VALUE;
    if (!*created) {
        WK_TRACE("open level marker",path,GetLastError());
        return FALSE;
    }
    ok=WriteFile(file,marker,sizeof(marker)-1,&written,NULL);
    if (!ok) WK_TRACE("write level marker",path,GetLastError());
    else if (written!=sizeof(marker)-1) {
        WK_TRACE("short level marker write",path,written);
        ok=FALSE;
    } else ok=flushHandle(file,path);      /* on the disk before the choice it owns */
    if (!CloseHandle(file)) {
        WK_TRACE("close level marker",path,GetLastError());
        return FALSE;
    }
    return ok;
}
#endif

#ifdef _WIN32
#define CNG_ID_CAP 76  /* ten decimal digits, colon, 64 hex digits and NUL */

static BOOL cngAbsent(const char *path)
{
    unsigned attributes, status=_dos_getfileattr(path,&attributes);
    return status==ERROR_FILE_NOT_FOUND || status==ERROR_PATH_NOT_FOUND;
}

static BOOL removeStage(const char *path)
{
    return cngAbsent(path) || !remove(path);
}

/* The drivers HOSTCTL puts in the system's folder from the kit's HOST folder,
 * each with the sizes and SHA-256 it has in releases 1.5 and 1.6, and in 1.7
 * to 1.10 where those releases changed it (installer/upgrade-*.json, held by
 * check_upgrade.py). An upgrade replaces such a file; any other is not known
 * to be the kit's (record 0177, 6.3). */
#ifndef WK_RELEASED_WDMHOST
#define WK_RELEASED_WDMHOST "573440:E3E0B49A9B5369B1F339ED768CF8268CA8CFD040B88466DE2303E045F329DFBB"
#define WK_RELEASED_STREAM "53248:9C0C264994E25638A1A91299FF883FB4E4FFA0434E4BB975B435C878108B74CB"
#endif
#ifndef WK_RELEASED_WDMHOST_17
#define WK_RELEASED_WDMHOST_17 "630784:99009C95711DA31175762FB32A6B9BCECD48786E3C66D5EEEC5CB68066C883FC"
#endif
#ifndef WK_RELEASED_WDMHOST_18
#define WK_RELEASED_WDMHOST_18 "630784:31691AB585005D7B13FF4D9DD00A8162FBA325D6CC3403D0C5AF2029B21086ED"
#endif
#ifndef WK_RELEASED_WDMHOST_19
#define WK_RELEASED_WDMHOST_19 "634880:ECC787E6D52176FF3557B3A48443BE97655D77757D49902528765AE7032AEF10"
#endif
#ifndef WK_RELEASED_WDMHOST_110
#define WK_RELEASED_WDMHOST_110 "647168:8B646A487D6785FDF78FA38CA578119906E981BABCFFDE726E6B546AE898C8D8"
#endif
#ifndef WK_RELEASED_RDCCNG
#define WK_RELEASED_RDCCNG "32768:3CB86EEF49E7276505425BA889332F8A8E7E8DEDF10E65BE1AB039C28553DD5B"
#endif
#ifndef WK_RELEASED_RDCCNG_17
#define WK_RELEASED_RDCCNG_17 "32768:DA872C0905DDBA8DD78E22C84F5DAA4E69209D24AB1E133125E2C210095891EB"
#endif
static const struct { const char *name, *stage, *released[5]; } systemFiles[]={
    {"WDMHOST.SYS","RDCWDMH.N16",{WK_RELEASED_WDMHOST,WK_RELEASED_WDMHOST_17,WK_RELEASED_WDMHOST_18,WK_RELEASED_WDMHOST_19,
                                 WK_RELEASED_WDMHOST_110}},
    {"STREAM.SYS","RDCSTRM.N16",{WK_RELEASED_STREAM,WK_RELEASED_STREAM,WK_RELEASED_STREAM,WK_RELEASED_STREAM,WK_RELEASED_STREAM}}
};
#define SYSTEM_FILES (sizeof(systemFiles)/sizeof(*systemFiles))

/* The second whole copy of WDMHOST.SYS that the service names while the file
 * of a host with Start 0 is replaced (record 0177, section 6.3). */
#define HOST_SERVICE "System\\CurrentControlSet\\Services\\WDMHOST"
static const char hostImage[]="\\SystemRoot\\System32\\drivers\\WDMHOST.SYS";
/* HOSTCTL writes the first name. NT does not find a boot driver by it: a
 * service with Start 0 that Windows starts through has this one (record 0190,
 * section 9), and the copy is named in the same form. */
static const char hostBoot[]="System32\\drivers\\WDMHOST.SYS";
static const char hostSide[]="System32\\drivers\\RDCWDMH.SYS";

/* Set when the service named the copy as this run began. Windows may have
 * started from it, and Last Known Good names it until the next start is taken
 * over: this run leaves the file, a later one deletes it. */
static BOOL hostSideKept;

/* The name of the kit's own that the text is, or NULL. */
static const char *hostKnown(const char *path)
{
    return !stricmp(path,hostImage) ? hostImage : !stricmp(path,hostBoot) ? hostBoot :
           !stricmp(path,hostSide) ? hostSide : NULL;
}

/* The same of the service; NULL too when it cannot be read. */
static const char *hostNamed(void)
{
    char path[PATH_CAP];
    HKEY key;
    DWORD bytes=sizeof(path), type;
    LONG status;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE,HOST_SERVICE,0,KEY_QUERY_VALUE,&key)!=ERROR_SUCCESS) return NULL;
    status=RegQueryValueExA(key,"ImagePath",NULL,&type,(BYTE *)path,&bytes);
    RegCloseKey(key);
    return status==ERROR_SUCCESS && (type==REG_SZ || type==REG_EXPAND_SZ) &&
           bytes && bytes<=sizeof(path) && path[bytes-1]==0 ? hostKnown(path) : NULL;
}

static BOOL nameHost(const char *image)
{
    HKEY key;
    BOOL ok;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE,HOST_SERVICE,0,KEY_QUERY_VALUE|KEY_SET_VALUE,&key)!=ERROR_SUCCESS) return FALSE;
    ok=RegSetValueExA(key,"ImagePath",0,REG_EXPAND_SZ,(const BYTE *)image,strlen(image)+1)==ERROR_SUCCESS &&
       RegFlushKey(key)==ERROR_SUCCESS;
    RegCloseKey(key);
    settleSystemHive();
    return ok;
}

/* Whether WinMM entries that HOSTCTL made by itself are recorded in the
 * host's key (its WinMMAuto), or may be when it cannot be read. */
static BOOL soundEntriesLeft(void)
{
    HKEY key;
    DWORD type, parts=0, size=sizeof(parts);
    LONG status=RegOpenKeyExA(HKEY_LOCAL_MACHINE,HOST_SERVICE,0,KEY_QUERY_VALUE,&key);
    if (status!=ERROR_SUCCESS) return status!=ERROR_FILE_NOT_FOUND;
    status=RegQueryValueExA(key,"WinMMAuto",NULL,&type,(BYTE *)&parts,&size);
    RegCloseKey(key);
    return status==ERROR_SUCCESS ? parts!=0 : status!=ERROR_FILE_NOT_FOUND;
}

static BOOL removeKitStages(const char *dir)
{
    char target[PATH_CAP], stage[PATH_CAP];
    int i;
    for (i=0;i<KIT_NAMED_COUNT;++i) {
        wsprintf(target,"%s\\%s",dir,files[i]);
        stagedPath(stage,target);
        if (!removeStage(stage)) return FALSE;
    }
    wsprintf(stage,"%s\\KIT.NEW",dir);
    if (!removeStage(stage)) return FALSE;
    wsprintf(stage,"%s\\KIT.N16",dir);
    return removeStage(stage);
}

/* 1 a whole one, 0 another content, -1 one that cannot be read. */
static int parseCngId(const char *path,char *id)
{
    FILE *f=fopen(path,"rb");
    size_t n;
    char *colon, *hex;
    BOOL bad;
    if (!f) return -1;
    n=fread(id,1,CNG_ID_CAP,f);
    bad=ferror(f);
    fclose(f);
    if (bad) return -1;
    if (n>=CNG_ID_CAP) return FALSE;
    id[n]=0;
    for (colon=id; *colon>='0' && *colon<='9'; ++colon) {}
    if (colon==id || *colon!=':' || n-(size_t)(colon-id)!=65 || strlen(colon+1)!=64)
        return FALSE;
    for (hex=colon+1; *hex; ++hex)
        if (!strchr("0123456789ABCDEF",*hex)) return FALSE;
    return TRUE;
}

static BOOL readCngId(const char *path,char *id)
{
    return parseCngId(path,id)==1;
}

/* Use the same decimal size and uppercase SHA-256 as Explorer Setup. */
static BOOL cngIdentity(HANDLE file,char *id)
{
    static const char hex[]="0123456789ABCDEF";
    WK_SHA256 sha;
    unsigned char data[1024], digest[32];
    DWORD n, total=0;
    unsigned i;
    WkSha256Start(&sha);
    for (;;) {
        if (!ReadFile(file,data,sizeof(data),&n,NULL)) return FALSE;
        if (!n) break;
        if (n>0xffffffffUL-total) return FALSE;
        total+=n;
        WkSha256Add(&sha,data,n);
    }
    WkSha256End(&sha,digest);
    id+=wsprintf(id,"%lu:",(unsigned long)total);
    for (i=0;i<sizeof(digest);++i) {
        *id++=hex[digest[i]>>4];
        *id++=hex[digest[i]&15];
    }
    *id=0;
    return TRUE;
}

/* Explorer Setup also uses FileDispositionInformation on the handle
 * whose contents it verified, so a replacement at the path is safe. */
static BOOL deleteCngHandle(HANDLE file)
{
    typedef LONG (WINAPI *SET_INFORMATION)(HANDLE,void *,void *,DWORD,DWORD);
    SET_INFORMATION setInformation=(SET_INFORMATION)GetProcAddress(
        GetModuleHandleA("NTDLL.DLL"),"NtSetInformationFile");
    DWORD status[2];
    BYTE disposition=1;
    return setInformation && setInformation(file,status,&disposition,1,13)==0;
}

/* The two staged names and RDCWDMH.SYS are in DRIVERS, which is not the kit's
 * folder: a file there is the kit's when it is one of a released kit or of
 * this one, and any other stays (record 0177, section 6.3). Setup brings each
 * there whole, so that a cut leaves no part of one that nothing knows.
 * systemBundled is this kit's own; "" when it is not known. */
static char systemBundled[SYSTEM_FILES][CNG_ID_CAP];
enum { COPY_NONE, COPY_OURS, COPY_OTHER, COPY_HELD };

static BOOL releasedIdentity(unsigned file,const char *id)
{
    unsigned i;
    for (i=0;i<sizeof(systemFiles[file].released)/sizeof(*systemFiles[file].released);++i)
        if (!strcmp(id,systemFiles[file].released[i])) return TRUE;
    return FALSE;
}

static BOOL systemFileKnown(unsigned file,const char *id)
{
    return !strcmp(id,systemBundled[file]) || releasedIdentity(file,id);
}

/* One that cannot be read is not known to be the kit's. With DROP one of the
 * kit's is deleted: COPY_NONE then, or COPY_HELD when it is in use. */
static int systemCopy(const char *path,unsigned file,BOOL drop)
{
    char id[CNG_ID_CAP];
    HANDLE f;
    int found=COPY_OTHER;
    if (cngAbsent(path)) return COPY_NONE;
    f=CreateFileA(path,drop ? GENERIC_READ|DELETE : GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    if (f==INVALID_HANDLE_VALUE) return COPY_OTHER;
    if (cngIdentity(f,id) && systemFileKnown(file,id))
        found=!drop ? COPY_OURS : deleteCngHandle(f) ? COPY_NONE : COPY_HELD;
    CloseHandle(f);
    return found;
}

/* Never the file the service names, or may name when it cannot be read. A
 * Windows that started from it holds it until its next start. */
static void removeHostSide(void)
{
    char side[PATH_CAP];
    const char *named;
    HKEY key;
    LONG status=RegOpenKeyExA(HKEY_LOCAL_MACHINE,HOST_SERVICE,0,KEY_QUERY_VALUE,&key);
    if (status==ERROR_SUCCESS) RegCloseKey(key);
    if (!systemDriverPath(side,"RDCWDMH.SYS") || systemCopy(side,0,FALSE)!=COPY_OURS) return;
    /* The disk may still name it when the flush of the name failed. */
    named=hostNamed();
    if (status==ERROR_FILE_NOT_FOUND || (!hostSideKept && named && named!=hostSide && nameHost(named)))
        systemCopy(side,0,TRUE);
}

/* What a run that was cut left in the system's folder. */
static BOOL removeSystemCopies(void)
{
    char stage[PATH_CAP];
    unsigned i;
    for (i=0;i<SYSTEM_FILES;++i)
        if (!systemDriverPath(stage,systemFiles[i].stage) || systemCopy(stage,i,TRUE)==COPY_HELD) return FALSE;
    removeHostSide();
    return TRUE;
}

static BOOL removeCng(const char *dir)
{
    char receipt[PATH_CAP], target[PATH_CAP], wanted[CNG_ID_CAP], actual[CNG_ID_CAP];
    HANDLE file;
    wsprintf(receipt,"%s\\RDCCNG.NEW",dir);
    if (!removeStage(receipt)) return FALSE;
    wsprintf(receipt,"%s\\RDCCNG.ID",dir);
    if (cngAbsent(receipt)) return TRUE;
    if (!systemDriverPath(target,"RDCCNG.SYS")) return FALSE;
    /* The receipt is written before the file: a torn one has none. */
    if (!readCngId(receipt,wanted)) return cngAbsent(target) && !remove(receipt);
    file=CreateFileA(target,GENERIC_READ|DELETE,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    if (file!=INVALID_HANDLE_VALUE) {
        BOOL ok=cngIdentity(file,actual);
        if (ok && !strcmp(actual,wanted)) ok=deleteCngHandle(file);
        if (!CloseHandle(file) || !ok) return FALSE;
    } else {
        DWORD status=GetLastError();
        if (status!=ERROR_FILE_NOT_FOUND && status!=ERROR_PATH_NOT_FOUND) return FALSE;
    }
    return !remove(receipt);
}
#endif

#if defined(_WIN32) && (defined(WK_DRIVER_SETUP) || defined(WK_SETUP))
static BOOL hostIdentity(const char *path,char *id)
{
    BOOL ok;
    HANDLE file=CreateFileA(path,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    if (file==INVALID_HANDLE_VALUE) return FALSE;
    ok=cngIdentity(file,id);
    return CloseHandle(file) && ok;
}

/* On the disk before the file it names. */
static BOOL writeHostReceipt(const char *receipt,const char *id)
{
    DWORD size=(DWORD)strlen(id), written;
    BOOL ok;
    HANDLE file=CreateFileA(receipt,GENERIC_WRITE,0,NULL,CREATE_NEW,0,NULL);
    if (file==INVALID_HANDLE_VALUE) return FALSE;
    ok=WriteFile(file,id,size,&written,NULL) && written==size && flushHandle(file,receipt);
    return CloseHandle(file) && ok;
}
#endif

#if defined(_WIN32) && defined(WK_DRIVER_SETUP)
/* Whose a file of the HOST folder is, its content says and not its name.
 * NAME.ID beside it has the size and SHA-256 of the one Setup placed. While
 * an upgrade replaces it, NAME.IDN has those of the new one, NAME.N16. Both
 * come under these names whole (placeHostSide), so that one that is not a
 * whole receipt, or not a file that a receipt has, is another program's. */
static void hostReceipt(char *receipt,const char *target,BOOL next)
{
    strcpy(receipt,target);
    strcpy(strrchr(receipt,'.')+1,next ? "IDN" : "ID");
}

/* 1 a whole receipt, 0 none or another file, -1 one that cannot be read. */
static int readHostReceipt(const char *target,BOOL next,char *id)
{
    char path[PATH_CAP];
    hostReceipt(path,target,next);
    return cngAbsent(path) ? 0 : parseCngId(path,id);
}

/* 1 when Setup placed this content under this name, -1 when that is not known. */
static int hostRecorded(const char *target,const char *id)
{
    char wanted[CNG_ID_CAP];
    int next, got, known=0;
    for (next=0;next<2;++next) {
        got=readHostReceipt(target,next,wanted);
        if (got>0 && !strcmp(wanted,id)) return 1;
        if (got<0) known=-1;
    }
    return known;
}

/* Uninstall. FALSE: in use, or the disk failed. *left: something is there
 * that Setup did not put there, and it stays. */
static BOOL removeHostFile(const char *target,BOOL *left)
{
    char path[PATH_CAP], id[CNG_ID_CAP];
    HANDLE file;
    int next;
    BOOL ok;
    stagedPath(path,target);
    for (next=0;next<2;++next) {
        const char *name=next ? target : path;
        file=CreateFileA(name,GENERIC_READ|DELETE,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
        if (file!=INVALID_HANDLE_VALUE) {
            ok=cngIdentity(file,id);
            if (ok) {
                switch (hostRecorded(target,id)) {
                case 1: ok=deleteCngHandle(file); break;
                case 0: *left=TRUE; break;
                default: ok=FALSE;
                }
            }
            if (!CloseHandle(file) || !ok) return FALSE;
        } else if (!cngAbsent(name)) return FALSE;
    }
    /* Last, so that a run after a cut still knows the file. */
    for (next=0;next<2;++next) {
        hostReceipt(path,target,next);
        if (cngAbsent(path)) continue;
        switch (readHostReceipt(target,next,id)) {
        case 1: if (remove(path)) return FALSE; break;
        case 0: *left=TRUE; break;
        default: return FALSE;
        }
    }
    return TRUE;
}
#endif

#if defined(_WIN32) && defined(WK_SETUP)
static BOOL cngMatches(const char *path,const char *wanted)
{
    char actual[CNG_ID_CAP];
    BOOL matches;
    HANDLE file=CreateFileA(path,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    if (file==INVALID_HANDLE_VALUE) return FALSE;
    matches=cngIdentity(file,actual) && !strcmp(actual,wanted);
    return CloseHandle(file) && matches;
}

static BOOL flushPath(const char *path,BOOL optional);

/* The receipt goes to the disk before the file it names. */
static BOOL writeCngReceipt(const char *receipt,const char *id)
{
    DWORD size=(DWORD)strlen(id), written;
    BOOL ok;
    HANDLE file=CreateFileA(receipt,GENERIC_WRITE,0,NULL,CREATE_NEW,0,NULL);
    if (file==INVALID_HANDLE_VALUE) return FALSE;
    ok=WriteFile(file,id,size,&written,NULL) && written==size;
    if (!CloseHandle(file)) ok=FALSE;
    return ok && flushPath(receipt,FALSE);
}

static BOOL moveStaged(char *stage,char *target,DWORD replace);
static BOOL moveStage(char *stage,char *target);

/* SOURCE's file, or without one the receipt ID, under a free name of the HOST
 * folder or of the system's. It is made as the kit folder's own HOSTCTL.N16,
 * whose place is free by now: a cut leaves no part of a file under NAME. */
static BOOL placeHostSide(char *stage,const char *source,const char *id,char *name)
{
    char made[CNG_ID_CAP];
    BOOL ok=source ? copy(source,stage) && flushPath(stage,FALSE) && hostIdentity(stage,made) && !strcmp(made,id) :
                     writeHostReceipt(stage,id);
    if (ok && moveStaged(stage,name,0)) return TRUE;
    WK_TRACE("upgrade could not make",name,GetLastError());
    removeStage(stage);
    return FALSE;
}

#ifdef WK_DRIVER_SETUP
/* Before an upgrade or repair changes anything: each name is free or Setup's
 * own. One that Setup placed and that is damaged since is put back. */
static BOOL hostFileOurs(const char *target,const char *source)
{
    char path[PATH_CAP], id[CNG_ID_CAP], wanted[CNG_ID_CAP];
    int next;
    if (!hostIdentity(source,wanted)) return FALSE;
    if (!cngAbsent(target)) {
        if (!hostIdentity(target,id)) return FALSE;
        hostReceipt(path,target,FALSE);
        if (strcmp(id,wanted) && hostRecorded(target,id)!=1 && !readCngId(path,id)) return FALSE;
    }
    for (next=0;next<2;++next) {
        hostReceipt(path,target,next);
        if (!cngAbsent(path) && readHostReceipt(target,next,id)!=1) return FALSE;
    }
    stagedPath(path,target);
    return cngAbsent(path) || (hostIdentity(path,id) && hostRecorded(target,id)==1);
}

/* The file and its receipt are the kit's already. */
static BOOL hostCurrent(const char *target,const char *source)
{
    char wanted[CNG_ID_CAP], id[CNG_ID_CAP];
    return hostIdentity(source,wanted) && hostIdentity(target,id) && !strcmp(id,wanted) &&
           readHostReceipt(target,FALSE,id)>0 && !strcmp(id,wanted);
}

/* The new content is written down before it is staged, and is the recorded
 * one alone once it is in place: after a cut each file is still known. The
 * names were looked at before the upgrade began (hostFileOurs). */
static BOOL refreshHostFile(const char *dir,const char *source,char *target)
{
    char id[CNG_ID_CAP], receiptId[CNG_ID_CAP], wanted[CNG_ID_CAP], receipt[PATH_CAP], next[PATH_CAP];
    char staged[PATH_CAP], stage[PATH_CAP];
    int pending;
    if (!hostIdentity(source,wanted)) return FALSE;
    hostReceipt(receipt,target,FALSE);
    hostReceipt(next,target,TRUE);
    stagedPath(staged,target);
    wsprintf(stage,"%s\\HOSTCTL.N16",dir);
    if (!removeStage(stage) || !hostFileOurs(target,source) || !removeStage(staged)) return FALSE;
    if (hostCurrent(target,source)) {
        WK_TRACE("upgrade left",target,0);
        return removeStage(next);
    }
    /* A cut after the file was replaced: its receipt becomes the first one
     * before anything else is written. */
    pending=readHostReceipt(target,TRUE,receiptId);
    if (pending<0) return FALSE;                /* it may be the only one that knows the file */
    if (pending && !cngAbsent(target) && !hostIdentity(target,id)) return FALSE;
    if (pending && !cngAbsent(target) && !strcmp(id,receiptId)) {
        if (!moveStage(next,receipt)) return FALSE;
        if (!strcmp(id,wanted)) return TRUE;
    }
    if (!removeStage(next) || !placeHostSide(stage,NULL,wanted,next) || !placeHostSide(stage,source,wanted,staged)) return FALSE;
    if (!moveStage(staged,target)) {
        removeStage(staged);
        return FALSE;
    }
    WK_TRACE("upgrade replaced",target,0);
    return moveStage(next,receipt);
}
#endif

static BOOL placeCng(const char *dir,char *source,char *leaf,BOOL kitOwned,BOOL *placed)
{
    char target[PATH_CAP], stage[PATH_CAP], receipt[PATH_CAP];
    char wanted[CNG_ID_CAP], actual[CNG_ID_CAP];
    unsigned attributes, status;
    BOOL newReceipt=FALSE, ok;
    HANDLE file;
    FILE *in;
    char data[1024];
    size_t n;
    DWORD written;

    if (!systemDriverPath(target,"CNG.SYS")) return FALSE;
    status=_dos_getfileattr(target,&attributes);
    if (!status) return TRUE; /* The system's own provider takes precedence. */
    if (status!=ERROR_FILE_NOT_FOUND && status!=ERROR_PATH_NOT_FOUND) return FALSE;
    if (!systemDriverPath(target,"RDCCNG.SYS")) return FALSE;
    strcpy(leaf+1,"RDCCNG.ID");
    if (!readCngId(source,wanted)) return FALSE;
    wsprintf(receipt,"%s\\RDCCNG.ID",dir);
    /* A run that was cut can leave its staged copy or a torn receipt. */
    wsprintf(stage,"%s\\RDCCNG.NEW",dir);
    if (!removeStage(stage)) return FALSE;
    if (kitOwned && !cngAbsent(target) && !readCngId(receipt,actual)) {
        /* A power cut lost the receipt and not the file: over an installed
         * kit a file with a released kit's bytes, or this one's, is the kit's. */
        BOOL current=cngMatches(target,wanted);
        const char *released=cngMatches(target,WK_RELEASED_RDCCNG_17) ? WK_RELEASED_RDCCNG_17 :
                                                                        WK_RELEASED_RDCCNG;
        if (!current && !cngMatches(target,released)) return FALSE;
        if (!removeStage(receipt) || !writeCngReceipt(receipt,current ? wanted : released))
            return FALSE;
    }
    if (!cngAbsent(receipt) && !readCngId(receipt,actual) && !removeCng(dir)) return FALSE;
    if (!cngAbsent(receipt)) {
        /* An earlier kit's file is taken back by its receipt, and this one
         * placed as the first; a changed one is not the kit's any more. */
        if (strcmp(actual,wanted)) {
            if ((!cngAbsent(target) && !cngMatches(target,actual)) || !removeCng(dir)) return FALSE;
            newReceipt=TRUE;
        }
    }
    if (!cngAbsent(receipt)) {
        if (!cngAbsent(target))
            return cngMatches(target,wanted);
    } else {
        if (!cngAbsent(target)) return FALSE;
        newReceipt=TRUE;
    }

    /* Publish only a verified, complete copy and never replace a file
     * that appeared while the copy was being written. */
    strcpy(leaf+1,"RDCCNG.SYS");
    in=fopen(source,"rb");
    if (!in) return FALSE;
    file=CreateFileA(stage,GENERIC_WRITE,0,NULL,CREATE_NEW,0,NULL);
    if (file==INVALID_HANDLE_VALUE) {
        fclose(in);
        return FALSE;
    }
    ok=TRUE;
    while ((n=fread(data,1,sizeof(data),in))!=0) {
        if (!WriteFile(file,data,(DWORD)n,&written,NULL) || written!=n) {
            ok=FALSE;
            break;
        }
    }
    ok=ok && !ferror(in);
    fclose(in);
    if (!CloseHandle(file)) ok=FALSE;
    if (!ok || !flushPath(stage,FALSE) || !cngMatches(stage,wanted)) {
        remove(stage);
        return FALSE;
    }
    if (newReceipt) {
        if (!cngAbsent(receipt)) {
            remove(stage);
            return FALSE;
        }
        ok=writeCngReceipt(receipt,wanted);
    }
    if (ok && MoveFileExA(stage,target,0)) {
        *placed=TRUE;
        return TRUE;
    }
    if (newReceipt) remove(receipt);
    remove(stage);
    return FALSE;
}
#endif

static BOOL driverChange(const char *driver,BOOL install)
{
#ifdef _WIN32
    BOOL ok=WkService(driver,install);
    settleSystemHive();
    return ok;
#else
    return WkEditVxd(driver,install);
#endif
}
#ifdef _WIN32
#define KIT_ARP_KEY "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit"
static const char arpKey[]=KIT_ARP_KEY;
static const char diagnosticsKey[]=KIT_ARP_KEY "\\Diagnostics";

static BOOL hasAddRemovePrograms(void)
{
    DWORD version=GetVersion();
    return !(version & 0x80000000UL) && (version & 0xffUL)>=4;
}

/* What the entry held before this run wrote it. A failed run deletes a key
 * it made, and gives a key that was there (an upgrade) its three values
 * back, leaving its other values and its Diagnostics subkey alone. */
static const char *const arpValues[3]={"UninstallString","DisplayName","Publisher"};
/* The same names for the wide calls: the NT registry keeps strings as
 * UTF-16, and the ANSI calls would convert them through the code page. NT 4.0
 * answers 998 (no access) for a name at an odd address, and Open Watcom puts
 * a wide constant at one or not by chance: each name is made on the stack,
 * in whole DWORDs (installer/check_wide.py looks for such constants). */
#define ARP_NAME_ROOM 8            /* "UninstallString" and its NUL */
static const WCHAR *arpNameW(DWORD *room,int i)
{
    WCHAR *to=(WCHAR *)room;
    const char *from=arpValues[i];
    while ((*to++=(BYTE)*from++)!=0) ;
    return (const WCHAR *)room;
}
static BOOL arpExisted;
static BOOL arpPriorHad[3];
static DWORD arpPriorType[3],arpPriorSize[3];   /* exact type and bytes */
static BYTE arpPrior[3][PATH_CAP*2];

static BOOL saveUninstaller(void)
{
    HKEY key;
    LONG result=ERROR_SUCCESS;
    DWORD name[ARP_NAME_ROOM];
    int i;

    for (i=0;i<3;++i) arpPriorHad[i]=FALSE;
    result=RegOpenKeyExA(HKEY_LOCAL_MACHINE,arpKey,0,KEY_QUERY_VALUE,&key);
    arpExisted=result==ERROR_SUCCESS;
    if (!arpExisted) return result==ERROR_FILE_NOT_FOUND;
    for (i=0;i<3;++i) {
        DWORD size=sizeof(arpPrior[i]);
        result=RegQueryValueExW(key,arpNameW(name,i),NULL,&arpPriorType[i],
                                arpPrior[i],&size);
        if (result==ERROR_FILE_NOT_FOUND) continue;
        if (result!=ERROR_SUCCESS) break;
        /* RegSetValueExW may extend a string that lacks its terminator, so
         * only a value it writes back byte for byte is taken: a nonempty
         * REG_SZ or REG_EXPAND_SZ (1, 2) of whole units ending in a NUL,
         * REG_MULTI_SZ (7) ending in two. */
        if (size && (arpPriorType[i]==1 || arpPriorType[i]==2 || arpPriorType[i]==7) &&
            (size%2 || arpPrior[i][size-1] || arpPrior[i][size-2] ||
             (arpPriorType[i]==7 && (size<4 || arpPrior[i][size-3] || arpPrior[i][size-4])))) {
            result=13L;                /* ERROR_INVALID_DATA */
            break;
        }
        arpPriorHad[i]=TRUE;
        arpPriorSize[i]=size;          /* a present empty value stays empty */
    }
    RegCloseKey(key);
    if (i<3) WK_TRACE("ARP RegQueryValueExW",arpValues[i],result);
    return i==3;
}

static BOOL registerUninstaller(const char *dir,BOOL *opened)
{
    HKEY key;
    LONG result;
    char command[PATH_CAP];
    static const char displayName[]=KIT_TITLE;
    static const char publisher[]="Retro Driver Consortium";

    /* A value that cannot be read back cannot be restored: write nothing. */
    if (!saveUninstaller()) return FALSE;
    result=RegCreateKeyA(HKEY_LOCAL_MACHINE,arpKey,&key);
    if (result!=ERROR_SUCCESS) {
        WK_TRACE("ARP RegCreateKeyA","WdmKit",result);
        return FALSE;
    }
    *opened=TRUE;
    wsprintf(command,"\"%s\\UNINST.EXE\"",dir);
    result=RegSetValueExA(key,"UninstallString",0,REG_SZ,
                          (const BYTE *)command,strlen(command)+1);
    if (result==ERROR_SUCCESS) {
        result=RegSetValueExA(key,"DisplayName",0,REG_SZ,
                              (const BYTE *)displayName,sizeof(displayName));
        if (result!=ERROR_SUCCESS) WK_TRACE("ARP RegSetValueExA","DisplayName",result);
        if (result==ERROR_SUCCESS) {
            result=RegSetValueExA(key,"Publisher",0,REG_SZ,
                                  (const BYTE *)publisher,sizeof(publisher));
            if (result!=ERROR_SUCCESS) WK_TRACE("ARP RegSetValueExA","Publisher",result);
        }
    } else WK_TRACE("ARP RegSetValueExA","UninstallString",result);
    RegCloseKey(key);
    return result==ERROR_SUCCESS;
}

static BOOL deleteUninstallerKey(void)
{
    BOOL kept;
    LONG result;
    if (!WkKeepSetupRecord(&kept)) return FALSE;
    if (kept) return TRUE;
    result=RegDeleteKeyA(HKEY_LOCAL_MACHINE,arpKey);
    return result==ERROR_SUCCESS || result==ERROR_FILE_NOT_FOUND;
}

static BOOL rollbackUninstaller(void)
{
    HKEY key;
    LONG result;
    BOOL restored=TRUE;
    DWORD name[ARP_NAME_ROOM];
    int i;

    if (!arpExisted) return deleteUninstallerKey();
    /* Setup never creates Diagnostics; an existing Trace value stays. */
    result=RegOpenKeyExA(HKEY_LOCAL_MACHINE,arpKey,0,KEY_SET_VALUE,&key);
    if (result!=ERROR_SUCCESS) return FALSE;
    for (i=0;i<3;++i) {
        if (arpPriorHad[i])
            result=RegSetValueExW(key,arpNameW(name,i),0,arpPriorType[i],
                                  arpPrior[i],arpPriorSize[i]);
        else {
            result=RegDeleteValueA(key,arpValues[i]);
            if (result==ERROR_FILE_NOT_FOUND) result=ERROR_SUCCESS;
        }
        if (result!=ERROR_SUCCESS) restored=FALSE;
    }
    RegCloseKey(key);
    return restored;
}

static BOOL unregisterUninstaller(void)
{
    LONG result=RegDeleteKeyA(HKEY_LOCAL_MACHINE,diagnosticsKey);
    if (result!=ERROR_SUCCESS && result!=ERROR_FILE_NOT_FOUND &&
        !regDeleteTree(HKEY_LOCAL_MACHINE,diagnosticsKey)) return FALSE;
    return deleteUninstallerKey();
}
#endif

#if defined(_WIN32) && defined(WK_SETUP)
/* Match DESKTOP's release version. KIT.ID retains its original ownership
 * format, including for the uninstaller of an older kit. */
#define VERSION_TEXT(value) #value
#define KIT_VERSION_TEXT(value) VERSION_TEXT(value)
/* KIT.VER holds the version and the product name, so a kit written under the
 * name before the rename is not taken for maintenance. */
static const char kitStamp[]=KIT_VERSION_TEXT(WK_KIT_VERSION) "\r\n" KIT_TITLE;
#undef KIT_VERSION_TEXT
#undef VERSION_TEXT

static const char *const previousStamps[]={"1.5\r\n" KIT_TITLE,"1.6\r\n" KIT_TITLE,
                                          "1.7\r\n" KIT_TITLE,"1.8\r\n" KIT_TITLE,"1.9\r\n" KIT_TITLE,
                                          "1.10\r\n" KIT_TITLE};

static BOOL stampMatches(const char *path,const char *stamp,size_t size)
{
    FILE *f=fopen(path,"rb");
    char version[sizeof(kitStamp)];
    size_t bytes;
    BOOL ok;
    if (!f) return FALSE;
    bytes=fread(version,1,sizeof(version),f);
    ok=!ferror(f) && bytes==size && !memcmp(version,stamp,size);
    return !fclose(f) && ok;
}

/* The kits this Setup upgrades: the same ones as KitEarlier in
 * installer/kit_version.nsh. */
static BOOL previousKit(const char *path)
{
    unsigned i;
    for (i=0;i<sizeof(previousStamps)/sizeof(*previousStamps);++i)
        if (stampMatches(path,previousStamps[i],strlen(previousStamps[i]))) return TRUE;
    return FALSE;
}

/* What KIT.NEW holds: on the disk before the first file of a first
 * installation, and there until everything is registered. By it Setup knows
 * its own installation that a power cut stopped (issue 0039). The KIT.NEW of
 * an earlier kit is empty and comes after the files, so it does not say so. */
static const char newMark[]="RDC WinWDM Setup has not finished this installation.\r\n";

/* PATH holds nothing but the start of TEXT, and zeros where the disk had not
 * been given the rest: what a cut leaves of a text that Setup writes. */
static BOOL tornText(const char *path,const char *text,size_t size)
{
    char data[80];
    size_t n, i=0;
    BOOL ok;
    FILE *f=fopen(path,"rb");
    if (!f) return FALSE;
    n=fread(data,1,sizeof(data),f);
    ok=!ferror(f) && n<=size;
    if (fclose(f) || !ok) return FALSE;
    while (i<n && data[i]==text[i]) ++i;
    while (i<n && !data[i]) ++i;
    return i==n;
}

static BOOL newMarkWhole(const char *dir)
{
    char path[PATH_CAP], data[sizeof(newMark)];
    size_t n;
    BOOL ok;
    FILE *f;
    wsprintf(path,"%s\\KIT.NEW",dir);
    f=fopen(path,"rb");
    if (!f) return FALSE;
    n=fread(data,1,sizeof(data),f);
    ok=!ferror(f) && n==sizeof(newMark)-1 && !memcmp(data,newMark,n);
    return !fclose(f) && ok;
}

/* The folder is a first installation of Setup's own that has no KIT.ID yet.
 * A mark that is not whole was cut before any file: it is there alone. */
static BOOL unfinishedInstall(const char *dir)
{
    char path[PATH_CAP];
    if (newMarkWhole(dir)) return TRUE;
    wsprintf(path,"%s\\KIT.NEW",dir);
    return tornText(path,newMark,sizeof(newMark)-1) && emptyFolder(dir,"KIT.NEW");
}

static BOOL markUnfinished(const char *dir)
{
    char path[PATH_CAP];
    FILE *f;
    BOOL ok;
    wsprintf(path,"%s\\KIT.NEW",dir);
    /* Whole to a reader is not yet on the disk. */
    if (newMarkWhole(dir)) return flushPath(path,FALSE);
    f=fopen(path,"wb");
    if (!f) return FALSE;
    ok=fwrite(newMark,1,sizeof(newMark)-1,f)==sizeof(newMark)-1;
    if (fclose(f)) ok=FALSE;
    return ok && flushPath(path,FALSE);
}

/* The files of that installation, which may be cut short. Its mark stays, and
 * so does a file under any other name. */
static BOOL clearUnfinished(const char *dir)
{
    char path[PATH_CAP];
    int i;
    for (i=0;i<KIT_FILE_COUNT;++i) {
        wsprintf(path,"%s\\%s",dir,files[i]);
        if (!removeStage(path)) return FALSE;
#ifdef FIRST_HOST_FILE
        if (i>=FIRST_HOST_FILE) {
            char receipt[PATH_CAP];
            hostReceipt(receipt,path,FALSE);
            if (!removeStage(receipt)) return FALSE;
        }
#endif
    }
#ifdef FIRST_HOST_FILE
    hostFolder(dir,FALSE);
#endif
    wsprintf(path,"%s\\KIT.VER",dir);
    if (!removeStage(path)) return FALSE;
    wsprintf(path,"%s\\KIT.ID",dir);
    return removeStage(path);
}

typedef enum {
    WK_KIT_ABSENT, WK_KIT_CURRENT, WK_KIT_UPGRADE,
    WK_KIT_UNSUPPORTED, WK_KIT_DESKTOP
} WK_KIT_STATE;
static WK_KIT_STATE installedKit(void)
{
    char dir[PATH_CAP], path[PATH_CAP], manifest[PATH_CAP];
    char version[sizeof(kitStamp)];
    FILE *f;
    size_t bytes;
    unsigned attributes, i;
    BOOL prefix;
    if (!paths(dir,path,manifest)) return WK_KIT_ABSENT;
    if (!owned(manifest)) {
        /* KIT.ID itself may have been cut. */
        if (!cngAbsent(manifest))
            return newMarkWhole(dir) && tornText(manifest,marker,sizeof(marker)-1) ? WK_KIT_ABSENT : WK_KIT_UNSUPPORTED;
        wsprintf(path,"%s\\DESKTOP.VER",dir);
        if (WkSetupIsNt4(GetVersion()) && !_dos_getfileattr(path,&attributes) &&
            !(attributes & _A_SUBDIR)) return WK_KIT_DESKTOP;
        return WK_KIT_ABSENT;
    }
    wsprintf(path,"%s\\KIT.VER",dir);
    f=fopen(path,"rb");
    if (f) {
        bytes=fread(version,1,sizeof(version),f);
        prefix=!ferror(f);
        if (fclose(f) || !prefix) return WK_KIT_UNSUPPORTED;
        prefix=bytes<=sizeof(kitStamp)-1 && !memcmp(version,kitStamp,bytes);
        if (prefix && bytes==sizeof(kitStamp)-1) return WK_KIT_CURRENT;
        if (previousKit(path)) return WK_KIT_UPGRADE;
        /* An earlier Setup's own upgrade may have been cut the same way. */
        for (i=0;!prefix && i<sizeof(previousStamps)/sizeof(*previousStamps);++i)
            prefix=bytes<strlen(previousStamps[i]) && !memcmp(version,previousStamps[i],bytes);
        if (!prefix) prefix=newMarkWhole(dir) && tornText(path,kitStamp,sizeof(kitStamp)-1);
    } else prefix=cngAbsent(path);
    /* A first installation of this kit, cut before its version was whole. */
    wsprintf(path,"%s\\KIT.NEW",dir);
    if (prefix && !_dos_getfileattr(path,&attributes) && !(attributes & _A_SUBDIR))
        return WK_KIT_CURRENT;
    wsprintf(path,"%s\\KIT.N16",dir);
    if (prefix && !_dos_getfileattr(path,&attributes) && !(attributes & _A_SUBDIR))
        return WK_KIT_UPGRADE;
    return WK_KIT_UNSUPPORTED;
}

BOOL WkUnsupportedKit(void)
{
    WK_KIT_STATE state=installedKit();
    return state==WK_KIT_UNSUPPORTED || state==WK_KIT_DESKTOP;
}

/* What the first page says over an installed kit; FALSE for a first
 * installation. Each text needs WK_NOTICE_CAP bytes. */
BOOL WkInstalledNotice(char *line,char *detail)
{
    char dir[PATH_CAP], path[PATH_CAP], manifest[PATH_CAP], version[16], old[16];
    const char *installed=NULL;
    unsigned i, n;
    WK_KIT_STATE state=installedKit();
    if (state!=WK_KIT_CURRENT && state!=WK_KIT_UPGRADE) return FALSE;
    if (!paths(dir,path,manifest)) return FALSE;
    for (n=0;n<sizeof(version)-1 && kitStamp[n]!='\r';++n) version[n]=kitStamp[n];
    version[n]=0;
    if (state==WK_KIT_CURRENT) {
        wsprintf(line,"RDC WinWDM %s is already installed.",version);
        strcpy(detail,"Setup can change its settings or repair it.");
        return TRUE;
    }
    wsprintf(path,"%s\\KIT.VER",dir);
    for (i=0;i<sizeof(previousStamps)/sizeof(*previousStamps);++i)
        if (stampMatches(path,previousStamps[i],strlen(previousStamps[i]))) installed=previousStamps[i];
    /* An upgrade cut while it wrote the version no longer says from which. */
    if (installed) {
        for (n=0;n<sizeof(old)-1 && installed[n]!='\r';++n) old[n]=installed[n];
        old[n]=0;
        wsprintf(line,"RDC WinWDM %s is installed.",old);
        wsprintf(detail,"Setup upgrades it to %s and keeps its settings.",version);
    } else {
        wsprintf(line,"The upgrade to RDC WinWDM %s is not finished.",version);
        strcpy(detail,"Setup finishes it and keeps the settings.");
    }
    return TRUE;
}

BOOL WkInstalledComponents(void)
{
    WK_KIT_STATE state=installedKit();
    return state==WK_KIT_CURRENT || state==WK_KIT_UPGRADE;
}

static BOOL refuseKit(HWND w,WK_KIT_STATE state,BOOL quiet)
{
    silentInstall=quiet;
    if (state==WK_KIT_DESKTOP) {
#ifdef WK_INSTALL_TRACE
        if (!tracePath[0]) startInstallTrace();
#elif defined(WK_UPGRADE_TRACE)
        startUpgradeTrace();
#endif
        return unavailable(w,"RDC WinWDM was installed with nt3-4\\nt4\\SETUP.EXE. "
                              "Run that program to upgrade it. Nothing was changed.");
    }
    return unavailable(w,"Setup could not identify this as a supported installation of RDC WinWDM. Use its original uninstaller before running Setup again.");
}

BOOL WkRefuseUnsupportedKit(HWND w,BOOL quiet)
{
    WK_KIT_STATE state=installedKit();
    if (state!=WK_KIT_UNSUPPORTED && state!=WK_KIT_DESKTOP) return FALSE;
    refuseKit(w,state,quiet);
    return TRUE;
}

static BOOL sameImage(const char *installed,const char *bundled)
{
    char left[512], right[512];
    FILE *a=fopen(installed,"rb"), *b;
    size_t n;
    BOOL same=FALSE, nonempty=FALSE;
    if (!a) return FALSE;
    b=fopen(bundled,"rb");
    if (b) {
        do {
            n=fread(left,1,sizeof(left),a);
            if (n) nonempty=TRUE;
            same=n==fread(right,1,sizeof(right),b) && !memcmp(left,right,n) &&
                 !ferror(a) && !ferror(b);
        } while (same && n==sizeof(left));
        same=same && nonempty;
        fclose(b);
    }
    fclose(a);
    return same;
}

/* WINWDM.SYS of 1.5 to 1.9: its size, and two bytes that hold the level. */
#ifndef WK_RELEASED_SIZE
#define WK_RELEASED_SIZE 28672UL
#define WK_RELEASED_LEVEL1 4097UL
#define WK_RELEASED_LEVEL2 4108UL
#endif
static unsigned releasedLevel(const char *path)
{
    static const struct { unsigned level; unsigned char first, second; } bytes[]={
        {0x100,144,0},{0x105,148,4},{0x110,152,8},{0x120,156,12}
    };
    unsigned char part[512], first=0, second=0;
    DWORD size=0;
    size_t n;
    unsigned i;
    BOOL ok;
    FILE *f=fopen(path,"rb");
    if (!f) return 0;
    do {
        n=fread(part,1,sizeof(part),f);
        if (WK_RELEASED_LEVEL1-size<n) first=part[WK_RELEASED_LEVEL1-size];
        if (WK_RELEASED_LEVEL2-size<n) second=part[WK_RELEASED_LEVEL2-size];
        size+=(DWORD)n;
    } while (n==sizeof(part) && size<=WK_RELEASED_SIZE);
    ok=!ferror(f) && size==WK_RELEASED_SIZE;
    fclose(f);
    for (i=0;ok && i<sizeof(bytes)/sizeof(*bytes);++i)
        if (bytes[i].first==first && bytes[i].second==second) return bytes[i].level;
    return 0;
}

static BOOL readable(const char *path)
{
    FILE *f=fopen(path,"rb");
    return f && !fclose(f);
}

/* An installed system file that is the one a release placed. */
static BOOL releasedSystemFile(unsigned file)
{
    char path[PATH_CAP], id[CNG_ID_CAP];
    HANDLE f;
    BOOL ok;
    if (!systemDriverPath(path,systemFiles[file].name)) return FALSE;
    f=CreateFileA(path,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_EXISTING,0,NULL);
    if (f==INVALID_HANDLE_VALUE) return FALSE;
    ok=cngIdentity(f,id) && releasedIdentity(file,id);
    return CloseHandle(f) && ok;
}

/* The file is gone and is the kit's to put back: its whole staged copy is still
 * there from a cut move, or it is the host the service still names. */
static BOOL lostSystemFile(unsigned file)
{
    char path[PATH_CAP];
    if (!systemDriverPath(path,systemFiles[file].name) || !cngAbsent(path) ||
        !systemDriverPath(path,systemFiles[file].stage)) return FALSE;
    if (systemCopy(path,file,FALSE)==COPY_OURS) return TRUE;
    return !file && hostNamed();
}

/* An installed host must match the host shipped alongside this wizard. */
static BOOL bundledHost(const char *source,const char *leaf)
{
    static const char relative[]="host\\WDMHOST.SYS";
    char system[PATH_CAP], bundled[PATH_CAP];
    unsigned attributes, status;
    if (!systemDriverPath(system,"WDMHOST.SYS")) return FALSE;
    status=_dos_getfileattr(system,&attributes);
    if (status) {
        HKEY key;
        LONG result;
        if (status!=ERROR_FILE_NOT_FOUND && status!=ERROR_PATH_NOT_FOUND) return FALSE;
        result=RegOpenKeyExA(HKEY_LOCAL_MACHINE,"System\\CurrentControlSet\\Services\\WDMHOST",
                             0,KEY_QUERY_VALUE,&key);
        if (result==ERROR_SUCCESS) RegCloseKey(key);
        return result==ERROR_FILE_NOT_FOUND;
    }
    if (leaf-source+1+sizeof(relative)>PATH_CAP) return FALSE;
    memcpy(bundled,source,leaf-source+1);
    strcpy(bundled+(leaf-source)+1,relative);
    return sameImage(system,bundled);
}


static BOOL serviceMissing(void)
{
    HKEY key;
    LONG status=RegOpenKeyExA(HKEY_LOCAL_MACHINE,"System\\CurrentControlSet\\Services\\WdmKit",
                              0,KEY_QUERY_VALUE,&key);
    if (status==ERROR_SUCCESS) RegCloseKey(key);
    return status==ERROR_FILE_NOT_FOUND;
}

/* An ownership marker that a cut left in part goes: it is on the disk before
 * the choice it is for is saved, so a choice that is there is not Setup's. */
static BOOL dropTornMarker(const char *dir,const char *name)
{
    char path[PATH_CAP];
    wsprintf(path,"%s\\%s",dir,name);
    if (cngAbsent(path) || owned(path) || !tornText(path,marker,sizeof(marker)-1)) return TRUE;
    return !remove(path);
}

/* KIT.NEW is there from before the first file until everything is registered. */
static BOOL finishRegistration(HWND w,const char *dir,const char *driver)
{
    char pending[PATH_CAP], version[PATH_CAP];
    BOOL missing=serviceMissing(), entryOpened=FALSE;
    wsprintf(version,"%s\\KIT.VER",dir);
    if (!stampMatches(version,kitStamp,sizeof(kitStamp)-1)) {
        BOOL ok;
        FILE *f=fopen(version,"wb");
        if (!f) return FALSE;
        ok=fwrite(kitStamp,1,sizeof(kitStamp)-1,f)==sizeof(kitStamp)-1;
        if (fclose(f) || !ok || !flushPath(version,FALSE)) return FALSE;
    }
    wsprintf(pending,"%s\\KIT.NEW",dir);
    if (!missing && cngAbsent(pending)) return TRUE;
    if (missing && !driverChange(driver,TRUE)) return FALSE;
    /* The group may be there in part. */
    WkGroup(w,dir,FALSE);
    if (!WkGroup(w,dir,TRUE)) return FALSE;
    if (hasAddRemovePrograms() && !registerUninstaller(dir,&entryOpened)) return FALSE;
    return removeStage(pending);
}

static BOOL upgradeServiceMatches(const char *driver)
{
    HKEY key;
    char path[PATH_CAP];
    DWORD bytes=sizeof(path), type;
    LONG status=RegOpenKeyExA(HKEY_LOCAL_MACHINE,"System\\CurrentControlSet\\Services\\WdmKit",
                              0,KEY_QUERY_VALUE,&key);
    if (status!=ERROR_SUCCESS) return FALSE;
    status=RegQueryValueExA(key,"ImagePath",NULL,&type,(BYTE *)path,&bytes);
    RegCloseKey(key);
    return status==ERROR_SUCCESS && (type==REG_SZ || type==REG_EXPAND_SZ) &&
           bytes && bytes<=sizeof(path) && path[bytes-1]==0 &&
           (!stricmp(path,"\\SystemRoot\\WINWDM\\WINWDM.SYS") ||
            !stricmp(path,driver));
}

static BOOL renameQueueClear(HKEY key,const char *value,const char *prefix)
{
    char pending[4096], path[PATH_CAP];
    const char *entry, *end;
    DWORD bytes=sizeof(pending), type;
    unsigned i;
    LONG status=RegQueryValueExA(key,value,NULL,&type,(BYTE *)pending,&bytes);
    if (status==ERROR_FILE_NOT_FOUND) return TRUE;
    if (status!=ERROR_SUCCESS || type!=REG_MULTI_SZ || bytes>sizeof(pending)) return FALSE;
    end=pending+bytes;
    /* Delete entries have an empty destination, so scan through the whole value. */
    for (entry=pending;entry<end;) {
        const char *name=entry;
        const char *nul=memchr(entry,0,end-entry);
        if (!nul) return FALSE;
        entry=nul+1;
        if (*name=='!') ++name;
        if (!strncmp(name,"\\??\\",4)) name+=4;
        if (!strnicmp(name,prefix,strlen(prefix))) return FALSE;
        if (!systemDriverPath(path,"RDCCNG.SYS") || !stricmp(name,path)) return FALSE;
        for (i=0;i<sizeof(systemFiles)/sizeof(*systemFiles);++i)
            if (!systemDriverPath(path,systemFiles[i].name) || !stricmp(name,path)) return FALSE;
    }
    return TRUE;
}

static BOOL upgradeRenameClear(const char *dir)
{
    HKEY key;
    char prefix[PATH_CAP];
    BOOL clear;
    LONG status=RegOpenKeyExA(HKEY_LOCAL_MACHINE,
        "System\\CurrentControlSet\\Control\\Session Manager",0,KEY_QUERY_VALUE,&key);
    if (status==ERROR_FILE_NOT_FOUND) return TRUE;
    if (status!=ERROR_SUCCESS) return FALSE;
    wsprintf(prefix,"%s\\",dir);
    clear=renameQueueClear(key,"PendingFileRenameOperations",prefix) &&
          renameQueueClear(key,"PendingFileRenameOperations2",prefix);
    RegCloseKey(key);
    return clear;
}

static BOOL upgradeProgramsClosed(const char *dir,char *path)
{
    static const char *const programs[]={"INFO.EXE","HOSTCTL.EXE","INFCONV.EXE",
                                         "INFCONVC.EXE","host\\HOSTCTL.EXE"};
    unsigned i;
    for (i=0;i<sizeof(programs)/sizeof(*programs);++i) {
        HANDLE file;
        wsprintf(path,"%s\\%s",dir,programs[i]);
        if (cngAbsent(path)) continue;
        file=CreateFileA(path,GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_EXISTING,0,NULL);
        if (file==INVALID_HANDLE_VALUE) {
            WK_TRACE("upgrade program in use",path,GetLastError());
            return FALSE;
        }
        if (!CloseHandle(file)) return FALSE;
    }
    return TRUE;
}

static BOOL flushPath(const char *path,BOOL optional)
{
    HANDLE file=CreateFileA(path,GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                            NULL,OPEN_EXISTING,0,NULL);
    BOOL ok;
    if (file==INVALID_HANDLE_VALUE) {
        if (!optional) WK_TRACE("upgrade open for flush",path,GetLastError());
        return optional;
    }
    ok=flushHandle(file,path);
    return CloseHandle(file) && ok;
}

/* REPLACE: 0, or MOVEFILE_REPLACE_EXISTING. */
static BOOL moveStaged(char *stage,char *target,DWORD replace)
{
    DWORD status;
    char volume[]="\\\\.\\C:";
    if (MoveFileExA(stage,target,replace|MOVEFILE_WRITE_THROUGH))
        return TRUE;
    status=GetLastError();
    WK_TRACE("upgrade move with write-through",target,status);
    if (status!=ERROR_INVALID_PARAMETER && status!=ERROR_NOT_SUPPORTED &&
        status!=ERROR_CALL_NOT_IMPLEMENTED)
        return FALSE;
    if (!MoveFileExA(stage,target,replace)) {
        WK_TRACE("upgrade move",target,GetLastError());
        return FALSE;
    }
    /* The new file is in place and its bytes were flushed before the move.
     * A flush that fails now is no reason to call the move failed. */
    flushPath(target,TRUE);
    volume[4]=target[0];
    if (target[1]==':') flushPath(volume,TRUE);
    return TRUE;
}

static BOOL moveStage(char *stage,char *target)
{
    return moveStaged(stage,target,MOVEFILE_REPLACE_EXISTING);
}

static BOOL refreshStagedFile(const char *source,char *target,char *stage,BOOL *changed)
{
    if (sameImage(target,source)) {
        if (removeStage(stage)) {
            WK_TRACE("upgrade left",target,0);
            return TRUE;
        }
        WK_TRACE("upgrade remove stale stage",stage,GetLastError());
        return FALSE;
    }
    if ((!sameImage(stage,source) && (!removeStage(stage) || !copy(source,stage))) ||
        !flushPath(stage,FALSE) || !sameImage(stage,source) || !moveStage(stage,target)) {
        WK_TRACE("upgrade replacement failed",target,GetLastError());
        removeStage(stage);
        return FALSE;
    }
    WK_TRACE("upgrade replaced",target,0);
    if (changed) *changed=TRUE;
    return TRUE;
}

/* The same for one of systemFiles: its stage is made whole in the kit's folder
 * and gets its name in the system's then. A file that a cut move lost goes
 * back from the stage first, also one of another release, so that the disk is
 * never without it. Nothing is written under the stage's own name, and after a
 * failure the whole stage stays for the next run. */
static BOOL refreshSystemFile(const char *dir,unsigned file,const char *source,char *target,char *stage,BOOL *changed)
{
    char made[PATH_CAP];
    if (cngAbsent(target) && systemCopy(stage,file,FALSE)==COPY_OURS) {
        if (!flushPath(stage,FALSE) || !moveStage(stage,target)) return FALSE;
        *changed=TRUE;
    }
    if (sameImage(target,source)) return systemCopy(stage,file,TRUE)!=COPY_HELD;
    wsprintf(made,"%s\\HOSTCTL.N16",dir);
    if (!sameImage(stage,source) && (systemCopy(stage,file,TRUE)!=COPY_NONE ||
        !placeHostSide(made,source,systemBundled[file],stage))) return FALSE;
    if (!flushPath(stage,FALSE) || !sameImage(stage,source) || !moveStage(stage,target)) {
        WK_TRACE("upgrade replacement failed",target,GetLastError());
        return FALSE;
    }
    WK_TRACE("upgrade replaced",target,0);
    *changed=TRUE;
    return TRUE;
}

static BOOL refreshKitFile(const char *source,char *target,BOOL *changed)
{
    char stage[PATH_CAP];
    stagedPath(stage,target);
    return refreshStagedFile(source,target,stage,changed);
}

/* FALSE when a read failed, which proves nothing. named is the kit's name the
 * service has, NULL for none or another's; first is its Start 0. */
static BOOL hostState(BOOL *first,const char **named)
{
    char path[PATH_CAP];
    HKEY key;
    DWORD start=1, bytes=sizeof(start), type;
    LONG status=RegOpenKeyExA(HKEY_LOCAL_MACHINE,HOST_SERVICE,0,KEY_QUERY_VALUE,&key);
    *first=FALSE;
    *named=NULL;
    if (status==ERROR_FILE_NOT_FOUND) return TRUE;
    if (status!=ERROR_SUCCESS) return FALSE;
    status=RegQueryValueExA(key,"Start",NULL,&type,(BYTE *)&start,&bytes);
    *first=status==ERROR_SUCCESS && type==REG_DWORD && start==0;
    if (status==ERROR_SUCCESS || status==ERROR_FILE_NOT_FOUND || status==ERROR_MORE_DATA) {
        bytes=sizeof(path);
        status=RegQueryValueExA(key,"ImagePath",NULL,&type,(BYTE *)path,&bytes);
        if (status==ERROR_SUCCESS && (type==REG_SZ || type==REG_EXPAND_SZ) &&
            bytes && bytes<=sizeof(path) && path[bytes-1]==0)
            *named=hostKnown(path);
    }
    RegCloseKey(key);
    return status==ERROR_SUCCESS || status==ERROR_FILE_NOT_FOUND || status==ERROR_MORE_DATA;
}

/* Before a host with Start 0 is replaced, and after it: at every cut the
 * service names a whole file that is on the disk. */
static BOOL hostSideOn(const char *dir,const char *source,const char *target,BOOL *same)
{
    char side[PATH_CAP], made[PATH_CAP], volume[]="\\\\.\\C:";
    const char *named;
    BOOL first;
    *same=hostSideKept=FALSE;
    if (!hostState(&first,&named)) return FALSE;
    hostSideKept=named==hostSide;
    /* By HOSTCTL's name Windows did not start through it. */
    if (!first || !named || named==hostImage) return TRUE;
    /* This one comparison decides, so that a later read that fails moves
     * nothing without the copy. */
    if (sameImage(target,source)) return *same=TRUE;
    /* Named by a run that was cut, it may be the file Windows started from,
     * and is whole. The name is written again: its flush may have failed. */
    if (named==hostSide) return nameHost(hostSide);
    wsprintf(made,"%s\\HOSTCTL.N16",dir);
    if (!systemDriverPath(side,"RDCWDMH.SYS") || (!cngAbsent(side) && !nameHost(hostBoot)) ||
        systemCopy(side,0,TRUE)!=COPY_NONE || !placeHostSide(made,source,systemBundled[0],side)) return FALSE;
    volume[4]=side[0];
    return flushPath(volume,FALSE) && nameHost(hostSide);
}

static BOOL hostSideOff(const char *source,const char *target)
{
    char side[PATH_CAP], volume[]="\\\\.\\C:";
    const char *named;
    BOOL first;
    if (!systemDriverPath(side,"RDCWDMH.SYS") || !hostState(&first,&named)) return FALSE;
    /* With the kit's copy there the name is written again before the copy
     * goes: its flush may have failed in an earlier run. */
    if (named==hostSide || (named && systemCopy(side,0,FALSE)==COPY_OURS)) {
        volume[4]=target[0];
        /* Its bytes were flushed under the staged name before the move. The
         * file itself may be running, which NT 3.1 does not open for writing. */
        if (!sameImage(target,source) || !flushPath(volume,FALSE) ||
            !nameHost(named==hostSide ? hostBoot : named)) return FALSE;
        if (!hostSideKept) systemCopy(side,0,TRUE);
    }
    return TRUE;
}

/* With the mutex of whoever changes how the service starts (record 0190,
 * section 5), from the look at Start to the end of the move. */
static BOOL refreshHost(const char *dir,const char *source,char *target,char *stage,BOOL *changed)
{
    BOOL ok=FALSE, same;
    HANDLE lock=CreateMutexA(NULL,FALSE,"RDC-WDMHOST-Start");
    DWORD wait=lock ? WaitForSingleObject(lock,60000) : WAIT_FAILED;
    if (wait==WAIT_OBJECT_0 || wait==WAIT_ABANDONED) {
        ok=hostSideOn(dir,source,target,&same) &&
           (same ? systemCopy(stage,0,TRUE)!=COPY_HELD : refreshSystemFile(dir,0,source,target,stage,changed)) &&
           hostSideOff(source,target);
        ReleaseMutex(lock);
    }
    if (lock) CloseHandle(lock);
    return ok;
}

static BOOL fileClusters(const char *path,DWORD cluster,DWORD *count)
{
    FILE *f=fopen(path,"rb");
    long bytes;
    if (!f) {
        *count=0;
        return cngAbsent(path);
    }
    bytes=fseek(f,0,SEEK_END) ? -1 : ftell(f);
    if (fclose(f) || bytes<0) return FALSE;
    *count=(DWORD)bytes/cluster+((DWORD)bytes%cluster!=0);
    return TRUE;
}

static BOOL stageSpace(const char *target,const char *source,const char *stage,DWORD cluster,DWORD *free)
{
    DWORD old, staged, needed;
    if (!fileClusters(stage,cluster,&staged)) return FALSE;
    if (source && sameImage(target,source)) {
        *free+=staged;
        return TRUE;
    }
    if (source) {
        if (!fileClusters(source,cluster,&needed) || !needed) return FALSE;
    } else needed=(sizeof(kitStamp)-2)/cluster+1;
    if (!fileClusters(target,cluster,&old)) return FALSE;

    /* Only one payload is staged at a time. A replaced file returns its clusters. */
    if (source ? !sameImage(stage,source) : !stampMatches(stage,kitStamp,sizeof(kitStamp)-1)) {
        *free+=staged;
        if (*free<needed) return FALSE;
        *free-=needed;
    }
    *free+=old;
    return TRUE;
}

static BOOL upgradeSpace(const char *target,const char *source,DWORD cluster,DWORD *free)
{
    char stage[PATH_CAP];
    stagedPath(stage,target);
    return stageSpace(target,source,stage,cluster,free);
}

/* Before anything is changed: a name Setup needs in the system's folder is
 * free or has a file of the kit's. */
static BOOL systemNameUsable(const char *path,unsigned file)
{
    if (systemCopy(path,file,FALSE)<=COPY_OURS) return TRUE;
    WK_TRACE("upgrade found another program's file",path,0);
    return FALSE;
}

/* The second copy of a host with Start 0 is there until the first is
 * replaced; used gets its clusters. One the service names, left by a run that
 * was cut, is used as it is; an older one goes first. */
static BOOL hostSideSpace(const char *source,const char *target,DWORD cluster,DWORD *free,DWORD *used)
{
    char side[PATH_CAP];
    const char *named;
    DWORD old;
    BOOL first;
    *used=0;
    if (!hostState(&first,&named)) return FALSE;
    if (!first || named!=hostBoot || sameImage(target,source)) return TRUE;
    if (!systemDriverPath(side,"RDCWDMH.SYS") || !systemNameUsable(side,0) || !fileClusters(side,cluster,&old) ||
        !fileClusters(source,cluster,used) || *free+old<*used) return FALSE;
    *free=*free+old-*used;
    return TRUE;
}

#ifdef WK_DRIVER_SETUP
/* Whether the volume keeps a short file in its own record, as NTFS does. */
static BOOL keepsShortFiles(const char *root,BOOL *keeps)
{
    char system[16];
    if (!GetVolumeInformationA(root,NULL,0,NULL,NULL,NULL,system,sizeof(system))) return FALSE;
    *keeps=!lstrcmpiA(system,"NTFS");
    return TRUE;
}

/* What refreshHostFile does with the two receipts, in its order. *later comes
 * back when the new one takes the first one's place. */
static BOOL hostReceiptSpace(const char *target,const char *source,DWORD cluster,BOOL resident,
                             DWORD *free,DWORD *later)
{
    char path[PATH_CAP], id[CNG_ID_CAP], pending[CNG_ID_CAP], wanted[CNG_ID_CAP];
    DWORD first, next;
    *later=0;
    hostReceipt(path,target,FALSE);
    if (!fileClusters(path,cluster,&first)) return FALSE;
    hostReceipt(path,target,TRUE);
    if (!fileClusters(path,cluster,&next)) return FALSE;
    /* NTFS keeps a file this short in its own record: it takes no cluster
     * and gives none back. */
    if (resident) first=next=0;
    if (hostCurrent(target,source)) {
        *free+=next;
        return TRUE;
    }
    if (readHostReceipt(target,TRUE,pending)>0 && hostIdentity(target,id) && !strcmp(id,pending)) {
        *free+=first;
        first=next;
        next=0;
        if (hostIdentity(source,wanted) && !strcmp(id,wanted)) return TRUE;
    }
    *free+=next;
    if (!resident) {
        if (!*free) return FALSE;
        --*free;
    }
    *later=first;
    return TRUE;
}
#endif

static BOOL refreshKit(const char *dir,char *source,char *leaf,BOOL *driverChanged,BOOL *hostChanged)
{
    typedef BOOL (WINAPI *DISK_SPACE)(LPCSTR,DWORD *,DWORD *,DWORD *,DWORD *);
    DISK_SPACE diskSpace=(DISK_SPACE)(void (*)(void))GetProcAddress(
        GetModuleHandleA("KERNEL32.DLL"),"GetDiskFreeSpaceA");
    static const int order[]={2,0,1,3,4,5,6
#ifdef WK_DRIVER_SETUP
        ,7,8,9,10
#endif
    };
    char target[PATH_CAP], system[PATH_CAP], root[]="C:\\";
    unsigned i, j, recorded, approximate, released;
    DWORD sectors, sectorSize, freeClusters, total, cluster;
    unsigned defaultLevel=WkSetupNtPolicy(GetVersion(),"")->wdmDefault;
    const char *stem=NULL, *fallback=NULL;
    BOOL preflight, place[sizeof(systemFiles)/sizeof(*systemFiles)];

    if (!WkReadLevels(&recorded,&approximate)) return FALSE;
    wsprintf(target,"%s\\WINWDM.SYS",dir);
    released=releasedLevel(target);
    for (j=0;j<WK_TARGET_COUNT;++j) {
        unsigned level=WkTargets[j].version;
        if (level<0x100 || level>0x120) continue;
        if (released ? level==released : level==recorded || (!fallback && level==defaultLevel))
            fallback=WkTargets[j].stem;
        wsprintf(leaf+1,"%s.SYS",WkTargets[j].stem);
        if (sameImage(target,source)) {
            stem=WkTargets[j].stem;
            break;
        }
    }
    if (!stem) {
        stem=fallback;
        if (!stem) return FALSE;
        WK_TRACE("upgrade selected recorded driver",stem,0);
    }
    for (i=0;i<sizeof(systemFiles)/sizeof(*systemFiles);++i) {
        place[i]=lostSystemFile(i);
        if (!systemDriverPath(system,systemFiles[i].name)) return FALSE;
        if (cngAbsent(system)) continue;
        wsprintf(leaf+1,"host\\%s",systemFiles[i].name);
        /* This kit's own is given again: a run cut after its move may have
         * left the staged file. */
        if (!readable(system)) {
            WK_TRACE("upgrade could not read",system,GetLastError());
            return FALSE;
        }
        place[i]=sameImage(system,source) || releasedSystemFile(i);
        if (!place[i]) WK_TRACE("upgrade left differing host",system,0);
    }

    root[0]=dir[0];
    if (dir[1]!=':' || !diskSpace || !diskSpace(root,&sectors,&sectorSize,&freeClusters,&total) ||
        !sectors || !sectorSize || sectors>0xffffffffUL/sectorSize) return FALSE;
    cluster=sectors*sectorSize;
    for (preflight=TRUE;;preflight=FALSE) {
        for (i=0;i<sizeof(order)/sizeof(*order);++i) {
            int file=order[i];
#ifdef WK_DRIVER_SETUP
            DWORD receipts=0;
            BOOL resident;
            unsigned attributes;
            /* An earlier kit has no HOST folder. It is made once this kit's
             * Uninstall is there, which knows it. */
            if (file==FIRST_HOST_FILE) {
                wsprintf(target,"%s\\HOST",dir);
                if (preflight) {
                    if (cngAbsent(target)) {
                        if (freeClusters<2) return FALSE;
                        freeClusters-=2;        /* its own, and one more of its parent's */
                    } else if (_dos_getfileattr(target,&attributes) || !(attributes & _A_SUBDIR))
                        return FALSE;           /* a file has the name */
                } else if (!hostFolder(dir,TRUE)) {
                    WK_TRACE("upgrade could not make",target,GetLastError());
                    return FALSE;
                }
            }
#endif
            wsprintf(target,"%s\\%s",dir,files[file]);
            if (file==0) wsprintf(leaf+1,"%s.SYS",stem);
            else strcpy(leaf+1,sourceName(files[file]));
#ifdef WK_DRIVER_SETUP
            if (file>=FIRST_HOST_FILE) {
                if (preflight) {
                    if (!hostFileOurs(target,source)) {
                        WK_TRACE("upgrade found another program's file",target,0);
                        return FALSE;
                    }
                    if (!keepsShortFiles(root,&resident) ||
                        !hostReceiptSpace(target,source,cluster,resident,&freeClusters,&receipts)) return FALSE;
                } else {
                    if (!refreshHostFile(dir,source,target)) return FALSE;
                    continue;
                }
            }
#endif
            if (preflight) {
                if (!upgradeSpace(target,source,cluster,&freeClusters)) {
                    WK_TRACE("upgrade space check failed",target,GetLastError());
                    return FALSE;
                }
#ifdef WK_DRIVER_SETUP
                if (file>=FIRST_HOST_FILE) freeClusters+=receipts;
#endif
            } else if (!refreshKitFile(source,target,file==0 ? driverChanged : NULL))
                return FALSE;
        }
        for (i=0;i<sizeof(systemFiles)/sizeof(*systemFiles);++i) {
            if (!place[i]) continue;
            if (!systemDriverPath(system,systemFiles[i].name) ||
                !systemDriverPath(target,systemFiles[i].stage)) return FALSE;
            wsprintf(leaf+1,"host\\%s",systemFiles[i].name);
            if (preflight) {
                DWORD extra=0;
                if (sameImage(system,source)) {
                    /* It is not staged: another's file under that name stays. */
                    if (systemCopy(target,i,FALSE)==COPY_OTHER) continue;
                } else if (!systemNameUsable(target,i)) return FALSE;
                if ((!i && !hostSideSpace(source,system,cluster,&freeClusters,&extra)) ||
                    !stageSpace(system,source,target,cluster,&freeClusters)) {
                    WK_TRACE("upgrade space check failed",system,GetLastError());
                    return FALSE;
                }
                freeClusters+=extra;
            } else if (i ? !refreshSystemFile(dir,i,source,system,target,hostChanged) :
                           !refreshHost(dir,source,system,target,hostChanged)) return FALSE;
        }
        if (!preflight) return TRUE;
        wsprintf(target,"%s\\KIT.VER",dir);
        if (!upgradeSpace(target,NULL,cluster,&freeClusters)) {
            WK_TRACE("upgrade space check failed",target,GetLastError());
            return FALSE;
        }
    }
}

static BOOL commitKitVersion(char *target)
{
    char stage[PATH_CAP];
    FILE *f;
    BOOL ok, oldVersion=previousKit(target);
    stagedPath(stage,target);
    if (!stampMatches(stage,kitStamp,sizeof(kitStamp)-1)) {
        /* During recovery KIT.N16 may be the only proof of an interrupted
         * commit, so it is written again under its name and never deleted
         * first: any part of it is proof enough for the next run. */
        f=fopen(stage,"wb");
        if (!f) goto failed;
        ok=fwrite(kitStamp,1,sizeof(kitStamp)-1,f)==sizeof(kitStamp)-1;
        if (fclose(f) || !ok) goto failed;
    }
    if (flushPath(stage,FALSE) && stampMatches(stage,kitStamp,sizeof(kitStamp)-1) &&
        moveStage(stage,target)) {
        WK_TRACE("upgrade replaced",target,0);
        return TRUE;
    }
failed:
    WK_TRACE("upgrade version commit failed",target,GetLastError());
    if (oldVersion) removeStage(stage);
    return FALSE;
}

static BOOL changeLevels(const char *optionPath,unsigned wdm,int optIn,
                         BOOL ownedApproximate,BOOL owned600)
{
    BOOL marked=FALSE;
    if (optIn>=0 && !owned(optionPath) && !writeOptionMarker(optionPath,&marked)) {
        if (marked && remove(optionPath))
            WK_TRACE("remove incomplete level marker",optionPath,GetLastError());
        return FALSE;
    }
    if (!WkChangeLevels(wdm,optIn,ownedApproximate,owned600)) {
        unsigned savedWdm, savedApproximate;
        /* If the choice could not be rolled back, leave its proof for retry. */
        if (marked && WkReadLevels(&savedWdm,&savedApproximate) &&
            (!optIn || savedApproximate!=(unsigned)optIn) && remove(optionPath))
            WK_TRACE("remove level marker",optionPath,GetLastError());
        return FALSE;
    }
    return TRUE;
}

/* Before any KMDF helper step the kit's files are on the disk (record 0101,
 * "Upgrade"): KIT.VER flushed, the kit's volume flushed through its handle,
 * then UNINST.EXE read back and found to be this Setup's; a failure stops
 * Setup before the framework is touched. */
static BOOL kmdfReady(const char *dir,char *source,char *leaf,const char *versionPath)
{
    char volume[]="\\\\.\\C:", target[PATH_CAP];
    HANDLE h;
    BOOL ok;
    if (!flushPath(versionPath,FALSE)) return FALSE;
    if (dir[1]!=':') return FALSE;
    volume[4]=dir[0];
    h=CreateFileA(volume,GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_EXISTING,0,NULL);
    if (h==INVALID_HANDLE_VALUE) {
        WK_TRACE("KMDF open volume for flush",volume,GetLastError());
        return FALSE;
    }
    ok=flushHandle(h,volume);
    if (!CloseHandle(h) || !ok) return FALSE;
    wsprintf(target,"%s\\UNINST.EXE",dir);
    strcpy(leaf+1,"UNINST.EXE");
    if (sameImage(target,source)) return TRUE;
    WK_TRACE("KMDF UNINST.EXE read back","not this Setup's",0);
    return FALSE;
}

/* Whether this run keeps the framework: the box, or the receipt's state,
 * where a removal begun stays a removal. */
static BOOL kmdfKept(void)
{
    return kmdfChoice<0 ? WkKmdfReceiptKeeps(WkKmdfReceipt()) : kmdfChoice!=0;
}

/* Before the kit's new version is committed: a run cut between the two finds
 * the kit current, and only the receipt says that the framework's new build
 * is still to be installed. Whether the framework can be changed now (the
 * host's refusal of the processors at this start, a file missing from the
 * media) makes no difference: it stays installed, its new build owed. A
 * removal is recorded there too, or the next run would keep the framework. */
static BOOL kmdfMark(void)
{
    if ((GetVersion() & 0xffUL)>=4) return TRUE;
    if (!kmdfKept()) return WkKmdfMarkRemoving()==WK_KMDF_OK;
    return WkKmdfMark()==WK_KMDF_OK;
}

static BOOL kmdfRestart;

/* The KMDF framework on NT 3.1 to 3.51 once the kit is in place. The kit
 * stays whatever the framework's step answers; Setup reports it. */
static BOOL kmdfStep(HWND w,const char *dir,char *source,char *leaf,const char *versionPath,BOOL upgrade)
{
    static const char recordError[]="The KMDF framework's record could not be read or written. Run Setup again to retry.";
    int choice, result;
    BOOL restart;
    if ((GetVersion() & 0xffUL)>=4) return TRUE;   /* NT 4.0's is Explorer Setup's */
    choice=kmdfKept();
    if (!choice && WkKmdfReceipt()==WK_KMDF_RECEIPT_NONE) return TRUE;
    if (choice && WkKmdfAvailable()!=WK_KMDF_OFFERED) {
        WK_TRACE("KMDF framework not available","left as it is",0);
        if (kmdfChoice!=1) return TRUE;
        /* The page offered it and the user chose it: the choice is kept for
         * the next run, and said. */
        installExitCode=1;
        return error(w,WkKmdfMark()==WK_KMDF_OK ? WkKmdfUnavailableText(WkKmdfAvailable()) : recordError);
    }
    /* The choice, before anything of the step can fail: the next run, a plain
     * silent one too, goes on with it. A first installation has it already. */
    if (choice && WkKmdfReceipt()==WK_KMDF_RECEIPT_NONE && WkKmdfMark()!=WK_KMDF_OK) {
        installExitCode=1;
        return error(w,recordError);
    }
    if (!kmdfReady(dir,source,leaf,versionPath)) {
        installExitCode=1;
        return error(w,"Setup could not confirm the kit's files on the disk, so the KMDF framework was not changed. Run Setup again to retry.");
    }
    result=WkKmdfApply(w,choice,upgrade,silentInstall,&restart);
    kmdfRestart=restart;
    if (result==WK_KMDF_DONE || result==WK_KMDF_RESTART) return TRUE;
    installExitCode=result==WK_KMDF_UNAVAILABLE ? 2 : 1;
    WK_TRACE("KMDF framework step failed",dir,(unsigned long)result);
    return FALSE;
}

#endif


#ifdef _WIN32
/* A command of the installed kit's HOSTCTL: early auto and early restore
 * (design record 0190) and winmm remove (record 0181). Its exit code, or -1
 * when it did not run to its end. */
static int hostTool(const char *dir,const char *what)
{
    char program[PATH_CAP], command[PATH_CAP+32];
    STARTUPINFOA startup;
    PROCESS_INFORMATION child;
    DWORD code=1;
    int result=-1;
    wsprintf(program,"%s\\HOSTCTL.EXE",dir);
    wsprintf(command,"\"%s\" %s",program,what);
    memset(&startup,0,sizeof(startup));
    startup.cb=sizeof(startup);
    startup.dwFlags=STARTF_USESHOWWINDOW;
    startup.wShowWindow=SW_HIDE;
    if (!CreateProcessA(program,command,NULL,NULL,FALSE,0,NULL,NULL,&startup,&child)) return -1;
    /* A registration is waited for to its end, as Explorer Setup waits: one
     * left running could make the service after Setup has read that there is
     * none. */
    if (WaitForSingleObject(child.hProcess,
                            strncmp(what,"host register",13) ? 120000 : INFINITE)==WAIT_OBJECT_0 &&
        GetExitCodeProcess(child.hProcess,&code)) result=(int)code;
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
    return result;
}
#endif

#ifdef _WIN32
/* Setup and Uninstall both: Uninstall is built without WK_SETUP.
 *
 * Whether the driver host's service is the kit's: HostService under the
 * kit's uninstall key, as Explorer Setup writes it (design record 0201). */
static BOOL hostOwned(void)
{
    HKEY key;
    char mark[2];
    DWORD type, bytes=sizeof(mark);
    LONG status;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE,KIT_ARP_KEY,0,KEY_QUERY_VALUE,&key)!=ERROR_SUCCESS) return FALSE;
    status=RegQueryValueExA(key,"HostService",NULL,&type,(BYTE *)mark,&bytes);
    RegCloseKey(key);
    return status==ERROR_SUCCESS && type==REG_SZ && bytes==sizeof(mark) && mark[0]=='1' && !mark[1];
}

/* On the disk before what follows. */
static BOOL setHostOwned(BOOL owned)
{
    HKEY key;
    LONG status;
    if (RegCreateKeyA(HKEY_LOCAL_MACHINE,KIT_ARP_KEY,&key)!=ERROR_SUCCESS) return FALSE;
    if (owned) status=RegSetValueExA(key,"HostService",0,REG_SZ,(const BYTE *)"1",2);
    else {
        status=RegDeleteValueA(key,"HostService");
        if (status==ERROR_FILE_NOT_FOUND) status=ERROR_SUCCESS;
    }
    if (status==ERROR_SUCCESS) status=RegFlushKey(key);
    RegCloseKey(key);
    settleSystemHive();
    return status==ERROR_SUCCESS;
}

/* Whether the host has a driver: then another program or the user put it
 * there, a keyboard's or a mouse's maybe. TRUE when that cannot be told. */
static BOOL hostHasDrivers(void)
{
    HKEY key;
    char name[PATH_CAP];
    DWORD n=sizeof(name);
    LONG status=RegOpenKeyExA(HKEY_LOCAL_MACHINE,HOST_SERVICE "\\Drivers",0,KEY_ENUMERATE_SUB_KEYS,&key);
    if (status==ERROR_FILE_NOT_FOUND) return FALSE;
    if (status!=ERROR_SUCCESS) return TRUE;
    status=RegEnumKeyExA(key,0,name,&n,NULL,NULL,NULL,NULL);
    RegCloseKey(key);
    return status!=ERROR_NO_MORE_ITEMS;
}

/* TRUE when Windows starts through the host, as it does from a USB disk
 * (its Start is 0), and when that cannot be told: Uninstall removes it only
 * once it is known that Windows does not. */
static BOOL hostMayStartWindows(void)
{
    HKEY key;
    DWORD start=0, bytes=sizeof(start), type=0;
    LONG status=RegOpenKeyExA(HKEY_LOCAL_MACHINE,HOST_SERVICE,0,KEY_QUERY_VALUE,&key);
    if (status==ERROR_FILE_NOT_FOUND) return FALSE;
    if (status!=ERROR_SUCCESS) return TRUE;
    status=RegQueryValueExA(key,"Start",NULL,&type,(BYTE *)&start,&bytes);
    RegCloseKey(key);
    return status!=ERROR_SUCCESS || type!=REG_DWORD || bytes!=sizeof(start) || !start;
}
#endif

#if defined(_WIN32) && defined(WK_SETUP)
/* 1 the service is there, 0 it is not, -1 that cannot be told. */
static int hostServiceThere(void)
{
    HKEY key;
    LONG status=RegOpenKeyExA(HKEY_LOCAL_MACHINE,HOST_SERVICE,0,KEY_QUERY_VALUE,&key);
    if (status==ERROR_SUCCESS) {
        RegCloseKey(key);
        return 1;
    }
    return status==ERROR_FILE_NOT_FOUND ? 0 : -1;
}

/* The driver host, installed by the command Explorer Setup runs on NT 4.0,
 * from the folder beside this program, where WDMHOST.SYS is. A service that
 * is there is left as it is. The mark is written before the service is made:
 * after a cut there is either both, or the mark alone and the next run makes
 * the service (design record 0201). FALSE when there is no service after it. */
static BOOL registerHost(char *source,char *leaf)
{
    int there=hostServiceThere(), code;
    BOOL marked=FALSE;
    if (there<0) return FALSE;
    if (!there && !hostOwned()) {
        if (!setHostOwned(TRUE)) return FALSE;
        marked=TRUE;
    }
    strcpy(leaf+1,"host");
    code=hostTool(source,"host register /setup");
    settleSystemHive();
    WK_TRACE("HOSTCTL host register",source,(unsigned long)code);
    if (code==0) return TRUE;
    /* 1: another's, made meanwhile. 2 with no service: nothing was made. Any
     * other answer may follow the service's making, and the mark stays. */
    if (marked && (code==1 || (code==2 && hostServiceThere()==0))) setHostOwned(FALSE);
    return code==1;
}
#endif

BOOL WkInstall(HWND w, unsigned selection, int approximate, unsigned wdmLevel, BOOL silent)
{
    char dir[PATH_CAP],driver[PATH_CAP],manifest[PATH_CAP],source[PATH_CAP],to[PATH_CAP];
    const char *why="Setup could not finish. Check the source files, Program Manager and write access.";
    char *leaf; FILE *f; int i, written=0;
    BOOL registered=FALSE, marked=FALSE;
#ifdef _WIN32
    BOOL optionWritten=FALSE;
    char optionPath[PATH_CAP], option600Path[PATH_CAP];
    BOOL optionMarked=FALSE;
    BOOL arpOpened=FALSE, levelsSaved=FALSE;
#ifdef WK_SETUP
    BOOL wdm600=wdmLevel==0x600 || approximate==2;
    WK_KIT_STATE state;
    BOOL maintenance, upgrade, versionWritten=FALSE, levelsKept=FALSE;
    BOOL driverChanged=FALSE, hostChanged=FALSE, kmdfDone, hosted=TRUE, audioRestart=FALSE;
    BOOL levelsChanged=FALSE, levelsKnown;
    unsigned wdmBefore=0, wdmAfter=0, approximateBefore=0, approximateAfter=0;
    const char *audioError="Setup could not save the audio settings.";
    const char *upgradeError="Setup could not finish the upgrade. Run Setup again to retry.";
    BOOL nt4=(GetVersion() & 0xffUL)==4, cngPlaced=FALSE;
    const char *cngError="Setup could not verify or install RDCCNG.SYS for WDM 6.00.";
    char versionPath[PATH_CAP];
#endif
#endif

#ifndef _WIN32
    (void)approximate;
#endif
#ifdef _WIN32
    optionPath[0]=0;
#endif
    silentInstall=silent;
#ifdef _WIN32
    if (!WkCheckSetupSystem(w,silent)) return FALSE;
#endif
#if defined(_WIN32) && defined(WK_SETUP)
    installExitCode=1;
    if (wdm600 && approximate>=0 && approximate!=2)
        return unavailable(w,"The requested level is unavailable on this system.");
#endif
#ifdef WK_INSTALL_TRACE
#if defined(_WIN32) && defined(WK_SETUP)
    tracePath[0]=0;
    if (approximate!=2)
#endif
        startInstallTrace();
#endif
    if (selection>=WK_TARGET_COUNT) {
        WK_TRACE("validate target","selection index",selection);
        return error(w,"Select a WDM version.");
    }
    if (!paths(dir,driver,manifest)) return error(w,"Cannot locate the Windows directory.");
#ifdef _WIN32
    wsprintf(optionPath,"%s\\WDM120.ID",dir);
    wsprintf(option600Path,"%s\\WDM600.ID",dir);
#endif
    if (GetWindowsDirectory(to,sizeof(to)) && strlen(to)<PATH_CAP-17) {
        strcat(to,"\\WDMKIT\\KIT.ID");
        if (!access(to,0)) return error(w,"Remove the earlier WDM Compatibility Kit before installing RDC WinWDM.");
    }
#if defined(_WIN32) && defined(WK_SETUP)
    wsprintf(versionPath,"%s\\KIT.VER",dir);
    state=installedKit();
    if (state==WK_KIT_UNSUPPORTED || state==WK_KIT_DESKTOP)
        return refuseKit(w,state,silent);
    upgrade=state==WK_KIT_UPGRADE;
    maintenance=upgrade || state==WK_KIT_CURRENT;
#else
    if (owned(manifest)) return error(w,"The kit is already installed. Run Uninstall before installing again.");
#endif
#ifndef _WIN32
    if (!(GetWinFlags() & WF_ENHANCED))
        return error(w,"Start Windows in 386 enhanced mode (WIN /3), then run Setup.");
#endif
#ifdef _WIN32
    if (!GetModuleFileName(NULL,source,sizeof(source)))
#else
    if (!GetModuleFileName((HINSTANCE)GetWindowWord(w,GWW_HINSTANCE),source,sizeof(source)))
#endif
        return error(w,"Cannot locate the installation files.");
    leaf=strrchr(source,'\\');
    /* Leave room for the host subfolder, WDMHOST.SYS, and the NUL. */
    if (!leaf || leaf-source>PATH_CAP-20) return error(w,"The installation path is too long.");
#if defined(_WIN32) && defined(WK_SETUP)
    for (i=0;maintenance && i<(int)SYSTEM_FILES;++i) {
        wsprintf(leaf+1,"host\\%s",systemFiles[i].name);
        if (!hostIdentity(source,systemBundled[i])) systemBundled[i][0]=0;
    }
    {
        DWORD version=GetVersion();
        if ((approximate==2 || (maintenance && (version & 0xffUL)==3)) &&
            !WkHostKeepsLevels(&levelsKept))
            return error(w,"Setup could not read the reported levels.");
        if (!levelsKept && !wdm600 && (wdmLevel || approximate>=0)) {
            int route;
            LONG status=kmdfReadConfiguredRoute(&route);
            if (status!=ERROR_SUCCESS) {
                char message[100];
                wsprintf(message,"Could not check the KMDF route (error %ld). The WDM level was not changed.",status);
                return unavailable(w,message);
            }
            if (route==WK_WDF_MICROSOFT)
                return unavailable(w,"Remove Microsoft's KMDF before choosing a WDM level below 6.00.");
        }
        if (levelsKept && approximate==2)
            return unavailable(w,"The registered WDMHOST keeps its settings. Remove the kit and install this one.");
    }
    if (approximate<0 && (wdm600 || (nt4 && maintenance && !wdmLevel))) {
        unsigned ceiling, savedApproximate;
        if (!maintenance || !WkReadLevels(&ceiling,&savedApproximate) ||
            (wdm600 && savedApproximate!=2))
            return unavailable(w,"The requested level is unavailable on this system.");
        /* The wizard passes no changes when the user keeps the current level. */
        wdm600=savedApproximate==2;
    }
    if (wdm600) wdmLevel=0;
    if (!maintenance && approximate>0) {
        unsigned attributes, status=_dos_getfileattr(approximate==2 ? option600Path : optionPath,&attributes);
        if (status!=ERROR_FILE_NOT_FOUND && status!=ERROR_PATH_NOT_FOUND)
            return unavailable(w,"Setup needs an empty WINWDM folder under Windows.");
    }
    if (approximate==2 && !bundledHost(source,leaf) && !(upgrade && releasedSystemFile(0)) &&
        !(maintenance && lostSystemFile(0)))
        return unavailable(w,"The installed WDMHOST.SYS cannot be verified for WDM 6.00. Remove the kit and install this one.");
#ifdef WK_INSTALL_TRACE
    if (approximate==2) startInstallTrace();
#endif
    if (upgrade) {
        BOOL refreshed;
#ifdef WK_UPGRADE_TRACE
        startUpgradeTrace();
#endif
        WK_TRACE("upgrade from an earlier kit",kitStamp,0);
        if (!upgradeServiceMatches(driver))
            return unavailable(w,"Setup could not verify the installed WdmKit service.");
        if (!upgradeRenameClear(dir))
            return busy(w,"Restart Windows before upgrading RDC WinWDM.");
        if (!upgradeProgramsClosed(dir,to)) {
            char message[PATH_CAP+64];
            wsprintf(message,"Close %s before upgrading RDC WinWDM.",strrchr(to,'\\')+1);
            return busy(w,message);
        }
        refreshed=refreshKit(dir,source,leaf,&driverChanged,&hostChanged);
        if (driverChanged || hostChanged) WK_TRACE("upgrade restart required",driver,0);
        if (!refreshed) return unavailable(w,upgradeError);
        /* (RDCCNG.SYS is replaced below, with the level it belongs to.) */
        if (!wdmLevel && approximate<0 && !(nt4 && wdm600)) goto commitUpgrade;
    }
    /* The same version again repairs: an altered or missing file is put back. */
    if (maintenance && !upgrade && !refreshKit(dir,source,leaf,&driverChanged,&hostChanged)) {
        static const char repair[]="Setup could not repair the installed files. Close the programs of RDC WinWDM and run Setup again.";
        return upgradeProgramsClosed(dir,to) ? unavailable(w,repair) : busy(w,repair);
    }
    /* A first installation cut before the end of its registration goes on. */
    if (maintenance && !upgrade && !finishRegistration(w,dir,driver)) return unavailable(w,why);
    if (maintenance) {
        if (!dropTornMarker(dir,"WDM120.ID") || !dropTornMarker(dir,"WDM600.ID"))
            return unavailable(w,"Setup could not save the reported levels.");
        if (levelsKept) {
            if (!silentInstall)
                MessageBox(w,"Setup kept the existing WDMHOST levels. Use HOSTCTL to change them.",KIT_TITLE,MB_OK);
        } else {
            if (nt4 && wdm600 && !placeCng(dir,source,leaf,TRUE,&cngPlaced))
                return upgrade ? unavailable(w,cngError) : error(w,cngError);
            levelsKnown=WkReadLevels(&wdmBefore,&approximateBefore);
            i=changeLevels(approximate==2 ? option600Path : optionPath,wdmLevel,
                           approximate,owned(optionPath),owned(option600Path));
            settleSystemHive();
            /* A driver that is loaded keeps what it asked for. */
            if (!levelsKnown || !WkReadLevels(&wdmAfter,&approximateAfter) ||
                wdmBefore!=wdmAfter || approximateBefore!=approximateAfter) levelsChanged=TRUE;
            if (!i) {
                why="Setup could not save the reported levels.";
                if (upgrade) return unavailable(w,why);
                goto failed;
            }
            if (nt4 && !wdm600) {
                unsigned savedWdm, savedApproximate;
                wsprintf(to,"%s\\RDCCNG.ID",dir);
                /* An unchanged selection can retry cleanup after a failed removal. */
                if (!cngAbsent(to) &&
                    (!WkReadLevels(&savedWdm,&savedApproximate) ||
                     (savedApproximate!=2 && !removeCng(dir))))
                    return unavailable(w,"Setup could not remove RDCCNG.SYS. Run Setup again to retry.");
            }
        }
commitUpgrade:
        i=WkSaveAudio(WkAudioChoice,&audioRestart);
        settleSystemHive();
        if (!i) return upgrade ? unavailable(w,audioError) : error(w,audioError);
        /* The host folder is beside this program, not in the kit's. */
        strcpy(leaf+1,"host\\HOSTCTL.EXE");
        if (upgrade) {
            i=WkRefreshWave(source);
            settleSystemHive();
            if (!i) return unavailable(w,upgradeError);
        }
        /* Entries of others that leave no room fail no Setup. */
        WkConnectSound(source);
        settleSystemHive();
        if (upgrade) {
            if (!kmdfMark() || !commitKitVersion(versionPath)) return unavailable(w,upgradeError);
            /* A run that goes on after a cut may find every file in place and
             * the earlier drivers still running. */
            WK_TRACE("upgrade finished, restart Windows",driver,0);
            if (!silentInstall)
                MessageBox(w,driverChanged && !hostChanged ? "Restart Windows to load the updated WINWDM.SYS." :
                             "Restart Windows to load the updated drivers.",KIT_TITLE,MB_OK);
        } else if (!removeSystemCopies() || !removeKitStages(dir)) {
            return busy(w,"A kit file is still in use. Close it and retry.");
        } else if ((driverChanged || hostChanged) && !silentInstall)
            MessageBox(w,"Restart Windows to load the updated drivers.",KIT_TITLE,MB_OK);
        if (upgrade || driverChanged || hostChanged || audioRestart || levelsChanged) noteRestart();
        if (!upgrade && audioRestart && !driverChanged && !hostChanged && !silentInstall)
            MessageBox(w,"The audio settings are used from the next start of Windows.",KIT_TITLE,MB_OK);
        goto installed;
    }
#endif
    if (mkdir(dir) && !emptyFolder(dir,NULL)) {
#if defined(_WIN32) && defined(WK_SETUP)
        if (unfinishedInstall(dir)) {
            WK_TRACE("begin a cut first installation again",dir,0);
            if (!clearUnfinished(dir)) return error(w,why);
        } else
#endif
        return error(w,"Setup needs an empty WINWDM folder under Windows.");
    }
#if defined(_WIN32) && defined(WK_SETUP)
    if (!markUnfinished(dir)) goto failed;
#endif
    for (i=0;i<KIT_FILE_COUNT;++i) {
#if defined(_WIN32) && defined(WK_DRIVER_SETUP)
        if (i==FIRST_HOST_FILE && !hostFolder(dir,TRUE)) goto failed;
#endif
        if (i==0) wsprintf(leaf+1,"%s%s",WkTargets[selection].stem,strrchr(KERNEL_FILE,'.'));
        else strcpy(leaf+1,sourceName(files[i]));
        wsprintf(to,"%s\\%s",dir,files[i]);
#ifdef FIRST_HOST_FILE
        if (i>=FIRST_HOST_FILE) {
            char id[CNG_ID_CAP], receipt[PATH_CAP];
            hostReceipt(receipt,to,FALSE);
            if (!hostIdentity(source,id) || !writeHostReceipt(receipt,id)) goto failed;
        }
#endif
        if (!copy(source,to)) goto failed;
        ++written;
    }
#if defined(_WIN32) && defined(WK_SETUP)
    /* From KIT.ID on, a run after a cut is a maintenance run, which knows the
     * framework's choice by its receipt alone. */
    if (!kmdfMark()) goto failed;
#endif
    f=fopen(manifest,"wb");
    if (!f) {
        WK_TRACE("marker open","KIT.ID",GetLastError());
        goto failed;
    }
    marked=fwrite(marker,1,sizeof(marker)-1,f)==sizeof(marker)-1;
    if (!marked) WK_TRACE("marker write","KIT.ID",GetLastError());
    if (fclose(f) || !marked) {
        if (marked) WK_TRACE("marker close","KIT.ID",GetLastError());
        goto failed;
    }
#if defined(_WIN32) && defined(WK_SETUP)
    /* On the disk before anything is registered: with a KIT.ID in part the
     * next run begins again, and nothing of this one is in the registry. */
    if (!flushPath(manifest,FALSE)) goto failed;
    f=fopen(versionPath,"wb");
    if (!f) goto failed;
    versionWritten=TRUE;
    i=(fwrite(kitStamp,1,sizeof(kitStamp)-1,f)==sizeof(kitStamp)-1);
    if (fclose(f) || !i || !flushPath(versionPath,FALSE)) goto failed;
    if (nt4 && wdm600 && !placeCng(dir,source,leaf,FALSE,&cngPlaced)) {
        why=cngError;
        goto failed;
    }
#endif
    registered=driverChange(driver,TRUE);
    if (!registered) goto failed;
#ifdef _WIN32
    if (approximate>0) {
        /* The ownership marker first, written whole and closed, so that
         * Uninstall can always find it if the choice is saved and a later
         * removal of the choice fails (Uninstall needs the marker to own
         * the choice). */
        if (approximate==2) strcpy(optionPath,option600Path);
        if (!writeOptionMarker(optionPath,&optionMarked)) goto failed;
        if (!WkApproximateChoice(TRUE,approximate)) goto failed;
        optionWritten=TRUE;
    }
#endif
    if (!WkGroup(w,dir,TRUE)) goto failed;
#ifdef _WIN32
    if (wdmLevel || approximate==2) {
        if (!WkSaveLevels(wdmLevel)) {
            WK_TRACE("WkSaveLevels","reported levels",1);
            why="Setup could not save the reported levels.";
            goto failed;
        }
        levelsSaved=TRUE;
    }
#ifdef WK_SETUP
    i=WkSaveAudio(WkAudioChoice,&audioRestart);
    settleSystemHive();
    if (!i) {
        why=audioError;
        goto failed;
    }
#endif
    if (hasAddRemovePrograms() && !registerUninstaller(dir,&arpOpened))
        goto failed;
#ifdef WK_SETUP
    wsprintf(to,"%s\\KIT.NEW",dir);
    if (!removeStage(to)) goto failed;
#endif
#else
    (void)wdmLevel;
#endif
#if defined(_WIN32) && defined(WK_SETUP)
installed:
    kmdfDone=kmdfStep(w,dir,source,leaf,versionPath,upgrade);
    settleSystemHive();
    if (kmdfRestart) noteRestart();
    /* NT 3.1 to 4.0 have no driver host of their own. */
    if ((GetVersion() & 0xffUL)<5) hosted=registerHost(source,leaf);
    /* A WDMHOST made by HOSTCTL is there already on an upgrade. After all
     * else that can fail, and also when the framework's step did: the rest
     * of the kit is installed then (record 0190, section 3). */
    i=hostTool(dir,"early auto");
    settleSystemHive();
    WK_TRACE("HOSTCTL early auto",dir,(unsigned long)i);
    if (i!=0 && i!=3 && !silentInstall)
        MessageBox(w,"Setup could not make the driver host start with Windows. Run HOSTCTL early on.",KIT_TITLE,MB_OK);
    if (!hosted) {
        installExitCode=redistRun ? 5 : 1;
        noteRestart();
        if (!silentInstall)
            MessageBox(w,"Setup could not install the driver host. Restart Windows, then run Setup again.",KIT_TITLE,MB_OK);
    }
    if (!kmdfDone || !hosted) {
#if defined(WK_INSTALL_TRACE) || defined(WK_UPGRADE_TRACE)
        if (traceLog) finishInstallTrace(kmdfDone ? "driver host step failed" : "KMDF framework step failed");
#endif
        return FALSE;
    }
#endif
#if defined(WK_INSTALL_TRACE) || defined(WK_UPGRADE_TRACE)
    finishInstallTrace(NULL);
#endif
    return TRUE;
failed:
#ifdef _WIN32
    /* The entry first: a later cleanup failure returns, and must not leave
     * an entry pointing at files the rollback removes. */
    /* Wording approved (roadmap question 566). */
    if (arpOpened && !rollbackUninstaller())
        return error(w,"Could not remove the Add/Remove Programs entry. Run Uninstall to retry.");
#ifdef WK_SETUP
    i=WkRestoreAudio();
    settleSystemHive();
    if (!i)
        return error(w,"Could not restore the audio settings. Run Uninstall to retry.");
#endif
    if (levelsSaved && !WkClearPendingLevels())
        return error(w,"Could not remove the pending reported levels. Run Uninstall to retry.");
    if (optionWritten && !WkApproximateChoice(FALSE,approximate))
        return error(w,"Could not remove the approximate WDM choice. Run Uninstall to retry.");
    if (optionMarked && remove(optionPath))
        return error(w,"Could not remove the approximate WDM marker. Run Uninstall to retry.");
#endif
    if (registered) { WkGroup(w,dir,FALSE); if (!driverChange(driver,FALSE))
        return error(w,"Driver rollback failed. The driver files were retained. Run Uninstall to retry."); }
#if defined(_WIN32) && defined(WK_SETUP)
    if (cngPlaced && !removeCng(dir))
        return error(w,"Setup could not remove RDCCNG.SYS. Run Uninstall to retry.");
    if (versionWritten) remove(versionPath);
    if (!maintenance)
#endif
    remove(manifest);
    for (i=0;i<written;++i) { wsprintf(to,"%s\\%s",dir,files[i]); remove(to); }
#if defined(_WIN32) && defined(WK_DRIVER_SETUP)
    /* The folder was empty when this run began. */
#ifdef WK_SETUP
    if (!maintenance)
#endif
    for (i=FIRST_HOST_FILE;i<KIT_FILE_COUNT;++i) {
        char receipt[PATH_CAP];
        wsprintf(to,"%s\\%s",dir,files[i]);
        hostReceipt(receipt,to,FALSE);
        removeStage(receipt);
    }
    hostFolder(dir,FALSE);
#endif
#if defined(_WIN32) && defined(WK_SETUP)
    if (!maintenance) {
        /* Last, and only from a folder that keeps nothing of this run: with
         * the mark the next one knows what is left. */
        wsprintf(to,"%s\\KIT.NEW",dir);
        if (cngAbsent(manifest) && cngAbsent(versionPath) && emptyFolder(dir,"KIT.NEW")) removeStage(to);
    }
    if (!maintenance)
#endif
    rmdir(dir);
    return error(w,why);
}

BOOL WkUninstall(HWND w)
{
    char dir[PATH_CAP],driver[PATH_CAP],manifest[PATH_CAP],to[PATH_CAP]; int i;
#ifdef FIRST_HOST_FILE
    BOOL left=FALSE;
#endif
#ifdef _WIN32
    BOOL own,kept;
#endif
#ifdef _WIN32
    /* The Win32 wizard is the NT service's (driverChange); Windows 95, 98
     * and Me are DESKTOP's, whose removal retires the log (record 0093). */
    if (GetVersion() & 0x80000000UL)
        return error(w,"This removal is for Windows NT. On Windows 95, 98 and Me, use Add/Remove Programs.");
#endif
    if (!paths(dir,driver,manifest) || !owned(manifest))
        return error(w,"Cannot verify the installed kit.");
#ifdef _WIN32
    /* Sound driver entries stop the removal of a kit whose HOSTCTL is gone,
     * before anything is changed: programs would load a driver whose host is
     * gone, and only HOSTCTL puts the old ones back. */
    wsprintf(to,"%s\\HOSTCTL.EXE",dir);
    if (cngAbsent(to) && soundEntriesLeft())
        return error(w,"HOSTCTL.EXE is missing, so the sound driver entries cannot be put back. Run Setup again to restore it, then run Uninstall.");
    /* The kit's own host goes with it, unless it has drivers. It cannot while
     * Windows starts from a USB disk through it, which is looked at before
     * anything is removed. */
    own=(GetVersion() & 0xffUL)<5 && hostOwned();
    /* A host with drivers registered in it stays, and Uninstall says so. */
    kept=own && hostHasDrivers();
    if (kept) own=FALSE;
    /* Only HOSTCTL removes it, and the mark goes with the kit. */
    if (own && cngAbsent(to))
        return error(w,"HOSTCTL.EXE is missing, so the driver host cannot be removed. Run Setup again to restore it, then run Uninstall.");
    /* Whoever made the host, and whatever it holds. */
    if ((GetVersion() & 0xffUL)<5 && hostMayStartWindows())
        return error(w,"Windows starts from a USB disk through RDC WinWDM, so it cannot be removed now. "
                       "Turn USB boot off in RDC USB Setup, restart Windows, then run Uninstall again.");
    /* The KMDF framework goes first, on NT 3.1 to 3.51: on a restart answer
     * or a failure Uninstall stops here, so the kit, its group and Uninstall
     * itself stay for the retry (record 0101, "Removal"). */
    if ((GetVersion() & 0xffUL)<4) {
        BOOL restart;
        i=WkKmdfApply(w,0,0,FALSE,&restart);
        settleSystemHive();
        if (i!=WK_KMDF_DONE) return FALSE;
    }
    /* Before the kit is removed: a WDMHOST made by HOSTCTL stays with its
     * drivers, and its start goes back to what it was before this kit set
     * it. A kit whose HOSTCTL is gone can still be removed; the start then
     * stays as it is. */
    if (own || !cngAbsent(to)) {
        i=hostTool(dir,"early restore");
        settleSystemHive();
        if (i!=0 && i!=3) return error(w,"Could not put back how the driver host starts. Run Uninstall again to retry.");
        /* The sound driver entries that HOSTCTL made by itself. */
        i=hostTool(dir,"winmm remove");
        settleSystemHive();
        if (i!=0) return error(w,"Could not put back the sound driver entries. Run Uninstall again to retry.");
        /* As Explorer Setup's uninstaller removes a host of its own. */
        if (own) {
            static const char *const steps[]={"midi remove","wave remove","host unregister"};
            unsigned step;
            for (step=0;step<sizeof(steps)/sizeof(*steps);++step) {
                i=hostTool(dir,steps[step]);
                settleSystemHive();
                if (i!=0) return error(w,"Uninstall could not remove the driver host. Run Uninstall again to retry.");
            }
            if (!setHostOwned(FALSE))
                return error(w,"Uninstall could not remove the driver host. Run Uninstall again to retry.");
        }
    }
#endif
    if (!driverChange(driver,FALSE)) return error(w,"Could not unregister the driver. Close RDC WinWDM Info and retry.");
#ifdef _WIN32
    /* While the HOST folder's receipts are there, which know this kit's. */
    for (i=0;i<(int)SYSTEM_FILES;++i) {
        systemBundled[i][0]=0;
#ifdef WK_DRIVER_SETUP
        wsprintf(to,"%s\\HOST\\%s",dir,systemFiles[i].name);
        if (readHostReceipt(to,FALSE,systemBundled[i])!=1) systemBundled[i][0]=0;
#endif
    }
    if (!removeSystemCopies()) return error(w,"A kit file is still in use. Close it and retry.");
#endif
#if defined(_WIN32) && defined(WK_DRIVER_SETUP)
    /* First the files that a program started from Info may hold: Uninstall,
     * its group and its entry are still there for the retry. */
    for (i=FIRST_HOST_FILE;i<KIT_FILE_COUNT;++i) {
        wsprintf(to,"%s\\%s",dir,files[i]);
        if (!removeHostFile(to,&left)) return error(w,"A kit file is still in use. Close it and retry.");
    }
#endif
#ifdef _WIN32
    if ((GetVersion() & 0xffUL)==4 && !removeCng(dir))
        return error(w,"Uninstall could not remove RDCCNG.SYS. Run Uninstall again to retry.");
    if (!WkClearPendingLevels()) return error(w,"Could not remove the pending reported levels.");
    if (!WkClearPendingAudio()) return error(w,"Could not remove the pending audio settings.");
    wsprintf(to,"%s\\WDM600.ID",dir);
    if (owned(to)) {
        if (!WkClearSetupChoice() || remove(to))
            return error(w,"Could not remove the approximate WDM choice.");
    }
    wsprintf(to,"%s\\WDM120.ID",dir);
    if (owned(to)) {
        if (!WkApproximateChoice(FALSE,0)) return error(w,"Could not remove the approximate WDM choice.");
        if (remove(to)) return error(w,"Could not remove the approximate WDM marker.");
    }
    /* Wording approved (roadmap question 566). */
    if (hasAddRemovePrograms() && !unregisterUninstaller())
        return error(w,"Could not remove the Add/Remove Programs entry. Retry the removal.");
#endif
    if (!WkGroup(w,dir,FALSE)) return error(w,"Program Manager could not remove the kit group.");
    for (i=0;i<KIT_NAMED_COUNT;++i) {
        wsprintf(to,"%s\\%s",dir,files[i]);
        if (access(to,0)==0 && remove(to)) return error(w,"A kit file is still in use. Close it and retry.");
    }
#ifdef _WIN32
    if (!removeKitStages(dir)) return error(w,"A kit file is still in use. Close it and retry.");
    wsprintf(to,"%s\\KIT.VER",dir);
    if (access(to,0)==0 && remove(to)) return error(w,"Could not remove the installation version.");
#endif
    if (remove(manifest)) return error(w,"Could not remove the installation marker.");
    /* A Program Manager item may make the kit directory the process working
     * directory. DOS cannot remove a directory while it is current. */
    if (GetWindowsDirectory(to,sizeof(to))) chdir(to);
#ifdef _WIN32
    /* What waited for a restart is gone with the kit. A file that is still
     * queued is in Windows' own list. */
    RegDeleteKeyA(HKEY_LOCAL_MACHINE,restartKey);
#endif
#if defined(_WIN32) && defined(WK_DRIVER_SETUP)
    hostFolder(dir,FALSE);
    if (left) MessageBox(w,"Files in WINWDM\\HOST that Setup did not put there were left.",KIT_TITLE,MB_OK);
#endif
    rmdir(dir);
#ifdef _WIN32
    if (kept)
        MessageBox(w,"The driver host was not removed, because drivers are registered in it.",KIT_TITLE,MB_OK|MB_ICONEXCLAMATION);
#endif
    return TRUE;
}

/* Run the removal UI from a temporary copy. The installed EXE can then be
 * deleted as soon as the user confirms removal. */
int WkRemoveLauncher(HINSTANCE app,LPSTR cmd)
{
    char source[PATH_CAP], temporary[PATH_CAP], command[PATH_CAP+16];
#ifdef _WIN32
    char tempdir[PATH_CAP];
    STARTUPINFOA startup;
    PROCESS_INFORMATION child;
    DWORD length, launchError;
#endif
    if (!lstrcmpi(cmd,"/cleanup")) return -1;
    if (!GetModuleFileName(app,source,sizeof(source))) return 1;
#ifdef _WIN32
    length=GetTempPathA(sizeof(tempdir),tempdir);
    if (!length || length>=sizeof(tempdir)-14 || !GetTempFileNameA(tempdir,"WDK",0,temporary)) return 1;
#else
    if (!GetTempFileName(0,"WDK",0,temporary)) return 1;
#endif
    if (!copy(source,temporary)) { remove(temporary); return 1; }
#ifdef _WIN32
    wsprintf(command,"\"%s\" /cleanup",temporary);
    memset(&startup,0,sizeof(startup));
    startup.cb=sizeof(startup);
    /* Give NT 3.1 the exact image name when launching the temporary PE. */
    if (CreateProcessA(temporary,command,NULL,NULL,FALSE,0,NULL,NULL,&startup,&child)) {
        CloseHandle(child.hThread);
        CloseHandle(child.hProcess);
        return 0;
    }
    launchError=GetLastError();
    wsprintf(command,"Could not start the temporary uninstaller. Windows error %lu.",launchError);
#else
    wsprintf(command,"%s /cleanup",temporary);
    if (WinExec(command,SW_SHOW)>31) return 0;
    strcpy(command,"Could not start the temporary uninstaller.");
#endif
    remove(temporary);
    error(NULL,command);
    return 1;
}

void WkCleanLauncher(HINSTANCE app)
{
    char file[PATH_CAP];
    if (!GetModuleFileName(app,file,sizeof(file))) return;
    if (!strrchr(file,'.') || stricmp(strrchr(file,'.'),".TMP")) return;
    if (remove(file)) {
#ifdef _WIN32
        MoveFileExA(file,NULL,MOVEFILE_DELAY_UNTIL_REBOOT);
        settleSystemHive();
#else
        char command[PATH_CAP+26];
        wsprintf(command,"COMMAND.COM /C DEL %s",file);
        WinExec(command,SW_HIDE);
#endif
    }
}
