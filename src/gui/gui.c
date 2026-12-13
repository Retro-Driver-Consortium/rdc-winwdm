#include "kit.h"
#include "rdckver.h"
#if defined(_WIN32) && !defined(WK_INFO) && !defined(WK_REMOVE)
#include "setup_levels.h"
#endif

#define BTN_BACK 110
#define BTN_MAIN 111
#define BTN_CANCEL 112
#define BOX_NDIS 115
#ifdef _WIN32
#define BOX_APPROXIMATE 116
#define PAGE_NDIS 1
#define PAGE_TARGET 2
#else
#define PAGE_TARGET 0
#endif
#ifdef WK_WPA
#define BOX_WPA 117
#endif
#define MENU_DRIVER_LOAD 120
#define MENU_DRIVER_UNLOAD 121
#define MENU_HOST_STATUS 122
#if defined(_WIN32) && !defined(WK_INFO) && !defined(WK_REMOVE)
#define GROUP_WDM 128
#define GROUP_NDIS 129
#define BOX_WDM 130
#define BOX_NDIS_LEVEL 140
static HWND wdmGroup, ndisGroup;
static HWND wdmRadio[WK_WDM_CHOICES], ndisRadio[WK_NDIS_CHOICES];
static WK_SETUP_CHOICES levels;
static BOOL maintenance, explicitWdm;
static unsigned currentWdm, currentNdis, currentApproximate, currentCeiling;
static const WK_SETUP_POLICY *levelPolicy;
#ifdef WK_WPA
#define SETUP_WPA 1
#else
#define SETUP_WPA 0
#endif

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
#ifdef WK_NDIS
#define SETUP_NDIS 1
#else
#define SETUP_NDIS 0
#endif
#endif
#ifdef _WIN32
static HWND approximateBox;
static BOOL approximateChoice(void)
{
    return approximateBox && SendMessage(approximateBox,BM_GETCHECK,0,0)==BST_CHECKED;
}
#else
static BOOL approximateChoice(void) { return FALSE; }
#endif
#ifdef WK_NDIS
static HWND ndisBox;
#endif
#ifdef WK_WPA
static HWND wpaBox;
#endif
static int activeTarget=-1;
static HINSTANCE app;
static HWND nextButton, backButton, cancelButton;
static int page;
/* Set when the window was cut down to a 640x480 screen. */
static BOOL compact;
static BOOL live, completed;
static HICON icon;
static HFONT heading;

#if defined(WK_INFO)
#define WINDOW_NAME "RDC WinWDM Info"
#define CLASS_NAME "WINWDM Info"
#elif defined(WK_REMOVE)
#define WINDOW_NAME "Remove RDC WinWDM"
#define CLASS_NAME "Remove WINWDM"
#else
#define WINDOW_NAME "RDC WinWDM Setup"
#define CLASS_NAME "WINWDM Setup"
#endif

static int bodyHeight, characterWidth;

#ifdef WK_NDIS
/* The NDIS component's checkbox, read when the install begins; the plain
 * build has no page, so the choice is always off. */
static BOOL ndisChoice(void)
{
    return ndisBox && SendMessage(ndisBox,BM_GETCHECK,0,0)==BST_CHECKED;
}
#else
static BOOL ndisChoice(void) { return FALSE; }
#endif

#ifdef WK_WPA
/* The supplicant's checkbox, offered only with the NDIS component: a WPA
 * tick without an NDIS tick counts as unticked. */
static BOOL wpaChoice(void)
{
    return ndisChoice() && wpaBox && SendMessage(wpaBox,BM_GETCHECK,0,0)==BST_CHECKED;
}
#else
static BOOL wpaChoice(void) { return FALSE; }
#endif

#if defined(_WIN32) && !defined(WK_INFO) && !defined(WK_REMOVE)
static void placeLevels(HWND *buttons,const WK_SETUP_LEVEL *options,unsigned count,
                       unsigned *level,unsigned fallback,const char *states,BOOL optIn,
                       int left,int top,int width,BOOL visible)
{
    unsigned i;
    char label[96];
    if (visible) {
        for (i=0;i<count;++i)
            if (options[i].value==*level && WkSetupAllowed(states[i],optIn)) break;
        if (i==count) *level=fallback;
    }
    for (i=0;i<count;++i) {
        BOOL show=visible && (options!=setupNdis || options[i].value!=0x614 ||
                              (SETUP_NDIS && WkSetupAllowed(states[i],FALSE)));
        if (show) {
            MoveWindow(buttons[i],left,top,width,bodyHeight+3,TRUE);
            /* Draft wording for the installed level. */
            wsprintf(label,"%s%s",options[i].label,
                     maintenance && options[i].value==(options==setupNdis ? currentNdis : currentWdm) ?
                     " (current)" : options[i].value==fallback ? " (default)" :
                     states[i]=='A' ? " - approximate" : "");
            SetWindowText(buttons[i],label);
            EnableWindow(buttons[i],WkSetupAllowed(states[i],optIn) &&
                         (options!=setupNdis || ndisChoice()));
            SendMessage(buttons[i],BM_SETCHECK,options[i].value==*level,0);
            top+=bodyHeight+3;
        }
        ShowWindow(buttons[i],show ? SW_SHOW : SW_HIDE);
    }
}

static void placeLevelFrame(HWND frame,int left,int top,int width,int height,BOOL visible)
{
    if (visible) MoveWindow(frame,left,top,width,height,TRUE);
    ShowWindow(frame,visible ? SW_SHOW : SW_HIDE);
}

static BOOL installChoices(HWND w)
{
    unsigned i;
    unsigned wdm=levels.wdm ? levels.wdm : levelPolicy->wdmDefault;
    unsigned ndis=ndisChoice() ? (levels.ndis ? levels.ndis : levelPolicy->ndisDefault) : 0;
    unsigned optIn=approximateChoice() ? (wdm==0x600 ? 2 : 1) : 0;
    BOOL repair=WkSetupWdmRepair(maintenance,explicitWdm,wdm,currentApproximate,currentCeiling);
    for (i=0;i<WK_TARGET_COUNT;++i)
        if (WkTargets[i].version==(wdm==0x600 ? levelPolicy->wdmDefault : wdm))
            return WkInstall(w,i,ndisChoice(),wpaChoice(),
                             maintenance && optIn==currentApproximate && !repair ? -1 : (int)optIn,
                             maintenance && wdm==currentWdm && !repair ? 0 : wdm,
                             maintenance && ndis==currentNdis ? 0 : ndis,
                             ndis==0x614,levels.silent);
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
    /* The levels page stacks two group boxes and two notes. On a 640x480
     * screen the notes would run under the buttons, so it spaces tighter. */
    if (compact && page==PAGE_TARGET && !completed) vpad=gap*3/4;
#endif
#ifdef WK_INFO
    char information[72];
    title="Driver information";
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
    } else if (page==PAGE_NDIS) {
        title="Choose components";
        line="WDM is always installed.";
        /* Option wording approval: roadmap question 566 (record 0040, 5.2). */
        detail=
            "Enable approximate WDM only if a driver needs it."
#ifdef WK_NDIS
            " The optional NDIS layer runs newer NDIS 5 network adapter drivers on older Windows. Tick it only if your adapter driver needs it."
#endif
            ;
    } else if (page==PAGE_TARGET) {
        title="Reported levels";
        line=levelPolicy->native;
        /* Draft wording for WDM 6.00. */
        detail=levels.wdm==0x600 ?
            "WDM 6.00 is approximate and only supports some Windows 7 driver features." :
            approximateChoice() ?
            "Warning: WDM 1.20 can fail to map reserved memory. WDM 1.00 can trigger Windows 98 driver paths." :
            "WDM 1.20 needs the approximate opt-in on the previous page. WDM 1.00 can trigger Windows 98 driver paths.";
    } else {
        title="RDC WinWDM Setup";
        line="Install the kernel driver and RDC WinWDM Info.";
        detail="Choose Next to continue.";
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
        int ndisHeight=bodyHeight+WK_NDIS_CHOICES*rowHeight+gap;
        int ndisTop=wdmTop+wdmHeight+gap;
#ifdef WK_WPA
        if (wpaBox) ndisHeight+=rowHeight;
#endif
        if (!draw) {
            placeLevelFrame(wdmGroup,left,wdmTop,right-left,wdmHeight,choose);
            placeLevels(wdmRadio,setupWdm,WK_WDM_CHOICES,&levels.wdm,
                        levelPolicy->wdmDefault,levelPolicy->wdmStates,approximateChoice(),
                        left+gap,wdmTop+bodyHeight,right-left-2*gap,choose);
            placeLevelFrame(ndisGroup,left,ndisTop,right-left,ndisHeight,choose);
            placeLevels(ndisRadio,setupNdis,WK_NDIS_CHOICES,&levels.ndis,
                        levelPolicy->ndisDefault,levelPolicy->ndisStates,FALSE,
                        left+gap,ndisTop+bodyHeight,right-left-2*gap,choose);
#ifdef WK_WPA
            if (wpaBox) {
                EnableWindow(wpaBox,ndisChoice());
                placeLevelFrame(wpaBox,left+gap+2*characterWidth,
                                ndisTop+bodyHeight+WK_NDIS_CHOICES*rowHeight,
                                right-left-2*gap-2*characterWidth,rowHeight,choose);
            }
#endif
        }
        if (choose) {
            top=ndisTop+ndisHeight;
            if (!ndisChoice())
                top=paragraph(dc,left,top+(vpad+1)/2,right,
#ifdef WK_NDIS
                              /* Draft wording for the maintainers (record 0117). */
                              "The NDIS levels, NDIS 6.20 among them, are active only with the optional NDIS layer ticked on the previous page. Tick it only if your newer network adapter driver needs it.",
#else
                              "This Setup build has no NDIS layer.",
#endif
                              RGB(0,0,0),draw);
        }
    }
#endif
#ifdef _WIN32
    if (approximateBox && page==PAGE_NDIS && !completed) {
        if (!draw) {
            MoveWindow(approximateBox,left,top,right-left,bodyHeight+8,TRUE);
            ShowWindow(approximateBox,SW_SHOW);
        }
        top+=bodyHeight+8;
#ifdef WK_NDIS
        if (ndisBox) top+=gap;
#endif
    } else if (!draw && approximateBox) ShowWindow(approximateBox,SW_HIDE);
#endif
#ifdef WK_NDIS
    if (ndisBox && page==PAGE_NDIS && !completed) {
        if (!draw) {
            MoveWindow(ndisBox,left,top,right-left,bodyHeight+8,TRUE);
            ShowWindow(ndisBox,SW_SHOW);
        }
        top+=bodyHeight+8;
    } else if (!draw && ndisBox) ShowWindow(ndisBox,SW_HIDE);
#endif
    paragraph(dc,left,top+vpad,right,detail,RGB(0,0,0),draw);
    SelectObject(dc,old);
    if (!draw) {
        buttonWidth=characterWidth*10+14;
        buttonX=right-buttonWidth;
        MoveWindow(cancelButton,buttonX,footer+2+gap,buttonWidth,buttonHeight,TRUE);
        buttonX-=buttonWidth+gap;
        MoveWindow(nextButton,buttonX,footer+2+gap,buttonWidth,buttonHeight,TRUE);
        if (backButton)
            MoveWindow(backButton,buttonX-buttonWidth-gap,
                       footer+2+gap,buttonWidth,buttonHeight,TRUE);
    }
}

static void refresh(HWND w)
{
    HDC dc=GetDC(w);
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
    SetWindowText(nextButton,completed ? "&Finish" : page==PAGE_TARGET ? "&Install" : "&Next >");
    EnableWindow(backButton,page>0 && !completed);
    EnableWindow(cancelButton,!completed);
    refresh(w);
}

LRESULT CALLBACK WK_EXPORT WkWindowProc(HWND w,UINT msg,WPARAM wp,LPARAM lp)
{
    RECT r;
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
            ndisGroup=CreateWindow("BUTTON","NDIS level",WS_CHILD|WS_GROUP|BS_GROUPBOX,
                                   0,0,0,0,w,(HMENU)GROUP_NDIS,app,NULL);
            if (!ndisGroup) return -1;
            for (i=0;i<WK_NDIS_CHOICES;++i) {
                ndisRadio[i]=CreateWindow("BUTTON",setupNdis[i].label,WS_CHILD|WS_TABSTOP|BS_RADIOBUTTON|(i==0 ? WS_GROUP : 0),
                                          0,0,0,0,w,(HMENU)(BOX_NDIS_LEVEL+i),app,NULL);
                if (!ndisRadio[i]) return -1;
            }
#ifdef WK_WPA
            if (WkSetupWpaOffered(levelPolicy)) {
                wpaBox=CreateWindow("BUTTON","WPA and WPA2 for Wi-Fi",
                                    WS_CHILD|WS_TABSTOP|WS_GROUP|BS_AUTOCHECKBOX,
                                    0,0,0,0,w,(HMENU)BOX_WPA,app,NULL);
                if (!wpaBox) return -1;
                /* Unticked unless asked for, even with NDIS 5.1 (maintainers). */
                SendMessage(wpaBox,BM_SETCHECK,levels.network && levels.wireless,0);
            }
#endif
            /* Draft wording. */
            approximateBox=CreateWindow("BUTTON","Allow approximate WDM 1.20 and 6.00",
                WS_CHILD|WS_TABSTOP|WS_GROUP|BS_AUTOCHECKBOX,
                98,89,210,17,w,(HMENU)BOX_APPROXIMATE,app,NULL);
            if (!approximateBox) return -1;
            SendMessage(approximateBox,BM_SETCHECK,levels.approximate,0);
#ifdef WK_NDIS
            ndisBox=CreateWindow("BUTTON","NDIS layer (optional)",
                                 WS_CHILD|WS_TABSTOP|WS_GROUP|BS_AUTOCHECKBOX,
                                 98,89,210,17,w,(HMENU)BOX_NDIS,app,NULL);
            if (!ndisBox) return -1;
            SendMessage(ndisBox,BM_SETCHECK,levels.network,0);
#endif
#endif
        }
        backButton=CreateWindow("BUTTON","< &Back",WS_CHILD|WS_VISIBLE|WS_TABSTOP,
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
    case WM_PAINT: paint(w); return 0;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
#if defined(_WIN32) && !defined(WK_INFO) && !defined(WK_REMOVE)
        case BOX_WDM: case BOX_WDM+1: case BOX_WDM+2: case BOX_WDM+3: case BOX_WDM+4:
            levels.wdm=setupWdm[LOWORD(wp)-BOX_WDM].value;
            explicitWdm=TRUE;
            refresh(w);
            return 0;
#ifdef WK_NDIS
        case BOX_NDIS:
#ifdef WK_WPA
            if (wpaBox && !ndisChoice())
                SendMessage(wpaBox,BM_SETCHECK,0,0);
#endif
            return 0;
#endif
        case BOX_NDIS_LEVEL: case BOX_NDIS_LEVEL+1: case BOX_NDIS_LEVEL+2:
            levels.ndis=setupNdis[LOWORD(wp)-BOX_NDIS_LEVEL].value;
            refresh(w);
            return 0;
#ifdef _WIN32
        case BOX_APPROXIMATE:
            if (!approximateChoice() && (levels.wdm==0x120 || levels.wdm==0x600)) levels.wdm=0;
            return 0;
#endif
#endif
#ifdef WK_INFO
#ifdef _WIN32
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
            live=WkKernelReady();
            activeTarget=live ? WkActiveTarget() : -1;
            refresh(w);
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
            if (page<PAGE_TARGET) ++page;
            else if (installChoices(w))
#else
            if (WkInstall(w,WK_INDEX_100,ndisChoice(),wpaChoice(),FALSE,0,0,FALSE,FALSE))
#endif
             { completed=TRUE; BringWindowToTop(w); SetActiveWindow(w); SetFocus(nextButton); }
            update(w);
#endif
#endif
            return 0;
        }
        break;
    case WM_DESTROY: PostQuitMessage(0); return 0;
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
        c.lpszMenuName=NULL; c.lpszClassName=CLASS_NAME;
        if (!RegisterClass(&c)) return 1;
    }
#ifdef WK_INFO
    live=WkKernelReady();
    activeTarget=live ? WkActiveTarget() : -1;
#endif
    screenX=GetSystemMetrics(SM_CXSCREEN); screenY=GetSystemMetrics(SM_CYSCREEN);
    width=characterWidth*56; if (width<416) width=416;
#if defined(_WIN32) && !defined(WK_INFO) && !defined(WK_REMOVE)
    width=characterWidth*80;
#endif
    if (width>screenX-24) width=screenX-24;
    height=bodyHeight*14+20; if (height<216) height=216;
#if defined(_WIN32) && !defined(WK_INFO) && !defined(WK_REMOVE)
    /* The group boxes paint their frames over the wizard's background. */
    style&=~WS_CLIPCHILDREN;
    height=bodyHeight*26+26;
#ifdef WK_WPA
    height+=2*bodyHeight+3;
#endif
#endif
    if (height>screenY-GetSystemMetrics(SM_CYCAPTION)-24) {
        height=screenY-GetSystemMetrics(SM_CYCAPTION)-24;
        compact=TRUE;
    }
    SetRect(&r,0,0,width,height);
#if defined(WK_INFO) && defined(_WIN32)
    AdjustWindowRect(&r,style,WkNtHost());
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
        int result=installChoices(w) ? 0 : WkInstallExitCode();
        DestroyWindow(w);
        DeleteObject(heading);
        return result;
    }
#endif
    ShowWindow(w,show); UpdateWindow(w);
    while (GetMessage(&msg,NULL,0,0)>0) {
        if (msg.message==WM_KEYDOWN && msg.wParam==VK_ESCAPE) {
            PostMessage(w,WM_CLOSE,0,0); continue;
        }
        if (msg.message==WM_KEYDOWN && msg.wParam==VK_RETURN) {
            HWND focus=GetFocus();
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
#if defined(_WIN32) && !defined(WK_INFO) && !defined(WK_REMOVE)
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
int PASCAL WinMain(HINSTANCE h,HINSTANCE prev,LPSTR cmd,int show)
{
    int result;
#if defined(_WIN32) && !defined(WK_INFO)
    HANDLE kitLock;
#endif
#ifdef WK_REMOVE
    result=WkRemoveLauncher(h,cmd);
    if (result>=0) return result;
#elif defined(WK_INFO) && defined(_WIN32)
    if (cmd && *cmd) return (int)WkVendorCommand(cmd);
#elif defined(_WIN32) && !defined(WK_INFO)
    BOOL installedNdis, installedWpa, quiet=quietSwitch(cmd);
    levelPolicy=detectLevelPolicy();
#endif
#if defined(_WIN32) && !defined(WK_INFO)
    SetLastError(0);
    kitLock=CreateMutexA(NULL,FALSE,"WINWDM-Kit-Setup");
    if (!kitLock || GetLastError()==ERROR_ALREADY_EXISTS) {
        if (kitLock) CloseHandle(kitLock);
        /* Draft wording. */
#if !defined(WK_REMOVE)
        if (!quiet)
#endif
            MessageBox(NULL,"Another RDC WinWDM Setup or Uninstall is running, or Setup could not lock the kit.",
                       KIT_TITLE,MB_OK|MB_ICONEXCLAMATION);
        return 2;
    }
#endif
#if defined(_WIN32) && !defined(WK_INFO) && !defined(WK_REMOVE)
    if (WkUnsupportedKit()) {
        if (!quiet) MessageBox(NULL,"Setup could not identify this as a supported installation of RDC WinWDM. Use its original uninstaller before running Setup again.",KIT_TITLE,MB_OK|MB_ICONEXCLAMATION);
        CloseHandle(kitLock);
        return 2;
    }
    /* The switches are judged after the kit is: an unsupported kit is refused
     * whatever they say. */
    if (!WkSetupParse(cmd ? cmd : "",&levels,SETUP_NDIS,levelPolicy)) {
        if (!quiet) MessageBox(NULL,"Invalid or unavailable reported level or Setup switch.",KIT_TITLE,MB_OK|MB_ICONEXCLAMATION);
        CloseHandle(kitLock);
        return 2;
    }
    explicitWdm=levels.wdm!=0;
    maintenance=WkInstalledComponents(&installedNdis,&installedWpa);
    if ((maintenance && !WkReadLevels(&currentWdm,&currentNdis,&currentApproximate)) ||
        !WkSetupComponents(&levels,maintenance,installedNdis,installedWpa,SETUP_WPA)) {
        if (!levels.silent) MessageBox(NULL,"Invalid or unavailable reported level or Setup switch.",KIT_TITLE,MB_OK|MB_ICONEXCLAMATION);
        CloseHandle(kitLock);
        return 2;
    }
    if (maintenance) {
        currentCeiling=currentWdm;
        if (currentApproximate==2) currentWdm=0x600;
        if (!currentWdm) currentWdm=levelPolicy->wdmDefault;
        if (!currentNdis) currentNdis=levelPolicy->ndisDefault;
#ifdef WK_NDIS
        /* Record 0117: the saved level is the level chosen. Where an
         * existing WDMHOST service keeps its own levels on NT 3.x and Setup
         * writes none, the layer the kit placed names it. Without the NDIS
         * layer, 6.20 is not carried over: adding the layer again places
         * the NDIS 6 layer only when 6.20 is chosen again. */
        if (installedNdis && WkNdis620Installed()) {
            BOOL kept=FALSE;
            DWORD version=GetVersion();
            if (!(version & 0x80000000UL) && (version & 0xffUL)==3 && WkHostKeepsLevels(&kept) && kept)
                currentNdis=0x614;
        }
        if (currentNdis==0x614 && (!installedNdis || !WkNdis620Installed())) {
            currentNdis=0;
            if (!levels.ndis) levels.ndis=levelPolicy->ndisDefault;
        }
#endif
        if (!levels.wdm) levels.wdm=currentWdm;
        if (!levels.ndis) levels.ndis=currentNdis;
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
