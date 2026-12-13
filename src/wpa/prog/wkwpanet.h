/* wkwpanet.h - the window-free model the Wi-Fi client windows below XP
 * share (design record 0126, section 4): the rows of the network list, the
 * signal in bars, the key prompt's check, the preferred networks' order and
 * the commands that apply it, Connect's commands, and the balloons. The
 * new-shell WKWPA.EXE and the Program Manager client RDCWPA3.EXE draw what
 * it gives; qa/wpanet_test.c tests it on the build host.
 *
 * Plain C, no windows.h, as wkwpaui.h; it calls only src/rt's string and
 * formatting functions and wkwpaui.c. The wording is a draft for the maintainers (roadmap question 566).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKWPANET_H
#define WINWDM_WKWPANET_H

#include "wkwpaui.h"

/* ---- signal --------------------------------------------------------------- */

#define WKNET_BARS_MAX        5

/* Bars from a scan result's signal: below 0 it is dBm (-55 or more 5, -62 4,
 * -69 3, -76 2, -83 1, else 0); above 0 a quality on 0 to 100 (one bar per
 * 20, rounded up, at most 5); 0 is 0 bars. */
int WkNetBars(int signal);

/* "Strong" (5, 4), "Good" (3), "Fair" (2), "Weak" (1), "Very weak" (0 and
 * anything else). */
const char *WkNetSignalName(int bars);

/* ---- the rows of the list --------------------------------------------------- */

#define WKNET_STATE_NONE       0
#define WKNET_STATE_CONNECTING 1
#define WKNET_STATE_CONNECTED  2

#define WKNET_ROWS_MAX        (WKUI_SCAN_MAX + 1)

typedef struct WkNetRow {
    unsigned char ssid[WKUI_SSID_MAX];
    unsigned long ssidLength;
    int           security;        /* WKUI_SEC_ */
    int           bars;            /* 0 to WKNET_BARS_MAX */
    int           locked;          /* any security but open */
    int           saved;           /* a saved network has this SSID */
    unsigned long savedId;         /* the first saved id with this SSID */
    int           state;           /* WKNET_STATE_ */
} WkNetRow;

/* The rows of the list from SCAN_RESULTS, LIST_NETWORKS and STATUS (record
 * 0126, section 4.2): one per scan item; saved when a saved network has its
 * SSID. CONNECTED and CONNECTING (including SCANNING) use the best match
 * by SSID and security, falling back to the SSID for unsupported security.
 * When connecting with no status SSID, use last (lastLength 0 for none).
 * An SSID STATUS gives with no security (before ASSOCIATED) marks a row
 * only when one scan item has that SSID.
 * A connected network with no matching scan row is added with its status
 * security and 0 bars. Ordered: connected or connecting first, then
 * saved, then more bars, then by SSID bytes, stable. status may be NULL.
 * Returns the count (at most max). */
int WkNetRows(const WkUiScanItem *scan, int scanCount, const WkUiSaved *saved, int savedCount,
              const WkUiStatus *status, const unsigned char *last, unsigned long lastLength,
              WkNetRow *rows, int max);

/* The row with this SSID and security, or -1. */
int WkNetFind(const WkNetRow *rows, int count, const unsigned char *ssid, unsigned long length, int security);

/* The Status column: "Connected", "Connecting", "Saved" or "". */
const char *WkNetRowStatus(const WkNetRow *row);

/* ---- the key prompt ------------------------------------------------------- */

#define WKNET_KEY_OK          0
#define WKNET_KEY_EMPTY       1    /* the first box is empty */
#define WKNET_KEY_MISMATCH    2    /* the two boxes differ */
#define WKNET_KEY_BAD_PSK     3    /* not 8 to 63 characters or 64 hexadecimal digits */
#define WKNET_KEY_BAD_WEP     4    /* not 5 or 13 characters or 10 or 26 hexadecimal digits */
#define WKNET_KEY_BAD_SECURITY 5   /* open, or a security that cannot be joined */

/* The check of the two boxes, in that precedence. */
int WkNetKeyCheck(int security, const char *key, const char *confirm);

/* The error line of a WKNET_KEY_ result; "" for OK. */
const char *WkNetKeyError(int result);

/* ---- the preferred networks ------------------------------------------------- */

#define WKNET_PSEC_OTHER      0
#define WKNET_PSEC_OPEN       1
#define WKNET_PSEC_WEP        2
#define WKNET_PSEC_PSK        3    /* WPA-Personal or WPA2-Personal */

typedef struct WkNetPreferred {
    unsigned long id;
    unsigned char ssid[WKUI_SSID_MAX];
    unsigned long ssidLength;
    long          priority;        /* as read; 0 when not read */
    int           automaticBefore; /* as read: not [DISABLED] */
    int           automatic;       /* as edited */
    int           removed;         /* as edited */
    int           security;        /* WKNET_PSEC_ */
    int           keyCount;        /* the key change's commands, 0 to 2 */
    char          key[2][WKUI_CMD_MAX];
} WkNetPreferred;

/* What a LIST_NETWORKS reply is. LIST: it starts with the supplicant's header
 * "network id / ssid / bssid / flags", its networks follow. NONE: no adapter
 * is served (served 0) and the reply is empty or FAIL (an optional CR and LF
 * after either), which is what the supplicant answers with no interface: no
 * saved network can be read or changed, an empty list. REFUSED: anything
 * else, a served adapter's FAIL among them, or no reply (NULL). */
#define WKNET_SAVED_REFUSED 0
#define WKNET_SAVED_LIST    1
#define WKNET_SAVED_NONE    2
int WkNetSavedReply(const char *reply, int served);

/* A signed 32-bit GET_NETWORK priority (an optional '-', 1 to 10 digits,
 * an optional CR and LF); 0 and *ok 0 for anything else. */
long WkNetParsePriority(const char *reply, int *ok);

/* The security of a saved network from its GET_NETWORK key_mgmt and
 * wep_key0 replies (either may be NULL for no reply): key_mgmt naming
 * WPA-PSK is PSK; NONE with wep_key0 "*" is WEP; NONE with any other wep_key0
 * reply (FAIL, none) is OPEN; anything else OTHER. */
int WkNetPreferredSecurity(const char *keyMgmt, const char *wepKey0);

/* Fills list from saved (LIST_NETWORKS's items): id, SSID, automatic from
 * [DISABLED], priority 0, OTHER; the caller then reads the priorities and the
 * security. Returns the count (at most max). */
int WkNetPreferredFrom(const WkUiSaved *saved, int savedCount, WkNetPreferred *list, int max);

/* Orders list by priority, highest first, then by id, stable. */
void WkNetSortPreferred(WkNetPreferred *list, int count);

/* The commands that turn the list as read (sorted by WkNetSortPreferred)
 * into list as edited, its array order the new order (record 0126, section
 * 4.4): REMOVE_NETWORK for each removed; when the order of the others
 * differs from their order by priority as read, SET_NETWORK <id> priority
 * <n>, n = remaining - position, for each whose priority differs from n; SET_NETWORK
 * <id> disabled 0 or 1 for each whose automatic changed; each key change's
 * commands; SAVE_CONFIG last when any came before. Returns the count, or -1
 * when max is too small. */
int WkNetApplyCommands(const WkNetPreferred *list, int count, char cmds[][WKUI_CMD_MAX], int max);

/* The commands of Connect for the saved network chosenId (record 0126,
 * section 4.5), list as read and sorted: the chosen network moved first (the
 * priorities of WkNetApplyCommands, sent only when the chosen is not already
 * alone at the highest priority, and only those that differ), then
 * SELECT_NETWORK <chosenId>, then SET_NETWORK <id> disabled 0 for each other
 * network that was automatic, then SAVE_CONFIG. Returns the count, or -1
 * when chosenId is not in list or max is too small. */
int WkNetConnectCommands(const WkNetPreferred *list, int count, unsigned long chosenId,
                         char cmds[][WKUI_CMD_MAX], int max);

/* The key change of Properties for network id: WPA-PSK, psk64 (64 hexadecimal
 * digits) as SET_NETWORK <id> psk; WEP, wepKey (WkUiWepKey's forms) as
 * SET_NETWORK <id> wep_key0 <hex> and wep_tx_keyidx 0. Writes into key and
 * keyCount of item; returns 1, or 0 when the key or security is not right. */
int WkNetKeyCommands(WkNetPreferred *item, const char *psk64, const char *wepKey);

/* The row text of Advanced's list: "<ssid>\t<automatic|manual>". */
void WkNetPreferredText(const WkNetPreferred *item, char *out, unsigned long cap);

/* The security text of Properties. */
const char *WkNetPreferredSecurityName(int security);

/* ---- balloons --------------------------------------------------------------- */

/* A balloon for a change of state: entering CONNECTED, "Connected to <ssid>."
 * of status; leaving CONNECTED for NOT_CONNECTED or UNKNOWN, "Disconnected
 * from <previous ssid>.". Returns 1 and writes the text, else 0 and "". */
int WkNetNotice(int previousState, const unsigned char *previousSsid, unsigned long previousLength,
                const WkUiStatus *status, char *out, unsigned long cap);

/* ---- wording --------------------------------------------------------------- */

/* The window's words (record 0126, section 7), by WKNET_W_. */
const char *WkNetText(int which);
enum {
    WKNET_W_CHOOSE, WKNET_W_COL_NAME, WKNET_W_COL_SECURITY, WKNET_W_COL_SIGNAL, WKNET_W_COL_STATUS,
    WKNET_W_CONNECT, WKNET_W_DISCONNECT, WKNET_W_KEY_TITLE, WKNET_W_KEY_NEEDS, WKNET_W_KEY_TYPE,
    WKNET_W_HIDDEN_TITLE, WKNET_W_ADV_TITLE, WKNET_W_ADV_SAVE_FAILED, WKNET_W_PROPS_TITLE,
    WKNET_W_AUTOMATIC, WKNET_W_MANUAL, WKNET_W_NT3_ONLY, WKNET_W_BALLOON_TITLE,
    WKNET_W_COUNT
};

#endif
