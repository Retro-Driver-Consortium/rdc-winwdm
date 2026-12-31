/* The registry key of a hosted bus driver's child (design record 0216,
 * section 2): keyHolder, placeKey, ownKey and childKey of hbus.c, extracted
 * by hbus_childkey_test.py, over htree.c, a tree and a registry of the
 * test's own. FTDI's adapters are named as ftdibus.sys 2.06 names its port:
 * by what the adapter's SymbolicName has after its 26th character.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include HTREE

#define TRUE 1
#define FALSE 0
#define NT_SUCCESS(status) ((status) >= 0)

typedef unsigned char BOOLEAN, KIRQL;
typedef unsigned short WCHAR, *PWCHAR;
typedef const unsigned short *PCWSTR;
typedef unsigned int ULONG;
typedef size_t SIZE_T;
typedef int KSPIN_LOCK;
typedef struct WH_NODE {
    struct WH_NODE *Parent, *NextAll;
    ULONG Number, State;
    unsigned char Wait;
    BOOLEAN HaveCaps, Reported;
    void *HostPdo;
    struct { ULONG UniqueID, Address; } Caps;
    WCHAR DeviceId[128], InstanceId[64], KeyPath[160];
} WH_NODE;
enum { WH_WAIT_SUBTREE = 1, WH_WAIT_BELOW };         /* host.h's */
enum { WH_NODE_ADDED, WH_NODE_STARTED, WH_NODE_STOPPED, WH_NODE_SURPRISE, WH_NODE_REMOVED };

static int checks, failures;
static void check(int ok, const char *name, int line)
{
    ++checks;
    if (ok) return;
    ++failures;
    printf("FAIL %s (line %d)\n", name, line);
}
#define CHECK(ok, name) check((ok) != 0, name, __LINE__)

static KSPIN_LOCK treeLock;
static int held;
static void KeAcquireSpinLock(KSPIN_LOCK *lock, KIRQL *old) { (void)lock; *old = 0; CHECK(!held++, "the tree's lock taken once"); }
static void KeReleaseSpinLock(KSPIN_LOCK *lock, KIRQL old) { (void)lock; (void)old; --held; }

static SIZE_T WhWcsLen(PCWSTR s) { SIZE_T n = 0; while (s[n]) ++n; return n; }
static void WhWcsCopy(PWCHAR out, PCWSTR in, SIZE_T capacity)
{
    SIZE_T n = 0;
    while (in[n] && n + 1 < capacity) { out[n] = in[n]; ++n; }
    out[n] = 0;
}
static void WhWcsAppend(PWCHAR out, PCWSTR in, SIZE_T capacity)
{ SIZE_T n = WhWcsLen(out); WhWcsCopy(out + n, in, capacity - n); }
static void WhWcsAppendHex(PWCHAR out, ULONG value, int digits, SIZE_T capacity)
{
    WCHAR text[2] = { 0, 0 };
    while (digits--) { text[0] = (WCHAR)"0123456789ABCDEF"[value >> (4 * digits) & 15]; WhWcsAppend(out, text, capacity); }
}
static void WhWcsAppendDec(PWCHAR out, ULONG value, SIZE_T capacity)
{
    WCHAR text[2] = { 0, 0 };
    if (value > 9) WhWcsAppendDec(out, value / 10, capacity);
    text[0] = (WCHAR)('0' + value % 10);
    WhWcsAppend(out, text, capacity);
}
static void appendHex8(PWCHAR out, ULONG value, ULONG capacity) { WhWcsAppendHex(out, value, 8, capacity); }
static void WhLog(const char *format, ...) { (void)format; }

/* The registry: the names of the keys below Devices. A key is made when its
 * device is started, so every node of the tree has one. */
static WCHAR keys[64][160];
static int keyCount;
static BOOLEAN WhDeviceKeyExists(PCWSTR name)
{
    int i;
    CHECK(!held, "no registry under the tree's lock");
    for (i = 0; i < keyCount; ++i) if (WhIdEqual(keys[i], name)) return TRUE;
    return FALSE;
}

static WH_NODE nodes[32], *allNodes;
static int nodeCount;
static void WhNodePublishKey(WH_NODE *n, PCWSTR key)
{
    WhWcsCopy(n->KeyPath, key, 160);
    if (!WhDeviceKeyExists(key)) WhWcsCopy(keys[keyCount++], key, 160);
}

#include "hbus_childkey_under_test.h"

/* ------------------------------------------------------------ the cases */
static void restart(void) { nodeCount = 0; allNodes = NULL; }
static void fresh(void) { restart(); keyCount = 0; }

static WH_NODE *add(WH_NODE *parent, PCWSTR id, PCWSTR instance, int unique, ULONG address)
{
    WH_NODE *n = &nodes[nodeCount++], **at;
    memset(n, 0, sizeof(*n));
    n->Parent = parent;
    n->Number = (ULONG)nodeCount;
    n->State = WH_NODE_STARTED;
    n->HaveCaps = n->Reported = TRUE;
    n->Caps.UniqueID = unique;
    n->Caps.Address = address;
    WhWcsCopy(n->DeviceId, id, 128);
    WhWcsCopy(n->InstanceId, instance, 64);
    for (at = &allNodes; *at; at = &(*at)->NextAll) ;
    *at = n;
    childKey(n);
    return n;
}

static WH_NODE *hub(PCWSTR path) { return add(NULL, L"USB\\RDCUEHCI_HUB", path, 1, 1); }
static WH_NODE *usb(WH_NODE *parent, PCWSTR serial, ULONG port)
{
    static WCHAR number[2];
    number[0] = (WCHAR)('0' + port);
    return add(parent, L"USB\\VID_0403&PID_6001", serial ? serial : number, serial != NULL, port);
}

/* The port of an FTDI adapter; SYMBOLIC: the host wrote SymbolicName. */
static WH_NODE *port(WH_NODE *adapter, int symbolic)
{
    WCHAR name[WH_SYMBOLIC_NAME_CHARS], id[128] = L"FTDIBUS\\VID_0403+PID_6001+";
    ULONG i, n = 26;
    if (symbolic) {
        CHECK(WhUsbSymbolicName(adapter->DeviceId, adapter->KeyPath, name, WH_SYMBOLIC_NAME_CHARS) > 26, "each adapter has a SymbolicName");
        for (i = 26; i < 58 && name[i] != '#'; ++i) id[n++] = name[i];
        id[n] = 0;
    }
    return add(adapter, id, L"0000", 1, (ULONG)-1);
}

static int is(WH_NODE *n, PCWSTR key) { return WhIdEqual(n->KeyPath, key) && WhWcsLen(n->KeyPath) == WhWcsLen(key); }
static int apart(WH_NODE *a, WH_NODE *b) { return a->KeyPath[0] && b->KeyPath[0] && !WhIdEqual(a->KeyPath, b->KeyPath); }

static void ftdi(void)
{
    WH_NODE *h, *a, *b, *p, *q;
    WCHAR keep[2][160];
    fresh();
    h = hub(L"1");
    a = usb(h, L"FTA00001", 1); b = usb(h, L"FTB00002", 2);
    p = port(a, 1); q = port(b, 1);
    CHECK(is(p, L"FTDIBUS#VID_0403+PID_6001+FTA00001#0000") && is(q, L"FTDIBUS#VID_0403+PID_6001+FTB00002#0000"),
          "a port's key has its adapter's serial number");
    /* The serial number is the port's name in any socket. */
    restart();
    h = hub(L"2");
    CHECK(is(port(usb(h, L"FTA00001", 7), 1), L"FTDIBUS#VID_0403+PID_6001+FTA00001#0000"), "the same key in another socket");

    fresh();
    h = hub(L"1");
    a = usb(h, NULL, 1); b = usb(h, NULL, 2);
    p = port(a, 1); q = port(b, 1);
    CHECK(apart(a, b) && apart(p, q), "two adapters without a serial number");
    CHECK(WhWcsLen(p->KeyPath) == 26 + 10 + 5, "the port's key names the socket");
    WhWcsCopy(keep[0], p->KeyPath, 160);
    WhWcsCopy(keep[1], q->KeyPath, 160);
    restart();
    h = hub(L"1");
    b = usb(h, NULL, 2); q = port(b, 1);
    a = usb(h, NULL, 1); p = port(a, 1);
    CHECK(is(p, keep[0]) && is(q, keep[1]), "the same keys in the other order");
}

/* What a driver's own name for its child leaves out (ftdibus.sys on a two
 * or four port chip, whose serial number it looks for elsewhere). */
static void guard(void)
{
    WH_NODE *h, *a, *b, *p, *q;
    WCHAR keep[160];
    fresh();
    h = hub(L"1");
    a = usb(h, L"A", 1); b = usb(h, L"B", 2);
    p = port(a, 0); q = port(b, 0);
    CHECK(is(p, L"FTDIBUS#VID_0403+PID_6001+#0000"), "the first keeps the plain key");
    CHECK(apart(p, q), "the second has a key of its own");
    WhWcsCopy(keep, q->KeyPath, 160);
    restart();
    h = hub(L"1");
    b = usb(h, L"B", 2); q = port(b, 0);
    a = usb(h, L"A", 1); p = port(a, 0);
    CHECK(is(q, keep) && is(p, L"FTDIBUS#VID_0403+PID_6001+#0000"), "each keeps its key in the other order");
    restart();
    h = hub(L"1");
    b = usb(h, L"B", 2);
    CHECK(is(port(b, 0), keep), "and alone");

    /* Unplugged with a program on it, and plugged in again: the old node
     * waits for the program. */
    fresh();
    h = hub(L"1");
    a = usb(h, L"A", 1);
    a->Wait = WH_WAIT_SUBTREE;
    CHECK(is(usb(h, L"A", 1), L"USB#VID_0403&PID_6001#A"), "a node that waits for its handles holds no key");
    a->Wait = 0;
    nodes[nodeCount - 1].Wait = WH_WAIT_SUBTREE;
    a->State = WH_NODE_SURPRISE;
    CHECK(is(usb(h, L"A", 1), L"USB#VID_0403&PID_6001#A"), "a node that is gone holds no key");

    fresh();
    h = hub(L"1");
    a = usb(h, L"A", 1);
    a->State = WH_NODE_SURPRISE;
    a->Wait = WH_WAIT_BELOW;
    CHECK(apart(a, usb(h, L"A", 2)), "an ejected adapter in its socket keeps its key");
    a->Reported = FALSE;
    CHECK(is(usb(h, L"A", 1), a->KeyPath), "an ejected adapter that is unplugged holds no key");
    fresh();
    h = hub(L"1");
    a = usb(h, L"A", 1);
    a->State = h->State = WH_NODE_SURPRISE;
    a->Wait = WH_WAIT_BELOW;
    h->Wait = WH_WAIT_SUBTREE;
    CHECK(is(usb(hub(L"1"), L"A", 1), a->KeyPath), "an ejected adapter whose hub is unplugged holds no key");
}

/* Adapters of one serial number, as copies of a chip have. */
static void copies(void)
{
    WH_NODE *h, *g, *n[5], *p[5];
    WCHAR keep[2][160];
    int i, j, round;
    fresh();
    for (round = 0; round < 2; ++round) {
        restart();
        h = hub(L"1"); g = hub(L"2");
        n[0] = usb(h, L"SAME", 1); n[1] = usb(h, L"SAME", 2); n[2] = usb(g, L"SAME", 1);
        n[3] = usb(g, L"SAME", 2); n[4] = usb(h, L"SAME", 3);
        for (i = 0; i < 5; ++i) p[i] = port(n[i], 1);
        for (i = 0; i < 5; ++i)
            for (j = 0; j < i; ++j) CHECK(apart(n[i], n[j]) && apart(p[i], p[j]), "copies of one serial number");
        if (!round) { WhWcsCopy(keep[0], n[1]->KeyPath, 160); WhWcsCopy(keep[1], p[1]->KeyPath, 160); }
        else CHECK(is(n[1], keep[0]) && is(p[1], keep[1]), "a copy keeps its key in its socket");
    }
    CHECK(is(n[0], L"USB#VID_0403&PID_6001#SAME"), "the first copy has the plain key");
    restart();
    h = hub(L"1");
    n[1] = usb(h, L"SAME", 2);
    CHECK(is(n[1], keep[0]) && is(port(n[1], 1), keep[1]), "a copy keeps its key in its socket");
    /* The first at one hub, then one copy after the other at the second. */
    fresh();
    h = hub(L"1"); g = hub(L"2");
    usb(h, L"SAME", 1);
    n[1] = usb(g, L"SAME", 1);
    WhWcsCopy(keep[0], n[1]->KeyPath, 160);
    n[1]->State = WH_NODE_SURPRISE;
    n[2] = usb(g, L"SAME", 2);
    CHECK(!WhIdEqual(n[2]->KeyPath, keep[0]), "a copy takes no other socket's key");
    CHECK(is(usb(g, L"SAME", 1), keep[0]), "a copy keeps its key in its socket");
}

/* Children of one parent and one ID whose bus driver tells no place, also
 * with names that fill the key. */
static void placeless(void)
{
    static WCHAR id[128], instance[64];
    WH_NODE *h, *n[12];
    int i, j, k;
    for (i = 0; i < 127; ++i) id[i] = 'D';
    for (i = 0; i < 63; ++i) instance[i] = 'I';
    for (k = 0; k < 2; ++k) {
        fresh();
        h = hub(L"1");
        for (i = 0; i < 12; ++i) n[i] = add(h, k ? id : L"BUS\\CHILD", k ? instance : L"0", 1, (ULONG)-1);
        for (i = 0; i < 12; ++i)
            for (j = 0; j < i; ++j) CHECK(apart(n[i], n[j]), "children with no place told");
    }
}

static void others(void)
{
    WH_NODE *h, *a, *b;
    WCHAR keep[160];
    fresh();
    h = hub(L"1");
    a = usb(h, L"FTA00001", 1);
    CHECK(is(a, L"USB#VID_0403&PID_6001#FTA00001") && is(h, L"USB#RDCUEHCI_HUB#1"), "keys of before stay");
    b = add(h, L"USB\\VID_1A86&PID_7523", L"4", 0, 4);
    WhWcsCopy(keep, L"USB#VID_1A86&PID_7523#", 160);
    appendHex8(keep, WhKeyHash(h->KeyPath), 160);
    WhWcsAppend(keep, L"&4", 160);
    CHECK(is(b, keep), "keys of before stay");
    b = add(h, L"USB\\VID_1A86&PID_7523", L"4", 0, 4);
    CHECK(is(b, keep), "an ID that is not said to be unique is left");
}

int main(void)
{
    ftdi();
    guard();
    copies();
    placeless();
    others();
    CHECK(!held, "the tree's lock released");
    printf("%s: hbus_childkey_test: %d checks, %d failed\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures != 0;
}
