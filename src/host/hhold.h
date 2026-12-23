/* Which hosted drivers wait while the host starts with Windows (design
 * record 0190, section 6), touching nothing of the system, for the build
 * host's test (qa/hhold_test.c).
 *
 * The kernel gives the drive letters after its system-start drivers, to
 * every disk and every place for one that is there then; a storage driver
 * makes its SCSI port with empty places when it is loaded. So only the
 * drivers on the way to a keyboard or pointer are loaded at once: those of
 * USB controllers and of input devices. Any other driver waits, whether
 * the host knows its kind or not. A filter does not: a device that starts at
 * once takes no filter later.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_HHOLD_H
#define WINWDM_HHOLD_H

#include "htree.h"

#define WH_HOLD_LIMIT_MS 300000UL       /* a system without a SOFTWARE hive: the rest is loaded all the same */
#define WH_HOLD_STEP_MS 100UL

/* The text begins with PREFIX, ASCII letters in any case. */
static __inline int WhHoldBegins(const WH_WCHAR *text, const char *prefix)
{
    for (; *prefix; ++text, ++prefix) {
        WH_WCHAR a = *text;
        char b = *prefix;
        if (a >= 'A' && a <= 'Z') a = (WH_WCHAR)(a + 32);
        if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
        if (a != (WH_WCHAR)(unsigned char)b) return 0;
    }
    return 1;
}

static __inline int WhHoldIs(const WH_WCHAR *text, const char *whole)
{
    unsigned i;
    if (!WhHoldBegins(text, whole)) return 0;
    for (i = 0; whole[i]; ++i) ;
    return !text[i];
}

/* An ID a driver is installed for that says enough by itself. A PCI ID can
 * have the class alone or after the model: USB controllers and bridges. */
static __inline int WhHoldEarlyId(const WH_WCHAR *id)
{
    if (WhHoldBegins(id, "PCI\\"))
        for (; *id; ++id) if (WhHoldBegins(id, "CC_0C03") || WhHoldBegins(id, "CC_06")) return 1;
    return WhHoldBegins(id, "HID\\") || WhHoldBegins(id, "USB\\Class_03") || WhHoldBegins(id, "USB\\Class_09") ||
        WhHoldBegins(id, "USB\\ROOT_HUB");
}

/* Whether a driver is loaded at once for this one of its IDs. className and
 * classGuid: of the INF that names the ID, empty when there is none. The
 * class USB is a controller's only with a PCI ID: disks and printers have
 * it too. */
static __inline int WhHoldEarly(const WH_WCHAR *id, const WH_WCHAR *className, const WH_WCHAR *classGuid)
{
    int usb = WhHoldIs(className, "USB") || WhHoldIs(classGuid, "{36FC9E60-C465-11CF-8056-444553540000}");
    if (WhHoldIs(className, "HIDClass") || WhHoldIs(className, "Keyboard") || WhHoldIs(className, "Mouse") ||
        WhHoldIs(classGuid, "{745A17A0-74D3-11D0-B6FE-00A0C90F57DA}") ||
        WhHoldIs(classGuid, "{4D36E96B-E325-11CE-BFC1-08002BE10318}") ||
        WhHoldIs(classGuid, "{4D36E96F-E325-11CE-BFC1-08002BE10318}")) return 1;
    return WhHoldEarlyId(id) || (usb && WhHoldBegins(id, "PCI\\"));
}

#define WH_HOLD_NAMES 4096              /* characters of the filters' names, a REG_MULTI_SZ */

/* The place of NAME in LIST, its end when it is not there. */
static __inline WH_U32 WhHoldFind(const WH_WCHAR *list, const WH_WCHAR *name)
{
    WH_U32 at = 0;
    while (list[at] && !WhIdEqual(list + at, name)) {
        while (list[at]) ++at;
        ++at;
    }
    return at;
}

/* NAME added to LIST once; 0 when it has no room. */
static __inline int WhHoldAdd(WH_WCHAR *list, WH_U32 room, const WH_WCHAR *name)
{
    WH_U32 at = WhHoldFind(list, name), n = 0;
    if (!*name || list[at]) return 1;
    while (name[n]) ++n;
    if (n + 2 > room - at) return 0;
    for (n = 0; name[n]; ++n) list[at + n] = name[n];
    list[at + n] = list[at + n + 1] = 0;
    return 1;
}

/* Whether this start of the host holds drivers back: it starts with
 * Windows as a system-start driver, and the session manager has not loaded
 * the SOFTWARE hive yet. Start 0 (the PC starts from USB) needs its disk
 * at once; at 2 and 3 the letters are given. */
static __inline int WhHoldWanted(unsigned long version, unsigned long start, int software)
{ return version < 0x0500 && start == 1 && !software; }

/* The waiting thread's next step. */
enum { WH_HOLD_WAIT, WH_HOLD_LETTERS, WH_HOLD_TIMEOUT, WH_HOLD_STOP };
static __inline int WhHoldStep(int shutdown, int software, unsigned long waitedMs)
{
    return shutdown ? WH_HOLD_STOP : software ? WH_HOLD_LETTERS : waitedMs >= WH_HOLD_LIMIT_MS ? WH_HOLD_TIMEOUT : WH_HOLD_WAIT;
}

#endif
