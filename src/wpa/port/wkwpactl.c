/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkwpaint.h"
struct ctrl_iface_priv { struct wpa_supplicant *supplicant; };
struct ctrl_iface_global_priv { struct wpa_global *global; };

struct ctrl_iface_priv *wpa_supplicant_ctrl_iface_init(struct wpa_supplicant *wpa_s)
{
    struct ctrl_iface_priv *p = os_zalloc(sizeof(*p));
    if (p)
        p->supplicant = wpa_s;
    wpa_msg_register_cb(WkWpaPortMessage);
    return p;
}
void wpa_supplicant_ctrl_iface_deinit(struct wpa_supplicant *wpa_s,
                                      struct ctrl_iface_priv *p)
{ (void) wpa_s; os_free(p); }
void wpa_supplicant_ctrl_iface_wait(struct ctrl_iface_priv *p) { (void) p; }
struct ctrl_iface_global_priv *wpa_supplicant_global_ctrl_iface_init(struct wpa_global *global)
{
    struct ctrl_iface_global_priv *p = os_zalloc(sizeof(*p));
    if (p)
        p->global = global;
    wpa_msg_register_cb(WkWpaPortMessage);
    return p;
}
void wpa_supplicant_global_ctrl_iface_deinit(struct ctrl_iface_global_priv *p)
{ wpa_msg_register_cb(NULL); os_free(p); }
