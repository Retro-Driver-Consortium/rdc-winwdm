/* wkwpa.h - the supplicant library that WKWPASVC.EXE and WKWPA.EXE link
 * (design record 0036, sections 3.6, 3.8 and 3.10): wpa_supplicant 2.12's
 * PSK build over the door of wknwpaif.h, run on a thread of its own, and
 * reached by the programs through the functions below alone.
 *
 * One supplicant per process, started once: wpa_supplicant's event loop is
 * the process's (eloop_win.c keeps it in static storage), so the library
 * keeps no handle and every function names the one supplicant. WkWpaStart
 * runs wpa_supplicant_init, wpa_supplicant_add_iface and wpa_supplicant_run
 * on the supplicant's thread; a program never calls wpa_supplicant's own
 * functions, which are not safe from a second thread.
 *
 * One adapter served at a time: the supplicant serves one 802.11 adapter of
 * the door, so that one configuration holds the saved networks and no second
 * interface's copy of them can be saved over the first's. The adapter served
 * is the one whose permanent address the value "adapter" under the prefix's
 * key names (written by the command WKWPA_SELECT, below), else the 802.11
 * adapter with the lowest number in the door's list; on the NT family an
 * adapter that Wireless Zero Configuration manages, or may manage, is never
 * taken, a saved one included (wkwpawzc.h). Its interface is named
 * WKWPA_IFNAME. A withdrawn adapter stays served, its session waiting for
 * its return (section 3.3).
 *
 * Commands: wpa_supplicant's control interface's text (STATUS, SCAN,
 * SCAN_RESULTS, ADD_NETWORK, SET_NETWORK, SAVE_CONFIG and the rest, section
 * 3.6), given to the served interface, and two of this library:
 *   WKWPA_ADAPTERS   one line per adapter of the door's list:
 *                    "<number> <permanent> <wireless> <served> <description>",
 *                    the address as 12 hexadecimal digits, wireless
 *                    "yes", "no" or "unknown", served "served" or "-";
 *                    "NONE" when the door lists none, "FAIL" when no door opened
 *   WKWPA_SELECT <permanent address, 12 hexadecimal digits>
 *                    saves the choice as the value "adapter" and serves that
 *                    adapter from then on (the interface taken down and added
 *                    again); "OK" or "FAIL"
 * Every reply line, these included, ends with a newline, as the control
 * interface's own replies do ("OK\n", "FAIL\n").
 * WkWpaCommand carries a command to the supplicant's thread and its reply
 * back: the service serves it on its named pipe, the window of Windows 95,
 * 98 and ME calls it directly (section 3.6). The library opens no pipe.
 *
 * Plain C types only, so that the programs, the library and the build host's
 * test (qa/wpaport_test.c) all take it.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKWPA_H
#define WINWDM_WKWPA_H

/* Where the networks are kept (section 3.8): config_winreg.c's form under
 * HKEY_LOCAL_MACHINE, its prefix built in as WPA_KEY_PREFIX, the
 * configuration under the prefix's "configs" key, each network a numbered key
 * under "configs\<name>\networks" (names drafts). WkWpaStart creates
 * "configs\<name>" and its "networks" key where they are missing, with the
 * value update_config 1 so that SAVE_CONFIG writes; it changes no security
 * descriptor, which the installer gives the prefix's key on the NT family. */
#define WKWPA_KEY_PREFIX      "SOFTWARE\\WINWDM\\Supplicant"
#define WKWPA_CONFIG          "default"
#define WKWPA_IFNAME          "WKNWPA"

/* The calling convention of every function below: the C one (__cdecl),
 * so that the library and the programs agree whichever compiler builds each
 * (Open Watcom's own default passes arguments in registers). */
#ifdef __WATCOMC__
#define WKWPA_CALL __cdecl
#else
#define WKWPA_CALL
#endif

/* Optional service diagnostics, set before starting any worker. */
typedef void (WKWPA_CALL *WkWpaTraceSink)(const char *message, const char *detail,
    unsigned long a, unsigned long b, unsigned long c);
void WKWPA_CALL WkWpaSetTrace(WkWpaTraceSink sink);
void WKWPA_CALL WkWpaTrace(const char *message, const char *detail,
    unsigned long a, unsigned long b, unsigned long c);

/* Results */
#define WKWPA_OK              0
#define WKWPA_ERR_STATE       1   /* WkWpaStart a second time; a command before it, or once WkWpaStop has begun */
#define WKWPA_ERR_INIT        2   /* wpa_supplicant_init failed, or the thread did not start */
#define WKWPA_ERR_RESOURCES   3
#define WKWPA_ERR_SHORT       4   /* WkWpaCommand: the reply was cut to the buffer; *length says its size */
#define WKWPA_ERR_BUSY        5   /* WkWpaCommand: no answer within WKWPA_COMMAND_MS */
#define WKWPA_ERR_FAILED      6   /* WkWpaCommand: the command was not run (out of memory in the supplicant) */
#define WKWPA_ERR_BAD_KEY     7   /* WkWpaPmk: not 8 to 63 characters of 20h to 7Eh, or an SSID over 32 bytes */

/* The longest WkWpaCommand waits for the supplicant's thread. */
#define WKWPA_COMMAND_MS      10000UL

/* WkWpaInfo: what the window tells the user (sections 3.7, 3.10 and 3.13),
 * as last found; each bit stays until what it says changes. */
#define WKWPA_INFO_RUNNING    0x00000001UL  /* the supplicant's thread runs its loop */
#define WKWPA_INFO_NO_DOOR    0x00000002UL  /* no door opened: on 98, ME and 2000 the protocol is not installed and bound */
#define WKWPA_INFO_DENIED     0x00000004UL  /* the door refused the caller: it lacks SeTcbPrivilege (NT family) */
#define WKWPA_INFO_NO_ADAPTER 0x00000008UL  /* no adapter served: the door lists no 802.11 one; looked for again
                                               every WKWPA_RELIST_MS */
#define WKWPA_INFO_NO_RANDOM  0x00000010UL  /* the selected random source failed:
                                               no WPA or WPA2 network is joined, open and WEP ones still are */
#define WKWPA_INFO_WZC        0x00000020UL  /* the XP family: an adapter was refused because Wireless Zero
                                               Configuration manages it, or whether it does could not be read
                                               (record 0036, section 3.11); set with NO_ADAPTER */

/* How often the door's list is read again while no adapter is served, and,
 * while one is, whether Wireless Zero Configuration has taken it since. */
#define WKWPA_RELIST_MS       10000UL

/* Starts the supplicant on a thread of its own and returns once its
 * initialisation has ended: WKWPA_OK with the thread running its loop
 * (serving an adapter, or looking for one), or an error with nothing left
 * running. Once per process: a second call, even after WkWpaStop, answers
 * WKWPA_ERR_STATE. configName: the configuration under the prefix's "configs"
 * key, WKWPA_CONFIG when NULL. logPath: a file for wpa_supplicant's debug log
 * at its debug level, NULL for none. Binary dumps are suppressed and
 * wpa_debug_show_keys stays 0. Both strings are copied. */
int WKWPA_CALL WkWpaStart(const char *configName, const char *logPath);

/* Runs one command (above) on the supplicant's thread and copies its reply,
 * NUL-ended, into reply (capacity bytes, at least 1); *length, when length
 * is not NULL, is the reply's whole length without the NUL. From any thread
 * but the supplicant's own and a monitor. Commands run one at a time, in the
 * order they come. The command is copied before the call waits, and no
 * argument is touched once the call has returned, whatever it answers.
 * WKWPA_ERR_BUSY: the command may still run, its reply then dropped.
 * WKWPA_ERR_STATE: not started, or WkWpaStop has begun (a command waiting
 * then is answered so). */
int WKWPA_CALL WkWpaCommand(const char *command, char *reply, unsigned long capacity, unsigned long *length);

/* A monitor: each message wpa_supplicant gives its control interface's
 * monitors (wpa_msg's: "CTRL-EVENT-CONNECTED" and the rest, unprefixed), with
 * ifname the interface it is of (WKWPA_IFNAME) or NULL for one of the whole
 * supplicant, and level wpa_debug.h's number, called on the supplicant's
 * thread. The text is the library's, valid only during the call. A monitor
 * must return at once: it copies what it keeps and posts it (PostMessage, a
 * queue of its own), never sends a window message or writes a pipe that may
 * block, and never calls WkWpaCommand, WkWpaStop or WkWpaSetMonitor.
 * WkWpaSetMonitor replaces the monitor (NULL removes it) and returns only
 * once no call of the one before is in progress, so that its context may be
 * freed then; from any thread but the supplicant's own, before or after
 * WkWpaStart. */
typedef void (WKWPA_CALL *WkWpaMonitor)(void *context, const char *ifname, int level, const char *text);
void WKWPA_CALL WkWpaSetMonitor(WkWpaMonitor monitor, void *context);

/* WKWPA_INFO_ bits. From any thread. */
unsigned long WKWPA_CALL WkWpaInfo(void);

/* Ends the supplicant: new commands are refused and those waiting answered
 * WKWPA_ERR_STATE; its loop ends; the interface is taken down (the
 * association left, the miniport's keys removed, the door's session closed);
 * the thread is waited for. From any thread but the supplicant's own and a
 * monitor; calls at once are taken one at a time, and a call when it is not
 * running returns at once. */
void WKWPA_CALL WkWpaStop(void);

/* The PMK of a passphrase (section 3.8): PBKDF2 with HMAC-SHA1, 4096
 * rounds, salted with the SSID, 32 bytes (pbkdf2_sha1). The passphrase is 8
 * to 63 characters of 20h to 7Eh; the SSID up to 32 bytes. Runs on the
 * caller's thread; the library need not be started. WKWPA_OK,
 * WKWPA_ERR_BAD_KEY, or WKWPA_ERR_FAILED should the hash itself fail. */
int WKWPA_CALL WkWpaPmk(const char *passphrase, const unsigned char *ssid, unsigned long ssidLength,
             unsigned char pmk[32]);

#endif
