/* wkwpadlg.h - what the two Wi-Fi client windows below XP share (design
 * record 0126, sections 3 and 4): the main window's list and its commands
 * (Connect, Disconnect, Add a hidden network, Advanced), the key prompt,
 * the hidden-network dialog, the preferred networks and Properties, and the
 * owner-drawn list of the Program Manager client. Plain USER and GDI calls
 * NT 3.1 and Windows 95 have; every decision is wkwpanet.c's. Each program
 * gives its transport (WkDlgIo) and, for a ListView, its list calls.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKWPADLG_H
#define WINWDM_WKWPADLG_H

#include "wkwpanet.h"
#include "wkwpares.h"

/* The program's transport: send is 1 when the supplicant answered, its
 * reply then in reply (NUL-ended); ok is 1 when that answer is OK. */
typedef struct WkDlgIo {
    int (*send)(const char *command);
    int (*ok)(const char *command);
    char *reply;
    /* Optional window hooks. drainEvents returns a WKUI_DRAIN_* result. */
    int (*drainEvents)(void);
    void (*failure)(const char *text);
} WkDlgIo;

typedef struct WkMain WkMain;
struct WkMain {
    const WkDlgIo *io;
    HINSTANCE      instance;
    HWND           window;          /* the main dialog */
    HWND           list;            /* WKID_LIST */
    int            adapterOk;       /* the program's: an adapter is served */
    int            adapterUnsupported;
    int            highContrast;
    int            column[4];       /* the owner-drawn list: each column's left, in pixels */
    int            itemHeight;
    WkUiScanItem   scan[WKUI_SCAN_MAX];
    int            scanCount;
    WkUiSaved      saved[WKUI_SAVED_MAX];
    int            savedCount;
    WkUiStatus     status;
    WkNetRow       rows[WKNET_ROWS_MAX];
    int            rowCount;
    unsigned char  last[WKUI_SSID_MAX];   /* the network last asked to join */
    unsigned long  lastLength;
    int            lastWep;
    int            lastUncertain;          /* last no longer marks the row being joined: it was joined, a later
                                              join failed, or the adapter changed */
    /* A ListView's calls (wkwpanew.c); NULL for the owner-drawn list. fill
     * shows rows, the row keep selected (-1 none); selected answers the
     * selected row, -1 for none. */
    void         (*fill)(WkMain *m, int keep);
    int          (*selected)(WkMain *m);
};

/* Makes the owner-drawn list with its column names in the WKID_PLACE
 * rectangle of m->window, in its place in the tab order; 1 when made. */
int WkMainOwnerList(WkMain *m);

/* WM_MEASUREITEM and WM_DRAWITEM of the owner-drawn list. */
void WkMainMeasure(WkMain *m, MEASUREITEMSTRUCT *item);
void WkMainDraw(WkMain *m, const DRAWITEMSTRUCT *item);

/* A STATUS just read (state, SSID): WEP told from open by what was last
 * joined (status->security is changed so), kept, and the rows redrawn
 * where they changed. */
void WkMainStatus(WkMain *m, WkUiStatus *status);

/* Reads LIST_NETWORKS and SCAN_RESULTS and redraws the rows where they
 * changed, the selection kept by SSID and security. */
void WkMainRead(WkMain *m);

/* The Connect button's text and state and the reason line, for the row
 * selected. */
void WkMainSelection(WkMain *m);

/* The commands of the main window. Each ends with the program's refresh,
 * which reads STATUS (WkMainStatus) and then the lists (WkMainRead). */
void WkMainConnect(WkMain *m, void (*refresh)(void));
void WkMainHidden(WkMain *m, void (*refresh)(void));
void WkMainAdvanced(WkMain *m, void (*refresh)(void));

#endif
