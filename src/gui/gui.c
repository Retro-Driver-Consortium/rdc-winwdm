#include "kit.h"

#define BTN_BACK 110
#define BTN_MAIN 111
#define BTN_CANCEL 112
#define BTN_PCI 113
#define BOX_TARGET 114
#define BOX_NDIS 115
#ifdef _WIN32
#define BOX_APPROXIMATE 116
#define PAGE_NDIS 1
#define PAGE_TARGET 2
#else
#define PAGE_TARGET 1
#endif
#ifdef WK_WPA
#define BOX_WPA 117
#endif
#define MENU_DRIVER_LOAD 120
#define MENU_DRIVER_UNLOAD 121
#define MENU_HOST_STATUS 122
static HWND targetBox;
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
static int selectionAtOpen=CB_ERR;
static int activeTarget=-1;
static HINSTANCE app;
static HWND nextButton, backButton, cancelButton;
static int page;
static BOOL live, completed;
static HICON icon;
static HFONT heading;

#if defined(WK_INFO)
#define WINDOW_NAME "WINWDM Info"
#elif defined(WK_REMOVE)
#define WINDOW_NAME "Remove WINWDM"
#else
#define WINDOW_NAME "WINWDM Setup"
#endif

static HWND pciButton;
static int bodyHeight, characterWidth;

static BOOL handleTargetKey(const MSG *message)
{
    int saved;
    if (!targetBox || !IsWindowVisible(targetBox) || message->message!=WM_KEYDOWN ||
        (message->wParam!=VK_RETURN && message->wParam!=VK_ESCAPE)) return FALSE;
    if (selectionAtOpen==CB_ERR && !SendMessage(targetBox,CB_GETDROPPEDSTATE,0,0))
        return FALSE;
    saved=selectionAtOpen;
    selectionAtOpen=CB_ERR;
    SendMessage(targetBox,CB_SHOWDROPDOWN,FALSE,0);
    if (message->wParam==VK_ESCAPE && saved!=CB_ERR)
        SendMessage(targetBox,CB_SETCURSEL,saved,0);
    return TRUE;
}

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
 * used for painting. The combo box and footer never share a text rectangle. */
static void layout(HWND window,HDC dc,BOOL draw)
{
    RECT area,box;
    HFONT old;
    int pad=bodyHeight, gap=(bodyHeight+1)/2, buttonHeight=bodyHeight+10;
    int rail,left,right,footer,top,buttonWidth,buttonX,comboHeight;
    BOOL choose=targetBox && page==PAGE_TARGET && !completed;
    const char *title,*line,*detail;
#ifdef WK_INFO
    char information[72];
    title="Driver information";
    if (live && activeTarget>=0)
        wsprintf(information,"Active WDM target %s",WkTargets[activeTarget].label);
    line=live ? (activeTarget>=0 ? information : "Driver is running.") : "Kernel driver unavailable.";
    detail=live ? "Kernel checks passed for bitmap, filter, deferred I/O and cancellation." :
        "Install the driver and restart Windows if prompted. Choose Refresh to check again.";
#elif defined(WK_REMOVE)
    title=completed ? "Removal complete" : "Remove WINWDM";
    line=completed ? "WINWDM has been unregistered." : "Remove the driver, Info and the WINWDM group.";
    detail=completed ? "Choose Finish to close this window." : "Close WINWDM Info before continuing.";
#else
#ifdef _WIN32
    if (completed) {
        title="Setup complete";
        line="The driver and WINWDM Info are installed.";
        detail="Open Info from the WINWDM group. Restart Windows first if prompted.";
    } else if (page==PAGE_NDIS) {
        title="Choose components";
        line="WDM is always installed.";
        /* The option's text is a draft for the maintainers (record 0040, 5.2). */
        detail=
#ifdef WK_NDIS
#ifdef WK_WPA
            "The NDIS layer is optional and is not selected by default. The Wi-Fi box adds the WPA supplicant only with NDIS. "
#else
            "The NDIS layer is optional and is not selected by default. Choose it only if you want hosted network adapters. "
#endif
#endif
            "Report WDM 1.20 (approximate). Tells drivers that this system offers WDM 1.20, the level of Windows XP. On Windows NT 3.1 to 4.0 some WDM 1.20 services are approximations: reserved address mappings are made only when used and can fail, and some others are limited. Leave this off unless a driver needs WDM 1.20. You can change it later with HOSTCTL wdm120.";
    } else if (page==PAGE_TARGET) {
        title="Choose a WDM target";
        line="";
        detail="The 1.x targets use smaller startup checks. The 6.0 target runs the extended checks.";
    } else {
        title="WINWDM Setup";
        line="Install the kernel driver and WINWDM Info.";
        detail="Choose Next to select the target version.";
    }
#else
    title=completed ? "Setup complete" : page ? "Choose a WDM target" : "WINWDM Setup";
    line=completed ? "The driver and WINWDM Info are installed." :
        page ? "" : "Install the kernel driver and WINWDM Info.";
    detail=completed ? "Open Info from the WINWDM group. Restart Windows first if prompted." :
        page ? "The 1.x targets use smaller startup checks. The 6.0 target runs the extended checks." :
        "Choose Next to select the target version.";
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
    top=paragraph(dc,left,pad,right,title,RGB(0,0,128),draw)+pad;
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
    if (choose) {
        if (!draw) {
            MoveWindow(targetBox,left,top,right-left,bodyHeight*(WK_TARGET_COUNT+2)+12,TRUE);
            ShowWindow(targetBox,SW_SHOW);
        }
        GetWindowRect(targetBox,&box);
        comboHeight=box.bottom-box.top;
        if (comboHeight<bodyHeight || comboHeight>bodyHeight*3) comboHeight=bodyHeight+8;
        top+=comboHeight;
    } else if (!draw && targetBox) ShowWindow(targetBox,SW_HIDE);
#ifdef WK_NDIS
    if (ndisBox && page==PAGE_NDIS && !completed) {
        if (!draw) {
            MoveWindow(ndisBox,left,top,right-left,bodyHeight+8,TRUE);
            ShowWindow(ndisBox,SW_SHOW);
        }
        top+=bodyHeight+8;
    } else if (!draw && ndisBox) ShowWindow(ndisBox,SW_HIDE);
#endif
#ifdef _WIN32
    if (approximateBox && page==PAGE_NDIS && !completed) {
        if (!draw) {
            MoveWindow(approximateBox,left,top,right-left,bodyHeight+8,TRUE);
            ShowWindow(approximateBox,SW_SHOW);
        }
        top+=bodyHeight+8;
    } else if (!draw && approximateBox) ShowWindow(approximateBox,SW_HIDE);
#endif
#ifdef WK_WPA
    if (wpaBox && page==PAGE_NDIS && !completed) {
        if (!draw) {
            MoveWindow(wpaBox,left,top,right-left,bodyHeight+8,TRUE);
            ShowWindow(wpaBox,SW_SHOW);
        }
        top+=bodyHeight+8;
    } else if (!draw && wpaBox) ShowWindow(wpaBox,SW_HIDE);
#endif
    paragraph(dc,left,top+pad,right,detail,RGB(0,0,0),draw);
    SelectObject(dc,old);
    if (!draw) {
        buttonWidth=characterWidth*10+14;
        buttonX=right-buttonWidth;
        MoveWindow(cancelButton,buttonX,footer+2+gap,buttonWidth,buttonHeight,TRUE);
        buttonX-=buttonWidth+gap;
        MoveWindow(nextButton,buttonX,footer+2+gap,buttonWidth,buttonHeight,TRUE);
        if (backButton || pciButton)
            MoveWindow(backButton ? backButton : pciButton,buttonX-buttonWidth-gap,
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
            if (!bar || !drivers ||
                !AppendMenuA(drivers, MF_STRING, MENU_DRIVER_LOAD, "&Load SYS...") ||
                !AppendMenuA(drivers, MF_STRING, MENU_DRIVER_UNLOAD, "&Unload SYS...") ||
                !AppendMenuA(drivers, MF_SEPARATOR, 0, NULL) ||
                !AppendMenuA(drivers, MF_STRING, MENU_HOST_STATUS, "WDM driver &host...") ||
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
        pciButton=CreateWindow("BUTTON","&PCI test",WS_CHILD|WS_VISIBLE|WS_TABSTOP,
                     108,r.bottom-32,78,23,w,(HMENU)BTN_PCI,app,NULL);
#endif
#ifndef WK_INFO
#ifndef WK_REMOVE
        {
            int i;
            targetBox=CreateWindow("COMBOBOX","",WS_CHILD|WS_TABSTOP|WS_VSCROLL|CBS_DROPDOWNLIST,
                                   98,89,210,112,w,(HMENU)BOX_TARGET,app,NULL);
            if (!targetBox) return -1;
            for (i=0;i<WK_TARGET_COUNT;++i)
                SendMessage(targetBox,CB_ADDSTRING,0,(LPARAM)(LPCSTR)WkTargets[i].label);
            SendMessage(targetBox,CB_SETCURSEL,WK_INDEX_600,0);
#ifdef WK_NDIS
            ndisBox=CreateWindow("BUTTON","NDIS layer (optional)",
                                 WS_CHILD|WS_TABSTOP|BS_AUTOCHECKBOX,
                                 98,89,210,17,w,(HMENU)BOX_NDIS,app,NULL);
            if (!ndisBox) return -1;
#endif
#ifdef _WIN32
            /* Draft label, off by default; after the NDIS box, as the page shows them. */
            approximateBox=CreateWindow("BUTTON","Report WDM 1.20 (approximate)",
                WS_CHILD|WS_TABSTOP|BS_AUTOCHECKBOX,
                98,89,210,17,w,(HMENU)BOX_APPROXIMATE,app,NULL);
            if (!approximateBox) return -1;
#endif
#ifdef WK_WPA
            wpaBox=CreateWindow("BUTTON","WPA and WPA2 for Wi-Fi (optional)",
                                WS_CHILD|WS_TABSTOP|BS_AUTOCHECKBOX,
                                98,89,210,17,w,(HMENU)BOX_WPA,app,NULL);
            if (!wpaBox) return -1;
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
#else
            "&Next >",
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
        case BOX_TARGET:
            {
#ifdef _WIN32
                UINT notice=HIWORD(wp);
#else
                UINT notice=HIWORD(lp);
#endif
                /* CBN_DROPDOWN is available on Windows 3.0, which lacks
                 * both CB_GETDROPPEDSTATE and the CBN_CLOSEUP notification. */
                if (notice==CBN_DROPDOWN)
                    selectionAtOpen=(int)SendMessage(targetBox,CB_GETCURSEL,0,0);
                else if (notice==CBN_CLOSEUP || notice==CBN_KILLFOCUS)
                    selectionAtOpen=CB_ERR;
            }
            return 0;
#ifdef WK_WPA
        case BOX_NDIS:
            /* The supplicant is offered only with NDIS: an unticked NDIS
             * unticked the WPA box too. */
            if (SendMessage(ndisBox,BM_GETCHECK,0,0)!=BST_CHECKED)
                SendMessage(wpaBox,BM_SETCHECK,BST_UNCHECKED,0);
            return 0;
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
        case BTN_PCI:
            if (WkPciCheck())
                MessageBox(w,"The QEMU PCI device counted two writes. Start, stop and D3/D0 passed. Pending I/O completed before removal.",
                           "WINWDM PCI test",MB_OK);
            else
                MessageBox(w,"The PCI test did not complete. This test requires QEMU with its pci-testdev device.",
                           "WINWDM PCI test",MB_OK);
            return 0;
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
            if (page<PAGE_TARGET) ++page;
            else if (WkInstall(w,(unsigned)SendMessage(targetBox,CB_GETCURSEL,0,0),ndisChoice(),wpaChoice(),approximateChoice())) { completed=TRUE; BringWindowToTop(w); SetActiveWindow(w); SetFocus(nextButton); }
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
        c.lpszMenuName=NULL; c.lpszClassName=WINDOW_NAME;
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
    height=bodyHeight*22+20;
#endif
    if (height>screenY-GetSystemMetrics(SM_CYCAPTION)-24)
        height=screenY-GetSystemMetrics(SM_CYCAPTION)-24;
    SetRect(&r,0,0,width,height);
#if defined(WK_INFO) && defined(_WIN32)
    AdjustWindowRect(&r,style,WkNtHost());
#else
    AdjustWindowRect(&r,style,FALSE);
#endif
    w=CreateWindow(WINDOW_NAME,WINDOW_NAME,style,
        (GetSystemMetrics(SM_CXSCREEN)-(r.right-r.left))/2,
        (GetSystemMetrics(SM_CYSCREEN)-(r.bottom-r.top))/2,
        r.right-r.left,r.bottom-r.top,NULL,NULL,app,NULL);
    if (!w) return 1;
    ShowWindow(w,show); UpdateWindow(w);
    while (GetMessage(&msg,NULL,0,0)>0) {
        if (handleTargetKey(&msg)) continue;
        if (msg.message==WM_KEYDOWN && msg.wParam==VK_ESCAPE) {
            PostMessage(w,WM_CLOSE,0,0); continue;
        }
        if (msg.message==WM_KEYDOWN && msg.wParam==VK_RETURN) {
            HWND focus=GetFocus();
            PostMessage(w,WM_COMMAND,focus && focus!=targetBox ? GetDlgCtrlID(focus) : BTN_MAIN,0); continue;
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
int PASCAL WinMain(HINSTANCE h,HINSTANCE prev,LPSTR cmd,int show)
{
    int result;
#ifdef WK_REMOVE
    result=WkRemoveLauncher(h,cmd);
    if (result>=0) return result;
#elif defined(WK_INFO) && defined(_WIN32)
    if (cmd && *cmd) return (int)WkVendorCommand(cmd);
#else
    (void)cmd;
#endif
    result=run(h,prev,show);
#ifdef WK_REMOVE
    WkCleanLauncher(h);
#endif
    return result;
}
