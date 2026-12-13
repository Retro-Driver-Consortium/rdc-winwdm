/* wkwpawzc.c - Wireless Zero Configuration's hold on an adapter, and the
 * choice of the adapter served (design record 0036, section 3.11).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkwpawzc.h"

static const char digits[] = "0123456789ABCDEF";

static char *hex(char *out, unsigned long value, int count)
{
    while (count--)
        *out++ = digits[(value >> (count * 4)) & 15];
    return out;
}

void WkWzcGuidText(const unsigned char guid[16], char text[WKWZC_GUID_TEXT])
{
    char *p = text;
    int i;
    /* Data1, Data2 and Data3 are little-endian in memory; Data4's bytes in order. */
    *p++ = '{';
    p = hex(p, (unsigned long)guid[0] | (unsigned long)guid[1] << 8 |
               (unsigned long)guid[2] << 16 | (unsigned long)guid[3] << 24, 8);
    *p++ = '-';
    p = hex(p, (unsigned long)guid[4] | (unsigned long)guid[5] << 8, 4);
    *p++ = '-';
    p = hex(p, (unsigned long)guid[6] | (unsigned long)guid[7] << 8, 4);
    *p++ = '-';
    p = hex(p, guid[8], 2);
    p = hex(p, guid[9], 2);
    *p++ = '-';
    for (i = 10; i < 16; ++i)
        p = hex(p, guid[i], 2);
    *p++ = '}';
    *p = 0;
}

static int upper(int c)
{
    return c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
}

static int is_guid_text(const char *s)
{
    int i;
    for (i = 0; i < WKWZC_GUID_TEXT - 1; ++i) {
        int c = upper((unsigned char)s[i]);
        if (i == 0) {
            if (c != '{') return 0;
        } else if (i == 9 || i == 14 || i == 19 || i == 24) {
            if (c != '-') return 0;
        } else if (i == WKWZC_GUID_TEXT - 2) {
            if (c != '}') return 0;
        } else if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'))) {
            return 0;
        }
    }
    return s[WKWZC_GUID_TEXT - 1] == 0;
}

int WkWzcGuidSame(const char *a, const char *b)
{
    int i;
    if (!a || !b || !is_guid_text(a) || !is_guid_text(b))
        return 0;
    for (i = 0; i < WKWZC_GUID_TEXT - 1; ++i)
        if (upper((unsigned char)a[i]) != upper((unsigned char)b[i]))
            return 0;
    return 1;
}

int WkWzcServiceState(const WKWZC_SCM *scm, void *ctx)
{
    void *manager, *service;
    unsigned long error = 0, state = 0;
    int answer;
    manager = scm->OpenManager(ctx);
    if (!manager)
        return WKWZC_SVC_UNKNOWN;
    service = scm->OpenService(ctx, manager, WKWZC_SERVICE_NAME, &error);
    if (!service) {
        scm->Close(ctx, manager);
        return error == WKWZC_ERROR_SERVICE_DOES_NOT_EXIST ? WKWZC_SVC_ABSENT : WKWZC_SVC_UNKNOWN;
    }
    if (!scm->Query(ctx, service, &state))
        answer = WKWZC_SVC_UNKNOWN;
    else if (state == WKWZC_SERVICE_STOPPED)
        answer = WKWZC_SVC_STOPPED;
    else
        /* a pending state is on its way to, or from, managing adapters:
         * never taken as either (section 3.11) */
        answer = state == WKWZC_SERVICE_RUNNING ? WKWZC_SVC_RUNNING : WKWZC_SVC_PENDING;
    scm->Close(ctx, service);
    scm->Close(ctx, manager);
    return answer;
}

int WkWzcAutoConf(const WKWZC_WLAN *wlan, void *ctx, const char *guid)
{
    void *handle, *listMemory = 0, *valueMemory = 0;
    const WKWZC_WLAN_IFACE *list = 0;
    unsigned long count = 0, i;
    char text[WKWZC_GUID_TEXT];
    int enabled = 0, answer = WKWZC_CONF_NOT_LISTED;
    handle = wlan->Open(ctx);
    if (!handle)
        return WKWZC_CONF_FAILED;
    if (!wlan->Enum(ctx, handle, &list, &count, &listMemory)) {
        wlan->Close(ctx, handle);
        return WKWZC_CONF_FAILED;
    }
    if (!list && count)
        answer = WKWZC_CONF_FAILED;
    else {
        if (count > WKWZC_MAX_ITEMS)
            count = WKWZC_MAX_ITEMS;
        for (i = 0; i < count; ++i) {
            WkWzcGuidText(list[i].Guid, text);
            if (!WkWzcGuidSame(text, guid))
                continue;
            if (!wlan->Query(ctx, handle, list[i].Guid, &enabled, &valueMemory))
                answer = WKWZC_CONF_FAILED;
            else
                answer = enabled ? WKWZC_CONF_ON : WKWZC_CONF_OFF;
            if (valueMemory)
                wlan->Free(ctx, valueMemory);
            break;
        }
    }
    if (listMemory)
        wlan->Free(ctx, listMemory);
    wlan->Close(ctx, handle);
    return answer;
}

int WkWzcState(const WKWZC_OPS *ops, void *ctx, const WKN_WPA_ADAPTER *a)
{
    char guid[WKWZC_GUID_TEXT];
    int service, setting;
    service = ops->Service(ctx);
    if (service == WKWZC_SVC_ABSENT || service == WKWZC_SVC_STOPPED)
        return WKWZC_FREE;
    if (service != WKWZC_SVC_RUNNING)
        return WKWZC_UNKNOWN;
    guid[0] = 0;
    if (!ops->Name(ctx, a, guid) || !is_guid_text(guid))
        return WKWZC_UNKNOWN;
    setting = ops->AutoConf(ctx, guid);
    if (setting == WKWZC_CONF_OFF)
        return WKWZC_FREE;
    return setting == WKWZC_CONF_ON ? WKWZC_MANAGED : WKWZC_UNKNOWN;
}

int WkWzcReturn(const WKWZC_RETURN_OPS *ops, void *ctx)
{
    unsigned long generation = 0, result;
    result = ops->Holding(ctx, &generation);
    if (result == WKN_WPA_WITHDRAWN)
        return WKWZC_RETURN_DORMANT;
    if (result != WKN_WPA_OK || !generation)
        return WKWZC_RETURN_RELEASE;
    if (!ops->Gate(ctx))
        return WKWZC_RETURN_RELEASE;
    result = ops->Resume(ctx, generation);
    if (result == WKN_WPA_OK)
        return WKWZC_RETURN_RESUMED;
    return result == WKN_WPA_WITHDRAWN ? WKWZC_RETURN_DORMANT : WKWZC_RETURN_RELEASE;
}

unsigned long WkWzcTicket(const WKWZC_TICKETS *t)
{
    return t->Current ? t->Current : 1;
}

void WkWzcSessionEnded(WKWZC_TICKETS *t)
{
    t->Current = WkWzcTicket(t) + 1;
    if (!t->Current)
        t->Current = 1;
}

int WkWzcTicketDue(const WKWZC_TICKETS *t, unsigned long ticket)
{
    return ticket && ticket == WkWzcTicket(t);
}

int WkWzcHolds(unsigned long version)
{
    unsigned long major = version & 0xFFUL, minor = (version >> 8) & 0xFFUL;
    if (version & 0x80000000UL)
        return 0;
    return major == 5 && (minor == 1 || minor == 2);
}

int WkWzcKeep(int verdict, int withdrawn)
{
    return withdrawn || verdict == WKWZC_FREE;
}

static int same_address(const unsigned char *a, const unsigned char *b)
{
    int i;
    for (i = 0; i < 6; ++i)
        if (a[i] != b[i])
            return 0;
    return 1;
}

int WkWzcChoose(const WKN_WPA_ADAPTER *list, unsigned count, const unsigned char *saved,
                const WKWZC_OPS *ops, void *ctx, int *refused)
{
    unsigned i;
    int choice = -1;
    *refused = 0;
    if (saved) {
        for (i = 0; i < count; ++i) {
            if (!same_address(saved, list[i].Permanent))
                continue;
            if (ops && WkWzcState(ops, ctx, &list[i]) != WKWZC_FREE) {
                *refused = 1;
                return -1;
            }
            return (int)i;
        }
    }
    for (i = 0; i < count; ++i) {
        if (list[i].Wireless != WKN_WPA_YES)
            continue;
        if (choice >= 0 && list[i].Number >= list[choice].Number)
            continue;
        if (ops && WkWzcState(ops, ctx, &list[i]) != WKWZC_FREE) {
            *refused = 1;
            continue;
        }
        choice = (int)i;
    }
    return choice;
}
