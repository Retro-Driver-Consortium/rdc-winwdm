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
