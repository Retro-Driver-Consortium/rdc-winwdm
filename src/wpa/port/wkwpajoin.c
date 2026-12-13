/* wkwpajoin.c - the network being joined, added to the supplicant's STATUS
 * reply (wkwpajoin.h).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifdef __GNUC__
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#endif
#include "includes.h"
#include "common.h"
#include "common/defs.h"
#ifdef __GNUC__
#pragma GCC diagnostic pop
#endif
#include "wkwpajoin.h"

static unsigned char target[SSID_MAX_LEN];
static size_t target_length;

void WkWpaJoinTarget(const void *data, unsigned long length, int ok)
{
    u32 n;
    target_length = 0;
    if (!ok || !data || length < 4 + SSID_MAX_LEN)
        return;
    os_memcpy(&n, data, 4);
    if (n > SSID_MAX_LEN)
        return;
    os_memcpy(target, (const unsigned char *) data + 4, n);
    target_length = n;
}

static int has_ssid_line(const char *answer, size_t length)
{
    size_t at = 0;
    while (at < length) {
        if (length - at >= 5 && !os_memcmp(answer + at, "ssid=", 5))
            return 1;
        while (at < length && answer[at] != '\n')
            at++;
        at++;
    }
    return 0;
}

char *WkWpaJoiningStatus(char *answer, size_t *length, int state,
                         const unsigned char *ssid, size_t ssidLength)
{
    const char *text;
    char *grown;
    size_t add;
    int n;
    if (!answer || !length || !*length || answer[*length - 1] != '\n' ||
        (state != WPA_AUTHENTICATING && state != WPA_ASSOCIATING) ||
        !ssid || !ssidLength || ssidLength > SSID_MAX_LEN ||
        ssidLength != target_length || os_memcmp(ssid, target, ssidLength) ||
        has_ssid_line(answer, *length))
        return answer;
    text = wpa_ssid_txt(ssid, ssidLength);
    add = 5 + os_strlen(text) + 1;
    grown = os_realloc(answer, *length + add + 1);
    if (!grown)
        return answer;
    n = os_snprintf(grown + *length, add + 1, "ssid=%s\n", text);
    if (os_snprintf_error(add + 1, n)) {
        grown[*length] = 0;
        return grown;
    }
    *length += add;
    return grown;
}
