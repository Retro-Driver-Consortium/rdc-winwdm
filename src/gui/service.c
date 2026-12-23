#include "kit.h"
#include <winsvc.h>
#include "../include/wkhiveflush.h"

static void detachFilter(void)
{
    DWORD bytes;
    HANDLE dev=CreateFileA("\\\\.\\WdmKit",GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                           NULL,OPEN_EXISTING,0,NULL);
    if (dev!=INVALID_HANDLE_VALUE) {
        DeviceIoControl(dev,WK_IOCTL_QUIESCE,NULL,0,NULL,0,&bytes,NULL);
        CloseHandle(dev);
    }
}

/* The named service belongs to this kit. Do not replace an existing service. */
BOOL WkService(const char *path, BOOL install)
{
    SC_HANDLE manager, service;
    SERVICE_STATUS state;
    DWORD start;
    BOOL ok=FALSE;
    if (install && GetFileAttributesA(path)==(DWORD)-1) {
        WK_TRACE("GetFileAttributesA",path,GetLastError());
        return FALSE;
    }
    manager=OpenSCManagerA(NULL,NULL,install ? SC_MANAGER_CREATE_SERVICE : SC_MANAGER_CONNECT);
    if (!manager) {
        if (install) WK_TRACE("OpenSCManagerA","WdmKit",GetLastError());
        return FALSE;
    }
    if (install) {
        service=CreateServiceA(manager,"WdmKit","WINWDM",SERVICE_START|DELETE,
            SERVICE_KERNEL_DRIVER,SERVICE_SYSTEM_START,SERVICE_ERROR_NORMAL,
            "\\SystemRoot\\" KIT_DIR "\\WINWDM.SYS",NULL,NULL,NULL,NULL,NULL);
        if (service) {
            /* The service's key is on the disk before its driver starts. */
            WkCommitSystemHive();
            ok=StartServiceA(service,0,NULL);
            if (!ok) {
                WK_TRACE("StartServiceA","WdmKit",GetLastError());
                DeleteService(service);
            }
        } else WK_TRACE("CreateServiceA","WdmKit",GetLastError());
    } else {
        service=OpenServiceA(manager,"WdmKit",SERVICE_STOP|SERVICE_QUERY_STATUS|DELETE);
        if (!service && GetLastError()==ERROR_SERVICE_DOES_NOT_EXIST) ok=TRUE;
        if (service && QueryServiceStatus(service,&state)) {
            if (state.dwCurrentState!=SERVICE_STOPPED && state.dwCurrentState!=SERVICE_STOP_PENDING) {
                detachFilter();
                ControlService(service,SERVICE_CONTROL_STOP,&state);
            }
            start=GetTickCount();
            while (state.dwCurrentState!=SERVICE_STOPPED && GetTickCount()-start<5000UL) {
                Sleep(100);
                if (!QueryServiceStatus(service,&state)) break;
            }
            if (state.dwCurrentState==SERVICE_STOPPED) ok=DeleteService(service);
        }
    }
    if (service) CloseServiceHandle(service);
    CloseServiceHandle(manager);
    return ok;
}

/* Setup's choice, not the driver's service. UI: record 0040, 5.2. Wording approval: roadmap question 566.
 * Refuse an existing value, so rollback never removes someone else's value. */
BOOL WkApproximateChoice(BOOL install, unsigned choice)
{
    HKEY key;
    DWORD setting=choice, type, bytes=4, value;
    LONG result;
    const char *path="Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit";
    if (!install) {
        result=RegOpenKeyA(HKEY_LOCAL_MACHINE,path,&key);
        if (result==ERROR_FILE_NOT_FOUND) return TRUE;
    } else result=RegCreateKeyA(HKEY_LOCAL_MACHINE,path,&key);
    if (result!=ERROR_SUCCESS) {
        if (install) WK_TRACE("Approximate RegCreateKeyA","WdmKit",result);
        return FALSE;
    }
    if (install) {
        result=RegQueryValueExA(key,"WdmApproximate",NULL,&type,(BYTE *)&value,&bytes);
        if (result==ERROR_FILE_NOT_FOUND) {
            result=RegSetValueExA(key,"WdmApproximate",0,REG_DWORD,(BYTE *)&setting,4);
            if (result!=ERROR_SUCCESS) WK_TRACE("Approximate RegSetValueExA","WdmApproximate",result);
        } else {
            WK_TRACE("Approximate RegQueryValueExA (value present or query error)","WdmApproximate",result);
            result=ERROR_ALREADY_EXISTS;
        }
    } else {
        BOOL matches;
        result=RegQueryValueExA(key,"WdmApproximate",NULL,&type,(BYTE *)&value,&bytes);
        matches=result==ERROR_SUCCESS && type==REG_DWORD && bytes==4 &&
                value==(choice ? choice : 1);
        if (matches) result=RegDeleteValueA(key,"WdmApproximate");
        if (result==ERROR_FILE_NOT_FOUND || result==ERROR_MORE_DATA) result=ERROR_SUCCESS;
    }
    RegCloseKey(key);
    return result==ERROR_SUCCESS;
}

/* NT3 Setup leaves the host unregistered. HOSTCTL applies these settings
 * when it creates the service. Preserve settings already staged by a kit. */
static const char pendingLevels[]="Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit";
static const char wdmLevelName[]="WdmMaxLevel";

#ifndef WK_SERVICE_TOOL
/* An unowned level can share the uninstall key with the wizard's entry. */
BOOL WkKeepSetupRecord(BOOL *kept)
{
    HKEY key;
    DWORD value, type, bytes=4;
    LONG result=RegOpenKeyA(HKEY_LOCAL_MACHINE,pendingLevels,&key);
    *kept=FALSE;
    if (result==ERROR_FILE_NOT_FOUND) return TRUE;
    if (result!=ERROR_SUCCESS) return FALSE;
    result=RegQueryValueExA(key,"WdmApproximate",NULL,&type,(BYTE *)&value,&bytes);
    if (result!=ERROR_SUCCESS && result!=ERROR_FILE_NOT_FOUND && result!=ERROR_MORE_DATA) {
        RegCloseKey(key);
        return FALSE;
    }
    *kept=result==ERROR_SUCCESS && type==REG_DWORD && bytes==4 && value==2;
    if (*kept) {
        static const char *const arp[]={"DisplayName","Publisher","UninstallString"};
        BYTE saved[3][PATH_CAP];
        DWORD types[3], sizes[3];
        BOOL removed[3]={FALSE,FALSE,FALSE};
        unsigned i;
        for (i=0;i<3;++i) {
            sizes[i]=sizeof(saved[i]);
            result=RegQueryValueExA(key,arp[i],NULL,&types[i],saved[i],&sizes[i]);
            if (result==ERROR_FILE_NOT_FOUND) sizes[i]=0;
            else if (result!=ERROR_SUCCESS || types[i]!=REG_SZ || !sizes[i]) {
                RegCloseKey(key);
                return FALSE;
            }
        }
        for (i=0;i<3;++i) {
            if (!sizes[i]) continue;
            result=RegDeleteValueA(key,arp[i]);
            if (result==ERROR_SUCCESS) removed[i]=TRUE;
            else if (result!=ERROR_FILE_NOT_FOUND) {
                while (i) {
                    --i;
                    if (removed[i] && RegSetValueExA(key,arp[i],0,types[i],saved[i],sizes[i])!=ERROR_SUCCESS)
                        WK_TRACE("restore uninstall entry",arp[i],1);
                }
                RegCloseKey(key);
                return FALSE;
            }
        }
    }
    RegCloseKey(key);
    return TRUE;
}
#endif

#if !defined(WK_SERVICE_TOOL)
static const char hostLevels[]="System\\CurrentControlSet\\Services\\WDMHOST";

#ifdef WK_SETUP
static LONG hostOwnership(BOOL *owned)
{
    HKEY settings;
    char mark[2];
    DWORD type, bytes=sizeof(mark);
    LONG result=RegOpenKeyExA(HKEY_LOCAL_MACHINE,pendingLevels,0,KEY_QUERY_VALUE,&settings);
    if (result==ERROR_SUCCESS) {
        result=RegQueryValueExA(settings,"HostService",NULL,&type,(BYTE *)mark,&bytes);
        RegCloseKey(settings);
        *owned=result==ERROR_SUCCESS && type==REG_SZ && bytes==sizeof(mark) &&
               mark[0]=='1' && mark[1]=='\0';
    } else if (result!=ERROR_FILE_NOT_FOUND) return result;
    else *owned=FALSE;
    return ERROR_SUCCESS;
}
#endif

static BOOL readLevel(HKEY key,const char *name,DWORD *value)
{
    DWORD type, bytes=sizeof(*value);
    LONG result=RegQueryValueExA(key,name,NULL,&type,(BYTE *)value,&bytes);
    if (result==ERROR_FILE_NOT_FOUND) { *value=0; return TRUE; }
    return result==ERROR_SUCCESS && type==REG_DWORD && bytes==sizeof(*value);
}

static BOOL restoreLevel(HKEY key,const char *name,DWORD value)
{
    LONG result;
    if (value) return RegSetValueExA(key,name,0,REG_DWORD,(BYTE *)&value,4)==ERROR_SUCCESS;
    result=RegDeleteValueA(key,name);
    return result==ERROR_SUCCESS || result==ERROR_FILE_NOT_FOUND;
}

#ifdef WK_SETUP
BOOL WkHostKeepsLevels(BOOL *kept)
{
    HKEY key;
    BOOL owned;
    LONG result;
    *kept=FALSE;
    if (hostOwnership(&owned)!=ERROR_SUCCESS) return FALSE;
    if (owned) return TRUE;
    result=RegOpenKeyExA(HKEY_LOCAL_MACHINE,hostLevels,0,KEY_QUERY_VALUE,&key);
    if (result==ERROR_FILE_NOT_FOUND) return TRUE;
    if (result!=ERROR_SUCCESS) return FALSE;
    RegCloseKey(key);
    *kept=TRUE;
    return TRUE;
}

static LONG openLevels(HKEY *key, REGSAM access)
{
    BOOL owned;
    LONG result=hostOwnership(&owned);
    if (result!=ERROR_SUCCESS) return result;
    if (owned) {
        result=RegOpenKeyExA(HKEY_LOCAL_MACHINE,hostLevels,0,access,key);
        if (result!=ERROR_FILE_NOT_FOUND) return result;
    }
    result=RegOpenKeyExA(HKEY_LOCAL_MACHINE,pendingLevels,0,access,key);
    if (result==ERROR_FILE_NOT_FOUND && (access & KEY_SET_VALUE))
        result=RegCreateKeyA(HKEY_LOCAL_MACHINE,pendingLevels,key);
    return result;
}

BOOL WkReadLevels(unsigned *wdm,unsigned *approximate)
{
    HKEY key;
    DWORD w, a;
    BOOL ok;
    LONG result=openLevels(&key,KEY_QUERY_VALUE);
    if (result==ERROR_FILE_NOT_FOUND) {
        *wdm=0;
        *approximate=FALSE;
        return TRUE;
    }
    if (result!=ERROR_SUCCESS) return FALSE;
    ok=readLevel(key,wdmLevelName,&w) &&
       readLevel(key,"WdmApproximate",&a);
    RegCloseKey(key);
    if (!ok) return FALSE;
    *wdm=w; *approximate=(unsigned)a;
    return TRUE;
}

BOOL WkChangeLevels(unsigned wdm,int optIn,BOOL ownedApproximate,BOOL owned600)
{
    HKEY key;
    DWORD value, previousWdm=0, previousApproximate=0;
    DWORD approximateRecord=0;
    LONG result;
    BOOL wdmChanged=FALSE, approximateMarked=FALSE;
    BOOL approximateChanged=FALSE;
    if (!wdm && optIn<0) return TRUE;
    if (openLevels(&key,KEY_SET_VALUE|KEY_QUERY_VALUE)!=ERROR_SUCCESS) return FALSE;
    if (((wdm || optIn==2) && !readLevel(key,wdmLevelName,&previousWdm)) ||
        (optIn>=0 && !readLevel(key,"WdmApproximate",&previousApproximate)) ||
        (optIn==2 && (!readLevel(key,"SetupWdmApproximate",&approximateRecord) ||
                      (previousApproximate &&
                       !(previousApproximate==1 && ownedApproximate) &&
                       !(previousApproximate==2 && (approximateRecord==2 || owned600))))))
        goto failed;
    if (optIn==2) {
        result=RegDeleteValueA(key,wdmLevelName);
        if (result!=ERROR_SUCCESS && result!=ERROR_FILE_NOT_FOUND) goto failed;
        wdmChanged=result==ERROR_SUCCESS;
    } else if (wdm) {
        value=wdm;
        if (RegSetValueExA(key,wdmLevelName,0,REG_DWORD,(BYTE *)&value,4)!=ERROR_SUCCESS)
            goto failed;
        wdmChanged=TRUE;
    }
    if (optIn>=0) {
        value=optIn;
        if (optIn==2 && previousApproximate!=2 && !approximateRecord) {
            if (RegSetValueExA(key,"SetupWdmApproximate",0,REG_DWORD,(BYTE *)&value,4)!=ERROR_SUCCESS)
                goto failed;
            approximateMarked=TRUE;
        }
        if (RegSetValueExA(key,"WdmApproximate",0,REG_DWORD,(BYTE *)&value,4)!=ERROR_SUCCESS)
            goto failed;
        approximateChanged=TRUE;
    }
    RegCloseKey(key);
    return TRUE;

failed:
    /* A value we could not restore still needs its ownership record. */
    if (approximateChanged && !restoreLevel(key,"WdmApproximate",previousApproximate))
        WK_TRACE("restore level","WdmApproximate",1);
    else if (approximateMarked && !restoreLevel(key,"SetupWdmApproximate",0))
        WK_TRACE("restore level","SetupWdmApproximate",1);
    if (wdmChanged && !restoreLevel(key,wdmLevelName,previousWdm))
        WK_TRACE("restore level",wdmLevelName,1);
    RegCloseKey(key);
    return FALSE;
}
#endif

/* A HOSTCTL registration does not make the service itself Setup-owned. */
static BOOL clearSetupValue(const char *path,BOOL requireRecord)
{
    static const char name[]="WdmApproximate", record[]="SetupWdmApproximate";
    const DWORD expected=2;
    HKEY key;
    DWORD type, bytes=4, value, written=0;
    LONG result=RegOpenKeyExA(HKEY_LOCAL_MACHINE,path,0,KEY_QUERY_VALUE|KEY_SET_VALUE,&key);
    if (result==ERROR_FILE_NOT_FOUND) return TRUE;
    if (result!=ERROR_SUCCESS) return FALSE;
    if (!readLevel(key,record,&written)) {
        RegCloseKey(key);
        return FALSE;
    }
    result=RegQueryValueExA(key,name,NULL,&type,(BYTE *)&value,&bytes);
    if (result==ERROR_SUCCESS && type==REG_DWORD && bytes==4 && value==expected &&
        (!requireRecord || written==expected))
        result=RegDeleteValueA(key,name);
    if ((result==ERROR_SUCCESS || result==ERROR_FILE_NOT_FOUND || result==ERROR_MORE_DATA) &&
        written==expected) result=RegDeleteValueA(key,record);
    RegCloseKey(key);
    return result==ERROR_SUCCESS || result==ERROR_FILE_NOT_FOUND || result==ERROR_MORE_DATA;
}

BOOL WkClearSetupChoice(void)
{
    return clearSetupValue(hostLevels,TRUE) && clearSetupValue(pendingLevels,FALSE);
}
#endif

BOOL WkSaveLevels(unsigned wdm)
{
    HKEY key;
    DWORD value, bytes=4, wdmValue=wdm;
    LONG result;
    if (RegCreateKeyA(HKEY_LOCAL_MACHINE,pendingLevels,&key)!=ERROR_SUCCESS) return FALSE;
    if (RegQueryValueExA(key,wdmLevelName,NULL,NULL,(BYTE *)&value,&bytes)!=ERROR_FILE_NOT_FOUND) {
        RegCloseKey(key);
        return FALSE;
    }
    result=wdm ? RegSetValueExA(key,wdmLevelName,0,REG_DWORD,(BYTE *)&wdmValue,4) : ERROR_SUCCESS;
    RegCloseKey(key);
    return result==ERROR_SUCCESS;
}

BOOL WkClearPendingLevels(void)
{
    HKEY key;
    LONG result=RegOpenKeyA(HKEY_LOCAL_MACHINE,pendingLevels,&key);
    if (result==ERROR_FILE_NOT_FOUND) return TRUE;
    if (result!=ERROR_SUCCESS) return FALSE;
    result=RegDeleteValueA(key,wdmLevelName);
    RegCloseKey(key);
    return result==ERROR_SUCCESS || result==ERROR_FILE_NOT_FOUND;
}

#if defined(WK_SETUP) && !defined(WK_SERVICE_TOOL)
#include "../include/wkaudreg.h"

/* Setup's audio choices (design record 0181, section 10): in the host's
 * service key, or, where HOSTCTL has not made the host yet, beside the
 * pending WDM level, from where HOSTCTL takes them. */
static HcAudioValue audioBefore[WK_AUDIO_SETTINGS];
static const char *audioSaved;

static LONG openAudio(HKEY *key, REGSAM access, const char **path)
{
    LONG result=RegOpenKeyExA(HKEY_LOCAL_MACHINE,*path=hostLevels,0,access,key);
    if (result!=ERROR_FILE_NOT_FOUND) return result;
    result=RegOpenKeyExA(HKEY_LOCAL_MACHINE,*path=pendingLevels,0,access,key);
    if (result==ERROR_FILE_NOT_FOUND && (access & KEY_SET_VALUE))
        result=RegCreateKeyA(HKEY_LOCAL_MACHINE,pendingLevels,key);
    return result;
}

BOOL WkReadAudio(DWORD values[WK_AUDIO_SETTINGS])
{
    HKEY key;
    const char *path;
    unsigned s;
    BOOL ok=TRUE;
    LONG result=openAudio(&key,KEY_QUERY_VALUE,&path);
    for (s=0;s<WK_AUDIO_SETTINGS;++s) values[s]=WkAudioSettingDefault(s);
    if (result==ERROR_FILE_NOT_FOUND) return TRUE;
    if (result!=ERROR_SUCCESS) return FALSE;
    for (s=0;s<WK_AUDIO_SETTINGS;++s) {
        HcAudioValue v;
        int invalid;
        if (wkAudioRead(&key,WkAudioSettingName(s),&v)) values[s]=HcAudioTaken(s,&v,&invalid);
        else ok=FALSE;
    }
    RegCloseKey(key);
    return ok;
}

/* All three or none. *restart: the host that is there read other values. */
BOOL WkSaveAudio(const DWORD values[WK_AUDIO_SETTINGS],BOOL *restart)
{
    static const int all[WK_AUDIO_SETTINGS]={1,1,1};
    unsigned long wanted[WK_AUDIO_SETTINGS];
    HcAudioStore store;
    HKEY key;
    const char *path;
    unsigned s;
    BOOL ok=TRUE;
    *restart=FALSE;
    if (openAudio(&key,KEY_QUERY_VALUE|KEY_SET_VALUE,&path)!=ERROR_SUCCESS) return FALSE;
    wkAudioStore(&store,&key);
    for (s=0;s<WK_AUDIO_SETTINGS;++s) {
        int invalid;
        wanted[s]=values[s];
        if (!wkAudioRead(&key,WkAudioSettingName(s),&audioBefore[s])) ok=FALSE;
        else if (path==hostLevels && HcAudioTaken(s,&audioBefore[s],&invalid)!=wanted[s]) *restart=TRUE;
    }
    ok=ok && HcAudioSet(&store,all,wanted)==HC_AUDIO_OK;
    RegCloseKey(key);
    if (ok) audioSaved=path;
    return ok;
}

/* Puts back what WkSaveAudio found. A key that is gone holds nothing. */
BOOL WkRestoreAudio(void)
{
    HKEY key;
    unsigned s;
    BOOL ok=TRUE;
    LONG result;
    if (!audioSaved) return TRUE;
    result=RegOpenKeyExA(HKEY_LOCAL_MACHINE,audioSaved,0,KEY_SET_VALUE,&key);
    if (result==ERROR_FILE_NOT_FOUND) return TRUE;
    if (result!=ERROR_SUCCESS) return FALSE;
    for (s=0;s<WK_AUDIO_SETTINGS;++s)
        if (!wkAudioRestore(&key,WkAudioSettingName(s),&audioBefore[s])) ok=FALSE;
    RegCloseKey(key);
    if (ok) audioSaved=NULL;
    return ok;
}

static BOOL runHostctl(const char *hostctl,const char *arguments)
{
    char command[PATH_CAP+32];
    STARTUPINFOA startup;
    PROCESS_INFORMATION child;
    DWORD code=1;
    wsprintf(command,"\"%s\" %s",hostctl,arguments);
    memset(&startup,0,sizeof(startup));
    startup.cb=sizeof(startup);
    startup.dwFlags=STARTF_USESHOWWINDOW;
    startup.wShowWindow=SW_HIDE;
    if (!CreateProcessA(hostctl,command,NULL,NULL,FALSE,0,NULL,NULL,&startup,&child)) {
        WK_TRACE("start HOSTCTL",arguments,GetLastError());
        return FALSE;
    }
    WaitForSingleObject(child.hProcess,INFINITE);
    GetExitCodeProcess(child.hProcess,&code);
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
    WK_TRACE("HOSTCTL",arguments,code);
    return code==0;
}

/* On an upgrade, HOSTCTL puts this kit's WDMWAVE.DLL in the system and adds
 * the mixer entry, where the wave driver is registered. */
BOOL WkRefreshWave(const char *hostctl)
{
    char name[8], value[PATH_CAP];
    int i;
    for (i=0;i<10;++i) {
        if (i) wsprintf(name,"wave%d",i);
        else strcpy(name,"wave");
        GetPrivateProfileStringA("Drivers32",name,"",value,sizeof(value),"system.ini");
        if (!lstrcmpi(value,"wdmwave.dll")) break;
    }
    if (i==10) return TRUE;
    return runHostctl(hostctl,"wave install /setup");
}

/* On an upgrade or repair, HOSTCTL connects the sound drivers that its
 * install has marked, or does nothing. */
BOOL WkConnectSound(const char *hostctl) { return runHostctl(hostctl,"winmm auto"); }
#endif

#if !defined(WK_SERVICE_TOOL)
/* Setup's pending audio values, which HOSTCTL has copied or never will. */
BOOL WkClearPendingAudio(void)
{
    static const char *const names[]={"VolumeControl","SoftwareMixer","RateConversionQuality"};
    HKEY key;
    unsigned i;
    BOOL ok=TRUE;
    LONG result=RegOpenKeyA(HKEY_LOCAL_MACHINE,pendingLevels,&key);
    if (result==ERROR_FILE_NOT_FOUND) return TRUE;
    if (result!=ERROR_SUCCESS) return FALSE;
    for (i=0;i<3;++i) {
        result=RegDeleteValueA(key,names[i]);
        if (result!=ERROR_SUCCESS && result!=ERROR_FILE_NOT_FOUND) ok=FALSE;
    }
    RegCloseKey(key);
    return ok;
}
#endif
