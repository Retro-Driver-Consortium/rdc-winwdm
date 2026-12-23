/* The node key request's form and HOSTCTL nodekey (design record 0188,
 * section 5): the public structures, WhNodeKeyInput and WhNodeKeyFill of the
 * host, and what HOSTCTL accepts, asks again for and prints.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* The altered copies are given by the command line (hostkey_alter.py). */
#ifndef HNODEKEY
#define HNODEKEY "../host/hnodekey.h"
#define NODEKEY "hostctl_nodekey.h"
#endif
#include HNODEKEY
#include "../host/hcontrol.h"
#include NODEKEY

/* CTL_CODE of the Windows 2000 DDK's devioctl.h: FILE_DEVICE_UNKNOWN 0x22,
 * METHOD_BUFFERED 0, FILE_READ_ACCESS 1. */
#define CODE(function, access) ((0x22UL << 16) | ((unsigned long)(access) << 14) | ((unsigned long)(function) << 2))
_Static_assert(WK_IOCTL_HOST_NODE_KEY == CODE(0x912, 1), "the request's code");
_Static_assert(sizeof(WK_HOST_KEY_QUERY) == 12 && sizeof(WK_HOST_KEY_REPLY) == 872, "the sizes");
_Static_assert(offsetof(WK_HOST_KEY_REPLY, KeyPath) == 40 && offsetof(WK_HOST_KEY_REPLY, DeviceId) == 360 &&
               offsetof(WK_HOST_KEY_REPLY, InstanceId) == 616 && offsetof(WK_HOST_KEY_REPLY, Service) == 744, "the strings");
_Static_assert(offsetof(WK_HOST_KEY_REPLY, Result) == 24 && offsetof(WK_HOST_KEY_REPLY, Flags) == 36, "the header");

static int checks, failures;
static void check(int ok, const char *name, int line)
{
    ++checks;
    if (ok) return;
    ++failures;
    printf("FAIL %s (line %d)\n", name, line);
}
#define CHECK(ok, name) check((ok) != 0, name, __LINE__)

static void set(unsigned short *out, const char *text) { do *out++ = (unsigned char)*text; while (*text++); }

static void codes(void)
{
    static const unsigned long others[] = {
        WH_IOCTL_REMOVE, WH_IOCTL_RESTART, WH_IOCTL_RESCAN, WH_IOCTL_EVENTS, WH_IOCTL_EVENTS_LEVEL,
        WH_IOCTL_KMDF_REGISTRY, WK_IOCTL_HOST_CONTROLLERS, WK_IOCTL_HOST_CONTROLLERS_V2
    };
    unsigned i;
    for (i = 0; i < sizeof(others) / sizeof(others[0]); ++i)
        CHECK(((others[i] >> 2) & 0xfff) != 0x912, "no other request has the function");
    for (i = 0x900; i < 0x912; ++i) CHECK(CODE(i, 1) != WK_IOCTL_HOST_NODE_KEY, "no other request has the function");
}

static WH_NODE_KEY_SNAPSHOT snapshot(unsigned state)
{
    WH_NODE_KEY_SNAPSHOT s;
    memset(&s, 0, sizeof(s));
    s.Node = 3;
    s.NextNode = 9;
    s.ParentNode = 1;
    s.Found = 1;
    s.State = state;
    s.Function = 1;
    set(s.KeyPath, "KEY");
    set(s.DeviceId, "DEVICE");
    set(s.InstanceId, "INSTANCE");
    set(s.Service, "SERVICE");
    return s;
}

static int is(const unsigned short *text, const char *expected)
{
    while (*text && *text == (unsigned char)*expected) { ++text; ++expected; }
    return !*text && !*expected;
}

static void fills(void)
{
    static const struct { unsigned state, function, result, shown; } states[] = {
        { WK_HOST_USB_ADDED, 1, WK_HOST_KEY_LIVE, WK_HOST_USB_ADDED },
        { WK_HOST_USB_STARTED, 1, WK_HOST_KEY_LIVE, WK_HOST_USB_STARTED },
        { WK_HOST_USB_STARTED, 0, WK_HOST_KEY_LIVE, WK_HOST_USB_NODRIVER },
        { WK_HOST_USB_STOPPED, 1, WK_HOST_KEY_LIVE, WK_HOST_USB_STOPPED },
        { WK_HOST_USB_SURPRISE, 1, WK_HOST_KEY_GONE, WK_HOST_USB_SURPRISE },
        { WK_HOST_USB_REMOVED, 1, WK_HOST_KEY_GONE, WK_HOST_USB_REMOVED },
        { WK_HOST_USB_FAILED, 1, WK_HOST_KEY_LIVE, WK_HOST_USB_FAILED },
        { WK_HOST_USB_NODRIVER, 0, WK_HOST_KEY_LIVE, WK_HOST_USB_NODRIVER }
    };
    static const struct { unsigned pdo, function, usb, kind; } kinds[] = {
        { 0, 0, 0, WK_HOST_KEY_CHILD }, { 1, 0, 0, WK_HOST_KEY_PCI }, { 1, 0, 1, WK_HOST_KEY_USB },
        { 1, 1, 0, WK_HOST_KEY_FUNCTION }, { 1, 1, 1, WK_HOST_KEY_FUNCTION }
    };
    union { WK_HOST_KEY_REPLY r; unsigned char bytes[900]; } u;
    WH_NODE_KEY_SNAPSHOT s;
    unsigned long written;
    unsigned i, j;
    for (i = 0; i < sizeof(states) / sizeof(states[0]); ++i) {
        s = snapshot(states[i].state);
        s.Function = states[i].function;
        memset(&u, 0xa5, sizeof(u));
        CHECK(WhNodeKeyFill(&u, 872, &s, &written) && written == 872, "a whole reply");
        CHECK(u.r.Size == 872 && u.r.Version == 1 && u.r.HeaderSize == 40 && u.r.Node == 3 && u.r.NextNode == 9 && u.r.ParentNode == 1,
              "the header");
        CHECK(u.r.Result == states[i].result && u.r.State == states[i].shown, "the state's result");
        if (states[i].result == WK_HOST_KEY_GONE) CHECK(!u.r.KeyPath[0], "gone node has no key");
        else CHECK(is(u.r.KeyPath, "KEY"), "the key");
        CHECK(is(u.r.DeviceId, "DEVICE") && is(u.r.InstanceId, "INSTANCE") && is(u.r.Service, "SERVICE"), "the node's strings");
        for (j = 0; j < 100; ++j) if (u.r.DeviceId[7 + j] || u.r.KeyPath[4 + j] || u.r.Service[8 + j % 50]) break;
        CHECK(j == 100 && u.bytes[872] == 0xa5, "every byte zeroed");
    }
    for (i = 0; i < sizeof(kinds) / sizeof(kinds[0]); ++i) {
        s = snapshot(WK_HOST_USB_STARTED);
        s.HostPdo = kinds[i].pdo;
        s.UsbFunction = kinds[i].function;
        s.UsbId = kinds[i].usb;
        s.Attachment = i & 1;
        WhNodeKeyFill(&u, 872, &s, &written);
        CHECK(u.r.Kind == kinds[i].kind, "function PDO is FUNCTION");
        CHECK(u.r.Flags == (WK_HOST_KEY_NOCLOBBER | (i & 1 ? WK_HOST_KEY_ATTACHMENT : 0)), "the flags");
    }
    s = snapshot(WK_HOST_USB_ADDED);
    s.KeyPath[0] = 0;
    WhNodeKeyFill(&u, 872, &s, &written);
    CHECK(u.r.Result == WK_HOST_KEY_NOKEY && !u.r.KeyPath[0] && !u.r.KeyPath[1], "no key yet");
    memset(&s, 0, sizeof(s));
    s.Node = 5;
    s.NextNode = s.ParentNode = WK_HOST_KEY_NONE;
    WhNodeKeyFill(&u, 872, &s, &written);
    CHECK(u.r.Result == WK_HOST_KEY_ABSENT && !u.r.Kind && !u.r.State && u.r.Flags == WK_HOST_KEY_NOCLOBBER && !u.r.DeviceId[0], "an absent node");

    s = snapshot(WK_HOST_USB_STARTED);
    memset(&u, 0xa5, sizeof(u));
    CHECK(!WhNodeKeyFill(&u, 39, &s, &written) && !written && u.bytes[0] == 0xa5, "39 bytes get nothing");
    for (i = 40; i <= 871; i += 831) {
        memset(&u, 0xa5, sizeof(u));
        CHECK(WhNodeKeyFill(&u, i, &s, &written) && written == 40 && u.r.Size == 872 && u.r.Result == WK_HOST_KEY_LIVE, "short reply");
        for (j = 40; j < sizeof(u) && u.bytes[j] == 0xa5; ++j) ;
        CHECK(j == sizeof(u), "short reply is header only");
    }
    /* A string that fills its array is ended in the reply's. */
    s = snapshot(WK_HOST_USB_STARTED);
    for (i = 0; i < 160; ++i) s.KeyPath[i] = 'k';
    WhNodeKeyFill(&u, 872, &s, &written);
    CHECK(u.r.KeyPath[158] == 'k' && !u.r.KeyPath[159], "a full string is ended");
}

static void inputs(void)
{
    WK_HOST_KEY_QUERY q[2];
    unsigned int node = 77;
    memset(q, 0, sizeof(q));
    q[0].Size = 12;
    q[0].Version = 1;
    q[0].Node = 4;
    CHECK(WhNodeKeyInput(q, 12, &node) && node == 4, "a request");
    q[0].Size = 24;
    CHECK(WhNodeKeyInput(q, 24, &node) && !WhNodeKeyInput(q, 23, &node), "a longer request");
    q[0].Size = 11;
    CHECK(!WhNodeKeyInput(q, 24, &node), "short input refused");
    q[0].Size = 12;
    CHECK(!WhNodeKeyInput(q, 11, &node) && !WhNodeKeyInput(NULL, 0, &node), "short input refused");
    q[0].Version = 0;
    CHECK(!WhNodeKeyInput(q, 12, &node), "unknown version refused");
    q[0].Version = 2;
    CHECK(!WhNodeKeyInput(q, 12, &node), "unknown version refused");
}

/* ----------------------------------------------------- HOSTCTL's side */
/* A host whose tree has the numbers first, first + step, ... */
static struct {
    unsigned int First, Step, Count, Asked;
    unsigned int ReplySize;                 /* 0: 872 */
    unsigned int HeaderSize;                /* 0: 40 */
    int Growing, Backwards, HeaderOnly, NoNul, Refuse;
    unsigned long Error;
} host;

static unsigned long fakeQuery(void *context, const WK_HOST_KEY_QUERY *query, void *out, unsigned long capacity, unsigned long *received)
{
    static unsigned char bytes[70000];
    WK_HOST_KEY_REPLY *r = (WK_HOST_KEY_REPLY *)bytes;
    WH_NODE_KEY_SNAPSHOT s = snapshot(WK_HOST_USB_STARTED);
    unsigned int size = host.ReplySize ? host.ReplySize : 872, i;
    unsigned long written;
    CHECK(context == &host && query->Size == 12 && query->Version == 1, "the request");
    ++host.Asked;
    if (host.Error) return host.Error;
    if (host.Growing) size += 4 * host.Asked;
    s.Node = query->Node;
    s.NextNode = WK_HOST_KEY_NONE;
    s.Found = 0;
    for (i = 0; i < host.Count; ++i) {
        unsigned int number = host.First + i * host.Step;
        if (number == query->Node) s.Found = 1;
        if ((query->Node == WK_HOST_KEY_FIRST || number > query->Node) && number < s.NextNode) s.NextNode = number;
    }
    if (host.Backwards && query->Node != WK_HOST_KEY_FIRST) s.NextNode = query->Node;
    memset(bytes, 0, sizeof(bytes));
    WhNodeKeyFill(bytes, 872, &s, &written);
    r->Size = size;
    if (host.HeaderSize) r->HeaderSize = host.HeaderSize;
    if (host.NoNul) for (i = 0; i < 160; ++i) r->KeyPath[i] = 'x';
    *received = size > capacity || host.HeaderOnly ? 40 : size;
    memcpy(out, bytes, *received);
    return 0;
}

static char output[1 << 20], errors[4096];

static int run(int all, unsigned int node, int machine)
{
    FILE *out = tmpfile(), *err = tmpfile();
    size_t n;
    int result;
    if (!out || !err) abort();
    host.Asked = 0;
    result = hcNodeKeyRun(out, err, fakeQuery, &host, all, node, machine);
    rewind(out);
    n = fread(output, 1, sizeof(output) - 1, out);
    output[n] = 0;
    rewind(err);
    n = fread(errors, 1, sizeof(errors) - 1, err);
    errors[n] = 0;
    fclose(out);
    fclose(err);
    return result;
}

static int lines(void)
{
    int n = 0;
    const char *p;
    for (p = output; (p = strchr(p, '\n')) != NULL; ++p) ++n;
    return n;
}

static void tree(unsigned int first, unsigned int step, unsigned int count)
{
    memset(&host, 0, sizeof(host));
    host.First = first;
    host.Step = step;
    host.Count = count;
}

static void commands(void)
{
    WK_HOST_KEY_REPLY r;
    tree(0, 1, 0);
    CHECK(run(1, 0, 0) == 0 && !strcmp(output, "no hosted nodes\n") && !errors[0], "an empty tree");
    CHECK(run(1, 0, 1) == 0 && !output[0], "an empty tree");
    tree(3, 4, 5);
    CHECK(run(1, 0, 0) == 0 && lines() == 5 && !errors[0] && strstr(output, "node 3: ") == output && strstr(output, "node 19: "),
          "walk over a tree");
    CHECK(run(0, 7, 0) == 0 && host.Asked == 1 &&
          !strcmp(output, "node 7: live, started, child, service SERVICE, device DEVICE [INSTANCE], key Devices\\KEY\n"), "one node");
    CHECK(run(0, 7, 1) == 0 && !strcmp(output, "K\t7\t11\t1\t0\t2\t4\t1\tKEY\tDEVICE\tINSTANCE\tSERVICE\n"), "a machine row");
    CHECK(run(0, 8, 0) == 1 && !strcmp(output, "node 8: absent\n"), "an absent node exits 1");
    tree(0, 1, 4096);
    CHECK(run(1, 0, 1) == 0 && lines() == 4096 && !errors[0], "exactly 4096 nodes, no truncation");
    tree(0, 1, 4097);
    CHECK(run(1, 0, 1) == 1 && lines() == 4096 && !strcmp(errors, "nodekey: stopped after 4096 nodes\n"), "4097 nodes are cut and told");
    tree(5, 1, 3);
    host.Backwards = 1;
    CHECK(run(1, 0, 0) == 1 && lines() == 1 && !strcmp(errors, "nodekey: the host gave a node number out of order\n"), "a number out of order");

    tree(0, 1, 2);
    host.Error = 1;
    CHECK(run(1, 0, 0) == 2 && !output[0] && !strcmp(errors, "nodekey: this driver host does not give node keys\n"), "an older host");
    host.Error = 50;
    CHECK(run(0, 1, 0) == 2, "an older host");
    host.Error = 170;
    CHECK(run(0, 1, 0) == 1 && !strcmp(errors, "nodekey: query failed, error 170\n"), "a busy host");

    /* Later forms of the reply. */
    tree(0, 1, 2);
    host.ReplySize = 900;
    CHECK(run(0, 1, 0) == 0 && host.Asked == 2 && strstr(output, "key Devices\\KEY\n"), "extended reply read");
    host.ReplySize = 65536;
    CHECK(run(0, 1, 0) == 0 && host.Asked == 2, "extended reply read");
    host.ReplySize = 65540;
    CHECK(run(0, 1, 0) == 1 && !strcmp(errors, "nodekey: invalid reply\n"), "a reply past the limit");
    host.ReplySize = 0;
    host.Growing = 1;
    CHECK(run(0, 1, 0) == 1 && host.Asked == HC_KEY_ASKS && !strcmp(errors, "nodekey: invalid reply\n"), "a size that keeps changing");
    host.Growing = 0;
    host.HeaderOnly = 1;
    CHECK(run(0, 1, 0) == 1 && !output[0], "header-only fit is invalid");
    host.HeaderOnly = 0;
    host.NoNul = 1;
    CHECK(run(0, 1, 0) == 1 && !output[0], "unterminated string is invalid");
    host.NoNul = 0;
    host.HeaderSize = 44;
    CHECK(run(0, 1, 0) == 1 && !output[0], "header size fixed");

    memset(&r, 0, sizeof(r));
    r.Size = 872;
    r.Version = 1;
    r.HeaderSize = 40;
    CHECK(hcNodeKeyCheck(&r, 872, 872) == HC_KEY_FULL && hcNodeKeyCheck(&r, 40, 40) == HC_KEY_RETRY, "the replies told apart");
    CHECK(hcNodeKeyCheck(&r, 40, 872) == HC_KEY_BAD, "header-only fit is invalid");
    CHECK(hcNodeKeyCheck(&r, 39, 872) == HC_KEY_BAD && hcNodeKeyCheck(&r, 871, 872) == HC_KEY_BAD &&
          hcNodeKeyCheck(&r, 873, 872) == HC_KEY_BAD, "any other count is invalid");
    r.Version = 2;
    CHECK(hcNodeKeyCheck(&r, 872, 872) == HC_KEY_BAD, "another version is invalid");
}

/* Turns a machine field back. */
static void decode(const char *field, unsigned short *out)
{
    if (!strcmp(field, "-")) { *out = 0; return; }
    while (*field) {
        unsigned int c = (unsigned char)*field++;
        if (c == '%') {
            char hex[5];
            memcpy(hex, field, 4);
            hex[4] = 0;
            c = (unsigned int)strtoul(hex, NULL, 16);
            field += 4;
        }
        *out++ = (unsigned short)c;
    }
    *out = 0;
}

static void strings(void)
{
    static const unsigned short texts[][8] = {
        { 'K', 0x00e9, 'x', 0 }, { 'K', 0x00e8, 'x', 0 }, { 'a', '%', 'b', 0 }, { 0 }, { '-', 0 }, { 'a', ' ', 0x09, 0x2028, 0 }
    };
    static const char *const fields[] = { "K%00E9x", "K%00E8x", "a%0025b", "-", "%002D", "a%0020%0009%2028" };
    char out[64];
    unsigned short back[16];
    unsigned i;
    CHECK(hcNodeKeyText(out, texts[0], 8, 0) && !strcmp(out, "K%00E9x"), "the readable line's text");
    CHECK(hcNodeKeyText(out, texts[5], 8, 0) && !strcmp(out, "a %0009%2028"), "the readable line's text");
    for (i = 0; i < sizeof(texts) / sizeof(texts[0]); ++i) {
        size_t n = 0;
        hcNodeKeyText(out, texts[i], 8, 1);
        CHECK(!strcmp(out, fields[i]), i < 2 ? "distinct keys print distinct" : i < 3 ? "a percent sign" : "empty and hyphen differ");
        decode(out, back);
        while (texts[i][n]) ++n;
        CHECK(!memcmp(back, texts[i], (n + 1) * sizeof(back[0])), "a field turns back");
    }
    /* The longest line there can be fits. */
    {
        static char line[HC_KEY_LINE + 1];
        WK_HOST_KEY_REPLY r;
        memset(&r, 0xff, sizeof(r));
        r.KeyPath[159] = r.DeviceId[127] = r.InstanceId[63] = r.Service[63] = 0;
        line[HC_KEY_LINE] = 'e';
        CHECK(hcNodeKeyLine(line, &r, 1) < HC_KEY_LINE && line[HC_KEY_LINE] == 'e', "the longest line");
        r.Result = 0;
        CHECK(hcNodeKeyLine(line, &r, 0) < HC_KEY_LINE && line[HC_KEY_LINE] == 'e', "the longest line");
    }
}

int main(void)
{
    codes();
    fills();
    inputs();
    commands();
    strings();
    printf("%s: hostkey_test: %d checks, %d failed\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures != 0;
}
