#include "kit.h"
#include "rdckver.h"
#if (defined(_WIN32) && !defined(WK_INFO)) || defined(WK_REMOVE)
#include "setup_levels.h"
#endif
#if defined(_WIN32) && !defined(WK_INFO) && !defined(WK_REMOVE)
#include "kmdfnt3w.h"
#include "audiorows.h"
#endif
#include "../include/wkdrvset.h"
#if defined(_WIN32) && defined(WK_INFO)
#include "hostedwin.h"
#include "audiowin.h"
#ifdef WK_DRIVER_SETUP
#include "drvwin.h"
#include "drvtext.h"
#endif
#endif

#define BTN_BACK 110
#define BTN_MAIN 111
#define BTN_CANCEL 112
#if defined(WK_DRV_MAIN) && WK_DRV_MAIN!=BTN_MAIN
#error drvwin.h has another main button
#endif
#ifdef _WIN32
#define BOX_APPROXIMATE 116
#define PAGE_TARGET 1
#define PAGE_AUDIO 2
#define PAGE_LAST PAGE_AUDIO
#else
#define PAGE_TARGET 0
#define PAGE_LAST PAGE_TARGET
#endif
#define MENU_DRIVER_LOAD 120
#define MENU_DRIVER_UNLOAD 121
#define MENU_HOST_STATUS 122
#define LIST_DRIVERS 123
#if defined(_WIN32) && !defined(WK_INFO) && !defined(WK_REMOVE)
#define GROUP_WDM 128
#define BOX_KMDF 129
#define BOX_WDM 130
static HWND wdmGroup, approximateBox, kmdfBox;
/* The KMDF component (record 0101, NT 3.x amendment, "Setup"): shown on
 * NT 3.1 to 3.51 only, unavailable with its reason where a limit applies. */
static int kmdfReason=WK_KMDF_NOT_NT3;
static BOOL kmdfTicked;
/* The hosted audio page (design record 0181, section 10). */
#define BOX_VOLUME 140
#define BOX_MIXER 141
#define GROUP_QUALITY 142
#define BOX_QUALITY 143
#define QUALITY_CHOICES WK_AUDIO_QUALITIES
static HWND volumeBox, mixerBox, qualityGroup, qualityNote, qualityRadio[QUALITY_CHOICES];
DWORD WkAudioChoice[3];
static DWORD mixerFound;
static const char *qualityHint="";
static HWND wdmRadio[WK_WDM_CHOICES];
static WK_SETUP_CHOICES levels;
static BOOL maintenance, explicitWdm, keepSilentLevels;
/* The first page's text over an installed kit (roadmap task 7.22). */
static char noticeLine[WK_NOTICE_CAP], noticeDetail[WK_NOTICE_CAP];
static unsigned currentWdm, currentApproximate, currentCeiling;
static const WK_SETUP_POLICY *levelPolicy;

static BOOL approximateChoice(void)
{
    return approximateBox && SendMessage(approximateBox,BM_GETCHECK,0,0)==BST_CHECKED;
}

static const WK_SETUP_POLICY *detectLevelPolicy(void)
{
    typedef BOOL (WINAPI *GET_VERSION_EX)(OSVERSIONINFOA *);
    DWORD version=GetVersion();
    OSVERSIONINFOA info;
    GET_VERSION_EX query;

    if (WkSetupIsNt4(version)) {
        /* Resolve the service pack query without adding an NT 3.1 import. */
        query=(GET_VERSION_EX)GetProcAddress(GetModuleHandle("KERNEL32.DLL"),"GetVersionExA");
        info.dwOSVersionInfoSize=sizeof(info);
        if (query && query(&info)) return WkSetupNtPolicy(version,info.szCSDVersion);
    }
    return WkSetupNtPolicy(version,"");
}
#endif
static int activeTarget=-1;
static HINSTANCE app;
static HWND nextButton, backButton, cancelButton;
static int page;
/* Set when the window was cut down to a 640x480 screen. */
static BOOL compact;
static BOOL live, completed;
#if defined(WK_DRIVER_SETUP) && defined(WK_INFO) && defined(_WIN32)
static char package[MAX_PATH];
#endif
static HICON icon;
static HFONT heading;

#if defined(WK_INFO)
#define WINDOW_NAME "RDC WinWDM Info"
#define CLASS_NAME "WINWDM Info"
#ifdef _WIN32
static WkInfoSystem infoSystem;
#endif
#elif defined(WK_REMOVE)
#define WINDOW_NAME "Remove RDC WinWDM"
#define CLASS_NAME "Remove WINWDM"
#else
#define WINDOW_NAME "RDC WinWDM Setup"
#define CLASS_NAME "WINWDM Setup"
#endif

static int bodyHeight, characterWidth;

#if defined(_WIN32) && !defined(WK_INFO) && !defined(WK_REMOVE)
static void placeWdmLevels(int left,int top,int width,BOOL visible)
{
    unsigned i;
    char label[96];
    unsigned fallback=levelPolicy->wdmDefault;
    const char *states=levelPolicy->wdmStates;
    BOOL optIn=approximateChoice();
    if (visible) {
        for (i=0;i<WK_WDM_CHOICES;++i)
            if (setupWdm[i].value==levels.wdm && WkSetupAllowed(states[i],optIn)) break;
        if (i==WK_WDM_CHOICES) levels.wdm=fallback;
    }
    for (i=0;i<WK_WDM_CHOICES;++i) {
        if (visible) {
            MoveWindow(wdmRadio[i],left,top,width,bodyHeight+3,TRUE);
            wsprintf(label,"%s%s",setupWdm[i].label,
                     maintenance && setupWdm[i].value==currentWdm ?
                     " (current)" : setupWdm[i].value==fallback ? " (default)" :
                     states[i]=='A' ? " - approximate" : "");
            SetWindowText(wdmRadio[i],label);
            EnableWindow(wdmRadio[i],WkSetupAllowed(states[i],optIn));
            SendMessage(wdmRadio[i],BM_SETCHECK,setupWdm[i].value==levels.wdm,0);
            top+=bodyHeight+3;
        }
        ShowWindow(wdmRadio[i],visible ? SW_SHOW : SW_HIDE);
    }
}

static void placeLevelFrame(HWND frame,int left,int top,int width,int height,BOOL visible)
{
    if (visible) MoveWindow(frame,left,top,width,height,TRUE);
    ShowWindow(frame,visible ? SW_SHOW : SW_HIDE);
}

/* -1 as it is, 0 remove, 1 keep or install (install.c, WkSetKmdfChoice). */
static int kmdfChoice(void)
{
    if (kmdfReason==WK_KMDF_NOT_NT3) return -1;
    if (!levels.silent) {
        if (kmdfReason!=WK_KMDF_OFFERED) return -1;
        return kmdfBox && SendMessage(kmdfBox,BM_GETCHECK,0,0)==BST_CHECKED;
    }
    switch (levels.kmdf) {
    case WK_KMDF_SWITCH_OWN: return 1;
    case WK_KMDF_SWITCH_REMOVE: return 0;
    case WK_KMDF_SWITCH_SKIP: return maintenance ? -1 : 0;
    default:
        /* As it is: none on a first run, as the page's box says. */
        return -1;
    }
}

/* The group's first line, a control of its own. */
#define QUALITY_NOTE "Used when a program plays at a different sample rate than the sound device."

static int paragraph(HDC dc,int left,int top,int right,const char *value,COLORREF color,BOOL draw);

/* Returns the y below the group box. */
static int placeAudio(HDC dc,int left,int top,int width,int gap,int note,BOOL visible,BOOL draw)
{
    WkAudioHeights heights;
    WkAudioRows rows;
    int i;
    int hintLeft=left+gap+WK_AUDIO_HINT_INDENT(bodyHeight), right=left+width-gap;
    WkAudioSetupHeights(bodyHeight,note,paragraph(dc,hintLeft,0,right,qualityHint,RGB(0,0,0),FALSE),&heights);
    WkAudioPlaceRows(top,gap,&heights,&rows);
    if (visible) paragraph(dc,hintLeft,rows.hint,right,qualityHint,RGB(0,0,0),draw);
    if (!draw) {
        placeLevelFrame(volumeBox,left,rows.volume,width,heights.box,visible);
        placeLevelFrame(mixerBox,left,rows.mixer,width,heights.box,visible);
        placeLevelFrame(qualityGroup,left,rows.group,width,rows.bottom-rows.group,visible);
        placeLevelFrame(qualityNote,left+gap,rows.note,width-2*gap,note,visible);
        for (i=0;i<QUALITY_CHOICES;++i)
            placeLevelFrame(qualityRadio[i],left+gap,rows.radio[i],width-2*gap,heights.radio,visible);
    }
    return rows.bottom;
}

static BOOL createAudio(HWND w)
{
    static const char *const qualities[QUALITY_CHOICES]={"&Good: lowest processor load",
        "B&etter: cleaner sound, more load",
        "Be&st: cleanest sound, highest load (Pentium or later recommended)"};
    int i;
    char best[64];
    mixerFound=WkAudioChoice[1];
    volumeBox=CreateWindow("BUTTON","Let Windows' &Volume Control set the volume of WDM audio",
        WS_CHILD|WS_TABSTOP|WS_GROUP|BS_AUTOCHECKBOX,0,0,0,0,w,(HMENU)BOX_VOLUME,app,NULL);
    mixerBox=CreateWindow("BUTTON","Software &mixer (several programs can play at once)",
        WS_CHILD|WS_TABSTOP|WS_GROUP|BS_AUTOCHECKBOX,0,0,0,0,w,(HMENU)BOX_MIXER,app,NULL);
    qualityGroup=CreateWindow("BUTTON","Sample rate conversion quality",WS_CHILD|BS_GROUPBOX,
        0,0,0,0,w,(HMENU)GROUP_QUALITY,app,NULL);
    qualityNote=CreateWindow("STATIC",QUALITY_NOTE,WS_CHILD,0,0,0,0,w,NULL,app,NULL);
    if (!volumeBox || !mixerBox || !qualityGroup || !qualityNote) return FALSE;
    qualityHint=WkAudioHint(qualities[2],best,sizeof(best));
    for (i=0;i<QUALITY_CHOICES;++i) {
        qualityRadio[i]=CreateWindow("BUTTON",i==2 ? best : qualities[i],WS_CHILD|WS_TABSTOP|BS_AUTORADIOBUTTON|(i==0 ? WS_GROUP : 0),
                                     0,0,0,0,w,(HMENU)(BOX_QUALITY+i),app,NULL);
        if (!qualityRadio[i]) return FALSE;
        SendMessage(qualityRadio[i],BM_SETCHECK,WkAudioChoice[2]==(DWORD)i,0);
    }
    SendMessage(volumeBox,BM_SETCHECK,WkAudioChoice[0]!=0,0);
    SendMessage(mixerBox,BM_SETCHECK,WkAudioChoice[1]!=0,0);
    return TRUE;
}

/* A mixer value of 2, set by hand, stays while its box is ticked. */
static void chooseAudio(void)
{
    int i;
    WkAudioChoice[0]=SendMessage(volumeBox,BM_GETCHECK,0,0)==BST_CHECKED;
    WkAudioChoice[1]=SendMessage(mixerBox,BM_GETCHECK,0,0)!=BST_CHECKED ? 0 : mixerFound==2 ? 2 : 1;
    for (i=0;i<QUALITY_CHOICES;++i)
        if (SendMessage(qualityRadio[i],BM_GETCHECK,0,0)==BST_CHECKED) WkAudioChoice[2]=i;
}

static BOOL installChoices(HWND w)
{
    unsigned i;
    unsigned wdm=levels.wdm ? levels.wdm : levelPolicy->wdmDefault;
    unsigned optIn=approximateChoice() ? (wdm==0x600 ? 2 : 1) : 0;
    BOOL repair=WkSetupWdmRepair(maintenance,explicitWdm,wdm,currentApproximate,currentCeiling);
    BOOL keepApproximate=keepSilentLevels || (maintenance && optIn==currentApproximate && !repair);
    BOOL keepWdm=keepSilentLevels || (maintenance && wdm==currentWdm && !repair);
    WkSetKmdfChoice(kmdfChoice());
    for (i=0;i<WK_TARGET_COUNT;++i)
        if (WkTargets[i].version==(wdm==0x600 ? levelPolicy->wdmDefault : wdm))
            return WkInstall(w,i,
                             keepApproximate ? -1 : (int)optIn,
                             keepWdm ? 0 : wdm, levels.silent);
    return FALSE;
}
#endif

static void panel(HDC dc,int x,int y,int width,int height,COLORREF color)
{
    RECT rect;
    HBRUSH brush=CreateSolidBrush(color);
    SetRect(&rect,x,y,x+width,y+height);
    FillRect(dc,&rect,brush);
    DeleteObject(brush);
}

static int paragraph(HDC dc,int left,int top,int right,const char *value,COLORREF color,BOOL draw)
{
    RECT rect;
    UINT flags=DT_LEFT|DT_WORDBREAK|DT_NOPREFIX;
    if (!*value) return top;
    SetRect(&rect,left,top,right,top);
    DrawText(dc,value,-1,&rect,flags|DT_CALCRECT);
    /* Windows 3.0 can narrow the measured rectangle by the raster font's
     * overhang. Reusing that width would wrap the last word a second time. */
    rect.right=right;
    ++rect.bottom;
    if (draw) {
        SetTextColor(dc,color);
        DrawText(dc,value,-1,&rect,flags);
    }
    return rect.bottom;
}

/* DrawText measures each paragraph with the same font, width and word wrapping
 * used for painting. Controls and the footer never share a text rectangle. */
static void layout(HWND window,HDC dc,BOOL draw)
{
    RECT area;
    HFONT old;
    int pad=bodyHeight, gap=(bodyHeight+1)/2, buttonHeight=bodyHeight+10;
    int rail,left,right,footer,top,buttonWidth,buttonX,vpad=pad;
    const char *title,*line,*detail;
#if defined(_WIN32) && !defined(WK_INFO) && !defined(WK_REMOVE)
    /* Leave room for the level choices and warning on small screens. */
    if (compact && page==PAGE_TARGET && !completed) vpad=gap*3/4;
    if (page==PAGE_AUDIO && !completed) vpad=WkAudioSetupPad(bodyHeight,compact);
#endif
#ifdef WK_INFO
    char information[72];
    title=
#ifdef _WIN32
#ifdef WK_DRIVER_SETUP
        WkDriversPage()==2 ? WKT_PAGE :
#endif
        WkAudioPageShown() ? "WDM audio settings" :
#endif
        "Driver information";
    if (live && activeTarget>=0)
        wsprintf(information,"Active WDM target %s",WkTargets[activeTarget].label);
    line=live ? (activeTarget>=0 ? information : "Driver is running.") : "Kernel driver unavailable.";
    detail=live ? "Kernel checks passed for bitmap, filter, deferred I/O and cancellation." :
        "Install the driver and restart Windows if prompted. Choose Refresh to check again.";
#elif defined(WK_REMOVE)
    title=completed ? "Removal complete" : "Remove RDC WinWDM";
    line=completed ? "RDC WinWDM has been unregistered." : "Remove the driver, Info and the RDC WinWDM group.";
    detail=completed ? "Choose Finish to close this window." : "Close RDC WinWDM Info before continuing.";
#else
#ifdef _WIN32
    if (completed) {
        title="Setup complete";
        line="The driver and RDC WinWDM Info are installed.";
        detail="Open Info from the RDC WinWDM group. Restart Windows first if prompted.";
    } else if (page==PAGE_TARGET) {
        title="Reported levels";
        line=levelPolicy->native;
        detail=levels.wdm==0x600 ?
            "WDM 6.00 is approximate and only supports some Windows 7 driver features." :
            approximateChoice() ?
            "Warning: WDM 1.20 can fail to map reserved memory. WDM 1.00 can trigger Windows 98 driver paths." :
            "WDM 1.20 needs the approximate opt-in above. WDM 1.00 can trigger Windows 98 driver paths.";
        if (kmdfReason!=WK_KMDF_NOT_NT3) {
            static char withReason[400];
            wsprintf(withReason,"%s\n%s",detail,kmdfReason==WK_KMDF_OFFERED ?
                "Drivers built on KMDF need the KMDF box ticked." :
                WkKmdfUnavailableText(kmdfReason));
            detail=withReason;
        }
    } else if (page==PAGE_AUDIO) {
        title="WDM audio";
        line="Choose how programs play sound through WDM audio drivers.";
        detail="The audio settings are used from the next start of Windows.";
    } else {
        title="RDC WinWDM Setup";
        line=noticeLine[0] ? noticeLine : "Install the kernel driver and RDC WinWDM Info.";
        detail=noticeLine[0] ? noticeDetail : "Choose support for WDM drivers on this computer.";
    }
#else
    title=completed ? "Setup complete" : "RDC WinWDM Setup";
    line=completed ? "The driver and RDC WinWDM Info are installed." :
        "Install the kernel driver and RDC WinWDM Info.";
    detail=completed ? "Open Info from the RDC WinWDM group. Restart Windows first if prompted." : "";
#endif
#endif
    GetClientRect(window,&area);
    rail=area.right/5; left=rail+pad; right=area.right-pad;
    footer=area.bottom-buttonHeight-gap*2-2;
    if (draw) {
        panel(dc,0,0,area.right,area.bottom,RGB(192,192,192));
        panel(dc,0,0,rail,footer,RGB(0,0,128));
        panel(dc,0,0,4,footer,RGB(0,128,128));
        DrawIcon(dc,(rail-GetSystemMetrics(SM_CXICON))/2,pad*2,icon);
        panel(dc,rail/4,footer-pad*3,rail/2,2,RGB(0,128,128));
        panel(dc,rail/4+gap,footer-pad*3+6,rail/2-gap,2,RGB(0,255,255));
        panel(dc,0,footer,area.right,1,RGB(128,128,128));
        panel(dc,0,footer+1,area.right,1,RGB(255,255,255));
        SetBkMode(dc,TRANSPARENT);
    }
    old=(HFONT)SelectObject(dc,heading ? heading : GetStockObject(SYSTEM_FONT));
    top=paragraph(dc,left,vpad,right,title,RGB(0,0,128),draw)+vpad;
    SelectObject(dc,GetStockObject(SYSTEM_FONT));
#if defined(WK_INFO) && defined(_WIN32)
#ifdef WK_DRIVER_SETUP
    /* Three tabs in what a 640 pixel screen leaves beside the rail. */
    top=WkAudioTabs(left,top-vpad+gap,buttonHeight,characterWidth*36>right-left ? (right-left)/3 : characterWidth*12,draw)+gap;
#else
    top=WkAudioTabs(left,top-vpad+gap,buttonHeight,characterWidth*12,draw)+gap;
#endif
    WkAudioLayout(dc,left,top,right,footer,bodyHeight,draw,paragraph);
#ifdef WK_DRIVER_SETUP
    if (WkDriversThere()) {
        if (!draw) WkHostedShow(FALSE);
        WkDriversLayout(dc,left,WkDriversPage()==2 ? top-buttonHeight-2*gap : top,right,footer,bodyHeight,characterWidth*12+14,draw,paragraph);
    } else
#endif
    if (!draw) WkHostedShow(!WkAudioPageShown());
#ifdef WK_DRIVER_SETUP
    if (!WkAudioPageShown() && !WkDriversPage()) {
#else
    if (!WkAudioPageShown()) {
#endif
#endif
    top=paragraph(dc,left,top,right,line,RGB(0,0,0),draw);
#ifdef WK_INFO_QA
    if (draw) {
        DWORD written, length=(DWORD)lstrlen(line);
        HANDLE report=CreateFile("C:\\WDMQA\\INFO.TXT",GENERIC_WRITE,FILE_SHARE_READ,
                                 NULL,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
        if (report!=INVALID_HANDLE_VALUE) {
            BOOL saved=WriteFile(report,line,length,&written,NULL) && written==length;
            CloseHandle(report);
            if (saved) PostMessage(window,WM_CLOSE,0,0);
        }
    }
#endif
#if defined(_WIN32) && !defined(WK_INFO) && !defined(WK_REMOVE)
    {
        BOOL choose=page==PAGE_TARGET && !completed;
        int wdmTop=top+(vpad+1)/2, rowHeight=bodyHeight+3;
        int wdmHeight=bodyHeight+WK_WDM_CHOICES*rowHeight+gap;
        if (!draw) {
            placeLevelFrame(wdmGroup,left,wdmTop,right-left,wdmHeight,choose);
            placeWdmLevels(left+gap,wdmTop+bodyHeight,right-left-2*gap,choose);
        }
        if (choose) top=wdmTop+wdmHeight+gap;
        if (!draw)
            placeLevelFrame(approximateBox,left,top,right-left,bodyHeight+8,choose);
        if (choose) top+=bodyHeight+8;
        if (kmdfBox) {
            if (!draw) placeLevelFrame(kmdfBox,left,top,right-left,bodyHeight+8,choose);
            if (choose) top+=bodyHeight+8;
        }
        choose=page==PAGE_AUDIO && !completed;
        {
            int note=choose ? paragraph(dc,left+gap,0,right-gap,QUALITY_NOTE,RGB(0,0,0),FALSE) : 0;
            int below=placeAudio(dc,left,top+vpad,right-left,gap,note,choose,draw);
            if (choose) top=below;
        }
    }
#endif
    top=paragraph(dc,left,top+vpad,right,detail,RGB(0,0,0),draw);
#if defined(WK_INFO) && defined(_WIN32)
    /* The drivers that use the kit, below the kernel driver's state. */
#ifdef WK_DRIVER_SETUP
    if (!WkDriversThere())
#endif
    {
    top=paragraph(dc,left,top+gap,right,"Drivers that use RDC WinWDM:",RGB(0,0,0),draw)+gap/2;
    if (!draw) WkHostedPlace(left,top,right-left,footer-gap-top);
    }
    }
#endif
    SelectObject(dc,old);
    if (!draw) {
        buttonWidth=characterWidth*10+14;
        buttonX=right-buttonWidth;
        MoveWindow(cancelButton,buttonX,footer+2+gap,buttonWidth,buttonHeight,TRUE);
        buttonX-=buttonWidth+gap;
        MoveWindow(nextButton,buttonX,footer+2+gap,buttonWidth,buttonHeight,TRUE);
#if defined(WK_INFO) && defined(_WIN32)
        WkAudioApplyButton(buttonX-buttonWidth-gap,footer+2+gap,buttonWidth,buttonHeight);
#endif
        if (backButton)
            MoveWindow(backButton,buttonX-buttonWidth-gap,
                       footer+2+gap,buttonWidth,buttonHeight,TRUE);
    }
}

static void refresh(HWND w)
{
    HDC dc=GetDC(w);
#if defined(WK_DRIVER_SETUP) && defined(WK_INFO) && defined(_WIN32)
    SetWindowText(nextButton,WkDriversMainLabel());
    SetWindowText(cancelButton,WkDriversCancelLabel());
    EnableWindow(nextButton,!WkDriversRunning() && !WkAudioRunning());
    EnableWindow(cancelButton,WkDriversPage()!=2 || !WkDriversRunning());
#endif
    layout(w,dc,FALSE);
    ReleaseDC(w,dc);
    InvalidateRect(w,NULL,FALSE);
}

static void paint(HWND w)
{
    PAINTSTRUCT ps;
    HDC dc=BeginPaint(w,&ps);
    layout(w,dc,TRUE);
    EndPaint(w,&ps);
}

static void update(HWND w)
{
    SetWindowText(nextButton,completed ? "&Finish" : page==PAGE_LAST ? "&Install" : "&Next >");
    EnableWindow(backButton,page>0 && !completed);
    EnableWindow(cancelButton,!completed);
    refresh(w);
}

LRESULT CALLBACK WK_EXPORT WkWindowProc(HWND w,UINT msg,WPARAM wp,LPARAM lp)
{
    RECT r;
#if defined(WK_INFO) && defined(_WIN32)
    if (infoSystem != WK_INFO_OLD) return WkNativeInfo(w,msg,wp,lp,app,heading,infoSystem);
#endif
    switch (msg) {
    case WM_CREATE:
        GetClientRect(w,&r);
#ifdef WK_INFO
#ifdef _WIN32
        if (WkNtHost()) {
            HMENU bar = CreateMenu(), drivers = CreatePopupMenu();
            /* The WDM driver host runs on NT 3.1 to 4.0 only; HOSTCTL
             * refuses to install it on Windows 2000 and later. */
            BOOL host = (GetVersion() & 0xff) < 5;
            if (!bar || !drivers ||
                !AppendMenuA(drivers, MF_STRING, MENU_DRIVER_LOAD, "&Load SYS...") ||
                !AppendMenuA(drivers, MF_STRING, MENU_DRIVER_UNLOAD, "&Unload SYS...") ||
                (host && (!AppendMenuA(drivers, MF_SEPARATOR, 0, NULL) ||
                          !AppendMenuA(drivers, MF_STRING, MENU_HOST_STATUS, "WDM driver &host..."))) ||
                !AppendMenuA(bar, MF_POPUP, (UINT_PTR)drivers, "&Drivers")) {
                if (drivers) DestroyMenu(drivers);
                if (bar) DestroyMenu(bar);
                return -1;
            }
            if (!SetMenu(w, bar)) {
                DestroyMenu(bar);
                return -1;
            }
        }
        if (!WkAudioCreate(w,app) || !WkHostedCreate(w,app,LIST_DRIVERS)) return -1;
#ifdef WK_DRIVER_SETUP
        if (!WkDriversCreate(w,app,package)) return -1;
        if (package[0]) PostMessage(w,WM_COMMAND,WK_DRV_GIVEN,0);
#endif
#endif
#endif
#ifndef WK_INFO
#ifndef WK_REMOVE
        {
#ifdef _WIN32
            unsigned i;
            wdmGroup=CreateWindow("BUTTON","WDM level",WS_CHILD|BS_GROUPBOX,
                                  0,0,0,0,w,(HMENU)GROUP_WDM,app,NULL);
            if (!wdmGroup) return -1;
            for (i=0;i<WK_WDM_CHOICES;++i) {
                wdmRadio[i]=CreateWindow("BUTTON",setupWdm[i].label,WS_CHILD|WS_TABSTOP|BS_RADIOBUTTON|(i==0 ? WS_GROUP : 0),
                                         0,0,0,0,w,(HMENU)(BOX_WDM+i),app,NULL);
                if (!wdmRadio[i]) return -1;
            }
            approximateBox=CreateWindow("BUTTON","Allow approximate WDM 1.20 and 6.00",
                WS_CHILD|WS_TABSTOP|WS_GROUP|BS_AUTOCHECKBOX,
                98,89,210,17,w,(HMENU)BOX_APPROXIMATE,app,NULL);
            if (!approximateBox) return -1;
            SendMessage(approximateBox,BM_SETCHECK,levels.approximate,0);
            if (kmdfReason!=WK_KMDF_NOT_NT3) {
                kmdfBox=CreateWindow("BUTTON","KMDF framework (optional)",
                    WS_CHILD|WS_TABSTOP|WS_GROUP|BS_AUTOCHECKBOX,0,0,0,0,w,(HMENU)BOX_KMDF,app,NULL);
                if (!kmdfBox) return -1;
                SendMessage(kmdfBox,BM_SETCHECK,kmdfReason==WK_KMDF_OFFERED && kmdfTicked,0);
                EnableWindow(kmdfBox,kmdfReason==WK_KMDF_OFFERED);
            }
            if (!createAudio(w)) return -1;
#endif
        }
        backButton=CreateWindow("BUTTON","< &Back",WS_CHILD|WS_VISIBLE|WS_TABSTOP|WS_GROUP,
                               116,r.bottom-32,75,23,w,(HMENU)BTN_BACK,app,NULL);
        EnableWindow(backButton,FALSE);
#endif
#endif
        nextButton=CreateWindow("BUTTON",
#ifdef WK_INFO
            "&Refresh",
#elif defined(WK_REMOVE)
            "&Remove",
#elif defined(_WIN32)
            "&Next >",
#else
            "&Install",
#endif
            WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_DEFPUSHBUTTON,196,r.bottom-32,82,23,w,(HMENU)BTN_MAIN,app,NULL);
        cancelButton=CreateWindow("BUTTON",
#ifdef WK_INFO
            "&Close",
#else
            "Cancel",
#endif
            WS_CHILD|WS_VISIBLE|WS_TABSTOP,286,r.bottom-32,78,23,w,(HMENU)BTN_CANCEL,app,NULL);
        refresh(w);
        SetFocus(nextButton);
        return 0;
    case WM_SIZE: if (nextButton && cancelButton) refresh(w); return 0;
    case WM_ERASEBKGND: return 1;
#ifdef _WIN32
    case WM_CTLCOLORBTN: case WM_CTLCOLORSTATIC:
        /* The page's grey, as layout() paints it, behind check boxes, radio
         * buttons, group titles and texts: NT 3.1 to 4.0 give these programs
         * white. The driver list keeps the system's colours. */
#ifdef WK_INFO
        if (GetDlgCtrlID((HWND)lp)==LIST_DRIVERS) break;
#ifdef WK_DRIVER_SETUP
        if (GetDlgCtrlID((HWND)lp)==WK_DRV_DETAILS) break;
#endif
#endif
        /* Black, as layout() writes: a scheme with white text would leave
         * these white on the page's grey. */
        SetTextColor((HDC)wp,RGB(0,0,0));
        SetBkMode((HDC)wp,TRANSPARENT);
        return (LRESULT)GetStockObject(LTGRAY_BRUSH);
#endif
    case WM_PAINT: paint(w); return 0;
#if defined(WK_INFO) && defined(_WIN32)
    case WM_TIMER:
        if (WkHostedTimer(w,wp)) return 0;
#ifdef WK_DRIVER_SETUP
        if (WkDriversTimer(w,wp)) return 0;
#endif
        if (WkAudioTimer(w,wp)) {
            EnableWindow(nextButton,!WkAudioRunning());
            return 0;
        }
        break;
#endif
    case WM_COMMAND:
#if defined(WK_INFO) && defined(_WIN32)
#ifdef WK_DRIVER_SETUP
        if (WkDriversCommand(w,wp)) {
            if (LOWORD(wp)!=WK_DRV_DETAILS) refresh(w);
            return 0;
        }
        if ((LOWORD(wp)==BTN_MAIN || LOWORD(wp)==BTN_CANCEL) && WkDriversAnswer(w,LOWORD(wp)==BTN_MAIN)) {
            refresh(w);
            return 0;
        }
#endif
        if (WkAudioCommandMessage(w,LOWORD(wp))) {
            if (HIWORD(wp)==BN_CLICKED) {
                EnableWindow(nextButton,!WkAudioRunning());
                refresh(w);
            }
            return 0;
        }
#endif
        switch (LOWORD(wp)) {
#if defined(_WIN32) && !defined(WK_INFO) && !defined(WK_REMOVE)
        case BOX_WDM: case BOX_WDM+1: case BOX_WDM+2: case BOX_WDM+3: case BOX_WDM+4:
            levels.wdm=setupWdm[LOWORD(wp)-BOX_WDM].value;
            explicitWdm=TRUE;
            refresh(w);
            return 0;
        case BOX_APPROXIMATE:
            if (!approximateChoice() && (levels.wdm==0x120 || levels.wdm==0x600)) levels.wdm=0;
            refresh(w);
            return 0;
        case BOX_VOLUME: case BOX_MIXER:
        case BOX_QUALITY: case BOX_QUALITY+1: case BOX_QUALITY+2:
            chooseAudio();
            return 0;
#endif
#ifdef WK_INFO
#ifdef _WIN32
        case LIST_DRIVERS:
            WkHostedCommand(wp);
            return 0;
        case MENU_HOST_STATUS:
            WkHostStatus(w);
            break;
        case MENU_DRIVER_LOAD: case MENU_DRIVER_UNLOAD:
            WkChooseVendor(w, LOWORD(wp) == MENU_DRIVER_LOAD);
            return 0;
#endif
#endif
        case BTN_CANCEL: DestroyWindow(w); return 0;
        case BTN_BACK: --page; update(w); return 0;
        case BTN_MAIN:
#ifdef WK_INFO
#ifdef _WIN32
            if (WkAudioRunning()) return 0;
#ifdef WK_DRIVER_SETUP
            if (WkDriversRunning()) return 0;
#endif
#endif
            live=WkKernelReady();
            activeTarget=live ? WkActiveTarget() : -1;
#ifdef _WIN32
            WkAudioRefresh();
#endif
            refresh(w);
#ifdef _WIN32
            WkHostedRefresh(w);
#endif
#else
            if (completed) { DestroyWindow(w); return 0; }
#ifdef WK_REMOVE
            if (WkUninstall(w)) {
                completed=TRUE; BringWindowToTop(w); SetActiveWindow(w); SetFocus(nextButton);
                SetWindowText(nextButton,"&Finish");
                EnableWindow(cancelButton,FALSE);
                refresh(w);
            }
#else
#ifdef _WIN32
            if (page<PAGE_LAST) ++page;
            else if (installChoices(w))
#else
            if (WkInstall(w,WK_INDEX_100,FALSE,0,FALSE))
#endif
             { completed=TRUE; BringWindowToTop(w); SetActiveWindow(w); SetFocus(nextButton); }
            update(w);
#endif
#endif
            return 0;
        }
        break;
    case WM_DESTROY:
#if defined(WK_INFO) && defined(_WIN32)
#ifdef WK_DRIVER_SETUP
        WkDriversDestroy(w);
#endif
        WkHostedDestroy(w);
        WkAudioDestroy(w);
#endif
        PostQuitMessage(0);
        return 0;
#ifndef WK_INFO
    case 0x3e1: case 0x3e4: return WkDdeMessage(w,msg,wp,lp);
#endif
    }
    return DefWindowProc(w,msg,wp,lp);
}

static int run(HINSTANCE instance, HINSTANCE previous, int show)
{
    WNDCLASS c; RECT r; HWND w; MSG msg;
    HDC desktop;
    TEXTMETRIC metrics;
    HFONT prior;
    int width,height,screenX,screenY;
    DWORD style=WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX|WS_CLIPCHILDREN;
    app=instance;
    icon=LoadIcon(app,MAKEINTRESOURCE(1));
    desktop=GetDC(NULL);
    prior=(HFONT)SelectObject(desktop,GetStockObject(SYSTEM_FONT));
    GetTextMetrics(desktop,&metrics);
    bodyHeight=metrics.tmHeight+metrics.tmExternalLeading;
    if (bodyHeight<12) bodyHeight=12;
    characterWidth=metrics.tmAveCharWidth;
    if (characterWidth<6) characterWidth=6;
    heading=CreateFont(-MulDiv(14,GetDeviceCaps(desktop,LOGPIXELSY),72),0,0,0,FW_BOLD,0,0,0,ANSI_CHARSET,
          OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,DEFAULT_QUALITY,DEFAULT_PITCH,"Helv");
    SelectObject(desktop,prior); ReleaseDC(NULL,desktop);
    if (!previous) {
        c.style=0; c.lpfnWndProc=WkWindowProc; c.cbClsExtra=0; c.cbWndExtra=0;
        c.hInstance=app; c.hIcon=icon; c.hCursor=LoadCursor(NULL,IDC_ARROW);
        c.hbrBackground=(HBRUSH)GetStockObject(LTGRAY_BRUSH);
#if defined(WK_INFO) && defined(_WIN32)
        /* The other Info window does not paint a page of its own: it takes
         * the system's dialog colour, as its texts do (native.c). */
        if (infoSystem != WK_INFO_OLD) c.hbrBackground=(HBRUSH)(COLOR_BTNFACE+1);
#endif
        c.lpszMenuName=NULL; c.lpszClassName=CLASS_NAME;
        if (!RegisterClass(&c)) return 1;
    }
#ifdef WK_INFO
#ifdef _WIN32
    if (infoSystem == WK_INFO_OLD)
#endif
    {
        live=WkKernelReady();
        activeTarget=live ? WkActiveTarget() : -1;
    }
#endif
    screenX=GetSystemMetrics(SM_CXSCREEN); screenY=GetSystemMetrics(SM_CYSCREEN);
    width=characterWidth*56; if (width<416) width=416;
#if defined(_WIN32) && !defined(WK_INFO) && !defined(WK_REMOVE)
    width=characterWidth*80;
#endif
    if (width>screenX-24) width=screenX-24;
    height=bodyHeight*14+20; if (height<216) height=216;
#if defined(WK_INFO) && defined(_WIN32)
    if (infoSystem == WK_INFO_OLD) {
        /* Room for the driver list and the paths in it. */
        width=characterWidth*80;
        if (width>screenX-24) width=screenX-24;
        height=bodyHeight*25;
        /* A group box paints its frame and title only, so the window paints
         * under its controls: what a page leaves goes with the next paint. */
        style&=~WS_CLIPCHILDREN;
    }
#endif
#if defined(_WIN32) && !defined(WK_INFO) && !defined(WK_REMOVE)
    /* The group boxes paint their frames over the wizard's background. */
    style&=~WS_CLIPCHILDREN;
    height=bodyHeight*26+26;
#endif
    if (height>screenY-GetSystemMetrics(SM_CYCAPTION)-24) {
        height=screenY-GetSystemMetrics(SM_CYCAPTION)-24;
        compact=TRUE;
    }
    SetRect(&r,0,0,width,height);
#if defined(WK_INFO) && defined(_WIN32)
    AdjustWindowRect(&r,style,infoSystem == WK_INFO_OLD && WkNtHost());
#else
    AdjustWindowRect(&r,style,FALSE);
#endif
    w=CreateWindow(CLASS_NAME,WK_KIT_CAPTION(WINDOW_NAME),style,
        (GetSystemMetrics(SM_CXSCREEN)-(r.right-r.left))/2,
        (GetSystemMetrics(SM_CYSCREEN)-(r.bottom-r.top))/2,
        r.right-r.left,r.bottom-r.top,NULL,NULL,app,NULL);
    if (!w) return 1;
#if defined(_WIN32) && !defined(WK_INFO) && !defined(WK_REMOVE)
    if (levels.silent) {
        int result=installChoices(w) ? WkInstallDoneCode() : WkInstallExitCode();
        DestroyWindow(w);
        DeleteObject(heading);
        return result;
    }
#endif
    ShowWindow(w,show); UpdateWindow(w);
    while (GetMessage(&msg,NULL,0,0)>0) {
        if (msg.message==WM_KEYDOWN && msg.wParam==VK_ESCAPE) {
#if defined(WK_DRIVER_SETUP) && defined(WK_INFO) && defined(_WIN32)
            if (WkDriversPage()==2) { PostMessage(w,WM_COMMAND,BTN_CANCEL,0); continue; }
#endif
            PostMessage(w,WM_CLOSE,0,0); continue;
        }
        if (msg.message==WM_KEYDOWN && msg.wParam==VK_RETURN) {
            HWND focus=GetFocus();
#if defined(WK_INFO) && defined(_WIN32)
            /* The window itself has the focus after a switch between programs. */
            if (focus==w) focus=nextButton;
#endif
            PostMessage(w,WM_COMMAND,focus ? GetDlgCtrlID(focus) : BTN_MAIN,0); continue;
        }
        if (!IsDialogMessage(w,&msg)) { TranslateMessage(&msg); DispatchMessage(&msg); }
    }
    DeleteObject(heading);
    return (int)msg.wParam;
}
#ifdef WK_REMOVE
extern int WkRemoveLauncher(HINSTANCE,LPSTR);
extern void WkCleanLauncher(HINSTANCE);
#endif
#if (defined(_WIN32) && !defined(WK_INFO)) || defined(WK_REMOVE)
/* True when the command line carries /S, read without judging the rest. */
static BOOL quietSwitch(const char *cmd)
{
    if (!cmd) return FALSE;
    while (*cmd) {
        const char *start;
        while (*cmd==' ' || *cmd=='	') ++cmd;
        start=cmd;
        while (*cmd && *cmd!=' ' && *cmd!='	') ++cmd;
        if (cmd-start==2 && start[0]=='/' && (start[1]=='S' || start[1]=='s')) return TRUE;
    }
    return FALSE;
}
#endif
#if defined(WK_DRIVER_SETUP) && defined(WK_INFO) && defined(_WIN32)
static BOOL packageArgument(const char *cmd)
{
    static const char word[]="/install ";
    const char *end;
    int i;
    while (*cmd==' ') ++cmd;
    for (i=0;word[i];++i) if (!cmd[i] || (cmd[i]|32)!=(word[i]|32)) return FALSE;
    cmd+=i;
    while (*cmd==' ') ++cmd;
    if (*cmd!='"') return FALSE;
    for (end=++cmd;*end && *end!='"';++end) ;
    if (*end!='"' || end==cmd || end-cmd>=(int)sizeof(package)) return FALSE;
    for (i=0;cmd+i<end;++i) package[i]=cmd[i];
    package[i]=0;
    return TRUE;
}
#endif
#if defined(_WIN32) && !defined(WK_INFO) && !defined(WK_REMOVE)
/* SETUP.EXE /REDIST runs this Setup (design record 0220). It names the kit's
 * mutex by the handle this process inherited: a variable alone, in whatever
 * program's environment, opens no lock. The handle is taken by it and given
 * back by the mutex's name: that works when both are one, and with no other. */
static BOOL redistStarter(void)
{
    static const char name[]="RDCWINWDM_REDIST";
    char text[12];
    DWORD value=0, i, n=GetEnvironmentVariableA(name,text,sizeof(text));
    HANDLE lock, named;
    BOOL one;
    if (!n || n>=sizeof(text)) return FALSE;
    SetEnvironmentVariableA(name,NULL);
    for (i=0;i<n;++i) {
        if (text[i]<'0' || text[i]>'9') return FALSE;
        value=value*10+(DWORD)(text[i]-'0');
    }
    lock=(HANDLE)value;
    if (!lock || WaitForSingleObject(lock,0)!=WAIT_OBJECT_0) return FALSE;
    named=CreateMutexA(NULL,FALSE,"WINWDM-Kit-Setup");
    one=named && ReleaseMutex(named);
    if (named) CloseHandle(named);
    if (!one) ReleaseMutex(lock);
    return one;
}
#endif
int PASCAL WinMain(HINSTANCE h,HINSTANCE prev,LPSTR cmd,int show)
{
    int result;
#if defined(_WIN32) && !defined(WK_INFO)
    HANDLE kitLock;
#endif
#ifdef WK_REMOVE
    if (cmd && WkRemoveRefused(cmd)) {
        if (!quietSwitch(cmd)) MessageBox(NULL,"Invalid or unavailable reported level or Setup switch.",KIT_TITLE,MB_OK|MB_ICONEXCLAMATION);
        return 2;
    }
    result=WkRemoveLauncher(h,cmd);
    if (result>=0) return result;
#elif defined(WK_INFO) && defined(_WIN32)
    infoSystem=WkInfoSystemVersion();
#ifdef WK_DRIVER_SETUP
    /* /install "FOLDER": RDC INF Converter's Install. */
    if (cmd && infoSystem==WK_INFO_OLD && WkNtHost() && packageArgument(cmd)) cmd=NULL;
#endif
    if (cmd && *cmd)
        return infoSystem == WK_INFO_OLD ? (int)WkVendorCommand(cmd) : ERROR_NOT_SUPPORTED;
#elif defined(_WIN32) && !defined(WK_INFO)
    BOOL quiet=quietSwitch(cmd);
    BOOL starter=redistStarter();
    if (starter) WkSetRedist();
    if (!WkCheckSetupSystem(NULL,quiet)) return 2;
    levelPolicy=detectLevelPolicy();
#endif
#if defined(_WIN32) && !defined(WK_INFO)
    SetLastError(0);
    kitLock=CreateMutexA(NULL,FALSE,"WINWDM-Kit-Setup");
#ifndef WK_REMOVE
    /* The starter of a /REDIST run holds it, and waits for this Setup. */
    if (kitLock && starter) SetLastError(0);
#endif
    if (!kitLock || GetLastError()==ERROR_ALREADY_EXISTS) {
        if (kitLock) CloseHandle(kitLock);
#if !defined(WK_REMOVE)
        if (!quiet)
#endif
            MessageBox(NULL,"Another RDC WinWDM Setup or Uninstall is running, or Setup could not lock the kit.",
                       KIT_TITLE,MB_OK|MB_ICONEXCLAMATION);
        return 2;
    }
#endif
#if defined(_WIN32) && !defined(WK_INFO) && !defined(WK_REMOVE)
    if (WkRefuseUnsupportedKit(NULL,quiet)) {
        CloseHandle(kitLock);
        return 2;
    }
    /* The switches are judged after the kit is: an unsupported kit is refused
     * whatever they say. */
    if (!WkSetupParse(cmd ? cmd : "",&levels,levelPolicy)) {
        if (!quiet) MessageBox(NULL,"Invalid or unavailable reported level or Setup switch.",KIT_TITLE,MB_OK|MB_ICONEXCLAMATION);
        CloseHandle(kitLock);
        return 2;
    }
    explicitWdm=levels.wdm!=0;
    maintenance=WkInstalledComponents();
    if (!WkInstalledNotice(noticeLine,noticeDetail)) noticeLine[0]=0;
    /* The KMDF component: NT 3.1 to 3.51 only; a switch for it elsewhere,
     * where a limit applies, or a removal with nothing installed, is refused. */
    kmdfReason=WkKmdfAvailable();
    /* Ticked only where a run recorded the framework, a cut first run too. */
    kmdfTicked=WkKmdfReceiptKeeps(WkKmdfReceipt());
    if (levels.kmdf==WK_KMDF_SWITCH_OWN) kmdfTicked=TRUE;
    if (levels.kmdf==WK_KMDF_SWITCH_REMOVE || (levels.kmdf==WK_KMDF_SWITCH_SKIP && !maintenance))
        kmdfTicked=FALSE;
    if ((levels.kmdf && kmdfReason==WK_KMDF_NOT_NT3) ||
        (levels.kmdf==WK_KMDF_SWITCH_OWN && kmdfReason!=WK_KMDF_OFFERED) ||
        (levels.kmdf==WK_KMDF_SWITCH_REMOVE && !maintenance)) {
        if (!levels.silent) MessageBox(NULL,kmdfReason!=WK_KMDF_NOT_NT3 && kmdfReason!=WK_KMDF_OFFERED &&
                                       levels.kmdf==WK_KMDF_SWITCH_OWN ? WkKmdfUnavailableText(kmdfReason) :
                                       "Invalid or unavailable reported level or Setup switch.",
                                       KIT_TITLE,MB_OK|MB_ICONEXCLAMATION);
        CloseHandle(kitLock);
        return 2;
    }
    keepSilentLevels=maintenance && levels.silent && !levels.wdm && !levels.approximate;
    if (maintenance && !WkReadLevels(&currentWdm,&currentApproximate)) {
        if (!levels.silent) MessageBox(NULL,"Invalid or unavailable reported level or Setup switch.",KIT_TITLE,MB_OK|MB_ICONEXCLAMATION);
        CloseHandle(kitLock);
        return 2;
    }
    WkReadAudio(WkAudioChoice);     /* what is there, or the defaults */
    if (maintenance) {
        currentCeiling=currentWdm;
        if (currentApproximate==2) currentWdm=0x600;
        if (!currentWdm) currentWdm=levelPolicy->wdmDefault;
        if (!levels.wdm) levels.wdm=currentWdm;
        if (currentApproximate) levels.approximate=TRUE;
    }
#elif !defined(_WIN32) && !defined(WK_INFO) && !defined(WK_REMOVE)
    (void)cmd;
#endif
    result=run(h,prev,show);
#if defined(_WIN32) && !defined(WK_INFO)
    CloseHandle(kitLock);
#endif
#ifdef WK_REMOVE
    WkCleanLauncher(h);
#endif
    return result;
}
