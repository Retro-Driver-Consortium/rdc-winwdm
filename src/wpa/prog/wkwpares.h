/* wkwpares.h - the resource numbers of the Wi-Fi client windows below XP
 * (design record 0126, section 3): the dialogs of wkwpa.rc (DIALOGEX, for
 * WKWPA.EXE) and rdcwpa3.rc (DIALOG, for RDCWPA3.EXE), which carry the same
 * numbers, so that the shared code of wkwpadlg.c serves both. Read by wrc
 * and by the C files; defines only.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKWPARES_H
#define WINWDM_WKWPARES_H

/* icons: 1 the program's; 2 to 4 the states' (ICON_TRAY + WKUI_TRAY_) */
#define WKID_ICON_PROGRAM     1
#define WKID_ICON_STATE       2

/* the dialogs */
#define WKID_DLG_MAIN         100
#define WKID_DLG_KEY          101
#define WKID_DLG_HIDDEN       102
#define WKID_DLG_ADVANCED     103
#define WKID_DLG_PROPS        104

/* The main window's controls. 200 to 221 are the numbers of today's window's
 * controls in wkwpa.c (its C_ list), so that the code it shares with the
 * new-shell window (the state, failure, notice and renew lines, the adapter
 * choice, the Wireless Zero Configuration button, Refresh) finds them in the
 * new window too; wkwpa.c checks that the numbers agree. */
#define WKID_ADAPTER          200
#define WKID_STATE            201
#define WKID_FAILURE          202
#define WKID_INFO             203
#define WKID_REFRESH          206
#define WKID_REASON           207
#define WKID_CONNECT          211
#define WKID_FOOTER           219
#define WKID_ADAPTER_TEXT     220
#define WKID_WZC              221
#define WKID_ADAPTER_LABEL    230
#define WKID_CHOOSE           231
#define WKID_PLACE            232   /* where the list goes */
#define WKID_LIST             233   /* the list, made at WM_INITDIALOG */
#define WKID_HIDDEN           234
#define WKID_ADVANCED         235
#define WKID_HEAD             236   /* 236 to 239: the owner-drawn list's column names */

/* the other dialogs' controls */
#define WKID_NEEDS            300
#define WKID_KEY1             301
#define WKID_KEY2             302
#define WKID_ERROR            303
#define WKID_NAME             304
#define WKID_SECURITY         305
#define WKID_PREF             306
#define WKID_UP               307
#define WKID_DOWN             308
#define WKID_REMOVE           309
#define WKID_PROPERTIES       310
#define WKID_PNAME            311
#define WKID_PSEC             312
#define WKID_AUTO             313
#define WKID_KEY1_LABEL       314
#define WKID_KEY2_LABEL       315

#endif
