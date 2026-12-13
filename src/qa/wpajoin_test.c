/* Host tests of the network being joined, added to the supplicant's STATUS
 * reply (wpa/port/wkwpajoin.h).
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "includes.h"
#include "common.h"
#include "common/defs.h"
#include "../wpa/port/wkwpajoin.h"

static int checks, failures;
#define CHECK(c) do { ++checks; if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

/* The reply as the processor gives it: allocated, not NUL-ended past length. */
static char *reply(const char *text, size_t *length)
{
    char *p;
    *length = strlen(text);
    p = os_malloc(*length);
    memcpy(p, text, *length);
    return p;
}

/* The set of OID_802_11_SSID as driver_ndis.c makes it: NDIS_802_11_SSID. */
static void given(const char *ssid, size_t ssidLength, int ok)
{
    unsigned char data[36];
    unsigned int n = (unsigned int)ssidLength;
    memset(data, 0, sizeof(data));
    memcpy(data, &n, 4);
    memcpy(data + 4, ssid, ssidLength);
    WkWpaJoinTarget(data, sizeof(data), ok);
}

/* Runs the addition and compares the reply with want; a reply that grew
 * keeps a NUL after its length. */
static int joined(const char *text, int state, const char *ssid, size_t ssidLength, const char *want)
{
    size_t length, before;
    char *p = reply(text, &length);
    int same;
    before = length;
    p = WkWpaJoiningStatus(p, &length, state, (const unsigned char *)ssid, ssidLength);
    same = length == strlen(want) && !memcmp(p, want, length) && (length == before || !p[length]);
    if (!same) printf("got %.*s\n", (int)length, p);
    os_free(p);
    return same;
}

int main(void)
{
    static const char associating[] = "wpa_state=ASSOCIATING\naddress=02:00:00:00:00:01\n";
    static const char associated[] = "bssid=02:00:00:00:00:02\nfreq=2412\nssid=Inn\nid=1\nmode=station\n"
                                     "wpa_state=ASSOCIATED\n";
    static const char scanning[] = "wpa_state=SCANNING\n";
    unsigned char odd[3] = { 'a', '\n', 0xff };
    size_t length;
    char *p;

    /* Chose Cafe, the supplicant joins Inn by itself: STATUS names Inn. */
    given("Inn", 3, 1);
    CHECK(joined(associating, WPA_ASSOCIATING, "Inn", 3,
                 "wpa_state=ASSOCIATING\naddress=02:00:00:00:00:01\nssid=Inn\n"));
    /* Chose Cafe and joining it: STATUS names Cafe. */
    given("Cafe", 4, 1);
    CHECK(joined(associating, WPA_AUTHENTICATING, "Cafe", 4,
                 "wpa_state=ASSOCIATING\naddress=02:00:00:00:00:01\nssid=Cafe\n"));
    /* The profile edited in place since the adapter was given Cafe, or the
     * random SSID of a leave last given: no name. */
    CHECK(joined(associating, WPA_ASSOCIATING, "Inn", 3, associating));
    CHECK(joined(associating, WPA_ASSOCIATING, "Caf", 3, associating));
    given("0123456789abcdef0123456789abcdef", 32, 1);
    CHECK(joined(associating, WPA_ASSOCIATING, "Cafe", 4, associating));
    /* A failed set, or data that is not a whole NDIS_802_11_SSID, forgets it. */
    given("Cafe", 4, 1); given("Cafe", 4, 0);
    CHECK(joined(associating, WPA_ASSOCIATING, "Cafe", 4, associating));
    given("Cafe", 4, 1); WkWpaJoinTarget("\4\0\0\0Caf", 7, 1);
    CHECK(joined(associating, WPA_ASSOCIATING, "Cafe", 4, associating));
    given("Cafe", 4, 1); WkWpaJoinTarget("\41\0\0\0", 4, 1);
    CHECK(joined(associating, WPA_ASSOCIATING, "Cafe", 4, associating));
    given("Cafe", 4, 1); WkWpaJoinTarget("\4\0\0\0Cafe", 8, 1);
    CHECK(joined(associating, WPA_ASSOCIATING, "Cafe", 4, associating));
    {
        unsigned char high[36] = { 4, 0, 0, 1, 'C', 'a', 'f', 'e' };
        given("Cafe", 4, 1); WkWpaJoinTarget(high, sizeof(high), 1);
        CHECK(joined(associating, WPA_ASSOCIATING, "Cafe", 4, associating));
    }
    given("Cafe", 4, 1); WkWpaJoinTarget(NULL, 36, 1);
    CHECK(joined(associating, WPA_ASSOCIATING, "Cafe", 4, associating));
    given("Cafe", 4, 1);
    /* From ASSOCIATED on STATUS has its own ssid line; nothing is added. */
    CHECK(joined(associated, WPA_ASSOCIATED, "Cafe", 4, associated));
    CHECK(joined(associated, WPA_4WAY_HANDSHAKE, "Cafe", 4, associated));
    CHECK(joined(associated, WPA_COMPLETED, "Cafe", 4, associated));
    /* An ssid line already given is kept, even in ASSOCIATING. */
    CHECK(joined("ssid=Inn\nwpa_state=ASSOCIATING\n", WPA_ASSOCIATING, "Cafe", 4,
                 "ssid=Inn\nwpa_state=ASSOCIATING\n"));
    /* Not joining: current_ssid may be a network left behind. */
    CHECK(joined(scanning, WPA_SCANNING, "Cafe", 4, scanning));
    CHECK(joined(scanning, WPA_DISCONNECTED, "Cafe", 4, scanning));
    CHECK(joined(scanning, WPA_INACTIVE, "Cafe", 4, scanning));
    /* No name to give, or one too long. */
    CHECK(joined(associating, WPA_ASSOCIATING, "", 0, associating));
    CHECK(joined(associating, WPA_ASSOCIATING, "0123456789abcdef0123456789abcdefX", 33, associating));
    /* A reply that does not end its last line is left alone. */
    CHECK(joined("wpa_state=ASSOCIATING", WPA_ASSOCIATING, "Inn", 3, "wpa_state=ASSOCIATING"));
    /* A name with bytes STATUS escapes is written as STATUS writes it. */
    given((const char *)odd, 3, 1);
    CHECK(joined(scanning, WPA_ASSOCIATING, (const char *)odd, 3, "wpa_state=SCANNING\nssid=a\\n\\xff\n"));
    /* NULL answer, NULL ssid. */
    length = 4;
    CHECK(WkWpaJoiningStatus(NULL, &length, WPA_ASSOCIATING, (const unsigned char *)"Inn", 3) == NULL && length == 4);
    p = reply(associating, &length);
    CHECK(WkWpaJoiningStatus(p, &length, WPA_ASSOCIATING, NULL, 3) == p && length == strlen(associating));
    os_free(p);

    printf("wpajoin: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
