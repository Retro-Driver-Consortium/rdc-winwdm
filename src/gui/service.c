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
        service=CreateServiceA(manager,"WdmKit",KIT_TITLE,SERVICE_START|DELETE,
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
BOOL WkApproximateChoice(BOOL install)
{
    HKEY key;
    DWORD one=1, type, bytes=4, value;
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
            result=RegSetValueExA(key,"WdmApproximate",0,REG_DWORD,(BYTE *)&one,4);
            if (result!=ERROR_SUCCESS) WK_TRACE("Approximate RegSetValueExA","WdmApproximate",result);
        } else {
            WK_TRACE("Approximate RegQueryValueExA (value present or query error)","WdmApproximate",result);
            result=ERROR_ALREADY_EXISTS;
        }
    } else {
        result=RegDeleteValueA(key,"WdmApproximate");
        if (result==ERROR_FILE_NOT_FOUND) result=ERROR_SUCCESS;
    }
    RegCloseKey(key);
    return result==ERROR_SUCCESS;
}

/* NT3 Setup leaves the host unregistered. HOSTCTL applies these settings
 * when it creates the service. Preserve settings already staged by a kit. */
static const char pendingLevels[]="Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit";
static const char *const levelNames[]={"WdmMaxLevel","NdisMaxLevel"};

#if defined(WK_SETUP) && !defined(WK_SERVICE_TOOL)
static const char hostLevels[]="System\\CurrentControlSet\\Services\\WDMHOST";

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
    if (result==ERROR_FILE_NOT_FOUND && access==KEY_SET_VALUE)
        result=RegCreateKeyA(HKEY_LOCAL_MACHINE,pendingLevels,key);
    return result;
}

static BOOL readLevel(HKEY key,const char *name,DWORD *value)
{
    DWORD type, bytes=sizeof(*value);
    LONG result=RegQueryValueExA(key,name,NULL,&type,(BYTE *)value,&bytes);
    if (result==ERROR_FILE_NOT_FOUND) { *value=0; return TRUE; }
    return result==ERROR_SUCCESS && type==REG_DWORD && bytes==sizeof(*value);
}

BOOL WkReadLevels(unsigned *wdm,unsigned *ndis,BOOL *approximate)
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
    *wdm=w; *ndis=n; *approximate=(a!=0);
    return TRUE;
}

BOOL WkChangeLevels(unsigned wdm,unsigned ndis,int optIn)
{
    HKEY key;
    DWORD value;
    BOOL ok=TRUE;
    if (!wdm && !ndis && optIn<0) return TRUE;
    if (openLevels(&key,KEY_SET_VALUE)!=ERROR_SUCCESS) return FALSE;
    if (wdm) {
        value=wdm;
        ok=RegSetValueExA(key,levelNames[0],0,REG_DWORD,(BYTE *)&value,4)==ERROR_SUCCESS;
    }
    if (ok && ndis) {
        value=ndis;
        ok=RegSetValueExA(key,levelNames[1],0,REG_DWORD,(BYTE *)&value,4)==ERROR_SUCCESS;
    }
    if (ok && optIn>=0) {
        value=optIn;
        ok=RegSetValueExA(key,"WdmApproximate",0,REG_DWORD,(BYTE *)&value,4)==ERROR_SUCCESS;
    }
    RegCloseKey(key);
    return ok;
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
    result=RegSetValueExA(key,levelNames[0],0,REG_DWORD,(BYTE *)&wdmValue,4);
    if (result==ERROR_SUCCESS && ndis) {
        result=RegSetValueExA(key,levelNames[1],0,REG_DWORD,(BYTE *)&ndisValue,4);
        if (result!=ERROR_SUCCESS) RegDeleteValueA(key,levelNames[0]);
    }
    RegCloseKey(key);
    return result==ERROR_SUCCESS;
}

BOOL WkClearPendingLevels(void)
{
    HKEY key;
    LONG result, other;
    result=RegOpenKeyA(HKEY_LOCAL_MACHINE,pendingLevels,&key);
    if (result==ERROR_FILE_NOT_FOUND) return TRUE;
    if (result!=ERROR_SUCCESS) return FALSE;
    result=RegDeleteValueA(key,levelNames[0]);
    other=RegDeleteValueA(key,levelNames[1]);
    RegCloseKey(key);
    return (result==ERROR_SUCCESS || result==ERROR_FILE_NOT_FOUND) &&
           (other==ERROR_SUCCESS || other==ERROR_FILE_NOT_FOUND);
}
