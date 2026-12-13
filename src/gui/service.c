#include "kit.h"
#include <winsvc.h>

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
static const char *const levelNames[]={"WdmMaxLevel","NdisMaxLevel"};

#ifndef WK_SERVICE_TOOL
/* An unowned level can share the uninstall key with the wizard's entry. */
BOOL WkKeepSetupRecord(BOOL *kept)
{
    static const char *const names[]={"WdmApproximate","NdisMaxLevel"};
    static const DWORD expected[]={2,0x614};
    HKEY key;
    unsigned i;
    LONG result=RegOpenKeyA(HKEY_LOCAL_MACHINE,pendingLevels,&key);
    *kept=FALSE;
    if (result==ERROR_FILE_NOT_FOUND) return TRUE;
    if (result!=ERROR_SUCCESS) return FALSE;
    for (i=0;i<2;++i) {
        DWORD value, type, bytes=4;
        result=RegQueryValueExA(key,names[i],NULL,&type,(BYTE *)&value,&bytes);
        if (result==ERROR_FILE_NOT_FOUND || result==ERROR_MORE_DATA) continue;
        if (result!=ERROR_SUCCESS) { RegCloseKey(key); return FALSE; }
        if (type==REG_DWORD && bytes==4 && value==expected[i]) *kept=TRUE;
    }
    if (*kept) {
        static const char *const arp[]={"DisplayName","Publisher","UninstallString"};
        BYTE saved[3][PATH_CAP];
        DWORD types[3], sizes[3];
        BOOL removed[3]={FALSE,FALSE,FALSE};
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

BOOL WkReadLevels(unsigned *wdm,unsigned *ndis,unsigned *approximate)
{
    HKEY key;
    DWORD w, n, a;
    BOOL ok;
    LONG result=openLevels(&key,KEY_QUERY_VALUE);
    if (result==ERROR_FILE_NOT_FOUND) {
        *wdm=*ndis=0;
        *approximate=FALSE;
        return TRUE;
    }
    if (result!=ERROR_SUCCESS) return FALSE;
    ok=readLevel(key,levelNames[0],&w) && readLevel(key,levelNames[1],&n) &&
       readLevel(key,"WdmApproximate",&a);
    RegCloseKey(key);
    if (!ok) return FALSE;
    *wdm=w; *ndis=n; *approximate=(unsigned)a;
    return TRUE;
}

BOOL WkChangeLevels(unsigned wdm,unsigned ndis,int optIn,BOOL ownedApproximate,BOOL owned600,
                    BOOL (*finish)(void *),void *context)
{
    HKEY key;
    DWORD value, previousWdm=0, previousNdis=0, previousApproximate=0;
    DWORD ndisRecord=0, approximateRecord=0;
    LONG result;
    BOOL wdmChanged=FALSE, ndisChanged=FALSE, ndisMarked=FALSE, approximateMarked=FALSE;
    BOOL approximateChanged=FALSE;
    if (!wdm && !ndis && optIn<0) return !finish || finish(context);
    if (openLevels(&key,KEY_SET_VALUE|KEY_QUERY_VALUE)!=ERROR_SUCCESS) return FALSE;
    if (((wdm || optIn==2) && !readLevel(key,levelNames[0],&previousWdm)) ||
        (ndis && !readLevel(key,levelNames[1],&previousNdis)) ||
        (optIn>=0 && !readLevel(key,"WdmApproximate",&previousApproximate)) ||
        (optIn==2 && (!readLevel(key,"SetupWdmApproximate",&approximateRecord) ||
                      (previousApproximate &&
                       !(previousApproximate==1 && ownedApproximate) &&
                       !(previousApproximate==2 && (approximateRecord==2 || owned600))))) ||
        (ndis==0x614 && !readLevel(key,"SetupNdisMaxLevel",&ndisRecord)))
        goto failed;
    if (optIn==2) {
        result=RegDeleteValueA(key,levelNames[0]);
        if (result!=ERROR_SUCCESS && result!=ERROR_FILE_NOT_FOUND) goto failed;
        wdmChanged=result==ERROR_SUCCESS;
    } else if (wdm) {
        value=wdm;
        if (RegSetValueExA(key,levelNames[0],0,REG_DWORD,(BYTE *)&value,4)!=ERROR_SUCCESS)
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
    /* The NDIS level last (design record 0117): a failed write before it
     * leaves the NDIS level as it was, in step with the NDIS 6.20 layer that
     * Setup places before the save and takes back when it fails, or takes
     * away only after it succeeds. */
    if (ndis) {
        value=ndis;
        if (ndis==0x614 && previousNdis!=ndis) {
            DWORD saved=previousNdis+1;
            if (RegSetValueExA(key,"SetupNdisMaxLevel",0,REG_DWORD,(BYTE *)&saved,4)!=ERROR_SUCCESS)
                goto failed;
            ndisMarked=TRUE;
        }
        if (RegSetValueExA(key,levelNames[1],0,REG_DWORD,(BYTE *)&value,4)!=ERROR_SUCCESS)
            goto failed;
        ndisChanged=TRUE;
    }
    if (finish && !finish(context)) goto failed;
    RegCloseKey(key);
    return TRUE;

failed:
    /* A value we could not restore still needs its ownership record. */
    if (approximateChanged && !restoreLevel(key,"WdmApproximate",previousApproximate))
        WK_TRACE("restore level","WdmApproximate",1);
    else if (approximateMarked && !restoreLevel(key,"SetupWdmApproximate",0))
        WK_TRACE("restore level","SetupWdmApproximate",1);
    if (ndisChanged && !restoreLevel(key,levelNames[1],previousNdis))
        WK_TRACE("restore level",levelNames[1],1);
    else if (ndisMarked && !restoreLevel(key,"SetupNdisMaxLevel",ndisRecord))
        WK_TRACE("restore level","SetupNdisMaxLevel",1);
    if (wdmChanged && !restoreLevel(key,levelNames[0],previousWdm))
        WK_TRACE("restore level",levelNames[0],1);
    RegCloseKey(key);
    return FALSE;
}
#endif

/* Restore the caps Setup supplied before taking the checked layer. On
 * failure the ownership records stay, and maintenance may keep the lower
 * pending cap already saved for a parent removal (record 0117). */
BOOL WkRemoveNdis6Levels(BOOL (*removeLayer)(void *),void *context,BOOL pendingLayer,BOOL keepPending)
{
    static const char *const paths[]={hostLevels,pendingLevels};
    static const char name[]="NdisMaxLevel", record[]="SetupNdisMaxLevel";
    HKEY keys[2]={NULL,NULL};
    DWORD current[2]={0,0}, previous[2]={0,0};
    BOOL changed[2]={FALSE,FALSE}, ok=FALSE;
    unsigned i;
    LONG result;
    for (i=0;i<2;++i) {
        result=RegOpenKeyExA(HKEY_LOCAL_MACHINE,paths[i],0,KEY_QUERY_VALUE|KEY_SET_VALUE,&keys[i]);
        if (result!=ERROR_SUCCESS) {
            keys[i]=NULL;
            if (result!=ERROR_FILE_NOT_FOUND) goto done;
        } else if (!readLevel(keys[i],record,&previous[i])) goto done;
    }
    for (i=0;i<2;++i) {
        BOOL fallback=i==1 && pendingLayer;
        DWORD value, type, bytes=sizeof(current[i]);
        if (!keys[i] || (!fallback && !previous[i])) continue;
        result=RegQueryValueExA(keys[i],name,NULL,&type,(BYTE *)&current[i],&bytes);
        if (result==ERROR_SUCCESS && (type!=REG_DWORD || bytes!=sizeof(current[i])))
            result=ERROR_MORE_DATA;
        if (result==ERROR_MORE_DATA) continue;
        if (result!=ERROR_SUCCESS && result!=ERROR_FILE_NOT_FOUND) goto undo;
        if (current[i]!=0x614) continue;
        value=previous[i] ? previous[i]-1 : 0;
        if (!value && i==1) value=0x501;
        if (current[i]!=value) {
            if (!restoreLevel(keys[i],name,value)) goto undo;
            changed[i]=TRUE;
        }
    }
    if (!removeLayer(context)) goto undo;
    ok=TRUE;
    for (i=0;i<2;++i)
        if (previous[i] && !restoreLevel(keys[i],record,0)) ok=FALSE;
    goto done;

undo:
    for (i=0;i<2;++i)
        if (changed[i] && !(i==1 && keepPending) && !restoreLevel(keys[i],name,current[i]))
            WK_TRACE("restore level",name,1);
done:
    for (i=0;i<2;++i) if (keys[i]) RegCloseKey(keys[i]);
    return ok;
}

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

BOOL WkSaveLevels(unsigned wdm, unsigned ndis)
{
    HKEY key;
    DWORD wdmValue=wdm, ndisValue=ndis;
    LONG result;
    unsigned i;
    if (RegCreateKeyA(HKEY_LOCAL_MACHINE,pendingLevels,&key)!=ERROR_SUCCESS) return FALSE;
    for (i=0;i<2;++i) {
        DWORD value, bytes=4;
        if (RegQueryValueExA(key,levelNames[i],NULL,NULL,(BYTE *)&value,&bytes)!=ERROR_FILE_NOT_FOUND) {
            RegCloseKey(key);
            return FALSE;
        }
    }
    result=wdm ? RegSetValueExA(key,levelNames[0],0,REG_DWORD,(BYTE *)&wdmValue,4) : ERROR_SUCCESS;
    if (result==ERROR_SUCCESS && ndis) {
        result=RegSetValueExA(key,levelNames[1],0,REG_DWORD,(BYTE *)&ndisValue,4);
        if (result!=ERROR_SUCCESS && wdm) RegDeleteValueA(key,levelNames[0]);
    }
    RegCloseKey(key);
    return result==ERROR_SUCCESS;
}

BOOL WkClearPendingLevels(void)
{
    HKEY key;
    LONG result, other;
    DWORD value, type, bytes=4;
    result=RegOpenKeyA(HKEY_LOCAL_MACHINE,pendingLevels,&key);
    if (result==ERROR_FILE_NOT_FOUND) return TRUE;
    if (result!=ERROR_SUCCESS) return FALSE;
    result=RegDeleteValueA(key,levelNames[0]);
    other=RegQueryValueExA(key,levelNames[1],NULL,&type,(BYTE *)&value,&bytes);
    if (other==ERROR_MORE_DATA ||
        (other==ERROR_SUCCESS && (type!=REG_DWORD || bytes!=4 || value!=0x614)))
        other=RegDeleteValueA(key,levelNames[1]);
    RegCloseKey(key);
    return (result==ERROR_SUCCESS || result==ERROR_FILE_NOT_FOUND) &&
           (other==ERROR_SUCCESS || other==ERROR_FILE_NOT_FOUND);
}
