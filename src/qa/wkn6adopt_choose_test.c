/* Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <assert.h>
#include <stdio.h>

#define WK_N6_STACKPROBE
#include "wkn6adopt_choose.h"

int main(void)
{
    assert(!wkN6CallerHasRoom(0x500f, 0x10, WK_N6_CALLER_ROOM_MIN));
    assert(wkN6CallerHasRoom(0x5010, 0x10, WK_N6_CALLER_ROOM_MIN));
    assert(wkN6CallerHasRoom(0x73e0, 0x10, WK_N6_CALLER_ROOM_MIN));
    assert(!wkN6CallerHasRoom(0x73e0, 0, WK_N6_CALLER_ROOM_MIN));
    assert(!wkN6CallerHasRoom(0x73e0, 0x0f, WK_N6_CALLER_ROOM_MIN));
    assert(!wkN6CallerHasRoom(0x5010, 0x5010, WK_N6_CALLER_ROOM_MIN));
    assert(!wkN6CallerHasRoom(0x5010, 0x5011, WK_N6_CALLER_ROOM_MIN));

    assert(!wkN6CallerHasRoom(0x040f, 0x10, WK_N6_VERSION_ROOM_MIN));
    assert(wkN6CallerHasRoom(0x0410, 0x10, WK_N6_VERSION_ROOM_MIN));
    assert(!wkN6CallerHasRoom(0x0410, 0, WK_N6_VERSION_ROOM_MIN));

    assert(wkN6ChooseCallerStack(1, 1, 0x070a));
    assert(!wkN6ChooseCallerStack(1, 0, 0x0800));
    assert(wkN6ChooseCallerStack(0, 0, 0x0800));
    assert(!wkN6ChooseCallerStack(0, 1, 0x0008));
    assert(!wkN6ChooseCallerStack(0, 0, 0x070a));
    assert(!wkN6ChooseCallerStack(0, 0, 0x0a07));

    /* Me install's entry and top, with a valid caller and selector limit. */
    assert(wkN6ProbeBound(0x73e0, 0x73fe, 0x10, 0, 0x7fff) == 0x7fff);
    assert(wkN6ProbeBound(0x73e0, 0x73fe, 0x10, 0x7fe0, 0x7fff) == 0x7fe0);
    assert(!wkN6ProbeBound(0x73e0, 0x73fe, 0x10, 0, 0x73fd));
    assert(!wkN6ProbeBound(0x73e0, 0x73fe, 0x0f, 0, 0x7fff));
    assert(!wkN6ProbeBound(0x73e0, 0x73fe, 0x10, 0x8000, 0x7fff));
    assert(!wkN6ProbeBound(0x50, 0x70, 0x10, 0, 0x7fff));

    /* Network control panel reinstall with no selected driver. */
    assert(wkN6PrivateStub("WK6R0001.SYS"));
    assert(wkN6PrivateStub("wk6r9999.sys"));
    assert(wkN6PrivateStub("WK510002.SYS"));
    assert(!wkN6PrivateStub("WKN6R.SYS"));
    assert(!wkN6PrivateStub("WK6R001.SYS"));
    assert(!wkN6PrivateStub("WK6R00A1.SYS"));
    assert(!wkN6PrivateStub("WK6R0001.SYS,X"));
    assert(!wkN6PrivateStub("WK6R0001.VXD"));
    assert(!wkN6PrivateStub("WK520001.SYS"));
    assert(!wkN6PrivateStub("rtwlanu.sys"));
    assert(!wkN6PrivateStub(""));
    /* A fresh Me key: every state value absent, plain binding values. */
    assert(wkN6ValueState(2) == WK_N6_KEY_CLEAN);
    assert(wkN6ValueState(0) == WK_N6_KEY_ADOPTED);
    assert(wkN6ValueState(234) == WK_N6_KEY_ADOPTED);
    assert(wkN6ValueState(3) == WK_N6_KEY_UNKNOWN);
    assert(wkN6ValueState(1011) == WK_N6_KEY_UNKNOWN);
    assert(wkN6KeyFold(WK_N6_KEY_CLEAN, WK_N6_KEY_CLEAN) == WK_N6_KEY_CLEAN);
    assert(wkN6KeyFold(WK_N6_KEY_CLEAN, WK_N6_KEY_UNKNOWN) == WK_N6_KEY_UNKNOWN);
    assert(wkN6KeyFold(WK_N6_KEY_UNKNOWN, WK_N6_KEY_CLEAN) == WK_N6_KEY_UNKNOWN);
    assert(wkN6KeyFold(WK_N6_KEY_UNKNOWN, WK_N6_KEY_ADOPTED) == WK_N6_KEY_ADOPTED);
    assert(wkN6KeyFold(WK_N6_KEY_ADOPTED, WK_N6_KEY_UNKNOWN) == WK_N6_KEY_ADOPTED);
    assert(wkN6KeyFold(WK_N6_KEY_ADOPTED, WK_N6_KEY_CLEAN) == WK_N6_KEY_ADOPTED);
    /* In place: 98 SE Found New Hardware (MSGSRV32, ESP off the TIB). */
    assert(wkN6InPlaceChoice(0, 0, 12800, 1, 0, 1));
    /* Me Found New Hardware: another image, 49176 bytes measured. */
    assert(wkN6InPlaceChoice(1, 49176, 12800, 1, 0, 0));
    assert(wkN6InPlaceChoice(1, 12800, 12800, 1, 0, 0));
    assert(!wkN6InPlaceChoice(1, 12799, 12800, 1, 0, 0));
    assert(!wkN6InPlaceChoice(1, 12799, 12800, 1, 0, 1));
    /* RUNDLL32 always defers, measured or not. */
    assert(!wkN6InPlaceChoice(1, 49176, 12800, 1, 1, 0));
    assert(!wkN6InPlaceChoice(0, 0, 12800, 1, 1, 0));
    /* No measured room and not MSGSRV32, or no image: defer. */
    assert(!wkN6InPlaceChoice(0, 0, 12800, 1, 0, 0));
    assert(!wkN6InPlaceChoice(1, 49176, 12800, 0, 0, 0));
    assert(wkN6PlainImage("rtwlanu.sys"));
    assert(wkN6PlainImage("netw5v32.sys"));
    assert(wkN6PlainImage("Net-RT_8187.SYS"));
    assert(!wkN6PlainImage(""));
    assert(!wkN6PlainImage(".sys"));
    assert(!wkN6PlainImage("a..b.sys"));
    assert(!wkN6PlainImage(".ab.sys"));
    assert(!wkN6PlainImage("rtwlanu.vxd"));
    assert(!wkN6PlainImage("a\\rtwlanu.sys"));
    assert(!wkN6PlainImage("a.sys,b.sys"));
    assert(!wkN6PlainImage("a b.sys"));
    assert(!wkN6PlainImage("WK6R0001.SYS"));
    assert(!wkN6PlainImage("wk510002.sys"));
    assert(!wkN6PlainImage("WKN6R.SYS"));
    assert(!wkN6PlainImage("wkn51r.sys"));
    assert(wkN6AdoptedBinding("WK6R0001.SYS", "wk6r0001.sys"));
    assert(!wkN6AdoptedBinding("WK6R0001.SYS", "WK6R0002.SYS"));
    assert(!wkN6AdoptedBinding("WK6R0001.SYS", "rtwlanu.sys"));
    assert(!wkN6AdoptedBinding("rtwlanu.sys", "rtwlanu.sys"));
    assert(!wkN6AdoptedBinding("", ""));
    assert(wkN6KeepOwned("WK6R0001.SYS", "WK6R0001.SYS", 1, 1, "0001"));
    assert(wkN6KeepOwned("WK6R0001.SYS", "WK6R0001.SYS", 1, 0, NULL));
    assert(!wkN6KeepOwned("WK6R0001.SYS", "WK6R0001.SYS", 0, 1, "0001"));
    assert(!wkN6KeepOwned("WK6R0001.SYS", "WK6R0001.SYS", 0, 0, NULL));
    assert(!wkN6KeepOwned("WK6R0001.SYS", "WK6R0001.SYS", 1, 1, "0002"));
    assert(!wkN6KeepOwned("WK6R0001.SYS", "WK6R0001.SYS", 1, 1, NULL));
    assert(!wkN6KeepOwned("WK6R0001.SYS", "rtwlanu.sys", 1, 0, NULL));
    assert(wkN6KeepOwned("WK510003.SYS", "wk510003.sys", 1, 1, "0003"));
    /* The INF's AddReg rewrote DeviceVxDs and DevLoader; NTMPDriver kept. */
    assert(wkN6KeepValue(1, "WK6R0001.SYS", "rtwlanu.sys"));
    assert(wkN6KeepValue(1, "*ndis,*ntkern,*ndis", "*ndis"));
    assert(!wkN6KeepValue(1, "WK6R0001.SYS", "WK6R0001.SYS"));
    assert(!wkN6KeepValue(1, "WK6R0001.SYS", "wk6r0001.sys"));
    assert(wkN6KeepValue(0, "WK6R0001.SYS", ""));

    puts("wkn6adopt stack choice: caller room, version fallback, probe bounds and reinstall keep passed");
    return 0;
}
