/* HOSTCTL nodekey: asks WDMHOST for the registry key of a node and prints
 * the answers (design record 0188, section 5.3).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef HOSTCTL_NODEKEY_H
#define HOSTCTL_NODEKEY_H

/* The caller supplies the stream, string and allocation declarations from
 * its runtime. */
#include "../include/wkhostinv.h"
#include "../include/wkhostkey.h"

enum { HC_KEY_BAD, HC_KEY_RETRY, HC_KEY_FULL };
/* DeviceIoControl's errors for a host without the request. */
enum { HC_KEY_INVALID_FUNCTION = 1, HC_KEY_NOT_SUPPORTED = 50 };
/* What hcNodeKeyAsk returns beside an error of the system. */
enum { HC_KEY_REPLY_BAD = -1, HC_KEY_NO_MEMORY = -2 };

#define HC_KEY_LIMIT 65536UL                /* the largest reply asked for */
#define HC_KEY_ASKS 5
#define HC_KEY_NODES 4096

typedef unsigned long (*HC_KEY_QUERY)(void *context, const WK_HOST_KEY_QUERY *query,
    void *buffer, unsigned long capacity, unsigned long *received);

static int hcNodeKeyEnds(const unsigned short *text, unsigned int chars)
{
    while (chars--) if (!*text++) return 1;
    return 0;
}

/* A reply is either whole, or its 40-byte header when the buffer offered
 * was smaller than Size; anything else is invalid. */
static int hcNodeKeyCheck(const WK_HOST_KEY_REPLY *r, unsigned long received, unsigned long capacity)
{
    if (received < WK_HOST_KEY_PREFIX_SIZE || received > capacity) return HC_KEY_BAD;
    if (r->Version != WK_HOST_KEY_VERSION || r->HeaderSize != WK_HOST_KEY_PREFIX_SIZE ||
        r->Size < sizeof(*r) || r->Size > HC_KEY_LIMIT) return HC_KEY_BAD;
    if (r->Size > capacity) return received == WK_HOST_KEY_PREFIX_SIZE ? HC_KEY_RETRY : HC_KEY_BAD;
    if (received != r->Size) return HC_KEY_BAD;
    if (!hcNodeKeyEnds(r->KeyPath, 160) || !hcNodeKeyEnds(r->DeviceId, 128) ||
        !hcNodeKeyEnds(r->InstanceId, 64) || !hcNodeKeyEnds(r->Service, 64)) return HC_KEY_BAD;
    return HC_KEY_FULL;
}

/* Asks for a node; a host with a longer reply is asked again with its size.
 * Returns 0 with the reply in out, a system error, or HC_KEY_REPLY_BAD or
 * HC_KEY_NO_MEMORY. */
static long hcNodeKeyAsk(HC_KEY_QUERY query, void *context, unsigned int node, WK_HOST_KEY_REPLY *out)
{
    WK_HOST_KEY_QUERY q;
    WK_HOST_KEY_REPLY *reply = out;
    unsigned long capacity = sizeof(*out), received, error;
    long result = HC_KEY_REPLY_BAD;
    int ask, state;
    q.Size = sizeof(q);
    q.Version = WK_HOST_KEY_VERSION;
    q.Node = node;
    for (ask = 0; ask < HC_KEY_ASKS; ++ask) {
        received = 0;
        error = query(context, &q, reply, capacity, &received);
        if (error) { result = (long)error; break; }
        state = hcNodeKeyCheck(reply, received, capacity);
        if (state == HC_KEY_FULL) {
            if (reply != out) memcpy(out, reply, sizeof(*out));
            result = 0;
            break;
        }
        if (state != HC_KEY_RETRY) break;
        capacity = reply->Size;
        if (reply != out) free(reply);
        reply = malloc(capacity);
        if (!reply) return HC_KEY_NO_MEMORY;
    }
    if (reply != out) free(reply);
    return result;
}

/* A string of the reply in ASCII that can be turned back: every unit but a
 * printable one other than '%' is '%' and four hex digits. For the machine
 * rows a space is one of those too, a "-" stands for an empty string and a
 * hyphen is always %002D. Returns the end. */
static char *hcNodeKeyText(char *out, const unsigned short *text, unsigned int chars, int machine)
{
    unsigned int i;
    if (machine && !text[0]) *out++ = '-';
    for (i = 0; i < chars && text[i]; ++i) {
        unsigned int c = text[i];
        if (c > 0x7e || c < 0x20 || c == '%' || (machine && (c == ' ' || c == '-')))
            out += sprintf(out, "%%%04X", c);
        else *out++ = (char)c;
    }
    *out = 0;
    return out;
}

#define HC_KEY_LINE 2400                    /* 416 units of five characters, and the numbers */

static int hcNodeKeyLine(char *line, const WK_HOST_KEY_REPLY *r, int machine)
{
    static const char *const results[] = { "live", "no key", "gone", "absent" };
    static const char *const states[] = { "unclaimed", "added", "started", "stopped",
                                          "surprise-removed", "removed", "failed", "no driver" };
    static const char *const kinds[] = { "unknown", "PCI function", "USB device", "USB function", "child" };
    char *p = line;
    if (machine) {
        p += sprintf(p, "K\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t", r->Node, r->NextNode, r->ParentNode,
                     r->Result, r->State, r->Kind, r->Flags);
        p = hcNodeKeyText(p, r->KeyPath, 160, 1);
        *p++ = '\t';
        p = hcNodeKeyText(p, r->DeviceId, 128, 1);
        *p++ = '\t';
        p = hcNodeKeyText(p, r->InstanceId, 64, 1);
        *p++ = '\t';
        p = hcNodeKeyText(p, r->Service, 64, 1);
    } else {
        p += sprintf(p, "node %u: %s", r->Node, r->Result < sizeof(results) / sizeof(results[0]) ?
                     results[r->Result] : "unknown");
        if (r->Result != WK_HOST_KEY_ABSENT) {
            p += sprintf(p, ", %s, %s, service ",
                         r->State < sizeof(states) / sizeof(states[0]) ? states[r->State] : "unknown",
                         r->Kind < sizeof(kinds) / sizeof(kinds[0]) ? kinds[r->Kind] : "unknown");
            p = r->Service[0] ? hcNodeKeyText(p, r->Service, 64, 0) : p + sprintf(p, "none");
            p += sprintf(p, ", device ");
            p = hcNodeKeyText(p, r->DeviceId, 128, 0);
            if (r->InstanceId[0]) {
                p += sprintf(p, " [");
                p = hcNodeKeyText(p, r->InstanceId, 64, 0);
                *p++ = ']';
            }
            if (r->KeyPath[0]) {
                p += sprintf(p, ", key Devices\\");
                p = hcNodeKeyText(p, r->KeyPath, 160, 0);
            }
            if (r->Flags & WK_HOST_KEY_ATTACHMENT) p += sprintf(p, " (for this attachment)");
        }
    }
    *p++ = '\n';
    *p = 0;
    return (int)(p - line);
}

static int hcNodeKeyWrite(FILE *out, const WK_HOST_KEY_REPLY *r, int machine)
{
    static char line[HC_KEY_LINE];
    size_t length = (size_t)hcNodeKeyLine(line, r, machine);
    return fwrite(line, 1, length, out) == length;
}

static int hcNodeKeyFailed(FILE *err, long error)
{
    if (error == HC_KEY_INVALID_FUNCTION || error == HC_KEY_NOT_SUPPORTED) {
        fprintf(err, "nodekey: this driver host does not give node keys\n");
        return 2;
    }
    if (error == HC_KEY_REPLY_BAD) fprintf(err, "nodekey: invalid reply\n");
    else if (error == HC_KEY_NO_MEMORY) fprintf(err, "nodekey: out of memory\n");
    else fprintf(err, "nodekey: query failed, error %ld\n", error);
    return 1;
}

/* One node, or every node when "all": the exit code. */
static int hcNodeKeyRun(FILE *out, FILE *err, HC_KEY_QUERY query, void *context, int all,
                        unsigned int node, int machine)
{
    static WK_HOST_KEY_REPLY r;
    unsigned int printed;
    long error = hcNodeKeyAsk(query, context, all ? WK_HOST_KEY_FIRST : node, &r);
    if (error) return hcNodeKeyFailed(err, error);
    if (!all) {
        if (!hcNodeKeyWrite(out, &r, machine)) return 1;
        return r.Result == WK_HOST_KEY_ABSENT;
    }
    /* The first reply is of no node: it only names the first one. */
    if (r.NextNode == WK_HOST_KEY_NONE) {
        if (!machine) fprintf(out, "no hosted nodes\n");
        return 0;
    }
    for (printed = 0; r.NextNode != WK_HOST_KEY_NONE; ++printed) {
        if (printed && r.NextNode <= node) {
            fprintf(err, "nodekey: the host gave a node number out of order\n");
            return 1;
        }
        if (printed == HC_KEY_NODES) {
            fprintf(err, "nodekey: stopped after %d nodes\n", HC_KEY_NODES);
            return 1;
        }
        node = r.NextNode;
        error = hcNodeKeyAsk(query, context, node, &r);
        if (error) return hcNodeKeyFailed(err, error);
        if (!hcNodeKeyWrite(out, &r, machine)) return 1;
    }
    return 0;
}

#endif
