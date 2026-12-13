#include "kit.h"
#include "wkrt.h"
#include <string.h>
#if defined(_WIN32) && defined(WK_SETUP)
#include "../include/wkwdfroute_reg.h"
#endif

extern BOOL WkGroup(HWND,const char *,BOOL,BOOL);
#ifdef _WIN32
#define KERNEL_FILE "WINWDM.SYS"
#else
#define KERNEL_FILE "WINWDM.386"
#endif
static const char *files[]={KERNEL_FILE,"INFO.EXE","UNINST.EXE"
#ifdef _WIN32
    ,"HOSTCTL.EXE"
    /* RDC INF Converter, copied from the top of the kit, the folder above
     * this wizard's (design record 0111, section 14). It is a Win32
     * program: the Windows 3.x wizard does not place it. */
    ,"INFCONV.EXE","INFCONVC.EXE"
#endif
};
#define KIT_FILE_COUNT ((int)(sizeof(files)/sizeof(*files)))
#ifdef _WIN32
#define KIT_TOP_FILES 2  /* the last entries of files[], at the kit's top */
#else
#define KIT_TOP_FILES 0
#endif
#define NDIS6_LEVEL 0x614

#ifdef WK_NDIS
#ifndef _WIN32
#error The NDIS component is offered on NT 3.x only; Windows 3.x has no NDIS host before release 2 (question 298).
#endif
/* The optional NDIS component on NT 3.1 to 3.51 (design record 0031,
 * section 3.5; question 294): the two translators and the INF the system's
 * network setup installs them from, in the kit's NDIS folder; and the host,
 * WKNDIS.SYS, in System32\Drivers, the one path the NT driver host loads it
 * from (design record 0030, section 3.2). */
static const char *ndisFiles[]={"OEMSETUP.INF","WKNDIS3.SYS","WKNDIS31.SYS"};
#define NDIS_HOST "WKNDIS.SYS"
#define NDIS_STAGED "WKNDIS.TMP"
/* The NDIS 6.20 choice (design record 0117): the NDIS 6 layer WKNDIS6.SYS
 * beside the host in System32\Drivers, where the driver host loads it, and
 * NDIS620.ID in the kit's NDIS folder, the record of the layer the kit
 * placed: its size and SHA-256, and whether the placement is pending (the
 * record written, the move perhaps not made) or done. */
#include "rtsha256.h"
#define NDIS6_LAYER "WKNDIS6.SYS"
#define NDIS6_CNG "RDCCNG.SYS"
#define NDIS6_CNG_STAGE "RDCCNG.NEW"
#define NDIS6_MARK "NDIS620.ID"
/* The layer's scratch names, fixed and the kit's alone: the staged copy in
 * the kit's NDIS folder, the private name a removal moves the layer to in
 * its own folder, and the record's next version beside the record. A
 * staged copy or a private name is recorded before it is made, so that a
 * run stopped at any step leaves no file that no record names; the record's
 * next version is deleted when the next run settles (ndis6Settle). */
#define NDIS6_STAGE_NAME "WKNDIS6.NEW"
#define NDIS6_AWAY_NAME "WKNDIS6.OLD"
#define NDIS6_MARK_NEXT "NDIS620.NEW"
#define NDIS6_MARK_HEAD "WINWDM NDIS 6.20 layer 2\r\n"
#endif
#if defined(WK_NDIS) || (defined(_WIN32) && defined(WK_SETUP))
static BOOL systemDriverPath(char *path,const char *name)
{
    int n=GetWindowsDirectory(path,PATH_CAP);
    if (!n || n>PATH_CAP-32) return FALSE;
    strcat(path,"\\SYSTEM32\\DRIVERS\\");
    strcat(path,name);
    return TRUE;
}
#endif
#ifdef WK_WPA
#ifndef _WIN32
#error The WPA component is offered on NT 3.x only; Windows 3.x has no supplicant before release 2 (record 0036, section 3.14).
#endif
/* The optional WPA supplicant component on NT 3.1 to 3.51 (record 0036,
 * section 3.13; question 482): the programs RDCWPA3.EXE (the Program
 * Manager client, design record 0126, section 9) and WKWPASVC.EXE in the
 * kit's NDIS folder, the service created stopped by WKWPASVC.EXE's "reg",
 * which also makes the Supplicant key with its security descriptor (section
 * 3.8). */
static const char *wpaFiles[]={"RDCWPA3.EXE","WKWPASVC.EXE"};
/* The window an earlier kit installed in RDCWPA3.EXE's place; removed with
 * the component. */
#define WPA_OLD_WINDOW "WKWPA.EXE"
#define WPA_KEY "SOFTWARE\\WINWDM\\Supplicant"

/* Runs "<dir>\<name>" <arg> and waits for it, answering its exit code, or -1
 * when it could not be started. The command line quotes the path, so a space
 * in the folder does not split it. */
static int execWait(const char *dir,const char *name,const char *arg)
{
    char command[PATH_CAP+16];
    char image[PATH_CAP];
    STARTUPINFOA startup;
    PROCESS_INFORMATION child;
    DWORD code;
    wsprintf(image,"%s\\%s",dir,name);
    wsprintf(command,"\"%s\" %s",image,arg);
    memset(&startup,0,sizeof(startup));
    startup.cb=sizeof(startup);
    if (!CreateProcessA(image,command,NULL,NULL,FALSE,0,NULL,NULL,&startup,&child)) return -1;
    CloseHandle(child.hThread);
    WaitForSingleObject(child.hProcess,INFINITE);
    if (!GetExitCodeProcess(child.hProcess,&code)) code=(DWORD)-1;
    CloseHandle(child.hProcess);
    return (int)code;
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

#ifdef WK_WPA
/* Whether the key exists: the standalone setup refuses a Supplicant key
 * already there, and so must this wizard, before it writes a WPA file, so
 * that a later failure's rollback deletes only the key this run made, not a
 * previous install's saved networks. */
static BOOL regKeyExists(HKEY root,const char *key)
{
    HKEY h;
    LONG r=RegOpenKeyExA(root,key,0,KEY_READ,&h);
    if (r==ERROR_SUCCESS) RegCloseKey(h);
    return r==ERROR_SUCCESS;
}
#endif
static const char marker[]="WINWDM software driver 1\r\n";

static BOOL silentInstall;
#if defined(_WIN32) && defined(WK_SETUP)
static int installExitCode=1;

int WkInstallExitCode(void)
{
    return installExitCode;
}
#endif
#ifdef WK_INSTALL_TRACE
/* Keep the trace outside the kit folder that rollback removes. */
static char tracePath[PATH_CAP];
static FILE *traceLog;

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

void WkInstallTrace(const char *step,const char *detail,DWORD status)
{
    char line[2*PATH_CAP+200];
    UINT n;
    if (!tracePath[0]) return;
    if (!traceLog) traceLog=fopen(tracePath,"wt");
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
#ifdef WK_INSTALL_TRACE
    finishInstallTrace(msg);
#endif
    if (!silentInstall) MessageBox(w,msg,KIT_TITLE,MB_ICONEXCLAMATION|MB_OK);
    return FALSE;
}

#if defined(_WIN32) && defined(WK_SETUP)
static BOOL unavailable(HWND w,const char *message)
{
    installExitCode=2;
    return error(w,message);
}
#endif

#ifdef WK_NDIS
static void showAdapterNote(HWND w,const char *ndisdir)
{
    /* Wording approval: roadmap question 566. */
    char note[PATH_CAP+128];
    if (silentInstall) return;
    wsprintf(note,"To use a hosted network adapter, add it in Control Panel, Network: Add Adapter, <Other>, and give the folder %s.",ndisdir);
    MessageBox(w,note,KIT_TITLE,MB_OK);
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
#ifdef _WIN32
/* NtSetInformationFile with FileDispositionInformation (class 13 of the
 * DDK's FILE_INFORMATION_CLASS; the DDK's ZwSetInformationFile), exported
 * by NTDLL.DLL from NT 3.1: on a handle opened with DELETE access, the file
 * that handle has open is deleted when the handle is closed, whatever name
 * it has then. Win32 on NT 3.x and 4.0 has no call that deletes the file a
 * handle has open; DeleteFile takes a name, which another file can take
 * between a check and the deletion. Kept outside the NDIS component's code,
 * so that Setup and Uninstall import the same names with and without it
 * (scripts/imports/nt3-setup.exe.allow, nt3-uninst.exe.allow). */
typedef LONG (WINAPI *NDIS6_SET_INFORMATION)(HANDLE,void *,void *,DWORD,int);
BOOL WkDeleteOpen(HANDLE h)
{
    NDIS6_SET_INFORMATION set;
    /* IO_STATUS_BLOCK: a status or pointer, and a ULONG_PTR. */
    union { DWORD words[4]; void *pointers[2]; } status;
    unsigned char disposition=1;
    HMODULE ntdll=GetModuleHandleA("NTDLL.DLL");
    if (!ntdll) return FALSE;
    set=(NDIS6_SET_INFORMATION)GetProcAddress(ntdll,"NtSetInformationFile");
    return set && set(h,&status,&disposition,1,13)>=0;
}
#endif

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

static BOOL versionMatch(const char *path)
{
    FILE *f=fopen(path,"rb");
    char version[sizeof(kitStamp)];
    size_t bytes;
    if (!f) return FALSE;
    bytes=fread(version,1,sizeof(version),f);
    fclose(f);
    return bytes==sizeof(version)-1 && !memcmp(version,kitStamp,bytes);
}

/* An owned kit whose KIT.VER is not this release's stamp was installed
 * before the rename or is another version: Setup does not maintain it. */
BOOL WkUnsupportedKit(void)
{
    char dir[PATH_CAP], path[PATH_CAP], manifest[PATH_CAP];
    if (!paths(dir,path,manifest) || !owned(manifest)) return FALSE;
    wsprintf(path,"%s\\KIT.VER",dir);
    return !versionMatch(path);
}

BOOL WkInstalledComponents(BOOL *ndis, BOOL *wpa)
{
    char dir[PATH_CAP], path[PATH_CAP], manifest[PATH_CAP];
    *ndis=*wpa=FALSE;
    if (!paths(dir,path,manifest) || !owned(manifest)) return FALSE;
    wsprintf(path,"%s\\KIT.VER",dir);
    if (!versionMatch(path)) return FALSE;
    wsprintf(path,"%s\\NDIS\\OEMSETUP.INF",dir);
    *ndis=access(path,0)==0;
    wsprintf(path,"%s\\NDIS\\WKWPASVC.EXE",dir);
    *wpa=access(path,0)==0;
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
    static const char relative[]="..\\HOST\\WDMHOST.SYS";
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
    if (leaf-source+sizeof(relative)>=PATH_CAP) return FALSE;
    memcpy(bundled,source,leaf-source+1);
    strcpy(bundled+(leaf-source)+1,relative);
    return sameImage(system,bundled);
}

#ifdef WK_NDIS
static BOOL readableImage(const char *path)
{
    unsigned char byte;
    FILE *in=fopen(path,"rb");
    BOOL ok;
    if (!in) return FALSE;
    ok=fread(&byte,1,1,in)==1 && !ferror(in);
    fclose(in);
    return ok;
}

static BOOL ndis6Payload(const char *source,const char *leaf,const char *dir,BOOL installed)
{
    char payload[PATH_CAP], target[PATH_CAP];
    unsigned i;
    memcpy(payload,source,leaf-source+1);
    strcpy(payload+(leaf-source)+1,NDIS6_LAYER);
    if (!readableImage(payload)) return FALSE;
    for (i=0;i<sizeof(ndisFiles)/sizeof(ndisFiles[0]);++i) {
        strcpy(payload+(leaf-source)+1,ndisFiles[i]);
        wsprintf(target,"%s\\NDIS\\%s",dir,ndisFiles[i]);
        if (installed ? !sameImage(target,payload) : !readableImage(payload)) return FALSE;
    }
    strcpy(payload+(leaf-source)+1,NDIS_HOST);
    if (!systemDriverPath(target,NDIS_HOST)) return FALSE;
    if (installed) return sameImage(target,payload);
    {
        unsigned attributes, status=_dos_getfileattr(target,&attributes);
        return readableImage(payload) && (status==ERROR_FILE_NOT_FOUND || status==ERROR_PATH_NOT_FOUND);
    }
}
#endif

static BOOL changeLevels(const char *optionPath,unsigned wdm,unsigned ndis,int optIn,
                         BOOL ownedApproximate,BOOL owned600,BOOL (*finish)(void *),void *context)
{
    BOOL marked=FALSE;
    if (optIn>=0 && !owned(optionPath) && !writeOptionMarker(optionPath,&marked)) {
        if (marked && remove(optionPath))
            WK_TRACE("remove incomplete level marker",optionPath,GetLastError());
        return FALSE;
    }
    if (!WkChangeLevels(wdm,ndis,optIn,ownedApproximate,owned600,finish,context)) {
        unsigned savedWdm, savedNdis, savedApproximate;
        /* If the choice could not be rolled back, leave its proof for retry. */
        if (marked && WkReadLevels(&savedWdm,&savedNdis,&savedApproximate) &&
            (!optIn || savedApproximate!=(unsigned)optIn) && remove(optionPath))
            WK_TRACE("remove level marker",optionPath,GetLastError());
        return FALSE;
    }
    return TRUE;
}

#ifdef WK_NDIS
static BOOL networkClear(void)
{
    static const char *const keys[]={
        "System\\CurrentControlSet\\Services\\WKNDIS3",
        "System\\CurrentControlSet\\Services\\WKNDIS31"
    };
    unsigned i;
    for (i=0;i<sizeof(keys)/sizeof(keys[0]);++i) {
        HKEY key;
        LONG result=RegOpenKeyExA(HKEY_LOCAL_MACHINE,keys[i],0,KEY_READ,&key);
        if (result==ERROR_SUCCESS) RegCloseKey(key);
        if (result!=ERROR_FILE_NOT_FOUND) return FALSE;
    }
    return TRUE;
}
#endif
#endif

#ifdef WK_NDIS
static const char ndis6There[]="WKNDIS6.SYS is already in the system's DRIVERS folder. Remove it, or choose NDIS 5.0 or 5.1, then run Setup again.";
/* Draft wording for the maintainers. */
static const char ndis6Unsure[]="Setup could not check WKNDIS6.SYS in the system's DRIVERS folder against the kit's record of it, NDIS\\NDIS620.ID in the kit's folder. Check that both can be read, then retry.";
/* Draft wording for the maintainers. */
static const char ndis6StageThere[]="NDIS\\WKNDIS6.NEW in the kit's folder is not the kit's. Remove it, or choose NDIS 5.0 or 5.1, then run Setup again.";
/* Draft wording for the maintainers. */
static const char ndis6CngThere[]="RDCCNG.SYS is already in the system's DRIVERS folder. Remove it, or choose NDIS 5.0 or 5.1, then run Setup again.";
static const char ndis6CngRetry[]="Setup could not place or remove RDCCNG.SYS in the system's DRIVERS folder. Close any program using it and retry.";
static const char ndis6InUse[]="WKNDIS6.SYS in the system's DRIVERS folder is in use. Restart Windows, then run Setup again.";

#define NDIS6_NONE 0
#define NDIS6_OWNED 1
#define NDIS6_UNSURE 2
/* A pending record whose staged copy is still there, as recorded: the move
 * was not made, so a WKNDIS6.SYS in the layer's place is not the kit's. */
#define NDIS6_STAGED 3
/* A removing record whose layer is at the private name it records. */
#define NDIS6_AWAY 4
/* ndis6Take's answers besides NDIS6_NONE and NDIS6_UNSURE: the file is
 * deleted; the file is the one recorded but in use, left at its path. */
#define NDIS6_GONE 5
#define NDIS6_KEPT 6
/* ndis6ReadRecord's answers besides 0 (none) and 1 (read). */
#define NDIS6_MALFORMED (-1)
#define NDIS6_UNREADABLE (-2)
/* The record's states: the layer placed; a placement recorded before its
 * move, the staged copy named; a removal recorded before the layer is moved
 * to a private name in its own folder, that name recorded; a placement whose
 * move was not made, its staged copy named, recorded before that copy is
 * deleted, so that the record stays while the copy does and the layer's
 * place, which holds nothing of the kit's, is never looked at. */
#define NDIS6_PLACED 0
#define NDIS6_PENDING 1
#define NDIS6_REMOVING 2
#define NDIS6_DISCARDING 3

typedef struct {
    int state;
    unsigned long size;
    char sha[65];
    char stage[16];
    char cngPhase;
    unsigned long cngSize;
    char cngSha[65];
} NDIS6_RECORD;

/* The identity of a file of no bytes, what the staged name holds once it is
 * made and before its copy is written, so that a discarding record written
 * for it before then is in the kit's form. */
static const char ndis6EmptySha[]="E3B0C44298FC1C149AFBF4C8996FB92427AE41E4649B934CA495991B7852B855";

/* The staged copy this run made, its identity once it is known, and whether
 * this run moved it into the layer's place, for ndis6Undo. */
static char ndis6Staged[PATH_CAP];
static NDIS6_RECORD ndis6StagedId;
static BOOL ndis6StagedKnown;
static BOOL ndis6Moved;
/* The receipt's layer state survives a stop. These flags are only for
 * rolling back changes made by the current call. */
static BOOL ndis6CngOnly;
static BOOL ndis6CngMoved;

static BOOL ndis6Paths(const char *dir,char *layer,char *mark,char *ndisdir)
{
    int n=GetWindowsDirectory(layer,PATH_CAP);
    if (!n || n>PATH_CAP-32) return FALSE;
    strcat(layer,"\\SYSTEM32\\DRIVERS\\" NDIS6_LAYER);
    wsprintf(ndisdir,"%s\\NDIS",dir);
    wsprintf(mark,"%s\\" NDIS6_MARK,ndisdir);
    return TRUE;
}

/* The folder a path is in. */
static void ndis6Folder(const char *path,char *folder)
{
    char *slash;
    strcpy(folder,path);
    slash=strrchr(folder,'\\');
    if (slash) *slash=0;
}

/* Whether nothing is at a path: the attribute query answers that the file
 * or its folder is not found. Any other failure (a denial) is not proof of
 * absence. */
static BOOL ndis6Absent(const char *path)
{
    unsigned attrib, found=_dos_getfileattr(path,&attrib);
    return found==2 || found==3;
}

static BOOL ndis6OpenIdentity(HANDLE h,unsigned long *size,char sha[65]);

/* A file's size and SHA-256 (r), read through one handle that shares no
 * writing. FALSE when it cannot be read; *missing says whether it is not
 * there at all, only when the system says the file or its folder is not
 * found. */
static BOOL ndis6Identity(const char *path,NDIS6_RECORD *r,BOOL *missing)
{
    HANDLE h=CreateFileA(path,GENERIC_READ,1,NULL,OPEN_EXISTING,0,NULL);
    BOOL ok;
    *missing=FALSE;
    if (h==INVALID_HANDLE_VALUE) { *missing=ndis6Absent(path); return FALSE; }
    ok=ndis6OpenIdentity(h,&r->size,r->sha);
    CloseHandle(h);
    return ok;
}

/* The next line of the record's text, without its CR LF; NULL at the end. */
static char *ndis6Line(char **text)
{
    char *line=*text, *end;
    if (!line) return NULL;
    end=strstr(line,"\r\n");
    if (!end) { *text=NULL; return *line ? line : NULL; }
    *end=0;
    *text=end+2;
    return line;
}

/* Whether a name is the scratch name a record in this state names: the
 * private name for a removal, the staged copy's name otherwise. */
static BOOL ndis6StageName(const char *stage,int state)
{
    return !stricmp(stage,state==NDIS6_REMOVING ? NDIS6_AWAY_NAME : NDIS6_STAGE_NAME);
}

/* 0 when there is no record, 1 when it was read, NDIS6_MALFORMED when it
 * is not in the kit's form, NDIS6_UNREADABLE when it is there but cannot be
 * read (a sharing or access denial), which proves nothing either way. */
static int ndis6ReadRecord(const char *mark,NDIS6_RECORD *r)
{
    char text[240], *rest=text, *state, *size, *sha, *stage, *cng, *separator;
    FILE *f;
    size_t n, head=sizeof(NDIS6_MARK_HEAD)-1;
    unsigned long value=0;
    unsigned attrib, found;
    int bad;
    found=_dos_getfileattr(mark,&attrib);
    if (found==2 || found==3) return 0;
    if (found) return NDIS6_UNREADABLE;
    f=fopen(mark,"rb");
    if (!f) return NDIS6_UNREADABLE;
    n=fread(text,1,sizeof(text)-1,f);
    bad=ferror(f);
    if (fclose(f) || bad) return NDIS6_UNREADABLE;
    text[n]=0;
    /* A record longer than the kit writes, or with a NUL in it, is not the
     * kit's. */
    if (n==sizeof(text)-1 || strlen(text)!=n) return -1;
    if (n<head || memcmp(text,NDIS6_MARK_HEAD,head)) return -1;
    rest=text+head;
    state=ndis6Line(&rest); size=ndis6Line(&rest); sha=ndis6Line(&rest); stage=ndis6Line(&rest);
    if (!state || !size || !sha || !stage || !rest) return -1;
    if (!strcmp(state,"pending")) r->state=NDIS6_PENDING;
    else if (!strcmp(state,"placed")) r->state=NDIS6_PLACED;
    else if (!strcmp(state,"removing")) r->state=NDIS6_REMOVING;
    else if (!strcmp(state,"discarding")) r->state=NDIS6_DISCARDING;
    else return -1;
    if (!*size || strlen(size)>9) return -1;
    for (;*size;++size) { if (*size<'0' || *size>'9') return -1; value=value*10+(unsigned long)(*size-'0'); }
    r->size=value;
    /* The SHA-256 as ndis6Identity writes it: 64 upper-case hex digits. */
    if (strlen(sha)!=64) return -1;
    for (value=0;value<64;++value)
        if (!((sha[value]>='0' && sha[value]<='9') || (sha[value]>='A' && sha[value]<='F'))) return -1;
    strcpy(r->sha,sha);
    /* The name is "-" or the scratch name of the state: a pending or
     * discarding record's staged copy in the kit's NDIS folder, a removing
     * record's private name in the layer's folder; nothing else. Each
     * always names one, the placed record none. */
    if (strcmp(stage,"-") && (strlen(stage)>=sizeof(r->stage) || !ndis6StageName(stage,r->state))) return -1;
    if ((r->state==NDIS6_PLACED)!=!strcmp(stage,"-")) return -1;
    strcpy(r->stage,strcmp(stage,"-") ? stage : "");
    r->cngPhase=0;
    if (!*rest) return 1; /* The original layer-only record. */
    cng=ndis6Line(&rest);
    if (!cng || !rest || *rest || !*cng || !strchr("SPI",*cng) || cng[1]!=':') return -1;
    size=cng+2;
    separator=strchr(size,':');
    if (!separator || separator==size || separator-size>9 || *size=='0') return -1;
    sha=separator+1;
    if (strlen(sha)!=64) return -1;
    for (value=0;value<64;++value)
        if (!strchr("0123456789ABCDEF",sha[value])) return -1;
    value=0;
    for (;size<separator;++size) {
        if (*size<'0' || *size>'9') return -1;
        value=value*10+(unsigned long)(*size-'0');
    }
    r->cngPhase=*cng;
    r->cngSize=value;
    strcpy(r->cngSha,sha);
    return 1;
}

/* Flushes the file at its new name. Rename durability still needs a
 * power-cut reading on the target file system. */
static BOOL ndis6FlushName(const char *path)
{
    HANDLE h=CreateFileA(path,GENERIC_WRITE,0,NULL,OPEN_EXISTING,0,NULL);
    BOOL ok;
    if (h==INVALID_HANDLE_VALUE) return FALSE;
    ok=FlushFileBuffers(h);
    CloseHandle(h);
    return ok;
}

/* Writes the record whole as its next version (NDIS620.NEW beside it, made
 * new through one handle, never a file that is there) and moves that over
 * the record, so that a record is only ever the old one or the new one.
 * FALSE after the move, when the record cannot be flushed at its name,
 * leaves the new record: every caller stops there, as a run stopped after
 * the write does, and the next run settles what the record names; a
 * next version a stopped run left, a part of a record of the kit's form, is
 * deleted when the next run settles (ndis6NextIsKits). */
static BOOL ndis6WriteRecord(const char *ndisdir,const char *mark,int state,const NDIS6_RECORD *id,
                             const char *stage)
{
    static const char *const states[]={"placed","pending","removing","discarding"};
    char temporary[PATH_CAP], target[PATH_CAP], text[240];
    HANDLE f;
    DWORD written;
    int n;
    BOOL ok;
    wsprintf(temporary,"%s\\" NDIS6_MARK_NEXT,ndisdir);
    strcpy(target,mark);
    if ((unsigned)state>=sizeof(states)/sizeof(states[0]) || id->size>999999999UL ||
        id->sha[64] || (stage && strlen(stage)>=sizeof(id->stage)) ||
        (id->cngPhase && (!strchr("SPI",id->cngPhase) || !id->cngSize ||
                          id->cngSize>999999999UL || id->cngSha[64]))) return FALSE;
    n=snprintf(text,sizeof(text),"%s%s\r\n%lu\r\n%s\r\n%s\r\n",NDIS6_MARK_HEAD,states[state],id->size,id->sha,
               stage && *stage ? stage : "-");
    if (n<=0 || (size_t)n>=sizeof(text)) return FALSE;
    if (id->cngPhase) {
        size_t room=sizeof(text)-(size_t)n;
        int tail=snprintf(text+n,room,"%c:%lu:%s\r\n",id->cngPhase,id->cngSize,id->cngSha);
        if (tail<=0 || (size_t)tail>=room) return FALSE;
        n+=tail;
    }
    /* A file there that the settling left is not the kit's: not written over. */
    f=CreateFileA(temporary,GENERIC_WRITE,0,NULL,CREATE_NEW,0,NULL);
    if (f==INVALID_HANDLE_VALUE) return FALSE;
    /* The next version on the disk before it is moved over the record, and
     * the record flushed at its name after the move, so that the record is
     * on the disk before the file step that depends on it (record 0117). */
    ok=WriteFile(f,text,(DWORD)n,&written,NULL) && written==(DWORD)n && FlushFileBuffers(f);
    if (!CloseHandle(f) || !ok || !MoveFileExA(temporary,target,MOVEFILE_REPLACE_EXISTING)) {
        remove(temporary);
        return FALSE;
    }
    return ndis6FlushName(target);
}

/* Whether text[at..n) begins a field of least to most characters of the
 * set then CR LF (most 0: the literal set itself, then CR LF): advances at past
 * the field when it is whole; *end set when the text ends inside it. */
static BOOL ndis6Field(const char *text,size_t n,size_t *at,const char *set,size_t least,size_t most,BOOL *end)
{
    size_t i=*at, k=0;
    if (!most) {
        for (;set[k];++k,++i) {
            if (i==n) { *end=TRUE; return TRUE; }
            if (text[i]!=set[k]) return FALSE;
        }
    } else {
        for (;i<n && k<most && text[i] && strchr(set,text[i]);++i,++k) ;
        if (i==n) { *end=TRUE; return TRUE; }
        if (k<least) return FALSE;
    }
    if (i==n) { *end=TRUE; return TRUE; }
    if (text[i]!='\r') return FALSE;
    if (++i==n) { *end=TRUE; return TRUE; }
    if (text[i]!='\n') return FALSE;
    *at=i+1;
    return TRUE;
}

/* Whether a file at the record's next version is the kit's: what a run
 * stopped while it wrote one leaves, nothing at all or the start of a
 * record ndis6WriteRecord writes (its head, a state, the size as %lu
 * writes it, the SHA-256 and the scratch name of that state, each field in
 * turn). Any other file there is not the kit's and is left alone. 1 when
 * it is the kit's, 0 when not, -1 when it cannot be read (whose it is
 * cannot be told). */
static int ndis6NextIsKits(const char *path)
{
    static const char *const states[]={"placed","pending","removing","discarding"};
    static const char *const stages[]={"-",NDIS6_STAGE_NAME,NDIS6_AWAY_NAME,NDIS6_STAGE_NAME};
    char text[240];
    size_t n, head=sizeof(NDIS6_MARK_HEAD)-1;
    int bad, s;
    FILE *f=fopen(path,"rb");
    if (!f) return -1;
    n=fread(text,1,sizeof(text),f);
    bad=ferror(f);
    if (fclose(f) || bad) return -1;
    if (n==sizeof(text)) return 0;
    if (memcmp(text,NDIS6_MARK_HEAD,n<head ? n : head)) return 0;
    if (n<=head) return 1;
    for (s=0;s<4;++s) {
        size_t at=head, size;
        BOOL end=FALSE;
        if (!ndis6Field(text,n,&at,states[s],0,0,&end)) continue;
        if (end) return 1;
        size=at;
        /* No leading zero but in "0" itself. */
        if (size+1<n && text[size]=='0' && text[size+1]>='0' && text[size+1]<='9') continue;
        if (!ndis6Field(text,n,&at,"0123456789",1,9,&end) ||
            (!end && !ndis6Field(text,n,&at,"0123456789ABCDEF",64,64,&end)) ||
            (!end && !ndis6Field(text,n,&at,stages[s],0,0,&end))) continue;
        if (end || at==n) return 1;
        /* Optional companion field, including a write stopped inside it. */
        if (!text[at] || !strchr("SPI",text[at++])) continue;
        if (at==n) return 1;
        if (text[at++]!=':') continue;
        size=at;
        if (at<n && text[at]=='0') continue;
        while (at<n && at-size<9 && text[at]>='0' && text[at]<='9') ++at;
        if (at==n) return 1;
        if (at==size || text[at++]!=':') continue;
        if (ndis6Field(text,n,&at,"0123456789ABCDEF",64,64,&end) && (end || at==n)) return 1;
    }
    return 0;
}

/* Whether the file is the one the record names, by its bytes. A file of
 * the same bytes put at the path between runs is outside the design (record
 * 0117, "What this design guards against"). */
static int ndis6Matches(const char *path,const NDIS6_RECORD *r)
{
    NDIS6_RECORD found;
    BOOL missing;
    if (!ndis6Identity(path,&found,&missing)) return missing ? NDIS6_NONE : NDIS6_UNSURE;
    return found.size==r->size && !strcmp(found.sha,r->sha) ? NDIS6_OWNED : NDIS6_NONE;
}

/* The size and SHA-256 of the file a handle has open, read through it. */
static BOOL ndis6OpenIdentity(HANDLE h,unsigned long *size,char sha[65])
{
    static const char digits[]="0123456789ABCDEF";
    char data[2048];
    unsigned char digest[32];
    WK_SHA256 sum;
    DWORD n;
    int i;
    WkSha256Start(&sum);
    *size=0;
    for (;;) {
        if (!ReadFile(h,data,sizeof(data),&n,NULL)) return FALSE;
        if (!n) break;
        WkSha256Add(&sum,data,n);
        *size+=n;
    }
    WkSha256End(&sum,digest);
    for (i=0;i<32;++i) { sha[2*i]=digits[digest[i]>>4]; sha[2*i+1]=digits[digest[i]&15]; }
    sha[64]=0;
    return TRUE;
}

/* Deletes the file at path only while it is the one r names, never a file
 * put there after a check: it is first moved to its private name in its own
 * folder (WKNDIS6.OLD, never over a file there), checked there and deleted
 * there; a file that is not the one recorded, or that cannot be deleted (a
 * layer in use), is moved back. With the record (mark), that private name
 * is recorded as a removal before the move, nothing being made before it,
 * and the record is set back to placed after a move back, so that a run
 * stopped part way finds the layer. Answers NDIS6_GONE (deleted),
 * NDIS6_NONE (not the file recorded, left at path), NDIS6_KEPT (the file
 * recorded, left at path, in use) or NDIS6_UNSURE. */
static int ndis6Take(const char *path,const char *ndisdir,const char *mark,const NDIS6_RECORD *r)
{
    char folder[PATH_CAP], away[PATH_CAP];
    int state;
    HANDLE h;
    BOOL deleting;
    ndis6Folder(path,folder);
    wsprintf(away,"%s\\" NDIS6_AWAY_NAME,folder);
    /* A file at the private name that no record names is not the kit's: it
     * is neither replaced nor deleted, and nothing is decided while the
     * layer is there. */
    if (!ndis6Absent(away)) return ndis6Absent(path) ? NDIS6_NONE : NDIS6_UNSURE;
    if (mark && !ndis6WriteRecord(ndisdir,mark,NDIS6_REMOVING,r,NDIS6_AWAY_NAME)) return NDIS6_UNSURE;
    if (!MoveFileExA((char *)path,away,0)) {
        if (mark && !ndis6WriteRecord(ndisdir,mark,NDIS6_PLACED,r,NULL)) return NDIS6_UNSURE;
        /* Not moved: the file at the path, if any, is the one recorded or
         * not. */
        state=ndis6Matches(path,r);
        return state==NDIS6_OWNED ? NDIS6_KEPT : state;
    }
    /* Checked and deleted through one handle that shares nothing, so that
     * the file deleted is the file checked. */
    h=CreateFileA(away,GENERIC_READ|DELETE,0,NULL,OPEN_EXISTING,0,NULL);
    if (h==INVALID_HANDLE_VALUE) state=NDIS6_UNSURE;
    else {
        unsigned long size;
        char sha[65];
        state=!ndis6OpenIdentity(h,&size,sha) ? NDIS6_UNSURE :
              size==r->size && !strcmp(sha,r->sha) ? NDIS6_OWNED : NDIS6_NONE;
        deleting=state==NDIS6_OWNED && WkDeleteOpen(h);
        CloseHandle(h);
        if (deleting) return ndis6Absent(away) ? NDIS6_GONE : NDIS6_UNSURE;
    }
    /* Another file, or the layer in use: moved back, never over a file. A
     * failed move back leaves the removing record naming it. */
    if (!MoveFileExA(away,(char *)path,0)) return NDIS6_UNSURE;
    if (mark && !ndis6WriteRecord(ndisdir,mark,NDIS6_PLACED,r,NULL)) return NDIS6_UNSURE;
    return state==NDIS6_OWNED ? NDIS6_KEPT : state;
}

/* The record checked against the disk, read only: NDIS6_OWNED when the
 * layer is the one recorded, NDIS6_NONE when nothing of the kit's is there,
 * NDIS6_STAGED when a pending or discarding record's staged copy is still
 * there as recorded (the move was not made, so the layer's place holds
 * nothing of the kit's), NDIS6_AWAY when a removing record's layer is at
 * its private name, NDIS6_UNSURE when that cannot be told. A pending
 * record's staged name that now holds another file is not the run's copy
 * and is left alone; a discarding record's staged name is the run's
 * whatever it holds (the copy, the empty name made for it, or a copy
 * part-written by a run stopped while it wrote; a file put at that name
 * between runs is outside the design, record 0117), and one that is gone
 * names nothing, whatever the layer's place holds; a removing record whose
 * private name is gone was deleted, and names nothing. */
static int ndis6Judge(const char *layer,const char *ndisdir,const NDIS6_RECORD *r)
{
    char staged[PATH_CAP], folder[PATH_CAP];
    if (r->state==NDIS6_PENDING || r->state==NDIS6_DISCARDING) {
        wsprintf(staged,"%s\\%s",ndisdir,r->stage);
        if (r->state==NDIS6_DISCARDING) {
            NDIS6_RECORD found;
            BOOL missing;
            if (ndis6Identity(staged,&found,&missing)) return NDIS6_STAGED;
            return missing ? NDIS6_NONE : NDIS6_UNSURE;
        }
        switch (ndis6Matches(staged,r)) {
        case NDIS6_UNSURE: return NDIS6_UNSURE;
        case NDIS6_OWNED: return NDIS6_STAGED;
        }
    } else if (r->state==NDIS6_REMOVING) {
        NDIS6_RECORD found;
        BOOL missing;
        ndis6Folder(layer,folder);
        wsprintf(staged,"%s\\%s",folder,r->stage);
        switch (ndis6Matches(staged,r)) {
        case NDIS6_UNSURE: return NDIS6_UNSURE;
        case NDIS6_OWNED: return NDIS6_AWAY;
        }
        /* The private name gone (the layer deleted there, moved back, or
         * the move not made): the layer's path tells. Another file there is
         * a file moved away whose move back failed: nothing is decided
         * while it is there. */
        if (!ndis6Identity(staged,&found,&missing) && !missing) return NDIS6_UNSURE;
        if (!missing) return NDIS6_UNSURE;
    }
    return ndis6Matches(layer,r);
}

static int ndis6Check(const char *dir,NDIS6_RECORD *r)
{
    char layer[PATH_CAP], mark[PATH_CAP], ndisdir[PATH_CAP];
    int read;
    if (!ndis6Paths(dir,layer,mark,ndisdir)) return NDIS6_UNSURE;
    read=ndis6ReadRecord(mark,r);
    if (!read) return NDIS6_NONE;
    if (read<0) return NDIS6_UNSURE;
    return ndis6Judge(layer,ndisdir,r);
}

#ifdef WK_SETUP
/* With no placement to settle, refuse collisions before touching the kit.
 * Recovery of a recorded run still uses the durable 0117 state machine. */
static const char *ndis6Preflight(const char *dir)
{
    char layer[PATH_CAP], mark[PATH_CAP], ndisdir[PATH_CAP], stage[PATH_CAP];
    NDIS6_RECORD record;
    int read;
    if (!ndis6Paths(dir,layer,mark,ndisdir)) return ndis6Unsure;
    read=ndis6ReadRecord(mark,&record);
    if (read==NDIS6_UNREADABLE) return ndis6Unsure;
    if (read>0) return NULL;
    if (!ndis6Absent(layer)) return access(layer,0) ? ndis6Unsure : ndis6There;
    wsprintf(stage,"%s\\" NDIS6_STAGE_NAME,ndisdir);
    return ndis6Absent(stage) ? NULL : ndis6StageThere;
}
#endif

/* Deletes a staged copy at its own name only while it is the one r names
 * (with r NULL, whatever the run's staged name holds), checked and deleted
 * through one handle that shares nothing (WkDeleteOpen; this wizard runs on
 * NT only), so that the file deleted is the file checked, and no private
 * name is made for it. Answers NDIS6_GONE, NDIS6_NONE (not there, or not
 * the copy recorded, left alone), NDIS6_KEPT (the copy, not deleted) or
 * NDIS6_UNSURE. */
static int ndis6DeleteHeld(const char *path,const NDIS6_RECORD *r)
{
    unsigned long size;
    char sha[65];
    int state;
    BOOL deleting;
    HANDLE h=CreateFileA(path,GENERIC_READ|DELETE,0,NULL,OPEN_EXISTING,0,NULL);
    if (h==INVALID_HANDLE_VALUE) return ndis6Absent(path) ? NDIS6_NONE : NDIS6_UNSURE;
    state=!ndis6OpenIdentity(h,&size,sha) ? NDIS6_UNSURE :
          !r || (size==r->size && !strcmp(sha,r->sha)) ? NDIS6_OWNED : NDIS6_NONE;
    deleting=state==NDIS6_OWNED && WkDeleteOpen(h);
    CloseHandle(h);
    if (deleting) return ndis6Absent(path) ? NDIS6_GONE : NDIS6_UNSURE;
    return state==NDIS6_OWNED ? NDIS6_KEPT : state;
}

/* Check and delete through the same handle. An empty or partial stage
 * left by a stopped writer is indistinguishable from a foreign file. */
static BOOL ndis6CngDelete(const char *path,const NDIS6_RECORD *r)
{
    NDIS6_RECORD id;
    int result;
    id.size=r->cngSize;
    strcpy(id.sha,r->cngSha);
    result=ndis6DeleteHeld(path,&id);
    return result==NDIS6_NONE || result==NDIS6_GONE;
}

/* Only I authorizes removal at the final name. Missing stage bytes alone
 * cannot establish that the move recorded as pending was made. */
static BOOL ndis6CngCleanup(const char *ndisdir,const NDIS6_RECORD *r)
{
    char path[PATH_CAP];
    if (!r->cngPhase) return TRUE;
    wsprintf(path,"%s\\" NDIS6_CNG_STAGE,ndisdir);
    if (!ndis6CngDelete(path,r)) return FALSE;
    return r->cngPhase!='I' ||
           (systemDriverPath(path,NDIS6_CNG) && ndis6CngDelete(path,r));
}

static BOOL ndis6Forget(const char *ndisdir,const char *mark,NDIS6_RECORD *r)
{
    return ndis6CngCleanup(ndisdir,r) && !remove(mark);
}

/* A placement whose move was not made: the record is marked discarding,
 * naming the staged copy, before the copy is deleted (ndis6DeleteHeld), and
 * deleted only once the copy is gone, so that a copy that stays is found
 * again and the record never comes to prove a file in the layer's place.
 * What the staged name holds is the run's: the copy, the empty name made
 * for it, or a copy part-written by a run stopped while it wrote. Answers
 * NDIS6_NONE or NDIS6_UNSURE (the copy or the record stays). */
static int ndis6Discard(const char *ndisdir,const char *mark,NDIS6_RECORD *r,BOOL keepCng)
{
    char staged[PATH_CAP];
    if (r->state!=NDIS6_DISCARDING &&
        !ndis6WriteRecord(ndisdir,mark,NDIS6_DISCARDING,r,r->stage)) return NDIS6_UNSURE;
    wsprintf(staged,"%s\\%s",ndisdir,r->stage);
    switch (ndis6DeleteHeld(staged,NULL)) {
    case NDIS6_GONE: case NDIS6_NONE: break;
    default: return NDIS6_UNSURE;
    }
    if (keepCng && r->cngPhase) return NDIS6_NONE;
    return ndis6Forget(ndisdir,mark,r) ? NDIS6_NONE : NDIS6_UNSURE;
}

/* Settles what an earlier run left: a pending placement whose layer is the
 * one recorded is finished; a pending placement whose staged copy is still
 * there, as recorded, never moved, so that copy goes under the record
 * marked discarding (ndis6Discard), and the layer's place is left alone; a removal stopped with the layer at its
 * private name puts it back; the record of a layer that is gone or was
 * replaced by another file is forgotten (the file is not the kit's). A
 * record that cannot be read stays and nothing is decided. On
 * NDIS6_OWNED, *r is the record of the layer as placed. Answers
 * NDIS6_OWNED, NDIS6_NONE or NDIS6_UNSURE. */
static int ndis6Settle(const char *dir,NDIS6_RECORD *r,BOOL keepCng)
{
    char layer[PATH_CAP], mark[PATH_CAP], ndisdir[PATH_CAP], staged[PATH_CAP], folder[PATH_CAP];
    int read;
    if (!ndis6Paths(dir,layer,mark,ndisdir)) return NDIS6_UNSURE;
    /* The record's next version a stopped run left, never the record nor a
     * file that is not the kit's. */
    wsprintf(staged,"%s\\" NDIS6_MARK_NEXT,ndisdir);
    if (!ndis6Absent(staged)) {
        int kits=ndis6NextIsKits(staged);
        if (kits<0 || (kits && remove(staged))) return NDIS6_UNSURE;
    }
    memset(r,0,sizeof(*r));
    read=ndis6ReadRecord(mark,r);
    if (!read) return NDIS6_NONE;
    if (read==NDIS6_UNREADABLE) return NDIS6_UNSURE;
    /* A record that is not in the kit's form proves nothing: it is
     * deleted, so that it blocks neither Setup nor Uninstall, and the layer
     * it might have named is left alone as not the kit's. */
    if (read<0) return remove(mark) ? NDIS6_UNSURE : NDIS6_NONE;
    switch (ndis6Judge(layer,ndisdir,r)) {
    case NDIS6_UNSURE:
        return NDIS6_UNSURE;
    case NDIS6_STAGED:
        return ndis6Discard(ndisdir,mark,r,keepCng);
    case NDIS6_AWAY:
        ndis6Folder(layer,folder);
        wsprintf(staged,"%s\\%s",folder,r->stage);
        if (!MoveFileExA(staged,layer,0)) return NDIS6_UNSURE;
        /* Put back, then checked at its path as any recorded layer is: a
         * file put at the private name since is not the kit's. */
        switch (ndis6Matches(layer,r)) {
        case NDIS6_OWNED: break;
        case NDIS6_NONE: return ndis6Forget(ndisdir,mark,r) ? NDIS6_NONE : NDIS6_UNSURE;
        default: return NDIS6_UNSURE;
        }
        r->state=NDIS6_PLACED;
        r->stage[0]=0;
        return ndis6WriteRecord(ndisdir,mark,NDIS6_PLACED,r,NULL) ? NDIS6_OWNED : NDIS6_UNSURE;
    case NDIS6_NONE:
        if (keepCng && r->cngPhase && ndis6Absent(layer)) return NDIS6_NONE;
        return ndis6Forget(ndisdir,mark,r) ? NDIS6_NONE : NDIS6_UNSURE;
    }
    /* A recovered layer can be taken for removal now. For placement, let
     * the companion finish before publishing a pending layer as placed. */
    if (r->state==NDIS6_PENDING && (r->cngPhase=='S' || r->cngPhase=='P'))
        return NDIS6_OWNED;
    /* A record left pending proves the layer as it is; a failed rewrite
     * keeps it pending, which proves as much. */
    if (r->state!=NDIS6_PLACED) ndis6WriteRecord(ndisdir,mark,NDIS6_PLACED,r,NULL);
    r->state=NDIS6_PLACED;
    r->stage[0]=0;
    return NDIS6_OWNED;
}

/* Writes the layer's staged copy through one handle that shares nothing,
 * which makes the staged name new (never a file that is there; *left FALSE
 * when it cannot be made), and takes its identity
 * (*id) from the bytes written, the payload as Setup read it, never from
 * the copy on the disk, which another file could replace once the handle is
 * closed. A copy that cannot be written whole is deleted through that same
 * handle (WkDeleteOpen), so that a failed run leaves no name in the NDIS
 * folder for the next Setup to find; *left says whether a file stays at
 * the name. */
static BOOL ndis6Stage(const char *source,const char *target,NDIS6_RECORD *id,BOOL *left)
{
    static const char digits[]="0123456789ABCDEF";
    FILE *in;
    HANDLE out;
    char data[2048];
    unsigned char digest[32];
    WK_SHA256 sum;
    size_t count;
    DWORD written;
    BOOL ok=TRUE, deleting;
    int i;
    *left=FALSE;
    out=CreateFileA(target,GENERIC_READ|GENERIC_WRITE|DELETE,0,NULL,CREATE_NEW,0,NULL);
    if (out==INVALID_HANDLE_VALUE) return FALSE;
    *left=TRUE;
    WkSha256Start(&sum);
    id->state=NDIS6_PENDING;
    id->cngPhase=0;
    id->size=0;
    in=fopen(source,"rb");
    if (!in) ok=FALSE;
    while (ok && (count=fread(data,1,sizeof(data),in))>0) {
        if (!WriteFile(out,data,(DWORD)count,&written,NULL) || written!=count) ok=FALSE;
        else { WkSha256Add(&sum,data,count); id->size+=(unsigned long)count; }
    }
    if (in) {
        if (ferror(in)) ok=FALSE;
        fclose(in);
    }
    /* A pending record checks the identity of the whole copy. */
    if (ok && !FlushFileBuffers(out)) ok=FALSE;
    deleting=!ok && WkDeleteOpen(out);
    if (!CloseHandle(out)) ok=FALSE;
    if (deleting) *left=!ndis6Absent(target);
    if (!ok) return FALSE;
    WkSha256End(&sum,digest);
    for (i=0;i<32;++i) { id->sha[2*i]=digits[digest[i]>>4]; id->sha[2*i+1]=digits[digest[i]&15]; }
    id->sha[64]=0;
    return TRUE;
}

/* The Win32 runtime returns GetLastError from its GetFileAttributesA
 * wrapper. Only file or path not found establishes absence. */
static unsigned ndis6NativeCng(void)
{
    char path[PATH_CAP];
    unsigned attributes;
    if (!systemDriverPath(path,"CNG.SYS")) return ERROR_ACCESS_DENIED;
    return _dos_getfileattr(path,&attributes);
}

#ifdef WK_SETUP
/* The file at the final name belongs to Setup only with a matching
 * receipt and proof the pending move happened. Check before any changes. */
static const char *ndis6CngPreflight(char *source,char *leaf,const char *dir)
{
    char layer[PATH_CAP], mark[PATH_CAP], ndisdir[PATH_CAP], path[PATH_CAP];
    NDIS6_RECORD r, id;
    BOOL missing, staged;
    unsigned status;
    int read;
    status=ndis6NativeCng();
    if (!status) return NULL;
    if (status!=ERROR_FILE_NOT_FOUND && status!=ERROR_PATH_NOT_FOUND) return ndis6CngRetry;
    strcpy(leaf+1,NDIS6_CNG);
    if (!ndis6Identity(source,&id,&missing) || !id.size) return ndis6CngRetry;
    if (!ndis6Paths(dir,layer,mark,ndisdir)) return ndis6CngRetry;
    read=ndis6ReadRecord(mark,&r);
    if (read==NDIS6_UNREADABLE) return ndis6CngRetry;
    if (read!=1) r.cngPhase=0;
    wsprintf(path,"%s\\" NDIS6_CNG_STAGE,ndisdir);
    staged=!ndis6Absent(path);
    if (r.cngPhase) {
        id.size=r.cngSize;
        strcpy(id.sha,r.cngSha);
    }
    if (staged && (!r.cngPhase || ndis6Matches(path,&id)!=NDIS6_OWNED)) return ndis6CngRetry;
    if (!systemDriverPath(path,NDIS6_CNG)) return ndis6CngRetry;
    if (ndis6Absent(path)) return NULL;
    if ((r.cngPhase=='I' || (r.cngPhase=='P' && !staged)) &&
        ndis6Matches(path,&id)==NDIS6_OWNED) return NULL;
    return ndis6CngThere;
}
#endif

static BOOL ndis6CngPlace(char *source,char *leaf,const char *mark,const char *ndisdir,
                         NDIS6_RECORD *r,BOOL *started,const char **why)
{
    char final[PATH_CAP], stage[PATH_CAP];
    NDIS6_RECORD id, written;
    BOOL missing, left, staged;
    unsigned status;
    *why=ndis6CngRetry;
    status=ndis6NativeCng();
    if (!status) {
        if (r->cngPhase!='S' && r->cngPhase!='P') return TRUE;
        if (!ndis6CngCleanup(ndisdir,r)) return FALSE;
        r->cngPhase=0;
        return ndis6WriteRecord(ndisdir,mark,r->state,r,r->stage);
    }
    if (status!=ERROR_FILE_NOT_FOUND && status!=ERROR_PATH_NOT_FOUND) return FALSE;
    if (!systemDriverPath(final,NDIS6_CNG)) return FALSE;
    wsprintf(stage,"%s\\" NDIS6_CNG_STAGE,ndisdir);
    staged=!ndis6Absent(stage);
    if (r->cngPhase) {
        id.size=r->cngSize;
        strcpy(id.sha,r->cngSha);
    }
    if (staged && (!r->cngPhase || ndis6Matches(stage,&id)!=NDIS6_OWNED)) return FALSE;
    if ((r->cngPhase=='I' || (r->cngPhase=='P' && !staged)) &&
        ndis6Matches(final,&id)==NDIS6_OWNED) {
        if (r->cngPhase=='I') return !staged || ndis6CngDelete(stage,r);
        /* Setup can finish this interrupted placement. Cleanup alone may
         * never infer ownership of the destination from phase P. */
        if (!ndis6FlushName(final)) return FALSE;
        r->cngPhase='I';
        return ndis6WriteRecord(ndisdir,mark,r->state,r,r->stage);
    }
    if (!ndis6Absent(final)) { *why=ndis6CngThere; return FALSE; }
    if (!*started) {
        ndis6CngOnly=TRUE;
        *started=TRUE;
    }
    if (staged) {
        if (!ndis6FlushName(stage)) return FALSE;
    } else {
        strcpy(leaf+1,NDIS6_CNG);
        if (!ndis6Identity(source,&id,&missing) || !id.size) return FALSE;
        r->cngPhase='S';
        r->cngSize=id.size;
        strcpy(r->cngSha,id.sha);
        if (!ndis6WriteRecord(ndisdir,mark,r->state,r,r->stage)) return FALSE;
        if (!ndis6Stage(source,stage,&written,&left)) {
            /* CREATE_NEW did not take an existing file. Disown that name. */
            if (!left) {
                r->cngPhase=0;
                if (!ndis6WriteRecord(ndisdir,mark,r->state,r,r->stage)) {
                    r->cngPhase='S';
                    *why=ndis6Unsure;
                }
            }
            return FALSE;
        }
        if (written.size!=id.size || strcmp(written.sha,id.sha)) return FALSE;
    }
    if (ndis6Matches(stage,&id)!=NDIS6_OWNED) return FALSE;
    r->cngPhase='P';
    if (!ndis6WriteRecord(ndisdir,mark,r->state,r,r->stage)) return FALSE;
    if (!MoveFileExA(stage,final,0)) {
        if (!ndis6Absent(final)) *why=ndis6CngThere;
        return FALSE;
    }
    ndis6CngMoved=TRUE;
    if (ndis6Matches(final,&id)!=NDIS6_OWNED || !ndis6FlushName(final)) return FALSE;
    r->cngPhase='I';
    return ndis6WriteRecord(ndisdir,mark,r->state,r,r->stage);
}

/* Places the layer once, never over a WKNDIS6.SYS that is not the kit's:
 * written whole at the staged name in the NDIS folder (WKNDIS6.NEW, made
 * new, never an existing file), under a record written before the name is
 * made that names it as a placement whose move was not made (discarding),
 * so that a run stopped once it is made finds it; checked against the size and SHA-256 of the bytes
 * written (ndis6Stage), the payload's as read before, which are recorded
 * as pending before the move, which never replaces a file; the layer
 * checked after the move and only then recorded as placed. *started says
 * that this run began a placement, for ndis6Undo. */
static BOOL ndis6Place(char *source,char *leaf,const char *dir,BOOL *started,const char **why)
{
    char layer[PATH_CAP], mark[PATH_CAP], ndisdir[PATH_CAP];
    NDIS6_RECORD placed, payload, written;
    BOOL left, missing;
    int state;
    const char *stage, *cngWhy;
    if (!ndis6Paths(dir,layer,mark,ndisdir)) return FALSE;
    ndis6CngOnly=FALSE;
    ndis6CngMoved=FALSE;
    state=ndis6Settle(dir,&placed,TRUE);
    if (state==NDIS6_OWNED) {
        if (!ndis6CngPlace(source,leaf,mark,ndisdir,&placed,started,&cngWhy)) {
            *why=cngWhy;
            return FALSE;
        }
        return placed.state!=NDIS6_PENDING ||
               (ndis6FlushName(layer) && ndis6WriteRecord(ndisdir,mark,NDIS6_PLACED,&placed,NULL));
    }
    if (state==NDIS6_UNSURE) { *why=ndis6Unsure; return FALSE; }
    if (!access(layer,0)) { *why=ndis6There; return FALSE; }
    ndis6Staged[0]=0;
    ndis6StagedKnown=FALSE;
    ndis6Moved=FALSE;
    stage=NDIS6_STAGE_NAME;
    wsprintf(ndis6Staged,"%s\\%s",ndisdir,stage);
    /* A file at the staged name that no record names is not the kit's: it
     * is neither written over nor deleted, and the run stops. */
    if (!ndis6Absent(ndis6Staged)) { ndis6Staged[0]=0; *why=ndis6StageThere; return FALSE; }
    *started=TRUE;
    /* The name is the run's once its record is written: ndis6Undo deletes
     * what it holds under the discarding record (ndis6Discard). */
    memset(&ndis6StagedId,0,sizeof(ndis6StagedId));
    ndis6StagedId.state=NDIS6_PENDING;
    strcpy(ndis6StagedId.sha,ndis6EmptySha);
    strcpy(ndis6StagedId.stage,stage);
    ndis6StagedKnown=TRUE;
    strcpy(leaf+1,NDIS6_LAYER);
    payload=placed;
    if (!ndis6Identity(source,&payload,&missing)) return FALSE;
    if (!ndis6WriteRecord(ndisdir,mark,NDIS6_DISCARDING,&payload,stage)) return FALSE;
    if (!ndis6Stage(source,ndis6Staged,&written,&left)) {
        if (!left) ndis6Staged[0]=0;
        return FALSE;
    }
    strcpy(written.stage,stage);
    ndis6StagedId=written;
    /* The bytes written are the payload's, and the copy is still those
     * bytes: a file put at its name since is not the run's. */
    if (written.size!=payload.size || strcmp(written.sha,payload.sha)) return FALSE;
    if (ndis6Matches(ndis6Staged,&ndis6StagedId)!=NDIS6_OWNED) return FALSE;
    /* Carry the companion receipt across replacement of an unpublished
     * layer stage, and record the flushed layer before touching CNG. */
    placed=payload;
    placed.state=NDIS6_PENDING;
    strcpy(placed.stage,stage);
    if (!ndis6WriteRecord(ndisdir,mark,placed.state,&placed,stage)) return FALSE;
    if (!ndis6CngPlace(source,leaf,mark,ndisdir,&placed,started,&cngWhy)) {
        *why=cngWhy;
        return FALSE;
    }
    if (!MoveFileExA(ndis6Staged,layer,0)) {
        if (!access(layer,0)) *why=ndis6There;
        return FALSE;
    }
    ndis6Staged[0]=0;
    ndis6Moved=TRUE;
    if (ndis6Matches(layer,&placed)!=NDIS6_OWNED) return FALSE;
    /* Keep the staged name in the record until the move is flushed. */
    if (!ndis6FlushName(layer)) return FALSE;
    return ndis6WriteRecord(ndisdir,mark,NDIS6_PLACED,&placed,NULL);
}

/* Takes back the placement this run began: the layer only if this run
 * moved it there and only while it is the one recorded (a file in the
 * layer's place after a failed move is not the run's); then a staged copy
 * still there under the record marked discarding (ndis6Discard), checked
 * against the bytes written, so that the record stays while the copy does;
 * then the record. FALSE when a file stays; the record then stays too, for
 * a later run to settle. */
static BOOL ndis6Undo(const char *dir,BOOL started)
{
    char layer[PATH_CAP], mark[PATH_CAP], ndisdir[PATH_CAP];
    NDIS6_RECORD r;
    int read;
    if (!started) return TRUE;
    if (!ndis6Paths(dir,layer,mark,ndisdir)) return FALSE;
    read=ndis6ReadRecord(mark,&r);
    if (read<0) return FALSE;
    if (read && r.cngPhase=='P' && ndis6CngMoved) {
        char final[PATH_CAP];
        NDIS6_RECORD id;
        int state;
        id.size=r.cngSize;
        strcpy(id.sha,r.cngSha);
        if (!systemDriverPath(final,NDIS6_CNG)) return FALSE;
        /* The live move can prove what a P receipt on its own cannot. */
        state=ndis6Matches(final,&id);
        if (state==NDIS6_UNSURE) return FALSE;
        if (state==NDIS6_OWNED) {
            r.cngPhase='I';
            if (!ndis6WriteRecord(ndisdir,mark,r.state,&r,r.stage)) return FALSE;
        }
    }
    ndis6CngMoved=FALSE;
    if (ndis6CngOnly) {
        if (read!=1 || !ndis6CngCleanup(ndisdir,&r)) return FALSE;
        if (r.cngPhase) {
            r.cngPhase=0;
            if (!ndis6WriteRecord(ndisdir,mark,r.state,&r,r.stage)) return FALSE;
        }
        ndis6CngOnly=FALSE;
        read=0;  /* Keep the older layer's record. */
    } else if (read && ndis6Moved) {
        switch (ndis6Take(layer,ndisdir,mark,&r)) {
        case NDIS6_GONE: case NDIS6_NONE: break;
        default: return FALSE;
        }
    }
    ndis6Moved=FALSE;
    /* A staged copy still there, whole or part-written, goes under the
     * record marked discarding. */
    if (ndis6Staged[0] && ndis6StagedKnown && !ndis6Absent(ndis6Staged)) {
        NDIS6_RECORD *discard=read && r.stage[0] ? &r : &ndis6StagedId;
        if (ndis6Discard(ndisdir,mark,discard,FALSE)!=NDIS6_NONE) return FALSE;
    } else if (read && !ndis6Forget(ndisdir,mark,&r)) return FALSE;
    ndis6Staged[0]=0;
    /* A next version of the record that a failed write could not delete
     * stays a file of the run's: the clean-up fails, keeping the kit for
     * Uninstall, which settles it. */
    {
        char next[PATH_CAP];
        wsprintf(next,"%s\\" NDIS6_MARK_NEXT,ndisdir);
        if (!ndis6Absent(next)) {
            int kits=ndis6NextIsKits(next);
            if (kits<0 || (kits && remove(next))) return FALSE;
        }
    }
    return TRUE;
}

/* Removes the layer the kit placed, the layer before its record, so that a
 * layer in use keeps the proof for a retry; a WKNDIS6.SYS that is not the
 * one recorded is left alone. Reports its own failure. */
static BOOL ndis6Remove(HWND w,const char *dir,BOOL *layerGone)
{
    char layer[PATH_CAP], mark[PATH_CAP], ndisdir[PATH_CAP];
    NDIS6_RECORD r;
    *layerGone=FALSE;
    if (!ndis6Paths(dir,layer,mark,ndisdir)) return error(w,ndis6Unsure);
    switch (ndis6Settle(dir,&r,FALSE)) {
    case NDIS6_UNSURE: return error(w,ndis6Unsure);
    case NDIS6_OWNED:
        switch (ndis6Take(layer,ndisdir,mark,&r)) {
        case NDIS6_GONE: case NDIS6_NONE: break;
        case NDIS6_KEPT: return error(w,ndis6InUse);
        default: return error(w,ndis6Unsure);
        }
        *layerGone=TRUE;
        if (!ndis6Forget(ndisdir,mark,&r)) return error(w,"A kit file is still in use. Close it and retry.");
        break;
    }
    return TRUE;
}

#if defined(WK_SETUP) || defined(WK_REMOVE)
typedef struct {
    HWND owner;
    const char *dir;
    BOOL failed, finished;
} NDIS6_REMOVAL;

static BOOL ndis6RemoveFile(void *context)
{
    NDIS6_REMOVAL *removal=context;
    BOOL layerGone;
    removal->failed=!ndis6Remove(removal->owner,removal->dir,&layerGone);
    /* Once the image is gone, a record cleanup failure must keep the
     * restored level in effect. The next run can settle that record. */
    removal->finished=!removal->failed || layerGone;
    return removal->finished;
}
#endif

static BOOL ndis6RemoveWithLevels(HWND w,const char *dir,BOOL restorePending,BOOL *finished)
{
#if defined(WK_SETUP) || defined(WK_REMOVE)
    NDIS6_RECORD record;
    int state=ndis6Check(dir,&record);
    NDIS6_REMOVAL removal;
    if (finished) *finished=FALSE;
    if (restorePending) {
        char layer[PATH_CAP], mark[PATH_CAP], ndisdir[PATH_CAP], stage[PATH_CAP];
        int read;
        if (state==NDIS6_UNSURE || !ndis6Paths(dir,layer,mark,ndisdir)) return error(w,ndis6Unsure);
        read=ndis6ReadRecord(mark,&record);
        if (read<0 || (read && state==NDIS6_NONE && !ndis6Absent(layer)))
            return error(w,ndis6Unsure);
        if (read && record.state==NDIS6_PENDING) {
            wsprintf(stage,"%s\\%s",ndisdir,record.stage);
            if (!ndis6Absent(stage) && ndis6Matches(stage,&record)!=NDIS6_OWNED)
                return error(w,ndis6Unsure);
        }
    }
    removal.owner=w;
    removal.dir=dir;
    removal.failed=removal.finished=FALSE;
    {
        BOOL ok=WkRemoveNdis6Levels(ndis6RemoveFile,&removal,restorePending ||
                                   state==NDIS6_OWNED || state==NDIS6_AWAY,restorePending);
        if (finished) *finished=removal.finished;
        if (!ok) {
            if (removal.failed) return FALSE;
            return error(w,"Setup could not save the reported levels.");
        }
    }
    return !removal.failed;
#else
    BOOL layerGone;
    (void)restorePending;
    (void)finished;
    return ndis6Remove(w,dir,&layerGone);
#endif
}

#ifdef WK_SETUP
static BOOL ndis6RemoveParent(void *context)
{
    NDIS6_REMOVAL *removal=context;
    removal->failed=!ndis6RemoveWithLevels(removal->owner,removal->dir,TRUE,&removal->finished);
    return removal->finished;
}
#endif

/* A moved layer with an unfinished companion is still owned for removal,
 * but Setup has not finished publishing it. */
BOOL WkNdis620Installed(void)
{
    char dir[PATH_CAP],driver[PATH_CAP],manifest[PATH_CAP];
    NDIS6_RECORD r;
    return paths(dir,driver,manifest) && ndis6Check(dir,&r)==NDIS6_OWNED &&
           (r.state!=NDIS6_PENDING || (r.cngPhase!='S' && r.cngPhase!='P'));
}

static BOOL removeComponents(HWND w,const char *dir,BOOL removeNdis,BOOL removeWpa)
{
    char to[PATH_CAP];
    int i;
#ifdef WK_WPA
    /* The supplicant, when it was installed, removed before the NDIS files:
     * its service unregistered (whose own unreg leaves the Supplicant key,
     * so this removal deletes the key, question 484), then its programs. A
     * file in use keeps the kit for a retry, as the NDIS files do. */
    wsprintf(to,"%s\\NDIS\\%s",dir,wpaFiles[1]);
    if (removeWpa && access(to,0)==0) {
        char ndis[PATH_CAP];
        wsprintf(ndis,"%s\\NDIS",dir);
        if (execWait(ndis,"WKWPASVC.EXE","unreg")!=0)
            return error(w,"The supplicant service could not be removed. Close the window and retry.");
        if (!regDeleteTree(HKEY_LOCAL_MACHINE,WPA_KEY))
            return error(w,"The saved wireless networks could not be removed. Retry the removal.");
        for (i=0;i<3;++i) {
            wsprintf(to,"%s\\NDIS\\%s",dir,i<2 ? wpaFiles[i] : WPA_OLD_WINDOW);
            if (access(to,0)==0 && remove(to)) return error(w,"A kit file is still in use. Close it and retry.");
        }
    }
#else
    (void)removeWpa;
#endif
    if (!removeNdis) return TRUE;
    /* The optional NDIS component, when it was installed, removed before the
     * group and UNINST.EXE, so that a file in use leaves the kit able to
     * retry; a file that is not there is not an error, as desktop.nsi's
     * uninstaller has it. The host in System32\Drivers is this kit's only
     * when the component's INF is in the kit's NDIS folder, which is removed
     * after it: the install never takes one it found there (question 295).
     * What the system's network setup copied from that folder is the
     * network settings' to remove (question 300). */
    wsprintf(to,"%s\\NDIS\\%s",dir,ndisFiles[0]);
    if (access(to,0)==0) {
        char host[PATH_CAP];
        if (systemDriverPath(host,NDIS_HOST) && access(host,0)==0 && remove(host))
            return error(w,"A kit file is still in use. Close it and retry.");
    }
    wsprintf(to,"%s\\NDIS\\" NDIS_STAGED,dir);
    if (access(to,0)==0 && remove(to)) return error(w,"A kit file is still in use. Close it and retry.");
    for (i=2;i>=0;--i) {
        wsprintf(to,"%s\\NDIS\\%s",dir,ndisFiles[i]);
        if (access(to,0)==0 && remove(to)) return error(w,"A kit file is still in use. Close it and retry.");
    }
    wsprintf(to,"%s\\NDIS",dir);
    rmdir(to);
    return TRUE;
}
#endif

BOOL WkInstall(HWND w, unsigned selection, BOOL ndis, BOOL wpa, int approximate,
               unsigned wdmLevel, unsigned ndisLevel, BOOL ndis620, BOOL silent)
{
    char dir[PATH_CAP],driver[PATH_CAP],manifest[PATH_CAP],source[PATH_CAP],to[PATH_CAP];
#ifdef WK_NDIS
    char ndisdir[PATH_CAP]="", ndishost[PATH_CAP]="", staged[PATH_CAP]="";
    static const char hostThere[]="WKNDIS.SYS is already in the system's DRIVERS folder. Remove it, then run Setup again.";
#endif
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
    BOOL maintenance, installedNdis, installedWpa, versionWritten=FALSE, levelsKept=FALSE;
    char versionPath[PATH_CAP];
#ifdef WK_NDIS
    BOOL removeParent=FALSE;
    NDIS6_REMOVAL parentRemoval;
#endif
#endif
#endif

#ifdef WK_NDIS
    int ndisWritten=0;
    BOOL ndisMade=FALSE, hostWritten=FALSE, stagedMade=FALSE;
    BOOL ndis6Started=FALSE;
#ifdef WK_WPA
    static const char wpaKeyThere[]="Supplicant files or settings already exist. Remove them first.";
    int wpaWritten=0;
    BOOL wpaRegistered=FALSE;
#else
    (void)wpa;
#endif
#else
    /* The components' choice is not offered in this build. */
    (void)ndis;
    (void)wpa;
    (void)ndis620;
#endif
#ifndef _WIN32
    (void)approximate;
#endif
#ifdef _WIN32
    optionPath[0]=0;
#endif
    silentInstall=silent;
#ifdef _WIN32
    /* The NT service's wizard (driverChange); Windows 95, 98 and Me install
     * and remove through DESKTOP. Refused before anything is changed. */
    if (GetVersion() & 0x80000000UL)
        return error(w,"This Setup is for Windows NT. On Windows 95, 98 and Me, run DESKTOP\\SETUP.EXE.");
#endif
#if defined(_WIN32) && defined(WK_SETUP)
    installExitCode=1;
    if (wdm600 && approximate>=0 && approximate!=2)
        return unavailable(w,"The requested level is unavailable on this system.");
#ifdef WK_NDIS
    if (ndis620 && ndis && !ndisLevel) ndisLevel=NDIS6_LEVEL;
    if (ndis620!=(ndisLevel==NDIS6_LEVEL) || (ndis620 && !ndis))
        return unavailable(w,"The requested level is unavailable on this system.");
    wpa=ndis && wpa;
#else
    if (ndis620 || ndisLevel==NDIS6_LEVEL)
        return unavailable(w,"The requested level is unavailable on this system.");
#endif
#endif
#ifdef WK_INSTALL_TRACE
#if defined(_WIN32) && defined(WK_SETUP)
    tracePath[0]=0;
    if (approximate!=2 && !ndis620)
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
    maintenance=WkInstalledComponents(&installedNdis,&installedWpa);
    if (!maintenance && owned(manifest))
        return unavailable(w,"Setup could not identify this as a supported installation of RDC WinWDM. Use its original uninstaller before running Setup again.");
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
    /* Room for "..\\" and an 8.3 name after the wizard's folder. */
    if (!leaf || leaf-source>PATH_CAP-20) return error(w,"The installation path is too long.");
#if defined(_WIN32) && defined(WK_SETUP)
    {
        DWORD version=GetVersion();
        BOOL legacyNt=!(version & 0x80000000UL) && (version & 0xffUL)>=3 && (version & 0xffUL)<=4;
        if ((wdm600 || ndis620) && !legacyNt)
            return unavailable(w,"The requested level is unavailable on this system.");
        if ((approximate==2 || ndis620 || (maintenance && legacyNt && (version & 0xffUL)==3)) &&
            !WkHostKeepsLevels(&levelsKept))
            return error(w,"Setup could not read the reported levels.");
        if (legacyNt && !levelsKept && !wdm600 && (wdmLevel || approximate>=0)) {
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
        if (levelsKept && (approximate==2
#ifdef WK_NDIS
                           || (ndis620 && !WkNdis620Installed())
#endif
                          ))
            return unavailable(w,"The registered WDMHOST keeps its settings. Remove the kit and install this one.");
    }
    if (wdm600 && approximate<0) {
        unsigned ceiling, savedNdis, savedApproximate;
        if (!maintenance || !WkReadLevels(&ceiling,&savedNdis,&savedApproximate) || savedApproximate!=2)
            return unavailable(w,"The requested level is unavailable on this system.");
    }
    if (wdm600) wdmLevel=0;
    if (!maintenance && approximate>0) {
        unsigned attributes, status=_dos_getfileattr(approximate==2 ? option600Path : optionPath,&attributes);
        if (status!=ERROR_FILE_NOT_FOUND && status!=ERROR_PATH_NOT_FOUND)
            return unavailable(w,"Setup needs an empty WINWDM folder under Windows.");
    }
    if (approximate==2 && !bundledHost(source,leaf))
        return unavailable(w,"The installed WDMHOST.SYS cannot be verified for WDM 6.00. Remove the kit and install this one.");
#ifdef WK_NDIS
    if (ndis620) {
        const char *failure=ndis6CngPreflight(source,leaf,dir);
        if (failure) return unavailable(w,failure);
    }
    if (ndis620 && (!maintenance || !WkNdis620Installed())) {
        const char *failure=ndis6Preflight(dir);
        if (failure) return unavailable(w,failure);
        if (!ndis || !ndis6Payload(source,leaf,dir,installedNdis) || !bundledHost(source,leaf))
            return unavailable(w,"The NDIS files could not be verified for NDIS 6.20. Remove the kit and install this one.");
    }
#endif
#ifdef WK_INSTALL_TRACE
    if (approximate==2 || ndis620) startInstallTrace();
#endif
    if (maintenance) {
#ifdef WK_NDIS
        /* Draft wording. Check every removal before taking back a component. */
#ifndef WK_WPA
        if (installedWpa && !ndis)
            return error(w,"Use Setup with the supplicant component to remove this NDIS layer.");
#endif
        if (installedNdis && !ndis && !networkClear())
            return error(w,"Remove the WINWDM adapter in Network Setup before removing NDIS.");
        removeParent=installedNdis && !ndis;
        parentRemoval.owner=w;
        parentRemoval.dir=dir;
        parentRemoval.failed=parentRemoval.finished=FALSE;
        /* The NDIS 6.20 choice on an NDIS layer already installed (record
         * 0117): the layer placed first and its level saved after it, the
         * level written again even when it reads as current, so that a
         * level an earlier run failed to save is saved; with 5.0 or 5.1 the
         * level is saved first and the layer taken away after it. A failed
         * save takes back the placement (maintainLevels). */
        if (installedNdis && ndis && ndis620) {
            if (!ndis6Place(source,leaf,dir,&ndis6Started,&why)) {
                if (!ndis6Undo(dir,ndis6Started))
                    return error(w,"A kit file is still in use. Close it and run Setup again.");
                return error(w,why);
            }
        }
        if (!removeParent && !removeComponents(w,dir,FALSE,installedWpa && !wpa))
            goto failed;
#ifdef WK_WPA
        /* Draft wording. Component removal has already succeeded. */
        if (!removeParent && installedWpa && !wpa && !WkWirelessGroup(w,dir,FALSE)) {
            WK_TRACE("WkWirelessGroup","remove Wireless networks shortcut",1);
            if (!silentInstall)
                MessageBox(w,"Setup could not remove the Wireless networks shortcut.",KIT_TITLE,MB_ICONEXCLAMATION|MB_OK);
        }
#endif
        if ((ndis && !installedNdis) || (wpa && !installedWpa)) goto components;
#endif
        goto maintainLevels;
    }
#endif
    if (mkdir(dir) && !emptyFolder(dir))
        return error(w,"Setup needs an empty WINWDM folder under Windows.");
    for (i=0;i<KIT_FILE_COUNT;++i) {
        if (i==0) wsprintf(leaf+1,"%s%s",WkTargets[selection].stem,strrchr(KERNEL_FILE,'.'));
        else if (i>=KIT_FILE_COUNT-KIT_TOP_FILES) wsprintf(leaf+1,"..\\%s",files[i]);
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
#ifdef WK_NDIS
components:
    if (ndis && (!maintenance || !installedNdis)) {
#else
    (void)installedNdis; (void)installedWpa;
#endif
#elif defined(WK_NDIS)
    if (ndis) {
#endif
#ifdef WK_NDIS
        wsprintf(ndisdir,"%s\\NDIS",dir);
        if (mkdir(ndisdir) && !emptyFolder(ndisdir)) goto failed;
        /* From here the folder may be removed on failure; before this point
         * it has no name to remove. */
        ndisMade=TRUE;
        for (i=0;i<3;++i) {
            strcpy(leaf+1,ndisFiles[i]);
            wsprintf(to,"%s\\%s",ndisdir,ndisFiles[i]);
            if (!copy(source,to)) goto failed;
            ++ndisWritten;
        }
        /* A WKNDIS.SYS already in System32\Drivers is not this run's: it is
         * neither replaced nor, on a failure, removed (question 295). The
         * host is written whole under a name of this run's in the NDIS
         * folder and then moved, which never replaces a file: one that
         * appears after the check is refused all the same. */
        if (!systemDriverPath(ndishost,NDIS_HOST)) goto failed;
        if (!access(ndishost,0)) { why=hostThere; goto failed; }
        wsprintf(staged,"%s\\" NDIS_STAGED,ndisdir);
        strcpy(leaf+1,NDIS_HOST);
        if (!copy(source,staged)) goto failed;
        stagedMade=TRUE;
        if (!MoveFileExA(staged,ndishost,0)) {
            if (!access(ndishost,0)) why=hostThere;
            goto failed;
        }
        stagedMade=FALSE;
        hostWritten=TRUE;
        if (ndis620 && !ndis6Place(source,leaf,dir,&ndis6Started,&why)) goto failed;
    }
#ifdef WK_WPA
#if defined(_WIN32) && defined(WK_SETUP)
    if (ndis && wpa && (!maintenance || !installedWpa)) {
        wsprintf(ndisdir,"%s\\NDIS",dir);
#else
    if (ndis && wpa) {
#endif
            /* Refuse a Supplicant key already there before any WPA file is
             * written, so the rollback deletes only the key this run's
             * service made, not a previous install's saved networks. */
            if (regKeyExists(HKEY_LOCAL_MACHINE,WPA_KEY)) { why=wpaKeyThere; goto failed; }
            for (i=0;i<2;++i) {
                wsprintf(to,"%s\\%s",ndisdir,wpaFiles[i]);
                if (!access(to,0)) { why=wpaKeyThere; goto failed; }
            }
            for (i=0;i<2;++i) {
                strcpy(leaf+1,wpaFiles[i]);
                wsprintf(to,"%s\\%s",ndisdir,wpaFiles[i]);
                if (!copy(source,to)) goto failed;
                ++wpaWritten;
            }
            if (execWait(ndisdir,"WKWPASVC.EXE","reg")!=0) goto failed;
            wpaRegistered=TRUE;
#if defined(_WIN32) && defined(WK_SETUP)
            if (maintenance && !WkWirelessGroup(w,dir,TRUE)) goto failed;
#endif
    }
#endif
#endif
#if defined(_WIN32) && defined(WK_SETUP)
    if (maintenance) {
maintainLevels:
        if (levelsKept) {
#ifdef WK_NDIS
            if (removeParent && !ndis6RemoveParent(&parentRemoval)) return FALSE;
#endif
            /* Draft wording for the maintainers. */
            if (!silentInstall)
                MessageBox(w,"Setup kept the existing WDMHOST levels. Use HOSTCTL to change them.",KIT_TITLE,MB_OK);
        } else if (!changeLevels(approximate==2 ? option600Path : optionPath,wdmLevel,
                                 ndisLevel,approximate,owned(optionPath),owned(option600Path),
#ifdef WK_NDIS
                                 removeParent ? ndis6RemoveParent : NULL,&parentRemoval
#else
                                 NULL,NULL
#endif
                                 )) {
#ifdef WK_NDIS
            if (removeParent && parentRemoval.failed) return FALSE;
#endif
            why="Setup could not save the reported levels.";
            goto failed;
        }
#ifdef WK_NDIS
        /* Release the parent only after the verified layer has gone and
         * record cleanup has completed. */
        if (removeParent) {
            if (parentRemoval.failed || !removeComponents(w,dir,TRUE,installedWpa)) return FALSE;
#ifdef WK_WPA
            if (installedWpa && !WkWirelessGroup(w,dir,FALSE))
                WK_TRACE("WkWirelessGroup","remove Wireless networks shortcut",1);
#endif
        }
        /* Save an explicit 5.x choice before taking back the layer. */
        if (installedNdis && ndis && !ndis620 &&
            !ndis6RemoveWithLevels(w,dir,FALSE,NULL)) {
#ifdef WK_WPA
            if (wpaWritten) {
                why=NULL;  /* Removal already reported the failure. */
                goto failed;
            }
#endif
            return FALSE;
        }
        if (ndis && !installedNdis) showAdapterNote(w,ndisdir);
#endif
        goto installed;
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
    if (!WkGroup(w,dir,TRUE,wpa)) goto failed;
#ifdef _WIN32
    /* Leave no failure after publishing 6.20. Its image is already placed. */
    if (ndisLevel==NDIS6_LEVEL && hasAddRemovePrograms() && !registerUninstaller(dir,&arpOpened))
        goto failed;
    if (wdmLevel || ndisLevel || approximate==2) {
        if (!WkSaveLevels(wdmLevel,ndisLevel)) {
            WK_TRACE("WkSaveLevels","reported levels",1);
            why="Setup could not save the reported levels.";
            goto failed;
        }
        levelsSaved=TRUE;
    }
    if (ndisLevel!=NDIS6_LEVEL && hasAddRemovePrograms() && !registerUninstaller(dir,&arpOpened))
        goto failed;
#else
    (void)wdmLevel; (void)ndisLevel;
#endif
#ifdef WK_NDIS
    if (ndis) showAdapterNote(w,ndisdir);
#endif
#if defined(_WIN32) && defined(WK_SETUP)
installed:
#endif
#ifdef WK_INSTALL_TRACE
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
    if (registered) { WkGroup(w,dir,FALSE,FALSE); if (!driverChange(driver,FALSE))
        return error(w,"Driver rollback failed. The driver files were retained. Run Uninstall to retry."); }
#ifdef WK_NDIS
    /* The NDIS 6.20 layer and the host go before the kit's marker and its
     * files, and a failure keeps the markers, the INF and the uninstaller,
     * so that Uninstall can still prove they are the kit's. */
    if (!ndis6Undo(dir,ndis6Started))
        return error(w,"A kit file is still in use. The kit files were retained. Close it and run Uninstall to retry.");
    if (hostWritten && remove(ndishost))
        return error(w,"A kit file is still in use. The kit files were retained. Close it and run Uninstall to retry.");
#ifdef WK_WPA
    /* The supplicant, when its registration was reached, unregistered and
     * its Supplicant key deleted before the marker and its programs are
     * taken back; a failed unreg or key deletion keeps the kit for a retry,
     * as the host's removal does. */
    if (wpaRegistered) {
#if defined(_WIN32) && defined(WK_SETUP)
        if (maintenance) WkWirelessGroup(w,dir,FALSE);
#endif
        if (execWait(ndisdir,"WKWPASVC.EXE","unreg")!=0)
            return error(w,"The supplicant service could not be removed. The kit files were retained. Run Uninstall to retry.");
        if (!regDeleteTree(HKEY_LOCAL_MACHINE,WPA_KEY))
            return error(w,"The saved wireless networks could not be removed. The kit files were retained. Run Uninstall to retry.");
    }
#endif
#endif
#if defined(_WIN32) && defined(WK_SETUP)
    if (versionWritten) remove(versionPath);
    if (!maintenance)
#endif
    remove(manifest);
#ifdef WK_NDIS
    /* A failure before the NDIS folder was reached, or with the component
     * unticked, must not name it at all. */
    if (stagedMade) remove(staged);
#ifdef WK_WPA
    for (i=0;i<wpaWritten;++i) { wsprintf(to,"%s\\%s",ndisdir,wpaFiles[i]); remove(to); }
#endif
    if (ndisMade) {
        for (i=0;i<ndisWritten;++i) { wsprintf(to,"%s\\%s",ndisdir,ndisFiles[i]); remove(to); }
        rmdir(ndisdir);
    }
#endif
    for (i=0;i<written;++i) { wsprintf(to,"%s\\%s",dir,files[i]); remove(to); }
#if defined(_WIN32) && defined(WK_SETUP)
    if (!maintenance)
#endif
    rmdir(dir);
    return why ? error(w,why) : FALSE;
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
#ifdef WK_NDIS
    if (!ndis6RemoveWithLevels(w,dir,FALSE,NULL) || !removeComponents(w,dir,TRUE,TRUE)) return FALSE;
#endif
#ifdef _WIN32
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
    if (!WkGroup(w,dir,FALSE,FALSE)) return error(w,"Program Manager could not remove the kit group.");
    for (i=0;i<KIT_FILE_COUNT;++i) {
        wsprintf(to,"%s\\%s",dir,files[i]);
        if (access(to,0)==0 && remove(to)) return error(w,"A kit file is still in use. Close it and retry.");
    }
#ifdef _WIN32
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
