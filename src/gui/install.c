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
#endif
};
#define KIT_FILE_COUNT ((int)(sizeof(files)/sizeof(*files)))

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
#if defined(_WIN32) && (defined(WK_SETUP) || defined(WK_INSTALL_TEST_WIN32))
static int installExitCode=1;

int WkInstallExitCode(void)
{
    return installExitCode;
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
    DWORD n=GetTempPathA(sizeof(tracePath),tracePath);
    if (!n || n>sizeof(tracePath)-sizeof("WINWDM-SETUP.LOG")) {
        tracePath[0]=0;
        return;
    }
    strcat(tracePath,"WINWDM-SETUP.LOG");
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

#if defined(_WIN32) && defined(WK_SETUP)
static BOOL unavailable(HWND w,const char *message)
{
    installExitCode=2;
    return error(w,message);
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
static BOOL emptyFolder(const char *dir)
{
    char pattern[PATH_CAP];
    struct find_t item;
    unsigned attr, result;
    if (_dos_getfileattr(dir,&attr) || !(attr & _A_SUBDIR)) return FALSE;
    wsprintf(pattern,"%s\\*.*",dir);
    result=_dos_findfirst(pattern,_A_RDONLY|_A_HIDDEN|_A_SYSTEM|_A_SUBDIR|_A_ARCH,&item);
    if (result) return result==18 || result==2;
    do {
        if (strcmp(item.name,".") && strcmp(item.name,"..")) {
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
    }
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

static BOOL removeKitStages(const char *dir)
{
    char target[PATH_CAP], stage[PATH_CAP];
    int i;
    for (i=0;i<KIT_FILE_COUNT;++i) {
        wsprintf(target,"%s\\%s",dir,files[i]);
        stagedPath(stage,target);
        if (!removeStage(stage)) return FALSE;
    }
    wsprintf(stage,"%s\\KIT.N16",dir);
    return removeStage(stage);
}

static BOOL readCngId(const char *path,char *id)
{
    FILE *f=fopen(path,"rb");
    size_t n;
    char *colon, *hex;
    BOOL ok;
    if (!f) return FALSE;
    n=fread(id,1,CNG_ID_CAP,f);
    ok=!ferror(f) && n<CNG_ID_CAP;
    fclose(f);
    if (!ok) return FALSE;
    id[n]=0;
    for (colon=id; *colon>='0' && *colon<='9'; ++colon) {}
    if (colon==id || *colon!=':' || n-(size_t)(colon-id)!=65 || strlen(colon+1)!=64)
        return FALSE;
    for (hex=colon+1; *hex; ++hex)
        if (!strchr("0123456789ABCDEF",*hex)) return FALSE;
    return TRUE;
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

static BOOL removeCng(const char *dir)
{
    char receipt[PATH_CAP], target[PATH_CAP], wanted[CNG_ID_CAP], actual[CNG_ID_CAP];
    HANDLE file;
    wsprintf(receipt,"%s\\RDCCNG.ID",dir);
    if (cngAbsent(receipt)) return TRUE;
    if (!readCngId(receipt,wanted) || !systemDriverPath(target,"RDCCNG.SYS")) return FALSE;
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

static BOOL placeCng(const char *dir,char *source,char *leaf,BOOL *placed)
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
    if (!cngAbsent(receipt)) {
        if (!readCngId(receipt,actual) || strcmp(actual,wanted)) return FALSE;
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
    wsprintf(stage,"%s\\RDCCNG.NEW",dir);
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
    if (!ok || !cngMatches(stage,wanted)) {
        remove(stage);
        return FALSE;
    }
    ok=TRUE;
    if (newReceipt) {
        DWORD size=(DWORD)strlen(wanted);
        file=CreateFileA(receipt,GENERIC_WRITE,0,NULL,CREATE_NEW,0,NULL);
        if (file==INVALID_HANDLE_VALUE) {
            remove(stage);
            return FALSE;
        }
        ok=WriteFile(file,wanted,size,&written,NULL) && written==size;
        if (!CloseHandle(file)) ok=FALSE;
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
    return WkService(driver,install);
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
 * UTF-16, and the ANSI calls would convert them through the code page. */
static const WCHAR arpUninstallW[]={'U','n','i','n','s','t','a','l','l','S','t','r','i','n','g',0};
static const WCHAR arpDisplayW[]={'D','i','s','p','l','a','y','N','a','m','e',0};
static const WCHAR arpPublisherW[]={'P','u','b','l','i','s','h','e','r',0};
static const WCHAR *const arpValuesW[3]={arpUninstallW,arpDisplayW,arpPublisherW};
static BOOL arpExisted;
static BOOL arpPriorHad[3];
static DWORD arpPriorType[3],arpPriorSize[3];   /* exact type and bytes */
static BYTE arpPrior[3][PATH_CAP*2];

static BOOL saveUninstaller(void)
{
    HKEY key;
    LONG result=ERROR_SUCCESS;
    int i;

    for (i=0;i<3;++i) arpPriorHad[i]=FALSE;
    result=RegOpenKeyExA(HKEY_LOCAL_MACHINE,arpKey,0,KEY_QUERY_VALUE,&key);
    arpExisted=result==ERROR_SUCCESS;
    if (!arpExisted) return result==ERROR_FILE_NOT_FOUND;
    for (i=0;i<3;++i) {
        DWORD size=sizeof(arpPrior[i]);
        result=RegQueryValueExW(key,arpValuesW[i],NULL,&arpPriorType[i],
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
    int i;

    if (!arpExisted) return deleteUninstallerKey();
    /* Setup never creates Diagnostics; an existing Trace value stays. */
    result=RegOpenKeyExA(HKEY_LOCAL_MACHINE,arpKey,0,KEY_SET_VALUE,&key);
    if (result!=ERROR_SUCCESS) return FALSE;
    for (i=0;i<3;++i) {
        if (arpPriorHad[i])
            result=RegSetValueExW(key,arpValuesW[i],0,arpPriorType[i],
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

static const char previousStamp[]="1.5\r\n" KIT_TITLE;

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
    unsigned attributes;
    BOOL prefix;
    if (!paths(dir,path,manifest)) return WK_KIT_ABSENT;
    if (!owned(manifest)) {
        if (!cngAbsent(manifest)) return WK_KIT_UNSUPPORTED;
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
        if (bytes==sizeof(previousStamp)-1 && !memcmp(version,previousStamp,bytes))
            return WK_KIT_UPGRADE;
    } else prefix=cngAbsent(path);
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

static BOOL upgradeRenameClear(const char *dir)
{
    HKEY key;
    char pending[4096], prefix[PATH_CAP];
    const char *entry, *end;
    DWORD bytes=sizeof(pending), type;
    LONG status=RegOpenKeyExA(HKEY_LOCAL_MACHINE,
        "System\\CurrentControlSet\\Control\\Session Manager",0,KEY_QUERY_VALUE,&key);
    if (status==ERROR_FILE_NOT_FOUND) return TRUE;
    if (status!=ERROR_SUCCESS) return FALSE;
    status=RegQueryValueExA(key,"PendingFileRenameOperations",NULL,&type,(BYTE *)pending,&bytes);
    RegCloseKey(key);
    if (status==ERROR_FILE_NOT_FOUND) return TRUE;
    if (status!=ERROR_SUCCESS || type!=REG_MULTI_SZ || bytes>sizeof(pending)) return FALSE;

    wsprintf(prefix,"%s\\",dir);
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
    }
    return TRUE;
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

static BOOL moveStage(char *stage,char *target)
{
    DWORD status;
    char volume[]="\\\\.\\C:";
    if (MoveFileExA(stage,target,MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
        return TRUE;
    status=GetLastError();
    WK_TRACE("upgrade move with write-through",target,status);
    if (status!=ERROR_INVALID_PARAMETER && status!=ERROR_NOT_SUPPORTED &&
        status!=ERROR_CALL_NOT_IMPLEMENTED)
        return FALSE;
    if (!MoveFileExA(stage,target,MOVEFILE_REPLACE_EXISTING)) {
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

static BOOL refreshKitFile(const char *source,char *target,BOOL *changed)
{
    char stage[PATH_CAP];
    stagedPath(stage,target);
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

static BOOL upgradeSpace(const char *target,const char *source,DWORD cluster,DWORD *free)
{
    char stage[PATH_CAP];
    DWORD old, staged, needed;
    stagedPath(stage,target);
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

static BOOL refreshKit(const char *dir,char *source,char *leaf,BOOL *driverChanged)
{
    typedef BOOL (WINAPI *DISK_SPACE)(LPCSTR,DWORD *,DWORD *,DWORD *,DWORD *);
    DISK_SPACE diskSpace=(DISK_SPACE)(void (*)(void))GetProcAddress(
        GetModuleHandleA("KERNEL32.DLL"),"GetDiskFreeSpaceA");
    static const int order[]={2,0,1,3,4,5};
    char target[PATH_CAP], system[PATH_CAP], root[]="C:\\";
    unsigned i, j, recorded, approximate;
    DWORD sectors, sectorSize, freeClusters, total, cluster;
    unsigned defaultLevel=WkSetupNtPolicy(GetVersion(),"")->wdmDefault;
    const char *stem=NULL, *fallback=NULL;
    BOOL preflight;

    if (!WkReadLevels(&recorded,&approximate)) return FALSE;
    wsprintf(target,"%s\\WINWDM.SYS",dir);
    for (j=0;j<WK_TARGET_COUNT;++j) {
        unsigned level=WkTargets[j].version;
        if (level<0x100 || level>0x120) continue;
        if (level==recorded || (!fallback && level==defaultLevel))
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
    if (systemDriverPath(system,"WDMHOST.SYS") && !cngAbsent(system) &&
        !bundledHost(source,leaf))
        WK_TRACE("upgrade left differing host",system,0);

    root[0]=dir[0];
    if (dir[1]!=':' || !diskSpace || !diskSpace(root,&sectors,&sectorSize,&freeClusters,&total) ||
        !sectors || !sectorSize || sectors>0xffffffffUL/sectorSize) return FALSE;
    cluster=sectors*sectorSize;
    for (preflight=TRUE;;preflight=FALSE) {
        for (i=0;i<sizeof(order)/sizeof(*order);++i) {
            int file=order[i];
            wsprintf(target,"%s\\%s",dir,files[file]);
            if (file==0) wsprintf(leaf+1,"%s.SYS",stem);
            else strcpy(leaf+1,files[file]);
            if (preflight) {
                if (!upgradeSpace(target,source,cluster,&freeClusters)) {
                    WK_TRACE("upgrade space check failed",target,GetLastError());
                    return FALSE;
                }
            } else if (!refreshKitFile(source,target,file==0 ? driverChanged : NULL))
                return FALSE;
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
    BOOL ok, oldVersion=stampMatches(target,previousStamp,sizeof(previousStamp)-1);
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
    BOOL driverChanged=FALSE;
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
    if (approximate==2 && !bundledHost(source,leaf))
        return unavailable(w,"The installed WDMHOST.SYS cannot be verified for WDM 6.00. Remove the kit and install this one.");
#ifdef WK_INSTALL_TRACE
    if (approximate==2) startInstallTrace();
#endif
    if (upgrade) {
        BOOL refreshed;
#ifdef WK_UPGRADE_TRACE
        startUpgradeTrace();
#endif
        WK_TRACE("upgrade from 1.5",kitStamp,0);
        if (!upgradeServiceMatches(driver))
            return unavailable(w,"Setup could not verify the installed WdmKit service.");
        if (!upgradeRenameClear(dir))
            return unavailable(w,"Restart Windows before upgrading RDC WinWDM.");
        if (!upgradeProgramsClosed(dir,to)) {
            char message[PATH_CAP+64];
            wsprintf(message,"Close %s before upgrading RDC WinWDM.",strrchr(to,'\\')+1);
            return unavailable(w,message);
        }
        refreshed=refreshKit(dir,source,leaf,&driverChanged);
        if (driverChanged) WK_TRACE("upgrade restart required",driver,0);
        if (!refreshed) return unavailable(w,upgradeError);
        if (!wdmLevel && approximate<0) goto commitUpgrade;
    }
    if (maintenance) {
        if (levelsKept) {
            if (!silentInstall)
                MessageBox(w,"Setup kept the existing WDMHOST levels. Use HOSTCTL to change them.",KIT_TITLE,MB_OK);
        } else {
            if (nt4 && wdm600 && !placeCng(dir,source,leaf,&cngPlaced))
                return upgrade ? unavailable(w,cngError) : error(w,cngError);
            if (!changeLevels(approximate==2 ? option600Path : optionPath,wdmLevel,
                              approximate,owned(optionPath),owned(option600Path))) {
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
        if (upgrade) {
            if (!commitKitVersion(versionPath)) return unavailable(w,upgradeError);
            if (driverChanged && !silentInstall)
                MessageBox(w,"Restart Windows to load the updated WINWDM.SYS.",KIT_TITLE,MB_OK);
        } else if (!removeKitStages(dir)) {
            return unavailable(w,"A kit file is still in use. Close it and retry.");
        }
        goto installed;
    }
#endif
    if (mkdir(dir) && !emptyFolder(dir))
        return error(w,"Setup needs an empty WINWDM folder under Windows.");
    for (i=0;i<KIT_FILE_COUNT;++i) {
        if (i==0) wsprintf(leaf+1,"%s%s",WkTargets[selection].stem,strrchr(KERNEL_FILE,'.'));
        else strcpy(leaf+1,files[i]);
        wsprintf(to,"%s\\%s",dir,files[i]);
        if (!copy(source,to)) goto failed;
        ++written;
    }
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
    f=fopen(versionPath,"wb");
    if (!f) goto failed;
    versionWritten=TRUE;
    i=(fwrite(kitStamp,1,sizeof(kitStamp)-1,f)==sizeof(kitStamp)-1);
    if (fclose(f) || !i) goto failed;
    if (nt4 && wdm600 && !placeCng(dir,source,leaf,&cngPlaced)) {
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
    if (hasAddRemovePrograms() && !registerUninstaller(dir,&arpOpened))
        goto failed;
#else
    (void)wdmLevel;
#endif
#if defined(_WIN32) && defined(WK_SETUP)
installed:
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
#if defined(_WIN32) && defined(WK_SETUP)
    if (!maintenance)
#endif
    rmdir(dir);
    return error(w,why);
}

BOOL WkUninstall(HWND w)
{
    char dir[PATH_CAP],driver[PATH_CAP],manifest[PATH_CAP],to[PATH_CAP]; int i;
#ifdef _WIN32
    /* The Win32 wizard is the NT service's (driverChange); Windows 95, 98
     * and Me are DESKTOP's, whose removal retires the log (record 0093). */
    if (GetVersion() & 0x80000000UL)
        return error(w,"This removal is for Windows NT. On Windows 95, 98 and Me, use Add/Remove Programs.");
#endif
    if (!paths(dir,driver,manifest) || !owned(manifest))
        return error(w,"Cannot verify the installed kit.");
    if (!driverChange(driver,FALSE)) return error(w,"Could not unregister the driver. Close RDC WinWDM Info and retry.");
#ifdef _WIN32
    if ((GetVersion() & 0xffUL)==4 && !removeCng(dir))
        return error(w,"Uninstall could not remove RDCCNG.SYS. Run Uninstall again to retry.");
    if (!WkClearPendingLevels()) return error(w,"Could not remove the pending reported levels.");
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
    for (i=0;i<KIT_FILE_COUNT;++i) {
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
    rmdir(dir);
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
#else
        char command[PATH_CAP+26];
        wsprintf(command,"COMMAND.COM /C DEL %s",file);
        WinExec(command,SW_HIDE);
#endif
    }
}
