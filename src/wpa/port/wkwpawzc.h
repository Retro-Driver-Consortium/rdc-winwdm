/* wkwpawzc.h - whether Wireless Zero Configuration manages an adapter, the
 * choice of the adapter the supplicant serves, and what becomes of a served
 * one (design record 0036, section 3.11, questions 851 and 853).
 *
 * On Windows XP, XP x64 and Server 2003 the supplicant serves only an
 * adapter that Wireless Zero Configuration does not manage, found out by
 * documented calls alone: the state of the service WZCSVC through the
 * service control manager; while it runs, the interface GUID of the door's
 * own binding of the adapter (the door's BINDING control: the name the
 * system bound the door with), then the Native Wifi API's WlanQueryInterface
 * with wlan_intf_opcode_autoconf_enabled for that interface, the
 * per-interface form of "Use Windows to configure my wireless network
 * settings". No address is matched: the interface is the binding's.
 * Whatever is not established counts as managed.
 *
 * Plain C over tables of calls, with no call of the system, so that the
 * build host's test (qa/wpawzc_test.c) models each call, and wkwpawzc32.c
 * binds the tables to the system's functions, found at run time.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKWPAWZC_H
#define WINWDM_WKWPAWZC_H

#include "../../include/wknwpaif.h"

/* The service WZCSVC */
#define WKWZC_SVC_ABSENT      0   /* not installed (or a system without services) */
#define WKWZC_SVC_STOPPED     1
#define WKWZC_SVC_RUNNING     2   /* SERVICE_RUNNING */
#define WKWZC_SVC_UNKNOWN     3   /* the service control manager could not say */
#define WKWZC_SVC_PENDING     4   /* starting, stopping, pausing, paused, continuing */

/* The setting of one interface */
#define WKWZC_CONF_OFF        0   /* Wireless Zero Configuration leaves it alone */
#define WKWZC_CONF_ON         1
#define WKWZC_CONF_NOT_LISTED 2   /* the API answered, the interface is not among its own */
#define WKWZC_CONF_FAILED     3   /* no API, or one of its calls failed */

/* The verdict on one adapter */
#define WKWZC_FREE            0
#define WKWZC_MANAGED         1
#define WKWZC_UNKNOWN         2   /* refused as managed */

/* The values of the system the decision reads (winerror.h, winsvc.h). */
#define WKWZC_ERROR_SERVICE_DOES_NOT_EXIST 1060UL
#define WKWZC_SERVICE_STOPPED              1UL
#define WKWZC_SERVICE_RUNNING              4UL
#define WKWZC_SERVICE_NAME                 "WZCSVC"

/* "{XXXXXXXX-XXXX-XXXX-XXXX-XXXXXXXXXXXX}" and its NUL */
#define WKWZC_GUID_TEXT       39

/* The service control manager. OpenManager and OpenService answer NULL on
 * failure, OpenService with the system's error in *error; Query answers
 * nonzero with the service's current state in *state. Close takes each
 * handle the two opens gave. */
typedef struct WKWZC_SCM {
    void *(*OpenManager)(void *ctx);
    void *(*OpenService)(void *ctx, void *manager, const char *name, unsigned long *error);
    int (*Query)(void *ctx, void *service, unsigned long *state);
    void (*Close)(void *ctx, void *handle);
} WKWZC_SCM;

/* One interface of WlanEnumInterfaces' list: its GUID in memory order. */
typedef struct WKWZC_WLAN_IFACE {
    unsigned char Guid[16];
} WKWZC_WLAN_IFACE;

/* The Native Wifi API (wlanapi.h). Open answers NULL on failure. Enum
 * answers nonzero with *count interfaces in *list, the API's own memory, and
 * *memory the block to give Free; Query answers nonzero with the setting in
 * *enabled and *memory the block to give Free. Close takes Open's handle. */
typedef struct WKWZC_WLAN {
    void *(*Open)(void *ctx);
    int (*Enum)(void *ctx, void *handle, const WKWZC_WLAN_IFACE **list, unsigned long *count, void **memory);
    int (*Query)(void *ctx, void *handle, const unsigned char guid[16], int *enabled, void **memory);
    void (*Free)(void *ctx, void *memory);
    void (*Close)(void *ctx, void *handle);
} WKWZC_WLAN;

/* What the decision asks: the service's state, the interface GUID of the
 * door's binding of adapter a (1 and its text, else 0), and the setting of
 * the interface of that GUID text. */
typedef struct WKWZC_OPS {
    int (*Service)(void *ctx);
    int (*Name)(void *ctx, const WKN_WPA_ADAPTER *a, char guid[WKWZC_GUID_TEXT]);
    int (*AutoConf)(void *ctx, const char *guid);
} WKWZC_OPS;

/* The most interfaces read of the API's list. */
#define WKWZC_MAX_ITEMS       64UL

/* The GUID in memory order as its text, upper case. */
void WkWzcGuidText(const unsigned char guid[16], char text[WKWZC_GUID_TEXT]);

/* Two GUID texts the same, case aside; 0 for a text that is not one. */
int WkWzcGuidSame(const char *a, const char *b);

/* The state of WZCSVC through scm, every handle closed: ABSENT for a
 * service not installed, STOPPED, RUNNING for SERVICE_RUNNING alone, PENDING
 * for any other state, UNKNOWN when it cannot be read. */
int WkWzcServiceState(const WKWZC_SCM *scm, void *ctx);

/* The setting of the interface of guid text through wlan, every block
 * freed and the handle closed. */
int WkWzcAutoConf(const WKWZC_WLAN *wlan, void *ctx, const char *guid);

/* The verdict on adapter a: FREE when the service is absent or stopped, or
 * is running with the setting off for the interface of the door's binding of
 * a; MANAGED with the setting on; UNKNOWN for anything else (a pending or
 * unreadable service, no binding name, the interface not listed, a call
 * failing). Never FREE from an interface found any other way. */
int WkWzcState(const WKWZC_OPS *ops, void *ctx, const WKN_WPA_ADAPTER *a);

/* The adapter to serve, of the count in list: the one whose permanent
 * address saved names, when saved is not NULL and the list holds it, else
 * the wireless one with the lowest number. With ops not NULL an adapter
 * whose verdict is not FREE is not taken: a saved one refused leaves none
 * served, rather than another taken in its place. The index taken, or -1;
 * *refused 1 when an adapter was passed over for its verdict, else 0. */
int WkWzcChoose(const WKN_WPA_ADAPTER *list, unsigned count, const unsigned char *saved,
                const WKWZC_OPS *ops, void *ctx, int *refused);

/* Whether a served adapter is kept, from its verdict now and whether the
 * door has told its withdrawal: a withdrawn adapter is kept, its session
 * dormant, nothing of it reaching the radio; a live one only while FREE.
 * An adapter coming back is asked with withdrawn 0 before it is used. */
int WkWzcKeep(int verdict, int withdrawn);

/* Whether the system GetVersion answered with is of the XP family (NT 5.1
 * and 5.2), the only systems whose sessions are made held ones (HOLDING,
 * RESUME): Windows 95, 98, ME, NT 3.1 to 4.0 and 2000 keep the return path
 * of 2000's door, whose earlier builds have neither control. */
int WkWzcHolds(unsigned long version);

/* The served session a queued release belongs to (record 0036, section
 * 3.11): a release queued for one session must never end another that has
 * replaced it meanwhile (WKWPA_SELECT, a removal and a new choice). The
 * ticket of the session served now; its end (moving on to the next ticket,
 * never 0); whether a queued ticket is still the session served now. */
/* A held session's adapter come back (record 0036, section 3.11): Holding
 * reads the binding the door gave the session back to (WKN_WPA_ results;
 * on WKN_WPA_OK its generation in *generation and the glue takes its number
 * and address); Gate asks ownership of that binding; Resume admits its
 * writes by that generation. WkWzcReturn answers RESUMED (all three passed),
 * DORMANT (withdrawn again before Holding or Resume) or RELEASE (anything
 * else: no binding readable, the gate refusing, the resume refused). Gate
 * and Resume are never asked unless the step before passed. */
#define WKWZC_RETURN_DORMANT  0
#define WKWZC_RETURN_RESUMED  1
#define WKWZC_RETURN_RELEASE  2
typedef struct WKWZC_RETURN_OPS {
    unsigned long (*Holding)(void *ctx, unsigned long *generation);
    int (*Gate)(void *ctx);
    unsigned long (*Resume)(void *ctx, unsigned long generation);
} WKWZC_RETURN_OPS;
int WkWzcReturn(const WKWZC_RETURN_OPS *ops, void *ctx);

typedef struct WKWZC_TICKETS {
    unsigned long Current;
} WKWZC_TICKETS;
unsigned long WkWzcTicket(const WKWZC_TICKETS *t);
void WkWzcSessionEnded(WKWZC_TICKETS *t);
int WkWzcTicketDue(const WKWZC_TICKETS *t, unsigned long ticket);

#endif
