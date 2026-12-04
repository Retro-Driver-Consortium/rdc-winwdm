/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkwpaint.h"
#include "l2_packet/l2_packet.h"

struct l2_packet_data {
    void (*receive)(void *, const u8 *, const u8 *, size_t);
    void *context;
    int header;
};
static struct l2_packet_data *receiver;

struct l2_packet_data *l2_packet_init(const char *ifname, const u8 *own_addr,
    unsigned short protocol, void (*callback)(void *, const u8 *, const u8 *, size_t),
    void *context, int header)
{
    struct l2_packet_data *p;
    (void) own_addr;
    if (!ifname || os_strcmp(ifname, WKWPA_IFNAME) ||
        protocol != WKN_WPA_ETHERTYPE || !WkWpaPortLink.Open ||
        (callback && receiver))
        return NULL;
    p = os_zalloc(sizeof(*p));
    if (!p)
        return NULL;
    p->receive = callback;
    p->context = context;
    p->header = header;
    if (callback)
        receiver = p;
    return p;
}

struct l2_packet_data *l2_packet_init_bridge(const char *bridge, const char *ifname,
    const u8 *own, unsigned short protocol,
    void (*callback)(void *, const u8 *, const u8 *, size_t), void *ctx, int header)
{
    (void) bridge;
    return l2_packet_init(ifname, own, protocol, callback, ctx, header);
}

void l2_packet_deinit(struct l2_packet_data *p)
{
    if (receiver == p)
        receiver = NULL;
    os_free(p);
}

int l2_packet_get_own_addr(struct l2_packet_data *p, u8 *addr)
{
    if (!p || !addr || !WkWpaPortLink.Open)
        return -1;
    os_memcpy(addr, WkWpaPortLink.Current, 6);
    return 0;
}

int l2_packet_send(struct l2_packet_data *p, const u8 *dst, u16 proto,
                    const u8 *buf, size_t len)
{
    u8 frame[WKN_WPA_MAX_FRAME];
    if (!p || !buf || !WkWpaPortLink.Open)
        return -1;
    if (!p->header) {
        if (!dst || proto != WKN_WPA_ETHERTYPE || len > sizeof(frame) - 14)
            return -1;
        os_memcpy(frame, dst, 6);
        os_memcpy(frame + 6, WkWpaPortLink.Current, 6);
        frame[12] = 0x88;
        frame[13] = 0x8e;
        os_memcpy(frame + 14, buf, len);
        buf = frame;
        len += 14;
    }
    if (len < 14 || len > sizeof(frame) || buf[12] != 0x88 || buf[13] != 0x8e)
        return -1;
    return WkWpaLinkSend(&WkWpaPortLink, buf, (unsigned long) len) == WKN_WPA_OK ? 0 : -1;
}

void WkWpaPortFrame(const unsigned char *frame, size_t length)
{
    struct l2_packet_data *p = receiver;
    if (p && length >= 14 && frame[12] == 0x88 && frame[13] == 0x8e)
        p->receive(p->context, frame + 6, p->header ? frame : frame + 14,
                   p->header ? length : length - 14);
}

int l2_packet_get_ip_addr(struct l2_packet_data *p, char *buf, size_t len)
{ (void) p; (void) buf; (void) len; return -1; }
void l2_packet_notify_auth_start(struct l2_packet_data *p) { (void) p; }
int l2_packet_set_packet_filter(struct l2_packet_data *p, enum l2_packet_filter_type type)
{ (void) p; (void) type; return -1; }
