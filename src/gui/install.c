#include "kit.h"
#include "wkrt.h"
#include <string.h>

extern BOOL WkGroup(HWND,const char *,BOOL,BOOL);
#ifdef _WIN32
#define KERNEL_FILE "WINWDM.SYS"
#else
#define KERNEL_FILE "WINWDM.386"
#endif
static const char *files[]={KERNEL_FILE,"INFO.EXE","UNINST.EXE"};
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
static BOOL ndisHostPath(char *path)
{
    int n=GetWindowsDirectory(path,PATH_CAP);
    if (!n || n>PATH_CAP-32) return FALSE;
    strcat(path,"\\SYSTEM32\\DRIVERS\\" NDIS_HOST);
    return TRUE;
}
#endif
#ifdef WK_WPA
#ifndef _WIN32
#error The WPA component is offered on NT 3.x only; Windows 3.x has no supplicant before release 2 (record 0036, section 3.14).
#endif
/* The optional WPA supplicant component on NT 3.1 to 3.51 (record 0036,
 * section 3.13; question 482): the programs WKWPA.EXE and WKWPASVC.EXE in
 * the kit's NDIS folder, the service created stopped by WKWPASVC.EXE's "reg",
 * which also makes the Supplicant key with its security descriptor (section
 * 3.8). */
static const char *wpaFiles[]={"WKWPA.EXE","WKWPASVC.EXE"};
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

/* Deletes the key and everything under it: RegDeleteKeyA removes only an
 * empty key, so the subkeys go first, the deepest last. A key that is not
 * there is already gone. */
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
static BOOL driverChange(const char *driver,BOOL install)
{
#ifdef _WIN32
    return WkService(driver,install);
#else
    return WkEditVxd(driver,install);
#endif
}
#ifdef _WIN32
static const char arpKey[]="Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit";

static BOOL hasAddRemovePrograms(void)
{
    DWORD version=GetVersion();
    return !(version & 0x80000000UL) && (version & 0xffUL)>=4;
}

static BOOL registerUninstaller(const char *dir,BOOL *opened)
{
    HKEY key;
    LONG result;
    char command[PATH_CAP];
    static const char displayName[]=KIT_TITLE;
    static const char publisher[]="Retro Driver Consortium";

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

static BOOL unregisterUninstaller(void)
{
    LONG result=RegDeleteKeyA(HKEY_LOCAL_MACHINE,arpKey);
    return result==ERROR_SUCCESS || result==ERROR_FILE_NOT_FOUND;
}
#endif

#if defined(_WIN32) && defined(WK_SETUP)
/* Match DESKTOP's release version. KIT.ID retains its original ownership
 * format, including for the uninstaller of an older kit. */
#define VERSION_TEXT(value) #value
#define KIT_VERSION_TEXT(value) VERSION_TEXT(value)
static const char kitVersion[]=KIT_VERSION_TEXT(WK_KIT_VERSION);
#undef KIT_VERSION_TEXT
#undef VERSION_TEXT

static BOOL versionMatch(const char *path)
{
    FILE *f=fopen(path,"rb");
    char version[sizeof(kitVersion)];
    size_t bytes;
    if (!f) return FALSE;
    bytes=fread(version,1,sizeof(version),f);
    fclose(f);
    return bytes==sizeof(version)-1 && !memcmp(version,kitVersion,bytes);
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

static BOOL changeLevels(HWND w,const char *optionPath,unsigned wdm,unsigned ndis,int optIn)
{
    if (optIn>=0 && !owned(optionPath)) {
        FILE *f=fopen(optionPath,"wb");
        BOOL ok;
        if (!f) return error(w,"Setup could not save the reported levels.");
        ok=fwrite(marker,1,sizeof(marker)-1,f)==sizeof(marker)-1;
        if (fclose(f) || !ok) {
            remove(optionPath);
            return error(w,"Setup could not save the reported levels.");
        }
    }
    if (!WkChangeLevels(wdm,ndis,optIn))
        return error(w,"Setup could not save the reported levels.");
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
        for (i=0;i<2;++i) {
            wsprintf(to,"%s\\NDIS\\%s",dir,wpaFiles[i]);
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
        if (ndisHostPath(host) && access(host,0)==0 && remove(host))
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

BOOL WkInstall(HWND w, unsigned selection, BOOL ndis, BOOL wpa, BOOL approximate,
               unsigned wdmLevel, unsigned ndisLevel, BOOL silent)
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
    char optionPath[PATH_CAP];
    BOOL optionMarked=FALSE;
    BOOL arpOpened=FALSE, levelsSaved=FALSE;
#ifdef WK_SETUP
    BOOL maintenance, installedNdis, installedWpa, versionWritten=FALSE, levelsKept=FALSE;
    char versionPath[PATH_CAP];
#endif
#endif

#ifdef WK_NDIS
    int ndisWritten=0;
    BOOL ndisMade=FALSE, hostWritten=FALSE, stagedMade=FALSE;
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
#endif
#ifndef _WIN32
    (void)approximate;
#endif
#ifdef _WIN32
    optionPath[0]=0;
#endif
    silentInstall=silent;
#ifdef WK_INSTALL_TRACE
    startInstallTrace();
#endif
    if (selection>=WK_TARGET_COUNT) {
        WK_TRACE("validate target","selection index",selection);
        return error(w,"Select a WDM version.");
    }
    if (!paths(dir,driver,manifest)) return error(w,"Cannot locate the Windows directory.");
#ifdef _WIN32
    wsprintf(optionPath,"%s\\WDM120.ID",dir);
#endif
    if (GetWindowsDirectory(to,sizeof(to)) && strlen(to)<PATH_CAP-17) {
        strcat(to,"\\WDMKIT\\KIT.ID");
        if (!access(to,0)) return error(w,"Remove the earlier WDM Compatibility Kit before installing WINWDM.");
    }
#if defined(_WIN32) && defined(WK_SETUP)
    wsprintf(versionPath,"%s\\KIT.VER",dir);
    maintenance=WkInstalledComponents(&installedNdis,&installedWpa);
    if (!maintenance)
#endif
    if (owned(manifest)) return error(w,"The kit is already installed. Run Uninstall before installing again.");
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
    if (!leaf || leaf-source>PATH_CAP-16) return error(w,"The installation path is too long.");
#if defined(_WIN32) && defined(WK_SETUP)
    if (maintenance) {
        DWORD version=GetVersion();
        if (!(version & 0x80000000UL) && (version & 0xffUL)==3 &&
            !WkHostKeepsLevels(&levelsKept))
            return error(w,"Setup could not read the reported levels.");
#ifdef WK_NDIS
        /* Draft wording. Check every removal before taking back a component. */
#ifndef WK_WPA
        if (installedWpa && !ndis)
            return error(w,"Use Setup with the supplicant component to remove this NDIS layer.");
#endif
        if (installedNdis && !ndis && !networkClear())
            return error(w,"Remove the WINWDM adapter in Network Setup before removing NDIS.");
        if (!removeComponents(w,dir,installedNdis && !ndis,installedWpa && !wpa))
            return FALSE;
#ifdef WK_WPA
        /* Draft wording. Component removal has already succeeded. */
        if (installedWpa && !wpa && !WkWirelessGroup(w,dir,FALSE)) {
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
    for (i=0;i<3;++i) {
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
    i=(fwrite(kitVersion,1,sizeof(kitVersion)-1,f)==sizeof(kitVersion)-1);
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
        if (!ndisHostPath(ndishost)) goto failed;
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
            /* Draft wording for the maintainers. */
            if (!silentInstall)
                MessageBox(w,"Setup kept the existing WDMHOST levels. Use HOSTCTL to change them.",KIT_TITLE,MB_OK);
        } else if (!changeLevels(w,optionPath,wdmLevel,ndisLevel,approximate)) return FALSE;
#ifdef WK_NDIS
        if (ndis && !installedNdis) showAdapterNote(w,ndisdir);
#endif
        goto installed;
    }
#endif
    registered=driverChange(driver,TRUE);
    if (!registered) goto failed;
#ifdef _WIN32
    if (approximate) {
        /* The ownership marker first, written whole and closed, so that
         * Uninstall can always find it if the choice is saved and a later
         * removal of the choice fails (Uninstall needs the marker to own
         * the choice). */
        f=fopen(optionPath,"wb");
        if (!f) {
            WK_TRACE("marker open","WDM120.ID",GetLastError());
            goto failed;
        }
        /* Owned from its creation: a short write or a failed close still
         * leaves a file that the rollback removes. */
        optionMarked=TRUE;
        i=(fwrite(marker,1,sizeof(marker)-1,f)==sizeof(marker)-1);
        if (!i) WK_TRACE("marker write","WDM120.ID",GetLastError());
        if (fclose(f) || !i) {
            if (i) WK_TRACE("marker close","WDM120.ID",GetLastError());
            goto failed;
        }
        if (!WkApproximateChoice(TRUE)) goto failed;
        optionWritten=TRUE;
    }
#endif
    if (!WkGroup(w,dir,TRUE,wpa)) goto failed;
#ifdef _WIN32
    if (wdmLevel) {
        if (!WkSaveLevels(wdmLevel,ndisLevel)) {
            WK_TRACE("WkSaveLevels","reported levels",1);
            why="Setup could not save the reported levels.";
            goto failed;
        }
        levelsSaved=TRUE;
    }
    if (hasAddRemovePrograms() && !registerUninstaller(dir,&arpOpened)) goto failed;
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
    if (optionWritten && !WkApproximateChoice(FALSE))
        return error(w,"Could not remove the approximate WDM choice. Run Uninstall to retry.");
    if (optionMarked && remove(optionPath))
        return error(w,"Could not remove the approximate WDM marker. Run Uninstall to retry.");
    if (levelsSaved && !WkClearPendingLevels())
        return error(w,"Could not remove the pending reported levels. Run Uninstall to retry.");
    /* Wording approved (roadmap question 566). */
    if (arpOpened && !unregisterUninstaller())
        return error(w,"Could not remove the Add/Remove Programs entry. Run Uninstall to retry.");
#endif
    if (registered) { WkGroup(w,dir,FALSE,FALSE); if (!driverChange(driver,FALSE))
        return error(w,"Driver rollback failed. The driver files were retained. Run Uninstall to retry."); }
#ifdef WK_NDIS
    /* The host goes first and its failure keeps the marker, the INF and the
     * uninstaller, so that Uninstall can still prove the host is the kit's. */
    if (hostWritten && remove(ndishost))
        return error(w,"A kit file is still in use. The kit files were retained. Close it and run Uninstall to retry.");
#ifdef WK_WPA
    /* The supplicant, when its registration was reached, unregistered and
     * its Supplicant key deleted before the marker and its programs are
     * taken back; a failed unreg or key deletion keeps the kit for a retry,
     * as the host's removal does. */
    if (wpaRegistered) {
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
    return error(w,why);
}

BOOL WkUninstall(HWND w)
{
    char dir[PATH_CAP],driver[PATH_CAP],manifest[PATH_CAP],to[PATH_CAP]; int i;
    if (!paths(dir,driver,manifest) || !owned(manifest))
        return error(w,"Cannot verify the installed kit.");
    if (!driverChange(driver,FALSE)) return error(w,"Could not unregister the driver. Close WINWDM Info and retry.");
#ifdef WK_NDIS
    if (!removeComponents(w,dir,TRUE,TRUE)) return FALSE;
#endif
#ifdef _WIN32
    if (!WkClearPendingLevels()) return error(w,"Could not remove the pending reported levels.");
    wsprintf(to,"%s\\WDM120.ID",dir);
    if (owned(to)) {
        if (!WkApproximateChoice(FALSE)) return error(w,"Could not remove the approximate WDM choice.");
        if (remove(to)) return error(w,"Could not remove the approximate WDM marker.");
    }
    /* Wording approved (roadmap question 566). */
    if (hasAddRemovePrograms() && !unregisterUninstaller())
        return error(w,"Could not remove the Add/Remove Programs entry. Retry the removal.");
#endif
    if (!WkGroup(w,dir,FALSE,FALSE)) return error(w,"Program Manager could not remove the kit group.");
    for (i=0;i<3;++i) {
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
