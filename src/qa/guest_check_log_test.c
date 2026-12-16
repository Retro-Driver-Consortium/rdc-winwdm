/* Host tests of the KITCHK log commands.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wk_log.h"

typedef int BOOL;
typedef int HANDLE;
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
#define ERROR_MORE_DATA 234
#define REG_DWORD 4
#define MAX_PATH 260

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
static LONG traceResult, kitOpenResult;
static int kitOpens, kitCloses, traceCreates, traceWrites;

static HANDLE CreateFileA(const char *path,DWORD access,DWORD share,void *security,
                          DWORD creation,DWORD flags,void *templateFile)
{
    (void)path; (void)access; (void)share; (void)security;
    (void)creation; (void)flags; (void)templateFile;
    return 1;
}

static void CloseHandle(HANDLE dev) { (void)dev; }
static DWORD GetLastError(void) { return error; }
static int lstrcmpiA(const char *left,const char *right) { return strcmp(left,right); }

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
    *out=2;
    return 0;
}

static LONG RegQueryValueExA(HKEY key,const char *name,void *reserved,
                             DWORD *type,LPBYTE data,DWORD *size)
{
    (void)reserved;
    CHECK(key==2 && strcmp(name,"Trace")==0);
    if (traceSize<=*size) memcpy(data,&traceValue,traceSize);
    *type=traceType;
    *size=traceSize;
    return traceResult;
}

static void RegCloseKey(HKEY key)
{
    CHECK(key==2 || key==3);
    if (key==3) ++kitCloses;
}

static LONG RegCreateKeyExA(HKEY root,const char *key,DWORD reserved,char *className,
                            DWORD options,DWORD access,void *security,HKEY *out,
                            DWORD *disposition)
{
    (void)reserved; (void)className; (void)options; (void)security;
    CHECK(kitOpens==1 && kitOpenResult==0 && kitCloses==0);
    CHECK(root==3 && strcmp(key,"Diagnostics")==0 && access==KEY_SET_VALUE);
    ++traceCreates;
    *out=2;
    *disposition=1;
    return 0;
}

static LONG RegSetValueExA(HKEY key,const char *name,DWORD reserved,DWORD type,
                           const BYTE *data,DWORD size)
{
    (void)reserved;
    CHECK(traceCreates==1 && key==2 && strcmp(name,"Trace")==0);
    CHECK(type==REG_DWORD && size==sizeof(DWORD) && *(const DWORD *)data==5);
    ++traceWrites;
    return 0;
}

static FILE *logOpen(const char *path,const char *mode)
{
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

static int logClose(FILE *file)
{
    CHECK(file==stdout);
    ++closes;
    return badClose ? EOF : 0;
}

#define fopen logOpen
#define fwrite logWrite
#define fclose logClose
#define WK_GUEST_CHECK_LOG_TEST
#include "guest_check.c"
#undef fclose
#undef fwrite
#undef fopen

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
    traceResult=kitOpenResult=0;
    kitOpens=kitCloses=traceCreates=traceWrites=0;
}

static void run(const char *option,int status,const char *message)
{
    char reportBuffer[1024], text[1024];
    FILE *report=fmemopen(reportBuffer,sizeof(reportBuffer),"w+");
    size_t length;
    if (!report) abort();
    CHECK(logCommand(option,"C:\\Kit\\KITCHK.TXT","Kit",report)==status);
    rewind(report);
    length=fread(text,1,sizeof(text)-1,report);
    text[length]=0;
    CHECK(fclose(report)==0);
    CHECK(strstr(text,message)!=NULL);
    CHECK(strstr(text,status ? "Log command FAIL" : "Log command PASS")!=NULL);
    if (status) CHECK(strstr(text,"Log text written")==NULL);
    if (status && strcmp(option,"/TRACE")==0)
        CHECK(strstr(text,"\nTrace value in the registry")==NULL);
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

int main(void)
{
    static const char redacted[] =
        "[00000123] WINWDM PnP: stack 2: Create_DevNode 0\r\n"
        "[00000123] WKW120: KMDF image wdfldr.sys size 0x00012000\r\n"
        "[00000123] WKW120: KMDF invalid mapped image wdf01000.sys\r\n"
        "[00000123] WKW120: KMDF image check returned wdf01000.sys -1073741701\r\n";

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

    printf("%d checks, %d failures\n",checks,failures);
    return failures!=0;
}
