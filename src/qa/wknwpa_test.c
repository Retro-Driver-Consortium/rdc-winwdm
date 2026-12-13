/* Host test of the pure part of the supplicant's door (src/ndis/wknwpa.c,
 * design record 0036, section 3.3): the OIDs passed, each only in its
 * direction, and those refused; the 802.11 answer of an adapter; the EAPOL
 * checks of a received and a sent frame; the session's send fence, a set held
 * behind an earlier send until each terminal status, the sends after it not
 * holding it, a failed send spoiling the epoch's sets but not its queries or
 * frames; a new epoch failing what is held, its first request waiting for the
 * old epoch's given requests, the old epoch's late completions counting for
 * nothing; the order of held requests; the admission over a withdrawal, a
 * reset, a failed reset and a return; the latched state given first, a reset
 * begun and ended between two waits still told; the queue of 32 and its
 * overflow with frames, with statuses alone, and a frame arriving at a queue
 * of statuses alone; a status's buffer truncated; an ended session.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include "../ndis/wknwpa.h"
#include "../ndis/ndispure.h"

static int failures, checks;
#define CHECK(cond) do { ++checks; if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

static WKN_WPA_SESSION session;
static WKN_WPA_EVENT ev;
static unsigned char data[WKN_WPA_MAX_FRAME];
static const unsigned char me[6] = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x55 };

static void oids(void)
{
    /* Each of section 3.5's rows, its directions and not the other. */
    CHECK(WkWpaOidAllowed(0x0D01011AUL, 1) && !WkWpaOidAllowed(0x0D01011AUL, 0));   /* BSSID_LIST_SCAN S */
    CHECK(WkWpaOidAllowed(0x0D010217UL, 0) && !WkWpaOidAllowed(0x0D010217UL, 1));   /* BSSID_LIST Q */
    CHECK(WkWpaOidAllowed(0x0D010108UL, 0) && WkWpaOidAllowed(0x0D010108UL, 1));    /* INFRASTRUCTURE_MODE */
    CHECK(WkWpaOidAllowed(0x0D010118UL, 0) && WkWpaOidAllowed(0x0D010118UL, 1));    /* AUTHENTICATION_MODE */
    CHECK(WkWpaOidAllowed(0x0D01011BUL, 0) && WkWpaOidAllowed(0x0D01011BUL, 1));    /* ENCRYPTION_STATUS */
    CHECK(WkWpaOidAllowed(0x0D010119UL, 1) && !WkWpaOidAllowed(0x0D010119UL, 0));   /* PRIVACY_FILTER S */
    CHECK(WkWpaOidAllowed(0x0D010102UL, 0) && WkWpaOidAllowed(0x0D010102UL, 1));    /* SSID */
    CHECK(WkWpaOidAllowed(0x0D010101UL, 0) && WkWpaOidAllowed(0x0D010101UL, 1));    /* BSSID */
    CHECK(WkWpaOidAllowed(0x0D01011FUL, 0) && !WkWpaOidAllowed(0x0D01011FUL, 1));   /* ASSOCIATION_INFORMATION Q */
    CHECK(WkWpaOidAllowed(0x0D01011DUL, 1) && !WkWpaOidAllowed(0x0D01011DUL, 0));   /* ADD_KEY S: no key read back */
    CHECK(WkWpaOidAllowed(0x0D01011EUL, 1) && !WkWpaOidAllowed(0x0D01011EUL, 0));   /* REMOVE_KEY S */
    CHECK(WkWpaOidAllowed(0x0D010113UL, 1) && !WkWpaOidAllowed(0x0D010113UL, 0));   /* ADD_WEP S */
    CHECK(WkWpaOidAllowed(0x0D010114UL, 1) && !WkWpaOidAllowed(0x0D010114UL, 0));   /* REMOVE_WEP S */
    CHECK(WkWpaOidAllowed(0x0D010115UL, 1) && !WkWpaOidAllowed(0x0D010115UL, 0));   /* DISASSOCIATE S */
    CHECK(WkWpaOidAllowed(0x0D010122UL, 0) && !WkWpaOidAllowed(0x0D010122UL, 1));   /* CAPABILITY Q */
    CHECK(WkWpaOidAllowed(0x0D010123UL, 0) && WkWpaOidAllowed(0x0D010123UL, 1));    /* PMKID */
    CHECK(WkWpaOidAllowed(0x01010102UL, 0) && !WkWpaOidAllowed(0x01010102UL, 1));   /* 802_3_CURRENT_ADDRESS Q */
    CHECK(WkWpaOidAllowed(0x0001010DUL, 0) && !WkWpaOidAllowed(0x0001010DUL, 1));   /* GEN_VENDOR_DESCRIPTION Q */
    CHECK(WkWpaOidAllowed(0x00010114UL, 0) && !WkWpaOidAllowed(0x00010114UL, 1));   /* GEN_MEDIA_CONNECT_STATUS Q */
    CHECK(WkWpaOidAllowed(0x0D010206UL, 0) && !WkWpaOidAllowed(0x0D010206UL, 1));   /* RSSI Q */
    /* Refused (question 390): the multicast list, the test OID, the addressing
     * settings the translator owns, a Native 802.11 OID, and others. */
    CHECK(!WkWpaOidAllowed(0x01010103UL, 0) && !WkWpaOidAllowed(0x01010103UL, 1));  /* 802_3_MULTICAST_LIST */
    CHECK(!WkWpaOidAllowed(0x0D010120UL, 0) && !WkWpaOidAllowed(0x0D010120UL, 1));  /* 802_11_TEST */
    CHECK(!WkWpaOidAllowed(0x0001010EUL, 1));                                        /* GEN_CURRENT_PACKET_FILTER */
    CHECK(!WkWpaOidAllowed(0x0001010FUL, 1));                                        /* GEN_CURRENT_LOOKAHEAD */
    CHECK(!WkWpaOidAllowed(0x01010101UL, 0));                                        /* 802_3_PERMANENT_ADDRESS */
    CHECK(!WkWpaOidAllowed(0x0D010300UL, 0) && !WkWpaOidAllowed(0x0D010300UL, 1));  /* OID_DOT11_ */
    CHECK(!WkWpaOidAllowed(0x0D01011CUL, 1));                                        /* RELOAD_DEFAULTS */
    CHECK(!WkWpaOidAllowed(0, 0) && !WkWpaOidAllowed(0xFFFFFFFFUL, 1));
}

static void wireless(void)
{
    CHECK(WkWpaWireless(WKN_OID_802_11_BSSID, WKN_SUCCESS, 6) == WKN_WPA_YES);
    CHECK(WkWpaWireless(WKN_OID_802_11_BSSID, WKN_SUCCESS, 4) == WKN_WPA_UNKNOWN);
    CHECK(WkWpaWireless(WKN_OID_802_11_SSID, WKN_SUCCESS, 36) == WKN_WPA_YES);
    CHECK(WkWpaWireless(WKN_OID_802_11_SSID, WKN_SUCCESS, 6) == WKN_WPA_UNKNOWN);
    CHECK(WkWpaWireless(WKN_OID_802_11_BSSID, WKN_NOT_SUPPORTED, 0) == WKN_WPA_NO);
    CHECK(WkWpaWireless(WKN_OID_802_11_SSID, WKN_INVALID_OID, 0) == WKN_WPA_NO);
    CHECK(WkWpaWireless(WKN_OID_802_11_BSSID, WKN_RESOURCES, 0) == WKN_WPA_UNKNOWN);
    CHECK(WkWpaWireless(WKN_OID_802_11_BSSID, WKN_RESET_IN_PROGRESS, 0) == WKN_WPA_UNKNOWN);
    CHECK(WkWpaWireless(WKN_OID_802_11_BSSID, WKN_ADAPTER_REMOVED, 0) == WKN_WPA_UNKNOWN);
}

static unsigned long makeFrame(unsigned char *f, unsigned long length, unsigned type, const unsigned char *source, unsigned char tag)
{
    memset(f, tag, length);
    memset(f, 0xFF, 6);
    if (length >= 12)
        memcpy(f + 6, source, 6);
    if (length >= 14) {
        f[12] = (unsigned char)(type >> 8);
        f[13] = (unsigned char)type;
    }
    return length;
}

static void frames(void)
{
    unsigned char f[1600];
    unsigned char other[6] = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x56 };
    CHECK(WkWpaIsEapol(f, makeFrame(f, 60, 0x888E, me, 1)));
    CHECK(!WkWpaIsEapol(f, makeFrame(f, 60, 0x0800, me, 1)));
    CHECK(!WkWpaIsEapol(f, makeFrame(f, 13, 0x888E, me, 1)));
    CHECK(!WkWpaIsEapol(f, makeFrame(f, 60, 0x8E88, me, 1)));
    CHECK(WkWpaCheckSend(f, makeFrame(f, 99, 0x888E, me, 1), me) == WKN_WPA_OK);
    CHECK(WkWpaCheckSend(f, makeFrame(f, 14, 0x888E, me, 1), me) == WKN_WPA_OK);
    CHECK(WkWpaCheckSend(f, makeFrame(f, 1514, 0x888E, me, 1), me) == WKN_WPA_OK);
    CHECK(WkWpaCheckSend(f, makeFrame(f, 1515, 0x888E, me, 1), me) == WKN_WPA_REFUSED);
    CHECK(WkWpaCheckSend(f, makeFrame(f, 13, 0x888E, me, 1), me) == WKN_WPA_REFUSED);
    CHECK(WkWpaCheckSend(f, makeFrame(f, 99, 0x0800, me, 1), me) == WKN_WPA_REFUSED);
    CHECK(WkWpaCheckSend(f, makeFrame(f, 99, 0x888E, other, 1), me) == WKN_WPA_REFUSED);
}

static void begin(int connected)
{
    memset(&session, 0x5A, sizeof session);
    WkWpaSessionBegin(&session, 77, connected);
}

/* The 4-way handshake's order: message 4 sent, then the pairwise key set. */
static void fence(void)
{
    WKN_WPA_REQ set, query, later;
    unsigned long seq4, seqAfter, result;
    WKN_WPA_REQ *r;
    int ok;

    for (ok = 0; ok < 2; ++ok) {
        begin(1);
        CHECK(session.Epoch == 1);
        CHECK(WkWpaSendPut(&session, 1, &seq4) == WKN_WPA_OK && seq4 == 1);
        CHECK(WkWpaRequestPut(&session, &set, 1, 1) == WKN_WPA_HELD);   /* the key behind message 4 */
        CHECK(!set.Given);
        /* A send after the set does not hold it back. */
        CHECK(WkWpaSendPut(&session, 1, &seqAfter) == WKN_WPA_OK && seqAfter == 2);
        CHECK(WkWpaNextHeld(&session, &result) == 0);
        WkWpaSendSettled(&session, 1, seq4, ok);
        r = WkWpaNextHeld(&session, &result);
        CHECK(r == &set);
        CHECK(result == (ok ? WKN_WPA_OK : WKN_WPA_EARLIER_FAILED));
        CHECK(set.Given == ok);
        CHECK(WkWpaNextHeld(&session, &result) == 0);
        /* A failed epoch still takes queries and frames, not sets. */
        CHECK(WkWpaRequestPut(&session, &query, 1, 0) == WKN_WPA_OK);
        CHECK(WkWpaRequestPut(&session, &later, 1, 1) == (ok ? WKN_WPA_HELD : WKN_WPA_EARLIER_FAILED));   /* behind send 2 */
        CHECK(WkWpaSendPut(&session, 1, &seqAfter) == WKN_WPA_OK && seqAfter == 3);
    }

    /* A set with no send before it goes at once; a send settled twice or of
     * a number never given changes nothing. */
    begin(1);
    CHECK(WkWpaRequestPut(&session, &set, 1, 1) == WKN_WPA_OK && set.Given);
    WkWpaRequestSettled(&session, &set);
    CHECK(session.GivenCurrent == 0);
    WkWpaRequestSettled(&session, &set);
    CHECK(session.GivenCurrent == 0);
    CHECK(WkWpaSendPut(&session, 1, &seq4) == WKN_WPA_OK);
    WkWpaSendSettled(&session, 1, 99, 0);
    CHECK(!session.Spoiled && session.OpenCount == 1);
    WkWpaSendSettled(&session, 1, seq4, 1);
    WkWpaSendSettled(&session, 1, seq4, 0);
    CHECK(!session.Spoiled && session.OpenCount == 0);

    /* Sends settled out of order: the set waits for the last of those before it. */
    begin(1);
    {
        unsigned long a, b, c;
        WkWpaSendPut(&session, 1, &a);
        WkWpaSendPut(&session, 1, &b);
        CHECK(WkWpaRequestPut(&session, &set, 1, 1) == WKN_WPA_HELD);
        WkWpaSendPut(&session, 1, &c);
        WkWpaSendSettled(&session, 1, b, 1);
        CHECK(WkWpaNextHeld(&session, &result) == 0);
        WkWpaSendSettled(&session, 1, c, 1);
        CHECK(WkWpaNextHeld(&session, &result) == 0);   /* c is after the set */
        WkWpaSendSettled(&session, 1, a, 1);
        CHECK(WkWpaNextHeld(&session, &result) == &set && result == WKN_WPA_OK);
    }

    /* Requests in order: a query behind a held set waits; both go at the send's end. */
    begin(1);
    WkWpaSendPut(&session, 1, &seq4);
    CHECK(WkWpaRequestPut(&session, &set, 1, 1) == WKN_WPA_HELD);
    CHECK(WkWpaRequestPut(&session, &query, 1, 0) == WKN_WPA_HELD);
    WkWpaSendSettled(&session, 1, seq4, 1);
    CHECK(WkWpaNextHeld(&session, &result) == &set && result == WKN_WPA_OK);
    CHECK(WkWpaNextHeld(&session, &result) == &query && result == WKN_WPA_OK);
    CHECK(session.GivenCurrent == 2);

    /* The open sends' limit. */
    begin(1);
    for (ok = 0; ok < WKN_WPA_SENDS_OPEN; ++ok)
        CHECK(WkWpaSendPut(&session, 1, &seq4) == WKN_WPA_OK);
    CHECK(WkWpaSendPut(&session, 1, &seq4) == WKN_WPA_RESOURCES);
    WkWpaSendSettled(&session, 1, 3, 1);
    CHECK(WkWpaSendPut(&session, 1, &seq4) == WKN_WPA_OK && seq4 == WKN_WPA_SENDS_OPEN + 1);
}

static void epochs(void)
{
    WKN_WPA_REQ held, given, given2, fresh, fresh2;
    WKN_WPA_REQ *failed, *r;
    unsigned long seq, seqOld, result, e;

    /* A failure, then a new epoch: what was held fails, the old epoch's given
     * requests hold the new epoch's first request until they settle, and the
     * old completions change nothing. */
    begin(1);
    CHECK(WkWpaRequestPut(&session, &given, 1, 1) == WKN_WPA_OK);
    CHECK(WkWpaRequestPut(&session, &given2, 1, 0) == WKN_WPA_OK);
    CHECK(WkWpaSendPut(&session, 1, &seqOld) == WKN_WPA_OK);
    CHECK(WkWpaRequestPut(&session, &held, 1, 1) == WKN_WPA_HELD);
    WkWpaFrame(&session, (const unsigned char *)"\xff\xff\xff\xff\xff\xff\x02\x11\x22\x33\x44\x55\x88\x8e\x01\x03", 16);
    CHECK(session.QueueCount == 1);
    e = WkWpaNewEpoch(&session, &failed);
    CHECK(e == 2 && session.Epoch == 2);
    CHECK(failed == &held && held.Next == 0);
    CHECK(session.QueueCount == 0);                         /* events before it discarded */
    CHECK(!WkWpaRequestCurrent(&session, &given));
    CHECK(!WkWpaSendCurrent(&session, 1) && WkWpaSendCurrent(&session, 2));
    /* Controls of the ended epoch. */
    CHECK(WkWpaSendPut(&session, 1, &seq) == WKN_WPA_EPOCH_ENDED);
    CHECK(WkWpaRequestPut(&session, &fresh, 1, 0) == WKN_WPA_EPOCH_ENDED);
    /* The new epoch's first request waits for the two old ones. */
    CHECK(WkWpaRequestPut(&session, &fresh, 2, 1) == WKN_WPA_HELD);
    CHECK(WkWpaSendPut(&session, 2, &seq) == WKN_WPA_OK && seq == 1);
    /* The old send fails late: the new epoch is not spoiled. */
    WkWpaSendSettled(&session, 1, seqOld, 0);
    CHECK(!session.Spoiled);
    WkWpaRequestSettled(&session, &given);
    CHECK(WkWpaNextHeld(&session, &result) == 0);
    WkWpaRequestSettled(&session, &given2);
    /* Now the fence of the new epoch: seq 1 was sent after the set, so the set goes. */
    r = WkWpaNextHeld(&session, &result);
    CHECK(r == &fresh && result == WKN_WPA_OK);
    CHECK(session.GivenOld == 0 && session.GivenCurrent == 1);
    /* An old request settling a second time changes nothing. */
    WkWpaRequestSettled(&session, &given);
    CHECK(session.GivenOld == 0 && session.GivenCurrent == 1);

    /* A spoiled epoch's failure is forgotten by the next. */
    begin(1);
    WkWpaSendPut(&session, 1, &seq);
    WkWpaSendSettled(&session, 1, seq, 0);
    CHECK(WkWpaRequestPut(&session, &fresh, 1, 1) == WKN_WPA_EARLIER_FAILED);
    WkWpaNewEpoch(&session, &failed);
    CHECK(failed == 0);
    CHECK(WkWpaRequestPut(&session, &fresh2, 2, 1) == WKN_WPA_OK);

    /* An old-epoch request still given and a held one when the session ends. */
    begin(1);
    WkWpaSendPut(&session, 1, &seq);
    CHECK(WkWpaRequestPut(&session, &held, 1, 1) == WKN_WPA_HELD);
    r = WkWpaSessionEnd(&session);
    CHECK(r == &held);
    CHECK(!session.Open);
    CHECK(WkWpaAdmit(&session) == WKN_WPA_ENDED);
    CHECK(!WkWpaSendCurrent(&session, 1));
    CHECK(WkWpaTakeEvent(&session, &ev, data) == WKN_WPA_ENDED && ev.Reply.Result == WKN_WPA_ENDED);
    CHECK(WkWpaEventReady(&session));
    /* Events after the end are not kept. */
    WkWpaStatus(&session, WKN_MEDIA_SPECIFIC_INDICATION, "x", 1);
    CHECK(session.QueueCount == 0);

    /* The epoch number never wraps to 0. */
    begin(1);
    session.Epoch = 0xFFFFFFFFUL;
    CHECK(WkWpaNewEpoch(&session, &failed) == 1);
}

static void admission(void)
{
    begin(0);
    CHECK(WkWpaAdmit(&session) == WKN_WPA_OK);
    WkWpaResetBegun(&session);
    CHECK(WkWpaAdmit(&session) == WKN_WPA_RESETTING);
    WkWpaResetEnded(&session, 1);
    CHECK(WkWpaAdmit(&session) == WKN_WPA_OK);
    WkWpaResetBegun(&session);
    WkWpaResetEnded(&session, 0);
    CHECK(WkWpaAdmit(&session) == WKN_WPA_RESETTING);       /* closed until a new binding */
    WkWpaResetBegun(&session);
    WkWpaResetEnded(&session, 1);
    CHECK(WkWpaAdmit(&session) == WKN_WPA_RESETTING);       /* a reset ending well does not reopen it */
    WkWpaWithdrawn(&session);
    CHECK(WkWpaAdmit(&session) == WKN_WPA_WITHDRAWN);
    WkWpaResetBegun(&session);
    CHECK(WkWpaAdmit(&session) == WKN_WPA_WITHDRAWN);
    WkWpaReturned(&session, 1);
    CHECK(WkWpaAdmit(&session) == WKN_WPA_OK);
}

static unsigned long takeState(void)
{
    if (WkWpaTakeEvent(&session, &ev, data) != WKN_WPA_OK || ev.Kind != WKN_WPA_EVENT_STATE)
        return 0xDEADUL;
    return ev.State;
}

static void latched(void)
{
    unsigned long st;
    begin(1);
    CHECK(!WkWpaEventReady(&session));
    CHECK(WkWpaTakeEvent(&session, &ev, data) == WKN_WPA_NONE && ev.Reply.Result == WKN_WPA_NONE);
    CHECK(ev.Reply.Epoch == 1);
    /* A reset begun and ended between two waits is still told. */
    WkWpaStatus(&session, WKN_RESET_START, 0, 0);
    WkWpaStatus(&session, WKN_RESET_END, 0, 0);
    CHECK(WkWpaEventReady(&session));
    st = takeState();
    CHECK(st & WKN_WPA_STATE_RESET_BEGUN);
    CHECK(st & WKN_WPA_STATE_RESET_ENDED);
    CHECK(st & WKN_WPA_STATE_ASSOC_LOST);
    CHECK(st & WKN_WPA_STATE_CONNECTED);
    CHECK(!WkWpaEventReady(&session));
    CHECK(WkWpaTakeEvent(&session, &ev, data) == WKN_WPA_NONE);
    /* The state comes before a frame queued earlier. */
    WkWpaFrame(&session, (const unsigned char *)"\x02\x11\x22\x33\x44\x55\x02\xaa\xbb\xcc\xdd\xee\x88\x8e\x01\x03", 16);
    WkWpaStatus(&session, WKN_MEDIA_DISCONNECT, 0, 0);
    st = takeState();
    CHECK(st == WKN_WPA_STATE_MEDIA_CHANGED);
    CHECK(WkWpaTakeEvent(&session, &ev, data) == WKN_WPA_OK && ev.Kind == WKN_WPA_EVENT_FRAME && ev.Length == 16);
    CHECK(data[14] == 1 && data[15] == 3);
    WkWpaStatus(&session, WKN_MEDIA_CONNECT, 0, 0);
    st = takeState();
    CHECK(st == (WKN_WPA_STATE_MEDIA_CHANGED | WKN_WPA_STATE_CONNECTED));
    /* A frame not EAPOL, or longer than a frame, is not queued. */
    WkWpaFrame(&session, (const unsigned char *)"\x02\x11\x22\x33\x44\x55\x02\xaa\xbb\xcc\xdd\xee\x08\x00\x45\x00", 16);
    CHECK(session.QueueCount == 0);
    /* Withdrawn, then given back. */
    WkWpaWithdrawn(&session);
    st = takeState();
    CHECK((st & WKN_WPA_STATE_WITHDRAWN) && (st & WKN_WPA_STATE_WAS_WITHDRAWN) && (st & WKN_WPA_STATE_ASSOC_LOST) &&
          !(st & WKN_WPA_STATE_CONNECTED));
    CHECK(WkWpaTakeEvent(&session, &ev, data) == WKN_WPA_NONE);
    WkWpaReturned(&session, 0);
    st = takeState();
    CHECK((st & WKN_WPA_STATE_RETURNED) && !(st & WKN_WPA_STATE_WITHDRAWN) && !(st & WKN_WPA_STATE_WAS_WITHDRAWN));
    /* A withdrawal and a return between two waits: both told. */
    WkWpaWithdrawn(&session);
    WkWpaReturned(&session, 1);
    st = takeState();
    CHECK((st & WKN_WPA_STATE_WAS_WITHDRAWN) && (st & WKN_WPA_STATE_RETURNED) && !(st & WKN_WPA_STATE_WITHDRAWN));
    CHECK(st & WKN_WPA_STATE_CONNECTED);
    /* A withdrawn state stays while it lasts, the transition once. */
    WkWpaWithdrawn(&session);
    st = takeState();
    WkWpaStatus(&session, WKN_MEDIA_DISCONNECT, 0, 0);
    st = takeState();
    CHECK((st & WKN_WPA_STATE_WITHDRAWN) && !(st & WKN_WPA_STATE_WAS_WITHDRAWN));
    WkWpaReturned(&session, 0);
    takeState();
    /* Losses before the queue: counted and latched. */
    WkWpaLost(&session, 1);
    WkWpaLost(&session, 0);
    WkWpaLost(&session, 0);
    st = takeState();
    CHECK((st & WKN_WPA_STATE_ASSOC_LOST) && ev.LostFrames == 1 && ev.LostStatuses == 2);
    /* A failed reset: told by its end's status, as a protocol is. */
    {
        static const unsigned char failed[4] = { 0x01, 0x00, 0x00, 0xC0 };   /* NDIS_STATUS_FAILURE */
        static const unsigned char fine[4] = { 0, 0, 0, 0 };
        WkWpaStatus(&session, WKN_RESET_START, 0, 0);
        WkWpaStatus(&session, WKN_RESET_END, fine, 4);
        CHECK(WkWpaAdmit(&session) == WKN_WPA_OK);
        st = takeState();
        CHECK((st & WKN_WPA_STATE_RESET_ENDED) && !(st & WKN_WPA_STATE_RESET_FAILED));
        WkWpaStatus(&session, WKN_RESET_START, 0, 0);
        WkWpaStatus(&session, WKN_RESET_END, failed, 4);
        CHECK(WkWpaAdmit(&session) == WKN_WPA_RESETTING);
        st = takeState();
        CHECK((st & WKN_WPA_STATE_RESET_FAILED) && !(st & WKN_WPA_STATE_RESET_ENDED));
        WkWpaReturned(&session, 0);
        takeState();
    }
    WkWpaResetBegun(&session);
    WkWpaResetEnded(&session, 0);
    st = takeState();
    CHECK((st & WKN_WPA_STATE_RESET_FAILED) && !(st & WKN_WPA_STATE_RESET_ENDED));
    /* The latched state survives a new epoch, the queue does not. */
    {
        WKN_WPA_REQ *failed;
        WkWpaStatus(&session, WKN_MEDIA_SPECIFIC_INDICATION, "ab", 2);
        WkWpaResetBegun(&session);
        WkWpaNewEpoch(&session, &failed);
        st = takeState();
        CHECK(st & WKN_WPA_STATE_RESET_BEGUN);
        CHECK(WkWpaTakeEvent(&session, &ev, data) == WKN_WPA_NONE);
    }
}

static void queue(void)
{
    unsigned char f[64];
    unsigned char big[700];
    unsigned i;
    unsigned long st;

    /* Statuses kept in order, a long buffer truncated at 512. */
    begin(1);
    memset(big, 0xA5, sizeof big);
    WkWpaStatus(&session, WKN_MEDIA_SPECIFIC_INDICATION, big, sizeof big);
    WkWpaStatus(&session, WKN_MEDIA_SPECIFIC_INDICATION, big, 512);
    WkWpaStatus(&session, 0x40010099UL, 0, 4);
    CHECK(WkWpaTakeEvent(&session, &ev, data) == WKN_WPA_OK);
    CHECK(ev.Kind == WKN_WPA_EVENT_STATUS && ev.Status == WKN_MEDIA_SPECIFIC_INDICATION && ev.Length == 512 && ev.Truncated);
    CHECK(data[511] == 0xA5);
    CHECK(WkWpaTakeEvent(&session, &ev, data) == WKN_WPA_OK && ev.Length == 512 && !ev.Truncated);
    CHECK(WkWpaTakeEvent(&session, &ev, data) == WKN_WPA_OK && ev.Status == 0x40010099UL && ev.Length == 0);

    /* Full with frames: the oldest frame goes, counted, the mark set. */
    begin(1);
    for (i = 0; i < WKN_WPA_QUEUE + 3; ++i)
        WkWpaFrame(&session, f, makeFrame(f, sizeof f, 0x888E, me, (unsigned char)i));
    CHECK(session.QueueCount == WKN_WPA_QUEUE);
    st = takeState();
    CHECK(st & WKN_WPA_STATE_ASSOC_LOST);
    CHECK(ev.LostFrames == 3 && ev.LostStatuses == 0);
    CHECK(WkWpaTakeEvent(&session, &ev, data) == WKN_WPA_OK && data[20] == 3);   /* frames 0 to 2 gone */

    /* Full of statuses, then a frame and a status: both dropped and counted. */
    begin(1);
    for (i = 0; i < WKN_WPA_QUEUE; ++i)
        WkWpaStatus(&session, 0x40010012UL, &i, sizeof i);
    WkWpaFrame(&session, f, makeFrame(f, sizeof f, 0x888E, me, 9));
    WkWpaStatus(&session, 0x40010012UL, "z", 1);
    CHECK(session.QueueCount == WKN_WPA_QUEUE);
    st = takeState();
    CHECK(st & WKN_WPA_STATE_ASSOC_LOST);
    CHECK(ev.LostFrames == 1 && ev.LostStatuses == 1);
    for (i = 0; i < WKN_WPA_QUEUE; ++i) {
        unsigned v;
        CHECK(WkWpaTakeEvent(&session, &ev, data) == WKN_WPA_OK && ev.Kind == WKN_WPA_EVENT_STATUS);
        memcpy(&v, data, sizeof v);
        CHECK(v == i);
    }
    CHECK(WkWpaTakeEvent(&session, &ev, data) == WKN_WPA_NONE);

    /* Full, mixed: a status arriving evicts the oldest frame, keeping the order of the rest. */
    begin(1);
    WkWpaStatus(&session, 0x40010012UL, "A", 1);
    WkWpaFrame(&session, f, makeFrame(f, sizeof f, 0x888E, me, 0x51));
    for (i = 2; i < WKN_WPA_QUEUE; ++i)
        WkWpaStatus(&session, 0x40010012UL, "B", 1);
    WkWpaStatus(&session, 0x40010012UL, "C", 1);
    st = takeState();
    CHECK(ev.LostFrames == 1 && ev.LostStatuses == 0);
    CHECK(WkWpaTakeEvent(&session, &ev, data) == WKN_WPA_OK && ev.Kind == WKN_WPA_EVENT_STATUS && data[0] == 'A');
    for (i = 2; i < WKN_WPA_QUEUE; ++i)
        CHECK(WkWpaTakeEvent(&session, &ev, data) == WKN_WPA_OK && data[0] == 'B');
    CHECK(WkWpaTakeEvent(&session, &ev, data) == WKN_WPA_OK && data[0] == 'C');
    CHECK(WkWpaTakeEvent(&session, &ev, data) == WKN_WPA_NONE);

    /* The ring wraps. */
    begin(1);
    for (i = 0; i < 3 * WKN_WPA_QUEUE; ++i) {
        WkWpaFrame(&session, f, makeFrame(f, sizeof f, 0x888E, me, (unsigned char)i));
        CHECK(WkWpaTakeEvent(&session, &ev, data) == WKN_WPA_OK && data[20] == (unsigned char)i);
    }
    CHECK(!WkWpaEventReady(&session));
}

/* The interface GUID of a binding's adapter name (record 0036, section 3.11). */
static unsigned long wide(const char *s, unsigned short *out)
{
    unsigned long n = 0;
    while (s[n]) { out[n] = (unsigned char)s[n]; ++n; }
    return n;
}
static void bindingGuid(void)
{
    unsigned short w[96];
    char out[WKN_WPA_NAME];
    unsigned long n;
    n = wide("\\Device\\{12345678-9ABC-def0-0123-456789ABCDEF}", w);
    CHECK(WkWpaBindingGuid(w, n, out) == 1);
    CHECK(!strcmp(out, "{12345678-9ABC-def0-0123-456789ABCDEF}"));
    n = wide("{12345678-9ABC-DEF0-0123-456789ABCDEF}", w);
    CHECK(WkWpaBindingGuid(w, n, out) == 1);
    n = wide("\\Device\\adapter0", w);
    CHECK(WkWpaBindingGuid(w, n, out) == 0 && out[0] == 0);
    n = wide("\\Device\\{12345678-9ABC-DEF0-0123-456789ABCDEF}x", w);
    CHECK(WkWpaBindingGuid(w, n, out) == 0 && out[0] == 0);
    n = wide("\\Device\\{12345678-9ABC-DEF0-0123-456789ABCDE}", w);
    CHECK(WkWpaBindingGuid(w, n, out) == 0);
    n = wide("\\Device\\{12345678-9ABC-DEF0-0123-456789ABCDEG}", w);
    CHECK(WkWpaBindingGuid(w, n, out) == 0 && out[0] == 0);
    n = wide("\\Device\\{12345678_9ABC-DEF0-0123-456789ABCDEF}", w);
    CHECK(WkWpaBindingGuid(w, n, out) == 0);
    n = wide("\\Device\\{12345678-9ABC-DEF0-0123-456789ABCDEF}", w);
    w[n - 1] = 0x017D;                           /* a wide character that is not a brace */
    CHECK(WkWpaBindingGuid(w, n, out) == 0);
    CHECK(WkWpaBindingGuid(NULL, 5, out) == 0 && out[0] == 0);
    CHECK(WkWpaBindingGuid(w, 0, out) == 0);
}

int main(void)
{
    bindingGuid();
    oids();
    wireless();
    frames();
    fence();
    epochs();
    admission();
    latched();
    queue();
    printf("wknwpa: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
