/* WKW120.SYS's approximations under the option (design record 0042,
 * sections 4.3 and 4.4): the names recorded none on a system, supplied only
 * with the option, each with its limit stated where it is written
 * (kernel/wkw120opt.c).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_W120OPT_H
#define WK_W120OPT_H

/* Every approximated name of native.csv (its Approx kernel/wkw120opt.c), by
 * name, ending { 0, 0 }; WkW120Initialize takes from it the names the
 * generated table marks Approx. */
extern const WK_RTL_EXPORT WkW120ApproxForms[];

/* Called once by WkW120Initialize, at PASSIVE_LEVEL, with the settings it
 * froze: the shutdown event made ready, and on the 98 family with the
 * option the time zone's bias read (section 4.4, "Time"). Nothing is
 * acquired that the image's own data does not hold. */
VOID WkW120OptInitialize(BOOLEAN family98, ULONG options);

/* The pure parts, given their inputs, for the host test. */
VOID WkW120OptStackPage(ULONG_PTR sp, PULONG_PTR low, PULONG_PTR high);
KIRQL WkW120OptIntToken(KIRQL irql, ULONG flags);
LONGLONG WkW120OptBias(void);

#endif
