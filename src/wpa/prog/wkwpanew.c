/* wkwpanew.c - the new-shell window of WKWPA.EXE (design record 0126,
 * section 3.1), for Windows 95, 98, ME, NT 4.0 and 2000: a modeless dialog
 * of the class WkWpaWindow whose list is the common controls' ListView with
 * the network pictures in an image list, or, where COMCTL32.DLL cannot give
 * it, the owner-drawn list of the Program Manager client. COMCTL32.DLL is
 * loaded and its calls found at run time, so that nothing is imported that
 * a system lacks. The wording is a draft for the maintainers (roadmap question 566).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include <commctrl.h>
#include "wkrt.h"
#include "wkwpanew.h"
#include "wkwpadraw.h"

#ifndef LVM_SETEXTENDEDLISTVIEWSTYLE
#define LVM_SETEXTENDEDLISTVIEWSTYLE (LVM_FIRST + 54)
#endif
#ifndef LVS_EX_FULLROWSELECT
#define LVS_EX_FULLROWSELECT 0x00000020
#endif
#ifndef WS_EX_CLIENTEDGE
#define WS_EX_CLIENTEDGE 0x00000200L
#endif

#define MASK RGB(255, 0, 255)   /* not a colour of the pictures */

typedef void (WINAPI *InitControls)(void);
typedef HIMAGELIST (WINAPI *ImageCreate)(int, int, UINT, int, int);
typedef int (WINAPI *ImageAddMasked)(HIMAGELIST, HBITMAP, COLORREF);
typedef BOOL (WINAPI *ImageDestroy)(HIMAGELIST);

static WkMain Main;
static HMODULE Controls;
static ImageCreate imageCreate;
static ImageAddMasked imageAddMasked;
static ImageDestroy imageDestroy;
static HIMAGELIST Images;
static int PreviousState;
static unsigned char PreviousSsid[WKUI_SSID_MAX];
static unsigned long PreviousLength;

/* ---- the ListView ---------------------------------------------------------------- */

static void viewFill(WkMain *m, int keep)
{
    LV_ITEMA item;
    char name[WKUI_SSID_MAX + 1];
    int i;
    SendMessageA(m->list, WM_SETREDRAW, FALSE, 0);
    SendMessageA(m->list, LVM_DELETEALLITEMS, 0, 0);
    for (i = 0; i < m->rowCount; i++) {
        WkUiSsidText(m->rows[i].ssid, m->rows[i].ssidLength, name, sizeof(name));
        memset(&item, 0, sizeof(item));
        item.mask = LVIF_TEXT | LVIF_IMAGE;
        item.iItem = i;
        item.pszText = name;
        item.iImage = WKDRAW_IMAGE(m->rows[i].bars, m->rows[i].locked);
        if ((int)SendMessageA(m->list, LVM_INSERTITEMA, 0, (LPARAM)&item) != i) continue;
        item.mask = LVIF_TEXT;
        item.iSubItem = 1;
        item.pszText = (char *)WkUiSecurityName(m->rows[i].security);
        SendMessageA(m->list, LVM_SETITEMTEXTA, i, (LPARAM)&item);
        item.iSubItem = 2;
        item.pszText = (char *)WkNetSignalName(m->rows[i].bars);
        SendMessageA(m->list, LVM_SETITEMTEXTA, i, (LPARAM)&item);
        item.iSubItem = 3;
        item.pszText = (char *)WkNetRowStatus(&m->rows[i]);
        SendMessageA(m->list, LVM_SETITEMTEXTA, i, (LPARAM)&item);
    }
    if (keep >= 0) {
        memset(&item, 0, sizeof(item));
        item.stateMask = item.state = LVIS_SELECTED | LVIS_FOCUSED;
        SendMessageA(m->list, LVM_SETITEMSTATE, keep, (LPARAM)&item);
        SendMessageA(m->list, LVM_ENSUREVISIBLE, keep, FALSE);
    }
    SendMessageA(m->list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(m->list, NULL, TRUE);
}

static int viewSelected(WkMain *m)
{
    return (int)SendMessageA(m->list, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED);
}

/* The 12 pictures in system colours (record 0126, section 6.1), again at
 * each change of the system's colours. */
static void viewImages(void)
{
    HIMAGELIST images, old;
    HBITMAP strip;
    HDC dc;
    Main.highContrast = WkDrawHighContrast();
    images = imageCreate(WKDRAW_CELL, WKDRAW_CELL, ILC_MASK, WKDRAW_IMAGES, 0);
    if (!images) return;
    dc = GetDC(Main.window);
    strip = dc ? WkDrawStrip(dc, MASK, Main.highContrast) : NULL;
    if (dc) ReleaseDC(Main.window, dc);
    if (!strip || imageAddMasked(images, strip, MASK) < 0) {
        if (strip) DeleteObject(strip);
        imageDestroy(images);
        return;
    }
    DeleteObject(strip);
    old = Images;
    Images = images;
    SendMessageA(Main.list, LVM_SETIMAGELIST, LVSIL_SMALL, (LPARAM)images);
    if (old) imageDestroy(old);
}

static int viewMake(void)
{
    static const int width[4] = { 0, 82, 40, 46 };   /* dialog units; the name takes the rest */
    InitControls init;
    LV_COLUMNA column;
    HWND placeholder;
    RECT place, r;
    POINT corner;
    int i, rest;
    Controls = LoadLibraryA("COMCTL32.DLL");
    if (!Controls) return 0;
    init = (InitControls)GetProcAddress(Controls, "InitCommonControls");
    imageCreate = (ImageCreate)GetProcAddress(Controls, "ImageList_Create");
    imageAddMasked = (ImageAddMasked)GetProcAddress(Controls, "ImageList_AddMasked");
    imageDestroy = (ImageDestroy)GetProcAddress(Controls, "ImageList_Destroy");
    if (!init || !imageCreate || !imageAddMasked || !imageDestroy) return 0;
    init();
    placeholder = GetDlgItem(Main.window, WKID_PLACE);
    if (!placeholder) return 0;
    GetWindowRect(placeholder, &place);
    corner.x = place.left; corner.y = place.top;
    ScreenToClient(Main.window, &corner);
    Main.list = CreateWindowExA(WS_EX_CLIENTEDGE, "SysListView32", "",
                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL |
                                LVS_SHOWSELALWAYS | LVS_SHAREIMAGELISTS | LVS_NOSORTHEADER,
                                corner.x, corner.y, place.right - place.left, place.bottom - place.top,
                                Main.window, (HMENU)WKID_LIST, Main.instance, NULL);
    if (!Main.list) return 0;
    SendMessageA(Main.list, WM_SETFONT, SendMessageA(Main.window, WM_GETFONT, 0, 0), FALSE);
    /* comctl32 4.70 and later; older ones ignore it */
    SendMessageA(Main.list, LVM_SETEXTENDEDLISTVIEWSTYLE, LVS_EX_FULLROWSELECT, LVS_EX_FULLROWSELECT);
    rest = place.right - place.left - GetSystemMetrics(SM_CXVSCROLL) - 4;
    for (i = 3; i >= 0; i--) {
        memset(&column, 0, sizeof(column));
        column.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
        r.left = width[i]; r.right = width[i]; r.top = 0; r.bottom = 0;
        MapDialogRect(Main.window, &r);
        column.cx = i ? r.left : rest;
        if (i) rest -= r.left;
        column.pszText = (char *)WkNetText(WKNET_W_COL_NAME + i);
        column.iSubItem = i;
        SendMessageA(Main.list, LVM_INSERTCOLUMNA, 0, (LPARAM)&column);
    }
    SetWindowPos(Main.list, placeholder, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    ShowWindow(placeholder, SW_HIDE);
    viewImages();
    Main.fill = viewFill;
    Main.selected = viewSelected;
    return 1;
}

/* ---- the window ------------------------------------------------------------------- */

static BOOL CALLBACK dialogProc(HWND dialog, UINT message, WPARAM wp, LPARAM lp)
{
    NMHDR *notice;
    switch (message) {
    case WM_INITDIALOG:
        Main.window = dialog;
        SetDlgItemTextA(dialog, WKID_WZC, WkUiWzcText(WKUI_WZC_LABEL));
        SetDlgItemTextA(dialog, WKID_CHOOSE, WkNetText(WKNET_W_CHOOSE));
        if (!viewMake()) {
            /* no ListView: COMCTL32.DLL is let go and the owner-drawn list made */
            if (Main.list) DestroyWindow(Main.list);
            WkNewEnd();
            Main.list = NULL;
            Main.fill = NULL;
            Main.selected = NULL;
            Main.highContrast = WkDrawHighContrast();
            WkMainOwnerList(&Main);
        }
        WkMainSelection(&Main);
        /* The adapter choice shows only for several adapters (wkwpa.c's
         * ReadAdapters); the focus starts on the list. */
        ShowWindow(GetDlgItem(dialog, WKID_ADAPTER), SW_HIDE);
        if (Main.list) SetFocus(Main.list);
        return Main.list ? FALSE : TRUE;
    case WM_NOTIFY:
        notice = (NMHDR *)lp;
        if (wp != WKID_LIST || !Main.fill) return FALSE;
        if (notice->code == LVN_ITEMCHANGED) WkMainSelection(&Main);
        else if (notice->code == NM_DBLCLK)
            PostMessageA(dialog, WM_COMMAND, MAKEWPARAM(WKID_CONNECT, BN_CLICKED), 0);
        return FALSE;
    case WM_MEASUREITEM:
        WkMainMeasure(&Main, (MEASUREITEMSTRUCT *)lp);
        return TRUE;
    case WM_DRAWITEM:
        WkMainDraw(&Main, (const DRAWITEMSTRUCT *)lp);
        return TRUE;
    case WM_SYSCOLORCHANGE:
        if (Main.fill) {
            SendMessageA(Main.list, WM_SYSCOLORCHANGE, 0, 0);
            viewImages();
        } else {
            Main.highContrast = WkDrawHighContrast();
            InvalidateRect(Main.list, NULL, TRUE);
        }
        return FALSE;
    }
    return FALSE;
}

HWND WkNewCreate(HINSTANCE instance, const WkDlgIo *io)
{
    memset(&Main, 0, sizeof(Main));
    Main.io = io;
    Main.instance = instance;
    return CreateDialogParamA(instance, MAKEINTRESOURCEA(WKID_DLG_MAIN), NULL, (DLGPROC)dialogProc, 0);
}

void WkNewAdapter(int ok, int unsupported)
{
    Main.adapterOk = ok;
    Main.adapterUnsupported = unsupported;
}

void WkNewStatus(WkUiStatus *status, int hidden)
{
    char text[WKUI_TEXT_MAX];
    WkMainStatus(&Main, status);
    if (WkNetNotice(PreviousState, PreviousSsid, PreviousLength, status, text, sizeof(text)) && hidden)
        WkAppBalloon(text);
    PreviousState = status->state;
    /* the name of the network left is the one last named */
    if (status->ssidLength && status->ssidLength <= WKUI_SSID_MAX) {
        memcpy(PreviousSsid, status->ssid, status->ssidLength);
        PreviousLength = status->ssidLength;
    }
}

void WkNewLastStale(void)
{
    Main.lastUncertain = 1;
}

void WkNewNotice(const char *text, int hidden)
{
    if (hidden && *text) WkAppBalloon(text);
}

int WkNewRead(void)
{
    if (Main.window) WkMainRead(&Main);
    return Main.scanCount;
}

void WkNewSelection(void)
{
    if (Main.window) WkMainSelection(&Main);
}

int WkNewCommand(int id, int notice)
{
    switch (id) {
    case WKID_CONNECT:
        if (notice == BN_CLICKED) WkMainConnect(&Main, WkAppRefresh);
        return 1;
    case WKID_HIDDEN:
        if (notice == BN_CLICKED) WkMainHidden(&Main, WkAppRefresh);
        return 1;
    case WKID_ADVANCED:
        if (notice == BN_CLICKED) WkMainAdvanced(&Main, WkAppRefresh);
        return 1;
    case WKID_LIST:
        if (notice == LBN_SELCHANGE) WkMainSelection(&Main);
        else if (notice == LBN_DBLCLK) WkMainConnect(&Main, WkAppRefresh);
        return 1;
    case IDCANCEL:
        /* Escape closes, as the close box does: to the notification area */
        PostMessageA(Main.window, WM_CLOSE, 0, 0);
        return 1;
    }
    return 0;
}

void WkNewEnd(void)
{
    if (Images && imageDestroy) imageDestroy(Images);
    Images = NULL;
    if (Controls) FreeLibrary(Controls);
    Controls = NULL;
}
