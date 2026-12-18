/* Host tests of the KITCHK diagnostics commands.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdarg.h>
#include "wk_log.h"

typedef int BOOL;
typedef int HANDLE;
typedef int HINSTANCE;
typedef int HKEY;
typedef unsigned long DWORD;
typedef long LONG;
typedef unsigned char BYTE;
typedef BYTE *LPBYTE;
#define TRUE 1
#define FALSE 0
#define INVALID_HANDLE_VALUE (-1)
#define OPEN_EXISTING 3
#define HKEY_LOCAL_MACHINE 1
#define KEY_SET_VALUE 2
#define KEY_QUERY_VALUE 1
#define KEY_CREATE_SUB_KEY 4
#define ERROR_FILE_NOT_FOUND 2
#define ERROR_PATH_NOT_FOUND 3
#define ERROR_ACCESS_DENIED 5
#define ERROR_INVALID_PARAMETER 87
#define ERROR_MORE_DATA 234
#define REG_DWORD 4
#define MAX_PATH 260
#define MB_OK 0

static int failures, checks;
#define CHECK(c) do { \
    ++checks; \
    if (!(c)) { ++failures; printf("FAIL line %d: %s\n",__LINE__,#c); } \
} while (0)

enum movement { STABLE, WRAP, CLEAR, SAVE, KEEP_WRAPPING, CLEAR_REFILL, OLD_VERSION };
static enum movement movement;
static WK_LOG_INFO_REPLY info;
static unsigned long error;
static unsigned char content;
static const char *ringText;
static int reads, infos, shortRead, shortInfo;
static int opens, writes, closes, badOpen, shortWrite, badClose;
static char exported[WK_LOG_RING_BYTES];
static size_t exportedBytes;
static DWORD traceType, traceSize, traceValue;
static LONG traceResult,kitOpenResult,diagnosticsOpenResult,createResult,writeResult,flushResult;
static int kitOpens,kitCloses,traceCreates,traceWrites,flushes,diagnosticsCloses,deviceOpens;
static const char *diagnosticName;
static DWORD writtenValue;
static int besideFails, tempFails, besideOpens, tempOpens, tempQueries, boxes;
static FILE *reportFile;
static int reportWrites, reportCloses, besideWriteFails, besideCloseFails, tempCloseFails;
static char besideBuffer[1024], tempBuffer[1024], boxText[512];

static const char *moduleName="C:\\Kit\\KITCHK.EXE";

static DWORD GetModuleFileNameA(HINSTANCE exe,char *path,DWORD size)
{
    size_t n=strlen(moduleName);
    CHECK(exe==1 && size==MAX_PATH && n<size);
    memcpy(path,moduleName,n+1);
    return (DWORD)n;
}

/* Code page 932: 0x81-0x9F and 0xE0-0xFC lead a double-byte character. */
static BOOL IsDBCSLeadByte(BYTE c)
{
    return (c>=0x81 && c<=0x9F) || (c>=0xE0 && c<=0xFC);
}

static DWORD GetTempPathA(DWORD size,char *path)
{
    static const char dir[]="C:\\Temp\\";
    CHECK(size==MAX_PATH && besideOpens==1);
    ++tempQueries;
    memcpy(path,dir,sizeof(dir));
    return sizeof(dir)-1;
}

static int MessageBoxA(void *owner,const char *message,const char *caption,unsigned flags)
{
    CHECK(owner==NULL && !strcmp(caption,"KITCHK") && flags==MB_OK);
    CHECK(strlen(message)<sizeof(boxText));
    snprintf(boxText,sizeof(boxText),"%s",message);
    ++boxes;
    return 1;
}

static HANDLE CreateFileA(const char *path,DWORD access,DWORD share,void *security,
                          DWORD creation,DWORD flags,void *templateFile)
{
    (void)path; (void)access; (void)share; (void)security;
    (void)creation; (void)flags; (void)templateFile;
    ++deviceOpens;
    return 1;
}

static void CloseHandle(HANDLE dev) { (void)dev; }
static DWORD GetLastError(void) { return error; }
static int lstrcmpiA(const char *left,const char *right) { return strcasecmp(left,right); }

static BOOL DeviceIoControl(HANDLE dev,DWORD code,const void *in,DWORD inBytes,
                            void *out,DWORD outBytes,DWORD *got,void *overlapped)
{
    DWORD offset,remaining;
    (void)overlapped;
    CHECK(dev==1);
    if (code==WK_LOG_INFO) {
        ++infos;
        CHECK(outBytes==sizeof(info));
        memcpy(out,&info,sizeof(info));
        *got=shortInfo ? sizeof(info)-1 : sizeof(info);
        return TRUE;
    }
    if (code==WK_LOG_TRACE) {
        CHECK(inBytes==sizeof(DWORD) && *(const DWORD *)in==5);
        CHECK(outBytes==sizeof(info));
        memcpy(out,&info,sizeof(info));
        *got=sizeof(info);
        return TRUE;
    }
    CHECK(code==WK_LOG_READ && inBytes==sizeof(WK_LOG_READ_REQUEST));
    offset=((const WK_LOG_READ_REQUEST *)in)->Offset;
    ++reads;
    if ((reads==2 && movement==WRAP) ||
        (movement==KEEP_WRAPPING && reads%2==0)) {
        ++info.Lost;
        ++content;
    } else if (reads==2 && movement==CLEAR) {
        info.Lost=0;
        info.Retained=8;
        ++info.Generation;
        content='C';
    } else if (reads==2 && movement==CLEAR_REFILL) {
        /* A clear and a refill to the same length and lost count. */
        ++info.Generation;
        content='R';
    } else if (reads==2 && movement==SAVE) {
        ++info.Saves;
    }
    remaining=offset<info.Retained ? info.Retained-offset : 0;
    *got=remaining<outBytes ? remaining : outBytes;
    if (shortRead && *got) --*got;
    if (ringText) {
        if (*got) memcpy(out,ringText+offset,*got);
    } else memset(out,content,*got);
    error=ERROR_MORE_DATA;
    return *got==remaining;
}

static LONG RegOpenKeyExA(HKEY root,const char *key,DWORD options,DWORD access,HKEY *out)
{
    CHECK(root==HKEY_LOCAL_MACHINE && options==0);
    if (strcmp(key,"Kit")==0) {
        CHECK(access==KEY_CREATE_SUB_KEY);
        ++kitOpens;
        if (kitOpenResult) return kitOpenResult;
        *out=3;
        return 0;
    }
    CHECK(strcmp(key,"Kit\\Diagnostics")==0 && access==KEY_QUERY_VALUE);
    if (diagnosticsOpenResult) return diagnosticsOpenResult;
    *out=2;
    return 0;
}

static LONG RegQueryValueExA(HKEY key,const char *name,void *reserved,
                             DWORD *type,LPBYTE data,DWORD *size)
{
    (void)reserved;
    CHECK(key==2 && strcmp(name,diagnosticName)==0);
    if (traceSize<=*size) memcpy(data,&traceValue,traceSize);
    *type=traceType;
    *size=traceSize;
    return traceResult;
}

static void RegCloseKey(HKEY key)
{
    CHECK(key==2 || key==3);
    if (key==3) ++kitCloses;
    else ++diagnosticsCloses;
}

static LONG RegCreateKeyExA(HKEY root,const char *key,DWORD reserved,char *className,
                            DWORD options,DWORD access,void *security,HKEY *out,
                            DWORD *disposition)
{
    (void)reserved; (void)className; (void)options; (void)security;
    CHECK(kitOpens==1 && kitOpenResult==0 && kitCloses==0);
    CHECK(root==3 && strcmp(key,"Diagnostics")==0);
    CHECK(access==(strcmp(diagnosticName,"Trace")==0 ? KEY_SET_VALUE : KEY_SET_VALUE | KEY_QUERY_VALUE));
    ++traceCreates;
    if (createResult) return createResult;
    *out=2;
    *disposition=1;
    return 0;
}

static LONG RegSetValueExA(HKEY key,const char *name,DWORD reserved,DWORD type,
                           const BYTE *data,DWORD size)
{
    (void)reserved;
    CHECK(traceCreates==1 && key==2 && strcmp(name,diagnosticName)==0);
    CHECK(type==REG_DWORD && size==sizeof(DWORD));
    writtenValue=*(const DWORD *)data;
    ++traceWrites;
    return writeResult;
}

static LONG RegFlushKey(HKEY key)
{
    CHECK(key==2 && traceWrites==1 && !writeResult && !diagnosticsCloses);
    ++flushes;
    return flushResult;
}

static FILE *logOpen(const char *path,const char *mode)
{
    if (strcmp(mode,"w")==0) {
        char *buffer;
        if (!strcmp(path,"C:\\Kit\\KITCHK.TXT")) {
            ++besideOpens;
            if (besideFails) return NULL;
            buffer=besideBuffer;
        } else {
            CHECK(!strcmp(path,"C:\\Temp\\KITCHK.TXT"));
            ++tempOpens;
            if (tempFails) return NULL;
            buffer=tempBuffer;
        }
        reportWrites=0;
        reportFile=fmemopen(buffer,sizeof(besideBuffer),"w");
        if (!reportFile) abort();
        return reportFile;
    }
    CHECK(strcmp(path,"C:\\Kit\\KITLOG.TXT")==0 && strcmp(mode,"wb")==0);
    ++opens;
    exportedBytes=0;
    return badOpen ? NULL : stdout;
}

static size_t logWrite(const void *data,size_t size,size_t count,FILE *file)
{
    size_t written=shortWrite ? count-1 : count;
    CHECK(file==stdout && size==1 && exportedBytes+written<=sizeof(exported));
    if (exportedBytes+written>sizeof(exported)) return 0;
    memcpy(exported+exportedBytes,data,written);
    exportedBytes+=written;
    ++writes;
    return written;
}

static int logPrint(FILE *file,const char *format,...)
{
    int result;
    va_list args;
    if (file==reportFile && ++reportWrites==besideWriteFails && !tempOpens)
        return -1;
    va_start(args,format);
    result=vfprintf(file,format,args);
    va_end(args);
    return result;
}

static int logClose(FILE *file)
{
    if (file==reportFile) {
        int result=fclose(file);
        reportFile=NULL;
        ++reportCloses;
        return (tempOpens ? tempCloseFails : besideCloseFails) ? EOF : result;
    }
    CHECK(file==stdout);
    ++closes;
    return badClose ? EOF : 0;
}

#define fprintf logPrint
#define fopen logOpen
#define fwrite logWrite
#define fclose logClose
#define WK_GUEST_CHECK_LOG_TEST
#include "guest_check.c"
#undef fclose
#undef fwrite
#undef fopen
#undef fprintf

static void reset(void)
{
    memset(&info,0,sizeof(info));
    info.Version=2;
    info.Generation=40;
    info.RingBytes=WK_LOG_RING_BYTES;
    info.Retained=WK_LOG_RING_BYTES;
    info.Lost=32;
    content='A';
    ringText=NULL;
    movement=STABLE;
    reads=infos=shortRead=shortInfo=0;
    opens=writes=closes=badOpen=shortWrite=badClose=0;
    exportedBytes=0;
    traceType=REG_DWORD;
    traceSize=sizeof(DWORD);
    traceValue=WK_TRACE_ALL;
    traceResult=kitOpenResult=diagnosticsOpenResult=createResult=writeResult=flushResult=0;
    kitOpens=kitCloses=traceCreates=traceWrites=flushes=diagnosticsCloses=deviceOpens=0;
    diagnosticName="Trace";
    writtenValue=99;
    besideFails=tempFails=besideOpens=tempOpens=tempQueries=boxes=0;
    reportFile=NULL;
    reportWrites=reportCloses=besideWriteFails=besideCloseFails=tempCloseFails=0;
    besideBuffer[0]=tempBuffer[0]=boxText[0]=0;
}

static void run(const char *option,int status,const char *message)
{
    char reportBuffer[1024], text[1024];
    FILE *report=fmemopen(reportBuffer,sizeof(reportBuffer),"w+");
    size_t length;
    if (!report) abort();
    if (isStartRefusedCommand(option)) {
        char line[DIAGNOSTIC_LINE_BYTES];
        diagnosticName="StartRefused";
        CHECK(startRefusedCommand(option,"Kit",line)==status);
        fprintf(report,"%s\n",line);
    } else {
        CHECK(logCommand(option,"C:\\Kit\\KITCHK.TXT","Kit",report)==status);
    }
    rewind(report);
    length=fread(text,1,sizeof(text)-1,report);
    text[length]=0;
    CHECK(fclose(report)==0);
    CHECK(strstr(text,message)!=NULL);
    if (strcmp(diagnosticName,"Trace")==0)
        CHECK(strstr(text,status ? "Log command FAIL" : "Log command PASS")!=NULL);
    else CHECK(deviceOpens==0);
    if (status) CHECK(strstr(text,"Log text written")==NULL);
    if (status && strcmp(option,"/TRACE")==0)
        CHECK(strstr(text,"\nTrace value in the registry")==NULL);
}

static void checkStartRefusedReport(void)
{
    static const char besideReport[]="Report file C:\\Kit\\KITCHK.TXT\n";
    static const char offNoFile[]="StartRefused off at the next start\nno report file";
    static const char deniedNoFile[]=
        "StartRefused setting could not be saved (registry 5)\nno report file";
    static const char offTemp[]=
        "StartRefused off at the next start\nReport file C:\\Temp\\KITCHK.TXT";

    reset();
    diagnosticName="StartRefused";
    CHECK(startRefusedWithReport(1,"/STARTREFUSED=1","Kit",0)==0);
    CHECK(besideOpens==1 && tempQueries==0 && tempOpens==0 && boxes==0);
    CHECK(traceWrites==1 && writtenValue==1 && flushes==1);
    CHECK(!strncmp(besideBuffer,besideReport,sizeof(besideReport)-1));

    reset();
    diagnosticName="StartRefused";
    besideFails=1;
    CHECK(startRefusedWithReport(1,"/STARTREFUSED=0","Kit",0)==0);
    CHECK(besideOpens==1 && tempQueries==1 && tempOpens==1 && boxes==1);
    CHECK(!strcmp(boxText,offTemp));
    CHECK(traceWrites==1 && writtenValue==0 && flushes==1);
    CHECK(!besideBuffer[0]);
    CHECK(!strcmp(tempBuffer,"Report file C:\\Temp\\KITCHK.TXT\n"
          "GetVersion 0x00000000\nStartRefused off at the next start\n"));

    for (int write=1;write<=3;++write) {
        reset();
        diagnosticName="StartRefused";
        besideWriteFails=write;
        CHECK(startRefusedWithReport(1,"/STARTREFUSED=0","Kit",0x1234)==0);
        CHECK(besideOpens==1 && tempQueries==1 && tempOpens==1 && boxes==1);
        CHECK(!strcmp(boxText,offTemp));
        CHECK(strstr(besideBuffer,"StartRefused off")==NULL);
        CHECK(reportCloses==2 && traceWrites==1 && writtenValue==0 && flushes==1);
        CHECK(!strcmp(tempBuffer,"Report file C:\\Temp\\KITCHK.TXT\n"
              "GetVersion 0x00001234\nStartRefused off at the next start\n"));
    }

    reset();
    diagnosticName="StartRefused";
    besideCloseFails=1;
    CHECK(startRefusedWithReport(1,"/STARTREFUSED=0","Kit",0)==0);
    CHECK(besideOpens==1 && tempQueries==1 && tempOpens==1 && boxes==1);
    CHECK(reportCloses==2 && !strcmp(boxText,offTemp));
    CHECK(!strcmp(tempBuffer,"Report file C:\\Temp\\KITCHK.TXT\n"
          "GetVersion 0x00000000\nStartRefused off at the next start\n"));

    reset();
    diagnosticName="StartRefused";
    besideCloseFails=tempCloseFails=1;
    writeResult=ERROR_ACCESS_DENIED;
    CHECK(startRefusedWithReport(1,"/STARTREFUSED=1","Kit",0)==1);
    CHECK(besideOpens==1 && tempQueries==1 && tempOpens==1 && boxes==1);
    CHECK(reportCloses==2 && traceWrites==1 && writtenValue==1 && flushes==0);
    CHECK(!strcmp(boxText,deniedNoFile));

    reset();
    diagnosticName="StartRefused";
    besideFails=tempFails=1;
    CHECK(startRefusedWithReport(1,"/STARTREFUSED=0","Kit",0)==0);
    CHECK(besideOpens==1 && tempQueries==1 && tempOpens==1 && boxes==1);
    CHECK(traceWrites==1 && writtenValue==0 && flushes==1);
    CHECK(!strcmp(boxText,offNoFile));

    reset();
    diagnosticName="StartRefused";
    besideFails=tempFails=1;
    writeResult=ERROR_ACCESS_DENIED;
    CHECK(startRefusedWithReport(1,"/STARTREFUSED=1","Kit",0)==1);
    CHECK(besideOpens==1 && tempQueries==1 && tempOpens==1 && boxes==1);
    CHECK(traceWrites==1 && writtenValue==1 && flushes==0);
    CHECK(!strcmp(boxText,deniedNoFile));

    reset();
    diagnosticName="StartRefused";
    besideFails=tempFails=1;
    traceValue=0;
    CHECK(startRefusedWithReport(1,"/STARTREFUSED","Kit",0)==0);
    CHECK(besideOpens==1 && tempQueries==1 && tempOpens==1 && boxes==1);
    CHECK(diagnosticsCloses==1 && traceWrites==0 && deviceOpens==0);
    CHECK(!strcmp(boxText,offNoFile));
}

static void checkExport(size_t expected,unsigned char byte)
{
    size_t pos;
    CHECK(opens==1 && writes==1 && closes==1);
    CHECK(exportedBytes==expected);
    for (pos=0;pos<exportedBytes;++pos)
        if ((unsigned char)exported[pos]!=byte) break;
    CHECK(pos==exportedBytes);
}

static void checkExportOmits(const char *text)
{
    size_t length=strlen(text), pos;
    for (pos=0;pos+length<=exportedBytes;++pos)
        if (!memcmp(exported+pos,text,length)) break;
    CHECK(pos+length>exportedBytes);
}

/* KITCHK.TXT has the same length as KITCHK.EXE, so any module path that fits fits the report. */
static void checkReportPathBoundary(void)
{
    char name[MAX_PATH], file[MAX_PATH];
    size_t length;
    for (length=MAX_PATH-2;length<=MAX_PATH-1;++length) {
        memset(name,'a',length);
        name[0]='C'; name[1]=':'; name[2]='\\';
        memcpy(name+length-11,"\\KITCHK.EXE",11);
        name[length]=0;
        moduleName=name;
        CHECK(reportPath(1,file));
        CHECK(strlen(file)==length && !strcmp(file+length-10,"KITCHK.TXT"));
    }
    /* A trail byte of 0x5C is not a separator. */
    memset(name,'a',sizeof(name));
    memcpy(name,"C:\\Kit\\\x83\x5C" "ABCDEF.EXE",sizeof("C:\\Kit\\\x83\x5C" "ABCDEF.EXE"));
    moduleName=name;
    CHECK(reportPath(1,file));
    CHECK(!strcmp(file,"C:\\Kit\\KITCHK.TXT"));
    /* A short program name near MAX_PATH leaves no room for the report name. */
    memset(name,'a',255);
    name[0]='C'; name[1]=':'; name[2]='\\';
    memcpy(name+249,"\\A.EXE",6);
    name[255]=0;
    moduleName=name;
    CHECK(!reportPath(1,file));
    moduleName="C:\\Kit\\KITCHK.EXE";
}

int main(void)
{
    static const char redacted[] =
        "[00000123] WINWDM PnP: stack 2: Create_DevNode 0\r\n"
        "[00000123] WKW120: KMDF image wdfldr.sys size 0x00012000\r\n"
        "[00000123] WKW120: KMDF invalid mapped image wdf01000.sys\r\n"
        "[00000123] WKW120: KMDF image check returned wdf01000.sys -1073741701\r\n";

    checkStartRefusedReport();
    checkReportPathBoundary();

    reset();
    ringText=redacted;
    info.Retained=sizeof(redacted)-1;
    run("/LOGTEXT",0,"Log text written to KITLOG.TXT");
    CHECK(opens==1 && writes==1 && closes==1);
    CHECK(exportedBytes==sizeof(redacted)-1 && !memcmp(exported,redacted,sizeof(redacted)-1));
    checkExportOmits("Create_DevNode 0, devnode 2\r\n");
    checkExportOmits("C:\\Kit\\WKWDF\\");
    checkExportOmits("0xC29C7AC0");
    checkExportOmits("C:\\WINDOWS\\SYSTEM\\DRIVER.SYS.W51.SYS");
    checkExportOmits("C:\\WINDOWS\\SYSTEM\\HOSTED\\WKD00018.SYS");

    reset();
    movement=WRAP;
    run("/LOGTEXT",0,"Log text written to KITLOG.TXT, 16384 bytes");
    checkExport(WK_LOG_RING_BYTES,'B');
    CHECK(reads==10 && infos==12);

    reset();
    movement=CLEAR;
    info.Lost=0;
    run("/LOGTEXT",0,"Log text written to KITLOG.TXT, 8 bytes");
    checkExport(8,'C');
    CHECK(reads==3 && infos==5);

    reset();
    movement=SAVE;
    run("/LOGTEXT",0,"Log text written to KITLOG.TXT, 16384 bytes");
    checkExport(WK_LOG_RING_BYTES,'A');
    CHECK(reads==8 && infos==9);

    reset();
    movement=CLEAR_REFILL;
    run("/LOGTEXT",0,"Log text written to KITLOG.TXT, 16384 bytes");
    checkExport(WK_LOG_RING_BYTES,'R');
    CHECK(reads==10 && infos==12);

    reset();
    info.Version=1;
    run("/LOGTEXT",1,"Log info version 1 has no clear generation");
    CHECK(reads==0 && opens==0);

    reset();
    movement=KEEP_WRAPPING;
    run("/LOGTEXT",1,"Log changed during both snapshot attempts");
    CHECK(reads==4 && infos==6 && opens==0);

    reset();
    badOpen=1;
    run("/LOGTEXT",1,"Could not open KITLOG.TXT");
    CHECK(opens==1 && writes==0 && closes==0);

    reset();
    shortWrite=1;
    run("/LOGTEXT",1,"Could not write all log text to KITLOG.TXT");
    CHECK(writes==1 && closes==1);

    reset();
    badClose=1;
    run("/LOGTEXT",1,"Could not close KITLOG.TXT");
    CHECK(writes==1 && closes==1);

    reset();
    shortRead=1;
    run("/LOGTEXT",1,"Log read incomplete at offset 0");
    CHECK(reads==1 && opens==0);

    reset();
    shortInfo=1;
    run("/LOGTEXT",1,"Log info reply incomplete");
    CHECK(reads==0 && opens==0);

    reset();
    info.Retained=0;
    run("/LOGTEXT",0,"Log text written to KITLOG.TXT, 0 bytes");
    CHECK(reads==0 && infos==1 && opens==1 && writes==0 && closes==1);

    reset();
    info.Retained=WK_LOG_RING_BYTES+1;
    run("/LOGTEXT",1,"Log info reports an invalid retained size");
    CHECK(reads==0 && opens==0);

    reset();
    run("/TRACE",0,"Trace value in the registry 7");

    reset();
    traceValue=WK_TRACE_ALL+1;
    run("/TRACE",1,"Invalid Trace mask in the registry 8");
    CHECK(infos==1);

    reset();
    traceType=1;
    run("/TRACE",1,"Invalid Trace value in the registry");

    reset();
    traceSize=2;
    run("/TRACE",1,"Invalid Trace value in the registry");

    reset();
    traceSize=sizeof(DWORD)+1;
    traceResult=ERROR_MORE_DATA;
    run("/TRACE",1,"Invalid Trace value in the registry");

    reset();
    traceResult=ERROR_FILE_NOT_FOUND;
    run("/TRACE",0,"Trace value not set");

    reset();
    traceResult=ERROR_ACCESS_DENIED;
    run("/TRACE",1,"Trace registry query failed");

    reset();
    kitOpenResult=ERROR_FILE_NOT_FOUND;
    run("/TRACE=5",1,"kit not installed, value not written");
    CHECK(kitOpens==1 && kitCloses==0 && traceCreates==0 && traceWrites==0);

    reset();
    kitOpenResult=ERROR_PATH_NOT_FOUND;
    run("/TRACE=5",1,"kit not installed, value not written");
    CHECK(kitOpens==1 && kitCloses==0 && traceCreates==0 && traceWrites==0);

    reset();
    run("/TRACE=5",0,"Trace value written 5, registry 0");
    CHECK(kitOpens==1 && kitCloses==1 && traceCreates==1 && traceWrites==1);
    CHECK(writtenValue==5 && flushes==0);

    reset();
    traceResult=ERROR_FILE_NOT_FOUND;
    run("/STARTREFUSED",0,"StartRefused absent (on at the next start)");
    CHECK(diagnosticsCloses==1 && traceWrites==0);

    reset();
    diagnosticsOpenResult=ERROR_PATH_NOT_FOUND;
    run("/STARTREFUSED",0,"StartRefused absent (on at the next start)");

    reset();
    traceValue=0;
    run("/STARTREFUSED",0,"StartRefused off at the next start");

    reset();
    traceValue=1;
    run("/STARTREFUSED",0,"StartRefused on at the next start");

    reset();
    run("/STARTREFUSED",0,"StartRefused on at the next start");

    reset();
    traceValue=0;
    traceType=1;
    run("/STARTREFUSED",0,"StartRefused on at the next start");

    reset();
    traceValue=0;
    traceSize=2;
    run("/STARTREFUSED",0,"StartRefused on at the next start");

    reset();
    traceResult=ERROR_MORE_DATA;
    run("/STARTREFUSED",0,"StartRefused on at the next start");

    reset();
    diagnosticsOpenResult=ERROR_ACCESS_DENIED;
    run("/STARTREFUSED",1,"StartRefused registry read failed");

    reset();
    traceResult=ERROR_ACCESS_DENIED;
    run("/STARTREFUSED",1,"StartRefused registry read failed");

    reset();
    run("/STARTREFUSED=0",0,"StartRefused off at the next start");
    CHECK(kitOpens==1 && kitCloses==1 && traceCreates==1 && traceWrites==1);
    CHECK(writtenValue==0 && flushes==1 && diagnosticsCloses==1);

    reset();
    run("/startrefused=1",0,"StartRefused on at the next start");
    CHECK(writtenValue==1 && flushes==1 && diagnosticsCloses==1);

    reset();
    run("/STARTREFUSED=",1,"Use /STARTREFUSED=0 or /STARTREFUSED=1");
    run("/startrefused=2",1,"Use /STARTREFUSED=0 or /STARTREFUSED=1");
    run("/STARTREFUSED=01",1,"Use /STARTREFUSED=0 or /STARTREFUSED=1");
    CHECK(kitOpens==0 && traceWrites==0 && flushes==0);

    reset();
    kitOpenResult=ERROR_FILE_NOT_FOUND;
    run("/STARTREFUSED=0",1,"kit not installed, value not written");
    CHECK(traceCreates==0 && flushes==0);

    reset();
    createResult=ERROR_ACCESS_DENIED;
    run("/STARTREFUSED=1",1,"StartRefused setting could not be saved");
    CHECK(kitCloses==1 && traceWrites==0 && flushes==0 && diagnosticsCloses==0);

    reset();
    writeResult=ERROR_ACCESS_DENIED;
    run("/STARTREFUSED=1",1,"StartRefused setting could not be saved");
    CHECK(flushes==0 && diagnosticsCloses==1);

    reset();
    flushResult=ERROR_ACCESS_DENIED;
    run("/STARTREFUSED=1",1,"StartRefused registry flush failed");
    CHECK(flushes==1 && diagnosticsCloses==1);

    printf("%d checks, %d failures\n",checks,failures);
    return failures!=0;
}
