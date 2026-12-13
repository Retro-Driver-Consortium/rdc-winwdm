/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKWPAINT_H
#define WINWDM_WKWPAINT_H
/* Suppress warnings in upstream inline declarations, not in port code. */
#ifdef __GNUC__
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#endif
#include "includes.h"
#include "common.h"
#include "eloop.h"
#include "wpa_supplicant_i.h"
#include "ctrl_iface.h"
#ifdef __GNUC__
#pragma GCC diagnostic pop
#endif
#include "wkwpa.h"
#include "wkwpadr.h"
#include "Packet32.h"
#include "wkwpawzc.h"
extern const WKWPA_DOOR_OPS WkWpaWin32Ops;
extern WKWPA_LINK WkWpaPortLink;
extern WKN_WPA_ADAPTER WkWpaPortAdapter;
extern int WkWpaPortChosen;
extern int WkWpaPortReopening;
void WkWpaPortInfo(unsigned long set, unsigned long clear);
/* The Wireless Zero Configuration check of the NT family (wkwpawzc32.c), NULL
 * on Windows 95, 98 and ME, which have none (record 0036, section 3.11). */
const WKWZC_OPS *WkWpaWzcOps(void);
int WkWpaHolds(void);                   /* the XP family: sessions made held ones */
/* The served session fenced and its release queued, for that session only. */
void WkWpaPortRelease(void);
void WkWpaPortMessage(void *ctx, int level, enum wpa_msg_type type,
                      const char *text, size_t length);
void WkWpaPortFrame(const unsigned char *frame, size_t length);
#endif
