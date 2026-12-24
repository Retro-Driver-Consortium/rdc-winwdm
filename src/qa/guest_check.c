/* Run in a disposable x86 Explorer guest after Setup. The report is written
 * beside this executable by default. The basic check opens the installed
 * driver and uses its public IOCTL without changing system settings. */
#ifndef WK_GUEST_CHECK_LOG_TEST
#include <windows.h>
#include "wkrt.h"
#include <string.h>
#include "protocol.h"
#include "wdm_target.h"

#define WK_LABEL(id, code, label, file) label,
static const char *targets[] = { WK_WDM_TARGETS(WK_LABEL) };

static BOOL checkDeferred(FILE *report)
{
    OVERLAPPED work;
    HANDLE dev;
    DWORD bytes=0, reply=0, error;
    BOOL ok;
    memset(&work,0,sizeof(work));
    work.hEvent=CreateEventA(NULL,TRUE,FALSE,NULL);
    if (!work.hEvent) return FALSE;
    dev=CreateFileA("\\\\.\\WdmKit",0,0,NULL,OPEN_EXISTING,FILE_FLAG_OVERLAPPED,NULL);
    if (dev==INVALID_HANDLE_VALUE) { CloseHandle(work.hEvent); return FALSE; }
    ok=DeviceIoControl(dev,WK_IOCTL_DEFERRED,NULL,0,&reply,sizeof(reply),&bytes,&work);
    error=ok ? 0 : GetLastError();
    if (!ok && error==ERROR_IO_PENDING)
        ok=GetOverlappedResult(dev,&work,&bytes,TRUE);
    fprintf(report,"Overlapped request start %lu, completion %lu, bytes %lu, reply 0x%lX\n",
            error,ok ? 0UL : GetLastError(),bytes,reply);
    CloseHandle(dev);
    CloseHandle(work.hEvent);
    return ok && bytes==sizeof(reply) && reply==WK_SIGNATURE;
}

#endif
#include "wk_log.h"
#include "wk_hang.h"
#include "wkhiveflush.h"

/* The 9x log commands (design record 0093, section 5): /LOG saves the ring
 * to WINWDM.LOG now, /LOGTEXT writes it to KITLOG.TXT beside this program,
 * /LOGCLEAR empties it, /TRACE reports the trace mask and /TRACE=n sets it
 * now and in the registry for the next start. The device is the gateway of
 * WINWDM.386 on Windows 95 and the VxD of the supplement on 98 and Me. */
static HANDLE openLogDevice(void)
{
    HANDLE dev=CreateFileA("\\\\.\\WDMKIT",0,0,NULL,OPEN_EXISTING,0,NULL);
    if (dev==INVALID_HANDLE_VALUE) dev=CreateFileA("\\\\.\\WKW120",0,0,NULL,OPEN_EXISTING,0,NULL);
    return dev;
}

static BOOL readLogInfo(HANDLE dev,WK_LOG_INFO_REPLY *info,FILE *report)
{
    DWORD bytes=0;
    if (!DeviceIoControl(dev,WK_LOG_INFO,NULL,0,info,sizeof(*info),&bytes,NULL)) {
        fprintf(report,"Log info error %lu\n",GetLastError());
        return FALSE;
    }
    if (bytes!=sizeof(*info)) {
        fprintf(report,"Log info reply incomplete\n");
        return FALSE;
    }
    return TRUE;
}

static BOOL logInfo(HANDLE dev,WK_LOG_INFO_REPLY *info,FILE *report)
{
    if (!readLogInfo(dev,info,report)) return FALSE;
    fprintf(report,"Log: ring %lu, retained %lu, lost %lu, trace %lu, saves %lu, save errors %lu, last error step %lu, saved bytes %lu\n",
            info->RingBytes,info->Retained,info->Lost,info->Trace,info->Saves,info->SaveErrors,
            info->LastSaveError,info->SavedBytes);
    return TRUE;
}

static BOOL logSnapshot(HANDLE dev,char *snapshot,DWORD *size,FILE *report)
{
    WK_LOG_INFO_REPLY start,current;
    WK_LOG_READ_REQUEST request;
    DWORD count,got,error;
    int attempt;

    for (attempt=0;attempt<2;++attempt) {
        if (!readLogInfo(dev,&start,report)) return FALSE;
        if (start.Version<2) {
            fprintf(report,"Log info version %lu has no clear generation\n",start.Version);
            return FALSE;
        }
        if (start.Retained>WK_LOG_RING_BYTES || start.Retained>start.RingBytes) {
            fprintf(report,"Log info reports an invalid retained size\n");
            return FALSE;
        }

        /* Each read's offset is relative to the oldest retained byte. */
        for (request.Offset=0;request.Offset<start.Retained;request.Offset+=got) {
            count=start.Retained-request.Offset;
            if (count>2048) count=2048;
            got=0;
            if (!DeviceIoControl(dev,WK_LOG_READ,&request,sizeof(request),
                                 snapshot+request.Offset,count,&got,NULL)) {
                error=GetLastError();
                if (error!=ERROR_MORE_DATA) {
                    fprintf(report,"Log read error %lu\n",error);
                    return FALSE;
                }
            }
            /* Offsets stay valid while nothing was overwritten or cleared;
             * new lines after the snapshot's end and saves do not matter. */
            if (!readLogInfo(dev,&current,report)) return FALSE;
            if (start.Generation!=current.Generation || start.Lost!=current.Lost) break;
            if (got!=count) {
                fprintf(report,"Log read incomplete at offset %lu\n",request.Offset);
                return FALSE;
            }
        }
        if (request.Offset==start.Retained) {
            *size=request.Offset;
            return TRUE;
        }
    }
    fprintf(report,"Log changed during both snapshot attempts\n");
    return FALSE;
}

static BOOL logText(HANDLE dev,const char *exe,FILE *report)
{
    static char snapshot[WK_LOG_RING_BYTES];
    char path[MAX_PATH],*leaf;
    DWORD size;
    FILE *out;
    BOOL written,closed;

    strcpy(path,exe);
    leaf=strrchr(path,'\\');
    if (!leaf || leaf-path>MAX_PATH-14) return FALSE;
    strcpy(leaf+1,"KITLOG.TXT");

    if (!logSnapshot(dev,snapshot,&size,report)) return FALSE;
    out=fopen(path,"wb");
    if (!out) {
        fprintf(report,"Could not open KITLOG.TXT\n");
        return FALSE;
    }
    written=!size || fwrite(snapshot,1,size,out)==size;
    closed=fclose(out)==0;
    if (!written) fprintf(report,"Could not write all log text to KITLOG.TXT\n");
    if (!closed) fprintf(report,"Could not close KITLOG.TXT\n");
    if (!written || !closed) return FALSE;
    fprintf(report,"Log text written to KITLOG.TXT, %lu bytes\n",size);
    return TRUE;
}

static LONG openDiagnostics(const char *arp,HKEY *key)
{
    char path[160];
    if (strlen(arp)+sizeof("\\Diagnostics")>sizeof(path)) return ERROR_INVALID_PARAMETER;
    strcpy(path,arp);
    strcat(path,"\\Diagnostics");
    return RegOpenKeyExA(HKEY_LOCAL_MACHINE,path,0,KEY_QUERY_VALUE,key);
}

#define DIAGNOSTIC_LINE_BYTES 128

static BOOL writeDiagnostic(const char *arp,const char *name,DWORD value,BOOL flush,char *line)
{
    HKEY h,kit;
    DWORD disposition;
    LONG r=RegOpenKeyExA(HKEY_LOCAL_MACHINE,arp,0,KEY_CREATE_SUB_KEY,&kit);
    if (r==ERROR_FILE_NOT_FOUND || r==ERROR_PATH_NOT_FOUND) {
        strcpy(line,"kit not installed, value not written");
        return FALSE;
    }
    if (r) {
        snprintf(line,DIAGNOSTIC_LINE_BYTES,"%s kit registry open failed (registry %ld)",name,r);
        return FALSE;
    }
    r=RegCreateKeyExA(kit,"Diagnostics",0,NULL,0,KEY_SET_VALUE | (flush ? KEY_QUERY_VALUE : 0),
                      NULL,&h,&disposition);
    RegCloseKey(kit);
    if (!r) {
        r=RegSetValueExA(h,name,0,REG_DWORD,(const BYTE *)&value,sizeof(value));
        if (!r && flush) {
            r=RegFlushKey(h);
            if (r) {
                snprintf(line,DIAGNOSTIC_LINE_BYTES,"%s registry flush failed (registry %ld)",name,r);
                RegCloseKey(h);
                return FALSE;
            }
        }
        RegCloseKey(h);
    }
    if (flush) {
        if (r) snprintf(line,DIAGNOSTIC_LINE_BYTES,"%s setting could not be saved (registry %ld)",name,r);
        else snprintf(line,DIAGNOSTIC_LINE_BYTES,"%s %s at the next start",name,value ? "on" : "off");
    } else {
        snprintf(line,DIAGNOSTIC_LINE_BYTES,"%s value written %lu, registry %ld",name,value,r);
    }
    return r==0;
}

static BOOL logTraceRegistry(const char *arp,DWORD *mask,FILE *report)
{
    HKEY h;
    DWORD type=0,value=0,size=sizeof(value);
    LONG r=openDiagnostics(arp,&h);
    if (r) { *mask=0; fprintf(report,"Trace value not set (registry %ld)\n",r); return TRUE; }
    r=RegQueryValueExA(h,"Trace",0,&type,(LPBYTE)&value,&size);
    RegCloseKey(h);
    *mask=0;
    if (r==ERROR_FILE_NOT_FOUND) {
        fprintf(report,"Trace value not set (registry %ld)\n",r);
        return TRUE;
    }
    if (r && r!=ERROR_MORE_DATA) {
        fprintf(report,"Trace registry query failed (registry %ld)\n",r);
        return FALSE;
    }
    if (r==ERROR_MORE_DATA || type!=REG_DWORD || size!=sizeof(value)) {
        fprintf(report,"Invalid Trace value in the registry (type %lu, size %lu)\n",type,size);
        return FALSE;
    }
    if (value & ~WK_TRACE_ALL) {
        fprintf(report,"Invalid Trace mask in the registry %lu\n",value);
        return FALSE;
    }
    *mask=value;
    fprintf(report,"Trace value in the registry %lu\n",*mask);
    return TRUE;
}

/* option, alone or followed by = and anything. */
static BOOL isSettingCommand(const char *args,const char *option)
{
    char name[16];
    const char *equals=strchr(args,'=');
    size_t length=strlen(option);
    if (!equals) return lstrcmpiA(args,option)==0;
    if ((size_t)(equals-args)!=length || length>=sizeof(name)) return FALSE;
    memcpy(name,args,length);
    name[length]=0;
    return lstrcmpiA(name,option)==0;
}

static BOOL isStartRefusedCommand(const char *args)
{
    return isSettingCommand(args,"/STARTREFUSED");
}

static BOOL isHangLogCommand(const char *args)
{
    return isSettingCommand(args,"/HANGLOG");
}

/* The recovery start and Safe mode may have no log device. */
static int startRefusedCommand(const char *args,const char *arp,char *line)
{
    HKEY h;
    DWORD type=0,value=0,size=sizeof(value);
    LONG r;
    if (lstrcmpiA(args,"/STARTREFUSED")) {
        if (!lstrcmpiA(args,"/STARTREFUSED=0"))
            return writeDiagnostic(arp,"StartRefused",0,TRUE,line) ? 0 : 1;
        if (!lstrcmpiA(args,"/STARTREFUSED=1"))
            return writeDiagnostic(arp,"StartRefused",1,TRUE,line) ? 0 : 1;
        strcpy(line,"Use /STARTREFUSED=0 or /STARTREFUSED=1");
        return 1;
    }
    r=openDiagnostics(arp,&h);
    if (!r) {
        r=RegQueryValueExA(h,"StartRefused",0,&type,(LPBYTE)&value,&size);
        RegCloseKey(h);
    }
    if (r==ERROR_FILE_NOT_FOUND || r==ERROR_PATH_NOT_FOUND) {
        strcpy(line,"StartRefused absent (on at the next start)");
    } else if (r && r!=ERROR_MORE_DATA) {
        snprintf(line,DIAGNOSTIC_LINE_BYTES,"StartRefused registry read failed (registry %ld), defaults to on",r);
        return 1;
    } else {
        snprintf(line,DIAGNOSTIC_LINE_BYTES,"StartRefused %s at the next start",
                !r && type==REG_DWORD && size==sizeof(value) && value==0 ? "off" : "on");
    }
    return 0;
}

/* The log that survives a hang (design record 0198): WINWDM.HNG in the
 * Windows folder, made here and only here, and the values HangLog and
 * HangLogId of the Diagnostics key. None of it needs the driver, so that
 * Safe mode can turn it off. */
#define HANG_FILE_READY   0
#define HANG_FILE_MISSING 1
#define HANG_FILE_OTHER   2     /* not one made here with the stored identity */
#define HANG_FILE_ERROR   3

static BOOL hangLogPath(char *path)
{
    UINT n=GetWindowsDirectoryA(path,MAX_PATH);
    if (!n || n>MAX_PATH-sizeof("\\" WK_HANG_FILE_NAME)) return FALSE;
    /* Only the root of a drive comes with its backslash. */
    if (n>3) path[n++]='\\';
    strcpy(path+n,WK_HANG_FILE_NAME);
    return TRUE;
}

/* id is left empty where none is stored or it is not one. */
static void readHangLogId(const char *arp,char *id)
{
    HKEY h;
    char value[WK_HANG_ID_CHARS+4];
    DWORD type=0,size=WK_HANG_ID_CHARS+1;
    id[0]=0;
    if (openDiagnostics(arp,&h)) return;
    memset(value,0,sizeof(value));
    if (!RegQueryValueExA(h,"HangLogId",0,&type,(LPBYTE)value,&size) &&
        type==REG_SZ && size==WK_HANG_ID_CHARS+1 && wkHangIdValid(value))
        strcpy(id,value);
    RegCloseKey(h);
}

static BOOL writeHangLogId(const char *arp,const char *id)
{
    HKEY h,kit;
    DWORD disposition;
    LONG r=RegOpenKeyExA(HKEY_LOCAL_MACHINE,arp,0,KEY_CREATE_SUB_KEY,&kit);
    if (r) return FALSE;
    r=RegCreateKeyExA(kit,"Diagnostics",0,NULL,0,KEY_SET_VALUE | KEY_QUERY_VALUE,NULL,&h,&disposition);
    RegCloseKey(kit);
    if (r) return FALSE;
    r=RegSetValueExA(h,"HangLogId",0,REG_SZ,(const BYTE *)id,WK_HANG_ID_CHARS+1);
    if (!r) r=WkRegFlushKey(h);
    RegCloseKey(h);
    return r==0;
}

/* Whether the file is the one made with id: its size and first sector. */
static int checkHangLogFile(const char *path,const char *id,DWORD *error)
{
    unsigned char sector[WK_HANG_SECTOR],expected[WK_HANG_SECTOR];
    DWORD got=0;
    int state=HANG_FILE_OTHER;
    HANDLE file=CreateFileA(path,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    *error=0;
    if (file==INVALID_HANDLE_VALUE) {
        *error=GetLastError();
        return *error==ERROR_FILE_NOT_FOUND ? HANG_FILE_MISSING : HANG_FILE_ERROR;
    }
    if (id[0] && SetFilePointer(file,0,NULL,FILE_END)==WK_HANG_FILE_BYTES &&
        SetFilePointer(file,0,NULL,FILE_BEGIN)==0 &&
        ReadFile(file,sector,WK_HANG_SECTOR,&got,NULL) && got==WK_HANG_SECTOR) {
        wkHangMakeFirst(expected,id);
        if (wkHangSame(sector,expected)) state=HANG_FILE_READY;
    }
    CloseHandle(file);
    return state;
}

/* A new file only: a name already taken is refused by the create itself. */
static int makeHangLogFile(const char *path,const char *id,DWORD *error)
{
    static unsigned char sectors[8*WK_HANG_SECTOR];
    DWORD at,count,done=0;
    BOOL ok=TRUE;
    HANDLE file=CreateFileA(path,GENERIC_WRITE,0,NULL,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,NULL);
    *error=0;
    if (file==INVALID_HANDLE_VALUE) {
        *error=GetLastError();
        return *error==ERROR_FILE_EXISTS || *error==ERROR_ALREADY_EXISTS ? HANG_FILE_OTHER : HANG_FILE_ERROR;
    }
    for (at=0;at<8;++at) wkHangMakeSector(sectors+at*WK_HANG_SECTOR,id,0,0,0);
    for (at=0;ok && at<WK_HANG_SECTORS;at+=count) {
        count=1;
        if (!at) {
            unsigned char first[WK_HANG_SECTOR];
            wkHangMakeFirst(first,id);
            ok=WriteFile(file,first,WK_HANG_SECTOR,&done,NULL);
        } else {
            count=WK_HANG_SECTORS-at<8 ? WK_HANG_SECTORS-at : 8;
            ok=WriteFile(file,sectors,count*WK_HANG_SECTOR,&done,NULL);
        }
        if (!ok) *error=GetLastError();
        else if (done!=count*WK_HANG_SECTOR) { ok=FALSE; *error=ERROR_DISK_FULL; }
    }
    if (ok && !FlushFileBuffers(file)) { *error=GetLastError(); ok=FALSE; }
    if (!CloseHandle(file) && ok) { *error=GetLastError(); ok=FALSE; }
    return ok ? HANG_FILE_READY : HANG_FILE_ERROR;
}

static void newHangLogId(char *id)
{
    SYSTEMTIME now;
    unsigned long high;
    GetSystemTime(&now);
    /* Year to minute in 32 bits, then the seconds over the tick count. */
    high=((unsigned long)(now.wYear & 0xFFF)<<20) | ((unsigned long)now.wMonth<<16) |
         ((unsigned long)now.wDay<<11) | ((unsigned long)now.wHour<<6) | now.wMinute;
    wkHangPutHex((unsigned char *)id,high,8);
    wkHangPutHex((unsigned char *)id+8,
        GetTickCount() ^ ((unsigned long)now.wSecond<<26) ^ ((unsigned long)now.wMilliseconds<<16),8);
    id[WK_HANG_ID_CHARS]=0;
}

static BOOL isWindows9x(DWORD version)
{
    return (version & 0x80000000UL) && (version & 0xFF)>=4;
}

static int hangLogCommand(const char *args,const char *arp,DWORD version,char *line)
{
    static const char other[]="another " WK_HANG_FILE_NAME " is in the Windows folder, delete or rename it";
    char path[MAX_PATH],id[WK_HANG_ID_CHARS+1];
    HKEY h;
    DWORD type=0,value=0,size=sizeof(value),error=0;
    BOOL on;
    int state;
    LONG r;
    if (!isWindows9x(version)) {
        strcpy(line,"HangLog is only for Windows 95, 98 and Me");
        return 1;
    }
    if (!lstrcmpiA(args,"/HANGLOG=0"))
        return writeDiagnostic(arp,"HangLog",0,TRUE,line) ? 0 : 1;
    if (lstrcmpiA(args,"/HANGLOG") && lstrcmpiA(args,"/HANGLOG=1")) {
        strcpy(line,"Use /HANGLOG=0 or /HANGLOG=1");
        return 1;
    }
    if (!hangLogPath(path)) {
        strcpy(line,"Windows folder not known, HangLog not changed");
        return 1;
    }
    if (!lstrcmpiA(args,"/HANGLOG")) {
        r=openDiagnostics(arp,&h);
        if (!r) {
            r=RegQueryValueExA(h,"HangLog",0,&type,(LPBYTE)&value,&size);
            RegCloseKey(h);
        }
        on=!r && type==REG_DWORD && size==sizeof(value) && value==1;
        readHangLogId(arp,id);
        state=checkHangLogFile(path,id,&error);
        snprintf(line,DIAGNOSTIC_LINE_BYTES,"HangLog %s at the next start, " WK_HANG_FILE_NAME " %s",
                on ? "on" : "off",
                state==HANG_FILE_READY ? "ready" : state==HANG_FILE_MISSING ? "missing" :
                state==HANG_FILE_OTHER ? "is not the log's file" : "could not be read");
        return 0;
    }
    /* No file is made for a kit that is not there. */
    r=RegOpenKeyExA(HKEY_LOCAL_MACHINE,arp,0,KEY_CREATE_SUB_KEY,&h);
    if (r) {
        snprintf(line,DIAGNOSTIC_LINE_BYTES,"kit not installed, HangLog not changed (registry %ld)",r);
        return 1;
    }
    RegCloseKey(h);
    readHangLogId(arp,id);
    state=checkHangLogFile(path,id,&error);
    if (state==HANG_FILE_MISSING) {
        newHangLogId(id);
        state=makeHangLogFile(path,id,&error);
        if (state==HANG_FILE_ERROR) {
            snprintf(line,DIAGNOSTIC_LINE_BYTES,WK_HANG_FILE_NAME " could not be made (error %lu), HangLog not changed",error);
            return 1;
        }
        if (state==HANG_FILE_READY && !writeHangLogId(arp,id)) {
            strcpy(line,"HangLogId could not be saved, delete " WK_HANG_FILE_NAME " and try again");
            return 1;
        }
    }
    if (state==HANG_FILE_OTHER) {
        strcpy(line,other);
        return 1;
    }
    if (state!=HANG_FILE_READY) {
        snprintf(line,DIAGNOSTIC_LINE_BYTES,WK_HANG_FILE_NAME " could not be read (error %lu), HangLog not changed",error);
        return 1;
    }
    return writeDiagnostic(arp,"HangLog",1,TRUE,line) ? 0 : 1;
}

static BOOL reportPath(HINSTANCE exe,char *file)
{
    char *leaf,*scan;
    DWORD n=GetModuleFileNameA(exe,file,MAX_PATH);
    if (!n || n>=MAX_PATH) return FALSE;
    /* The last separator, stepping over double-byte characters whose trail byte is 0x5C. */
    for (leaf=NULL,scan=file;*scan;++scan) {
        if (IsDBCSLeadByte((BYTE)*scan)) {
            if (!scan[1]) break;
            ++scan;
        } else if (*scan=='\\') {
            leaf=scan;
        }
    }
    if (!leaf || (size_t)(MAX_PATH-(leaf+1-file))<sizeof("KITCHK.TXT")) return FALSE;
    strcpy(leaf+1,"KITCHK.TXT");
    return TRUE;
}

static BOOL writeSettingReport(const char *file,DWORD version,const char *line)
{
    FILE *report=fopen(file,"w");
    BOOL ok;
    if (!report) return FALSE;
    ok=fprintf(report,"Report file %s\n",file)>=0 &&
        fprintf(report,"GetVersion 0x%08lX\n",version)>=0 &&
        fprintf(report,"%s\n",line)>=0;
    if (fclose(report)!=0) ok=FALSE;
    return ok;
}

static int settingWithReport(HINSTANCE exe,const char *args,const char *arp,DWORD version)
{
    char file[MAX_PATH], line[DIAGNOSTIC_LINE_BYTES];
    char message[DIAGNOSTIC_LINE_BYTES+MAX_PATH+sizeof("\nReport file ")];
    const char *location="no report file";
    const char *label="";
    DWORD n;
    int status=isHangLogCommand(args) ? hangLogCommand(args,arp,version,line)
                                      : startRefusedCommand(args,arp,line);

    if (reportPath(exe,file) && writeSettingReport(file,version,line)) return status;
    n=GetTempPathA(sizeof(file),file);
    if (n && n<=sizeof(file)-sizeof("KITCHK.TXT")) {
        strcpy(file+n,"KITCHK.TXT");
        if (writeSettingReport(file,version,line)) {
            label="Report file ";
            location=file;
        }
    }
    snprintf(message,sizeof(message),"%s\n%s%s",line,label,location);
    MessageBoxA(NULL,message,"KITCHK",MB_OK);
    return status;
}

static int logCommand(const char *args,const char *exe,const char *arp,FILE *report)
{
    HANDLE dev=openLogDevice();
    WK_LOG_INFO_REPLY info;
    DWORD bytes=0,mask=0;
    BOOL ok=FALSE,registry=FALSE;
    if (!lstrcmpiA(args,"/LOG")) {
        if (dev!=INVALID_HANDLE_VALUE) {
            ok=DeviceIoControl(dev,WK_LOG_SAVE,NULL,0,NULL,0,&bytes,NULL);
            fprintf(report,"Log save %s, error %lu\n",ok ? "done" : "failed",ok ? 0UL : GetLastError());
            logInfo(dev,&info,report);
        }
    } else if (!lstrcmpiA(args,"/LOGTEXT")) {
        ok=dev!=INVALID_HANDLE_VALUE && logText(dev,exe,report);
    } else if (!lstrcmpiA(args,"/LOGCLEAR")) {
        ok=dev!=INVALID_HANDLE_VALUE && DeviceIoControl(dev,WK_LOG_CLEAR,NULL,0,NULL,0,&bytes,NULL);
        fprintf(report,"Log clear %s\n",ok ? "done" : "failed");
    } else if (!lstrcmpiA(args,"/TRACE")) {
        registry=logTraceRegistry(arp,&mask,report);
        ok=dev!=INVALID_HANDLE_VALUE && logInfo(dev,&info,report) && registry;
    } else if (!strncmp(args,"/TRACE=",7)) {
        unsigned long value=0;
        const char *digit=args+7;
        BOOL valid=*digit!=0;
        for (;*digit;++digit) {
            if (*digit<'0' || *digit>'9' || value>WK_TRACE_ALL) { valid=FALSE; break; }
            value=value*10+(unsigned long)(*digit-'0');
        }
        if (!valid || value>WK_TRACE_ALL) {
            fprintf(report,"Trace must be 0 to %lu\n",WK_TRACE_ALL);
        } else {
            char line[DIAGNOSTIC_LINE_BYTES];
            mask=value;
            registry=writeDiagnostic(arp,"Trace",mask,FALSE,line);
            fprintf(report,"%s\n",line);
            if (dev!=INVALID_HANDLE_VALUE)
                ok=DeviceIoControl(dev,WK_LOG_TRACE,&mask,sizeof(mask),&info,sizeof(info),&bytes,NULL);
            fprintf(report,"Trace set now %s\n",ok ? "done" : "failed");
            ok=ok && registry;
        }
    }
    if (dev==INVALID_HANDLE_VALUE) fprintf(report,"Open log device error %lu\n",GetLastError());
    else CloseHandle(dev);
    fprintf(report,"Log command %s\n",ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}

#ifndef WK_GUEST_CHECK_LOG_TEST
/* Windows 9x: a lost registry write leaves a static VxD's files in the
 * System folder with no registration, so it never loads. */
static void checkVxdRegistration(const char *name,FILE *report)
{
    char path[MAX_PATH+32], key[96], value[MAX_PATH];
    HKEY h;
    DWORD size=sizeof(value), type, attributes;
    LONG r;
    UINT n=GetSystemDirectoryA(path,MAX_PATH);
    if (!n || n>=MAX_PATH) return;
    sprintf(path+n,"\\%s\\%s.VXD",name,name);
    attributes=GetFileAttributesA(path);
    if (attributes==INVALID_FILE_ATTRIBUTES || (attributes&FILE_ATTRIBUTE_DIRECTORY)) return;
    sprintf(key,"System\\CurrentControlSet\\Services\\VxD\\%s",name);
    r=RegOpenKeyExA(HKEY_LOCAL_MACHINE,key,0,KEY_QUERY_VALUE,&h);
    if (!r) {
        r=RegQueryValueExA(h,"StaticVxD",0,&type,(LPBYTE)value,&size);
        RegCloseKey(h);
    }
    if (r || type!=REG_SZ || size<2 || !value[0])
        fprintf(report,"%s registration missing, run Setup again (remove the kit first if Setup refuses)\n",name);
}

int PASCAL WinMain(HINSTANCE h,HINSTANCE prev,LPSTR args,int show)
{
    const char *arp="Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit";
    char file[MAX_PATH],setting[MAX_PATH];
    HKEY key;
    DWORD size, type, version=GetVersion(), bytes=0, reply=0, error;
    BOOL nt=!(version&0x80000000UL), ioctl=FALSE;
    BOOL exact=!strncmp(args,"/pci=",5);
    BOOL requirePci=exact || !lstrcmpiA(args,"/pci"), registered=FALSE;
    int selected=-1, index, matches=0;
    LONG result;
    DWORD missing=0;
    HANDLE dev;
    FILE *report;
    (void)prev;(void)show;
    if (isStartRefusedCommand(args) || isHangLogCommand(args)) return settingWithReport(h,args,arp,version);
    if (!reportPath(h,file)) return 1;
    report=fopen(file,"w");
    if (!report) return 1;
    fprintf(report,"GetVersion 0x%08lX\n",version);
    if (!strncmp(args,"/LOG",4) || !strncmp(args,"/TRACE",6)) {
        int status=logCommand(args,file,arp,report);
        fclose(report);
        return status;
    }
    result=RegOpenKeyExA(HKEY_LOCAL_MACHINE,arp,0,KEY_QUERY_VALUE,&key);
    fprintf(report,"Uninstall registry open %ld\n",result);
    if (!result) {
        size=sizeof(setting);
        if (!RegQueryValueExA(key,"DisplayName",0,&type,(LPBYTE)setting,&size)) {
            fprintf(report,"DisplayName %s\n",setting);
            registered=!lstrcmpiA(setting,"RDC WinWDM");
        }
        size=sizeof(setting);
        if (!RegQueryValueExA(key,"UninstallString",0,&type,(LPBYTE)setting,&size)) {
            fprintf(report,"UninstallString %s\n",setting);
            registered=registered && *setting;
        } else registered=FALSE;
        size=sizeof(missing);
        if (!nt && !RegQueryValueExA(key,"KmdfRegistrationMissing",0,&type,(LPBYTE)&missing,&size) &&
            type==REG_DWORD && size==sizeof(missing) && missing)
            fprintf(report,"KMDF registration missing, re-run Setup\n");
        RegCloseKey(key);
    }
    if (!nt) {
        checkVxdRegistration("WKW120",report);
    }
    dev=CreateFileA("\\\\.\\WDMKIT",0,0,NULL,OPEN_EXISTING,0,NULL);
    if (dev==INVALID_HANDLE_VALUE) {
        error=GetLastError();
        fprintf(report,"Open device error %lu\n",error);
    } else {
        for (index=0;index<WK_TARGET_COUNT;++index) {
            if (DeviceIoControl(dev,WK_IOCTL_TARGET_BASE+4UL*index,NULL,0,NULL,0,&bytes,NULL)) {
                selected=index;
                ++matches;
            }
        }
        fprintf(report,"Matching WDM targets %d, active %s\n",matches,selected>=0 ? targets[selected] : "unknown");
        if (exact) fprintf(report,"Requested WDM target %s\n",args+5);
        ioctl=DeviceIoControl(dev,WK_IOCTL,NULL,0,nt ? &reply : NULL,
                              nt ? sizeof(reply) : 0,&bytes,NULL);
        error=ioctl ? 0 : GetLastError();
        fprintf(report,"DeviceIoControl error %lu, bytes %lu, reply 0x%lX\n",error,bytes,reply);
        ioctl=ioctl && matches==1 && (!exact || !lstrcmpiA(args+5,targets[selected])) &&
              (!nt || (bytes==sizeof(reply) && reply==WK_SIGNATURE));
        if (ioctl)
            fprintf(report,"%s\n",selected==WK_INDEX_600 ?
                    "Seven-device dispatch, 5000-byte extension and 12-location IRP reuse passed" :
                    "Two-device startup check and stack-sized IRP reuse passed");
        bytes=reply=0;
        if (ioctl) {
            ioctl=DeviceIoControl(dev,WK_IOCTL_STACK,NULL,0,nt ? &reply : NULL,
                                  nt ? sizeof(reply) : 0,&bytes,NULL);
            fprintf(report,"Attached filter request error %lu, bytes %lu, reply 0x%lX\n",
                    ioctl ? 0UL : GetLastError(),bytes,reply);
            ioctl=ioctl && (!nt || (bytes==sizeof(reply) && reply==(WK_STACK_BASE|WK_STACK_FILTER)));
        }
        if (ioctl && !nt) {
            ioctl=DeviceIoControl(dev,WK_IOCTL_DEFERRED,NULL,0,NULL,0,&bytes,NULL);
            fprintf(report,"VMM deferred request error %lu\n",ioctl ? 0UL : GetLastError());
        }
        if (ioctl) {
            BOOL pci;
            reply=bytes=0;
            pci=DeviceIoControl(dev,WK_IOCTL_PCI,NULL,0,nt ? &reply : NULL,
                                nt ? sizeof(reply) : 0,&bytes,NULL);
            fprintf(report,"PCI PnP, power and device counter: error %lu, bytes %lu, reply %lu\n",
                    pci ? 0UL : GetLastError(),bytes,reply);
            if (pci && (!nt || (bytes==sizeof(reply) && reply==2)))
                fprintf(report,"Pending I/O completed before device removal\n");
            if (requirePci)
                ioctl=pci && (!nt || (bytes==sizeof(reply) && reply==2));
        }
        CloseHandle(dev);
    }
    if (ioctl && nt) ioctl=checkDeferred(report);
    if (requirePci && LOBYTE(LOWORD(version))>=4 && !registered) {
        fprintf(report,"Required Add/Remove Programs entry is missing or incomplete\n");
        ioctl=FALSE;
    }
    fprintf(report,"Kernel check %s\n",ioctl ? "PASS" : "FAIL");
    fclose(report);
    return ioctl ? 0 : 1;
}
#endif
