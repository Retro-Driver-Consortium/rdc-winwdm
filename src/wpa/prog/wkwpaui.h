/* wkwpaui.h - what WKWPASVC.EXE and WKWPA.EXE share that needs no window
 * and no system call: the checks of a key, the text commands the window
 * sends to the supplicant (record 0036, sections 3.6 to 3.8) and the parsing
 * of the replies, the wording of the window (wording approval in
 * roadmap question 566), the allow-list of commands the service forwards,
 * and the ring of events the service keeps for the window.
 *
 * Plain C, no windows.h, so that the programs and the build host's test
 * (qa/wpaprog_test.c) take the same source. It calls only functions of
 * src/rt (strlen, strcpy, strcat, strchr, strrchr, strstr, strcmp, stricmp,
 * strncmp, strnicmp, atoi, memcpy, memmove, memset, memcmp, strtoul, sprintf,
 * malloc, free) and WkWpaPmk of wkwpa.h. The parsers allocate line scratch
 * and return empty results if it is unavailable.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKWPAUI_H
#define WINWDM_WKWPAUI_H

#include "wkwpa.h"

/* The service's named pipe, message mode: one request message (a command),
 * one reply message (its reply, at most WKUI_REPLY_MAX bytes, NUL-ended by
 * the reader), then the service disconnects. */
#define WKUI_PIPE_NAME        "\\\\.\\pipe\\WKWPA"
/* FILE_APPEND_DATA also allows creating a server instance. */
#define WKUI_PIPE_CLIENT_ACCESS (FILE_GENERIC_READ | FILE_WRITE_DATA | FILE_WRITE_ATTRIBUTES)
#define WKUI_SERVICE_NAME     "WKWPASVC"
#define WKUI_SERVICE_DISPLAY  "WINWDM WPA supplicant"
#define WKUI_COMMAND_MAX      1024UL   /* a request, with its NUL */
#define WKUI_REPLY_MAX        16384UL  /* a reply, with its NUL */
#define WKUI_STARTING_REPLY   "STARTING"
#define WKUI_PIPE_IDLE_MS     5000UL   /* how long the service waits for a request once a client has connected */

/* Sizes the parsers fill. */
#define WKUI_SSID_MAX         32
#define WKUI_SCAN_MAX         64
#define WKUI_SAVED_MAX        32
#define WKUI_CMD_MAX          256      /* one command built here, with its NUL */
#define WKUI_TEXT_MAX         160

/* The security of a network, as the window names it. */
#define WKUI_SEC_OPEN         0
#define WKUI_SEC_WEP          1
#define WKUI_SEC_WPA          2   /* WPA-Personal (PSK, TKIP or CCMP) */
#define WKUI_SEC_WPA2         3   /* WPA2-Personal (PSK, CCMP), also a transition-mode network */
#define WKUI_SEC_WPA3_ONLY    4   /* SAE and no PSK: cannot be joined with this adapter */
#define WKUI_SEC_UNSUPPORTED  5   /* WPA or WPA2 with 802.1X (EAP), or a form not known here */

/* Results of polling queued events before a command changes the connection. */
#define WKUI_DRAIN_BUSY       (-2)
#define WKUI_DRAIN_SHUTDOWN   (-1)
#define WKUI_DRAIN_FAILED     0
#define WKUI_DRAIN_DONE       1

/* A failed poll is best effort. An active drain or shutdown cancels the command. */
int WkUiDrainAllowsCommand(int result);

/* A WkHostCommand result on 95, 98 and ME: 1 when the window should say the
 * supplicant could not be started (it is not running: WKWPA_ERR_STATE, or
 * WkHostStart's result hostResult failed); 0 for WKWPA_OK and for a command
 * that only failed (BUSY behind a slow join, SHORT, FAILED). */
int WkUiHostLost(int result, int hostResult);

/* ---- keys ---------------------------------------------------------------- */

#define WKUI_KEY_PASSPHRASE   1   /* 8 to 63 characters of 20h to 7Eh */
#define WKUI_KEY_HEX64        2   /* 64 hexadecimal digits: the PMK itself */
#define WKUI_KEY_BAD          0

/* Which form a WPA or WPA2 key is, or WKUI_KEY_BAD. Exactly 64 characters that
 * are all hexadecimal digits are WKUI_KEY_HEX64 (a 64-character passphrase of
 * hexadecimal digits cannot be told from a PMK and is taken as one, as
 * wpa_supplicant does); otherwise a passphrase of 8 to 63 characters of 20h to
 * 7Eh. Anything else (a shorter or longer string, a control or non-ASCII
 * byte, NULL) is BAD. */
int WkUiKeyKind(const char *key);

/* The PMK of a WPA or WPA2 key as 64 lower-case hexadecimal digits and a NUL
 * (hex64 has 65 bytes), the form SET_NETWORK's psk takes: a HEX64 key is copied
 * in lower case with no computation; a passphrase is given to WkWpaPmk exactly
 * once (the PMK is computed when the user types the passphrase and never
 * again). Returns WKWPA_OK, WKWPA_ERR_BAD_KEY when WkUiKeyKind is BAD or the
 * SSID is over 32 bytes or WkWpaPmk says so. hex64 is zeroed on failure. */
int WkUiPskHex(const char *key, const unsigned char *ssid, unsigned long ssidLength, char hex64[65]);

/* A WEP key: 5 or 13 characters of 20h to 7Eh (ASCII), or 10 or 26 hexadecimal
 * digits. Returns the key's length in bytes (5 or 13) or 0 when it is neither;
 * when bytes is not NULL (13 bytes) it receives the key's bytes. */
int WkUiWepKey(const char *key, unsigned char *bytes);

/* ---- text helpers --------------------------------------------------------- */

/* bytes as lower-case hexadecimal digits and a NUL; out must hold 2*length+1.
 * Returns the digits written. */
unsigned long WkUiHexEncode(const unsigned char *bytes, unsigned long length, char *out);

/* The SSID of wpa_supplicant's printf_encode form (a scan result's last
 * column, a LIST_NETWORKS line's second): the escapes \\ \" \e \n \r \t and
 * \xNN are decoded, every other byte is itself. Returns the length in bytes
 * (at most 32; 0 for an empty or longer one, which the window never lists),
 * and writes them into out (32 bytes). */
unsigned long WkUiDecodeSsid(const char *text, unsigned char out[WKUI_SSID_MAX]);

/* Writes the SSID for display: printable bytes (20h to 7Eh) as themselves,
 * every other as '?'; cap includes the NUL. */
void WkUiSsidText(const unsigned char *ssid, unsigned long length, char *out, unsigned long cap);

/* Zeroes a buffer that held a key in a way the compiler may not drop. */
void WkUiWipe(void *data, unsigned long length);

/* ---- the commands the window sends ----------------------------------------- */

/* What the window knows of a network it is about to add. */
typedef struct WkUiNetwork {
    unsigned char ssid[WKUI_SSID_MAX];
    unsigned long ssidLength;      /* 1 to 32 */
    int           security;        /* WKUI_SEC_OPEN, _WEP, _WPA, _WPA2 */
    char          psk[65];         /* WPA and WPA2: WkUiPskHex's result */
    char          wepKey[27];      /* WEP: as typed (WkUiWepKey says it is right) */
    int           hidden;          /* the network does not announce its name: scan_ssid 1 */
    int           automatic;       /* "Connect automatically": disabled 0, else 1 */
} WkUiNetwork;

/* The SET_NETWORK commands that make network number id (the number ADD_NETWORK
 * answered), in the order to send them, each a NUL-ended string of at most
 * WKUI_CMD_MAX bytes written into cmds[i]; the caller wipes them after use
 * (they hold a key). The SSID is given in hexadecimal. WPA and WPA2: ssid,
 * key_mgmt WPA-PSK, proto "WPA RSN" for a WPA2 network and "WPA" for WPA, psk
 * (64 digits), then the common ones; WEP: key_mgmt NONE, wep_key0 (the key in
 * hexadecimal, 10 or 26 digits), wep_tx_keyidx 0; open: key_mgmt NONE. The
 * common ones: scan_ssid 1 when hidden, disabled 0 or 1. Returns the count (at
 * most max), or 0 when n is not right (length 0 or over 32, an unknown
 * security, a WEP key WkUiWepKey refuses, a PSK that is not 64 hexadecimal
 * digits) or max is too small. */
int WkUiBuildNetwork(const WkUiNetwork *n, unsigned long id, char cmds[][WKUI_CMD_MAX], int max);

/* True for a command the service forwards to the supplicant, or serves itself:
 * the first word, case-sensitive, is one of PING STATUS SCAN SCAN_RESULTS
 * LIST_NETWORKS ADD_NETWORK SET_NETWORK SELECT_NETWORK ENABLE_NETWORK
 * DISABLE_NETWORK REMOVE_NETWORK SAVE_CONFIG DISCONNECT RECONNECT REASSOCIATE
 * WKWPA_ADAPTERS WKWPA_SELECT WKWPA_INFO EVENTS; the word is followed by NUL or a space;
 * or exactly GET_NETWORK <id> priority, key_mgmt or wep_key0, the id 1 to 10
 * decimal digits, single spaces, nothing after (record 0126, section 5.3);
 * the command is under WKUI_COMMAND_MAX bytes, holds no control byte but a
 * tab, and no byte of 80h or above. TERMINATE, SET, LOG_LEVEL, any other
 * GET_NETWORK (psk among them) and every other are refused. */
int WkUiCommandAllowed(const char *command);

/* ---- the replies ------------------------------------------------------------ */

typedef struct WkUiScanItem {
    unsigned char ssid[WKUI_SSID_MAX];
    unsigned long ssidLength;
    int           security;        /* WKUI_SEC_ */
    int           signal;          /* dBm as given; 0 when not a number */
    char          flags[96];       /* the flags column, cut at 95 bytes */
} WkUiScanItem;

/* The security of a scan result's flags column: "[WPA2-PSK-CCMP][ESS]" and the
 * like. WPA2- or RSN- with PSK in the same bracket: WPA2 (a "PSK+SAE"
 * transition-mode network is WPA2); WPA2- or RSN- with SAE and no PSK:
 * WPA3_ONLY; WPA- with PSK: WPA (WPA2 when a WPA2 bracket is also there);
 * either with EAP or another key management and no PSK: UNSUPPORTED; WEP: WEP;
 * none of these: OPEN. */
int WkUiScanSecurity(const char *flags);

/* SCAN_RESULTS: a header line, then lines of tab-separated bssid, frequency,
 * signal, flags and SSID. Lines with an empty SSID or a short line are
 * skipped; several lines of one SSID and security make one item, the one with
 * the strongest signal. Items in the order of first appearance. Returns the
 * count (at most max). */
int WkUiParseScan(const char *reply, WkUiScanItem *items, int max);

typedef struct WkUiSaved {
    unsigned long id;              /* the network number */
    unsigned char ssid[WKUI_SSID_MAX];
    unsigned long ssidLength;
    int           current;         /* "[CURRENT]" */
    int           disabled;        /* "[DISABLED]" */
} WkUiSaved;

/* LIST_NETWORKS: a header line, then lines of tab-separated network id, SSID,
 * bssid and flags. Returns the count (at most max), in the order given (the
 * order in which the supplicant tries them). */
int WkUiParseSaved(const char *reply, WkUiSaved *items, int max);

/* A complete LIST_NETWORKS reply has no enabled profile. A failed,
 * malformed or potentially truncated reply returns 0. */
int WkUiNoEnabledSaved(const char *reply);

#define WKUI_STATE_UNKNOWN       0   /* no reply, or a state not known here */
#define WKUI_STATE_NOT_CONNECTED 1   /* DISCONNECTED, INACTIVE, INTERFACE_DISABLED */
#define WKUI_STATE_SCANNING      2
#define WKUI_STATE_CONNECTING    3   /* AUTHENTICATING, ASSOCIATING, ASSOCIATED, 4WAY_HANDSHAKE, GROUP_HANDSHAKE */
#define WKUI_STATE_CONNECTED     4   /* COMPLETED */

/* The window's icon in the notification area, by state (WKWPA.EXE's
 * resources ICON_TRAY + n, src/wpa/prog/wkwpa.rc). */
#define WKUI_TRAY_OFF            0   /* not connected, no adapter, the supplicant not reached */
#define WKUI_TRAY_BUSY           1   /* looking for networks or connecting */
#define WKUI_TRAY_ON             2   /* connected */
#define WKUI_TRAY_COUNT          3

/* The icon of a WKUI_STATE_: CONNECTED is ON; SCANNING and CONNECTING are
 * BUSY; NOT_CONNECTED, UNKNOWN and any other value are OFF. */
int WkUiTrayIcon(int state);

typedef struct WkUiStatus {
    int           state;           /* WKUI_STATE_ */
    unsigned char ssid[WKUI_SSID_MAX];
    unsigned long ssidLength;      /* 0 when not given */
    int           security;        /* from key_mgmt: WPA2-PSK, WPA2-PSK+SAE: WPA2; WPA-PSK: WPA; NONE: OPEN
                                      (WEP is not told from open by STATUS: the window keeps what it joined) */
    char          cipher[16];      /* pairwise_cipher as given, "" when not */
    int           securityGiven;   /* key_mgmt was given (not before ASSOCIATED: security is then OPEN, unknown) */
} WkUiStatus;

/* STATUS: lines of key=value. A reply that is not lines of key=value ("FAIL",
 * empty) gives state UNKNOWN. */
void WkUiParseStatus(const char *reply, WkUiStatus *status);

/* ---- wording -------------------------------------------------------- */

const char *WkUiSecurityName(int security);
/* "WPA2-Personal", "WPA-Personal", "WEP", "Open", "WPA3 (cannot be joined with this adapter)",
 * "Not supported". */

/* The state line: "Not connected." / "Looking for networks." / "Connecting to <ssid>." /
 * "Connected to <ssid> (<security>, <cipher>)." -- without the cipher part
 * when it is empty; "Connecting." when STATUS names no network. The name is
 * STATUS's only. Written into out (cap bytes, cut at cap-1). */
void WkUiStateText(const WkUiStatus *status, char *out, unsigned long cap);

/* The system the program runs on, for the wording that differs. */
#define WKUI_FAMILY_NT        0
#define WKUI_FAMILY_2000      1
#define WKUI_FAMILY_95        2
#define WKUI_FAMILY_98ME      3

/* The notice for WkWpaInfo's bits, the first that applies in this order, else
 * "": NO_DOOR (on 98, ME and 2000 the protocol door is not installed and
 * bound, and the text says where to add it: the network settings, from the
 * kit's NDIS folder; on 95 and NT 3.1 to 4.0 the NDIS layer is not running),
 * DENIED (the program lacks the privilege the door asks), NO_ADAPTER ("No
 * wireless adapter that this program can use was found."), NO_RANDOM ("This
 * Windows lacks the system's random number service, so WPA and WPA2 networks
 * cannot be joined. Open and WEP networks still can."). Cut at cap-1. */
void WkUiInfoText(unsigned long info, int family, char *out, unsigned long cap);
/* WZC (the XP family, record 0036, section 3.11) comes after DENIED and
 * before NO_ADAPTER: "Windows manages this adapter: clear "Use
 * Windows to configure my wireless network settings" on its Wireless
 * Networks tab, or stop Wireless Zero Configuration." */

/* ---- stopping Wireless Zero Configuration, on the user's choice --------------- */

/* The service control manager as the window's button uses it (record 0036,
 * section 3.11, question 852). OpenManager and OpenService answer NULL on
 * failure; Disable sets the service's start type to Disabled and Stop sends
 * it the stop control, each nonzero on success, Stop with the system's error
 * in *error on failure; Query answers nonzero with its current state;
 * Sleep waits; Close takes each handle the opens gave. */
typedef struct WkUiScmOps {
    void *(*OpenManager)(void *ctx);
    void *(*OpenService)(void *ctx, void *manager, const char *name);
    int (*Disable)(void *ctx, void *service);
    int (*Stop)(void *ctx, void *service, unsigned long *error);
    int (*Query)(void *ctx, void *service, unsigned long *state);
    void (*Sleep)(void *ctx, unsigned long ms);
    void (*Close)(void *ctx, void *handle);
} WkUiScmOps;

#define WKUI_WZC_SERVICE      "WZCSVC"
#define WKUI_WZC_STOP_MS      10000UL  /* the longest the stop is waited for */
#define WKUI_WZC_POLL_MS      250UL
#define WKUI_WZC_STOPPED      1        /* WkUiStopWzc: set to Disabled and stopped */
#define WKUI_WZC_DISABLED     2        /* set to Disabled, but not seen stopped */
#define WKUI_WZC_FAILED       0        /* nothing changed */

/* Sets WZCSVC to Disabled, then stops it and waits up to WKUI_WZC_STOP_MS
 * for SERVICE_STOPPED (1); ERROR_SERVICE_NOT_ACTIVE (1062) from the stop is
 * a service already stopped. A failure at any step ends it there: nothing
 * is stopped that could not first be disabled. Every handle is closed.
 * WKUI_WZC_STOPPED; WKUI_WZC_DISABLED when the start type was changed but
 * the stop failed or was not seen within the wait, so that the window says
 * the service stays Disabled; WKUI_WZC_FAILED when nothing was changed. */
int WkUiStopWzc(const WkUiScmOps *ops, void *ctx);

/* The start with Windows of Windows 95, 98 and ME: the RunServices value
 * that Setup writes (installer/wpasetup.nsi) and the uninstaller removes,
 * starting WKWPA.EXE /background. There the window is the supplicant's only
 * holder (wkwpahost.h), so the value also makes the automatic join at the
 * start; the NT family's service joins without it and has no such value. */
#define WKUI_RUN_KEY          "Software\\Microsoft\\Windows\\CurrentVersion\\RunServices"
#define WKUI_RUN_NAME         "WINWDM WPA"
#define WKUI_RUN_ON           1
#define WKUI_RUN_OFF          0
#define WKUI_RUN_UNKNOWN      (-1)
#define WKUI_RUN_MAX          300      /* the value's data: a path of MAX_PATH, quoted, and the switch */

/* The value's data for the program's full path, as Setup writes it:
 * "<program>" /background. Returns 0, out empty, when program is empty,
 * holds a quote or does not fit. */
int WkUiRunValue(const char *program, char *out, unsigned long cap);

/* The value's calls: Read answers WKUI_RUN_ON when the value is there (any
 * data), WKUI_RUN_OFF when it is not, WKUI_RUN_UNKNOWN when it cannot be
 * read; Write and Delete answer nonzero on success. */
typedef struct WkUiRunOps {
    int (*Read)(void *ctx);
    int (*Write)(void *ctx, const char *data);
    int (*Delete)(void *ctx);
} WkUiRunOps;

/* Turns the start with Windows on (writes the value for program) or off
 * (deletes it), then reads it back. Returns the state read back, which is
 * the one asked for on success; WKUI_RUN_UNKNOWN when it cannot be read. A
 * value already as asked is not written again. */
int WkUiSetRun(const WkUiRunOps *ops, void *ctx, const char *program, int on);

/* The window's wording for the button: its label, the question it asks
 * first, and the result of WkUiStopWzc. */
const char *WkUiWzcText(int which);
#define WKUI_WZC_LABEL        0
#define WKUI_WZC_QUESTION     1
#define WKUI_WZC_DONE         2
#define WKUI_WZC_NOT_DONE     3
#define WKUI_WZC_HALF_DONE    4

/* The last failure, plainly, from one event line of the supplicant (wpa_msg's
 * text): CTRL-EVENT-SSID-TEMP-DISABLED with reason=WRONG_KEY, and
 * CTRL-EVENT-DISCONNECTED with reason=15: "The key may be wrong."; the other
 * reasons of CTRL-EVENT-SSID-TEMP-DISABLED, and CTRL-EVENT-ASSOC-REJECT and
 * CTRL-EVENT-AUTH-REJECT: "The network did not accept the connection.";
 * CTRL-EVENT-NETWORK-NOT-FOUND: "The network was not found.";
 * WKWPA-RENEW-ADVISE (the host's own line when it could not ask for a new
 * address): the renew advice of family ("Run ipconfig /renew to get an address." on the NT family,
 * "Run WINIPCFG and renew to get an address." on 95, 98 and ME). Returns 1 and writes the text,
 * or 0 and writes "" for any other line. */
int WkUiFailureText(const char *event, int family, char *out, unsigned long cap);

/* Whether an event is CTRL-EVENT-NETWORK-NOT-FOUND. */
int WkUiNetworkNotFound(const char *event);

/* Whether an event line makes the window's failure text stale and clears
 * it: CTRL-EVENT-CONNECTED, a join that succeeded after the failure. The
 * ring's order keeps a failure that follows it in the same batch. */
int WkUiFailureCleared(const char *event);

/* ---- the ring of events the service keeps for the window ------------------------ */

/* The last WKUI_RING_COUNT event lines, each cut to WKUI_RING_LINE-1 bytes,
 * numbered from 1 in the order they came. No locking: the caller holds its
 * own lock around each call. */
#define WKUI_RING_COUNT       32
#define WKUI_RING_LINE        160

typedef struct WkUiRing {
    unsigned long last;                                /* the number of the newest line, 0 when none */
    char          line[WKUI_RING_COUNT][WKUI_RING_LINE];
} WkUiRing;

void WkUiRingInit(WkUiRing *ring);
void WkUiRingPush(WkUiRing *ring, const char *text);

/* The reply of "EVENTS <n>": the first line "SEQ <last>", then each line
 * numbered above n that the ring still holds, oldest first, each followed by LF
 * ("<number> <text>"). A line the ring has dropped is not given; the reply is
 * cut at a whole line to fit cap. Returns the reply's length without the NUL
 * (cap at least 16). */
unsigned long WkUiRingReply(const WkUiRing *ring, unsigned long after, char *out, unsigned long cap);

/* The n of the command text "EVENTS <n>" (0 when it has none or it is not a
 * decimal number), and 1 in *isEvents when the command is EVENTS at all. */
unsigned long WkUiEventsArg(const char *command, int *isEvents);

#endif
