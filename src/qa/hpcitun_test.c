/* Exercise the host's actual tunnel IOCTL, BAR callbacks and publication
 * commit against PCI ports, a simulated interrupt flag and a spinlock.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../host/htree.h"
#include "../include/wkpcipub.h"

typedef unsigned int ULONG;
typedef int BOOLEAN, NTSTATUS, KIRQL, KSPIN_LOCK;
typedef unsigned char UCHAR, *PUCHAR;
typedef unsigned short USHORT;
typedef void *PVOID, *PCM_RESOURCE_LIST;
typedef ULONG *PULONG;

#define TRUE 1
#define FALSE 0
#define STATUS_SUCCESS 0
#define STATUS_INVALID_DEVICE_STATE (-1)
#define STATUS_NOT_FOUND (-2)
#define STATUS_NOT_SUPPORTED (-3)
#define STATUS_INVALID_DEVICE_REQUEST (-4)
#define STATUS_DEVICE_BUSY (-5)
#define STATUS_INVALID_PARAMETER (-6)
#define NT_SUCCESS(status) ((status) >= 0)
#define WH_MAX_PDOS 4

typedef struct Device {
    struct WH_PDO *DeviceExtension;
    struct Device *AttachedDevice;
} *PDEVICE_OBJECT;
typedef struct WH_PDO {
    ULONG Bus, Slot, Function, Index, UsbId, UsbFunction;
    ULONG TunnelGrant, TunnelIdentity, PublishedGrant, ResourceBytes;
    WH_PUB_ENTRY Pub;
    struct WH_PDO *Bridge;
    PVOID Node;
    PCM_RESOURCE_LIST Raw, Translated;
    PDEVICE_OBJECT Self;
    UCHAR Config[256];
} WH_PDO;

static WH_PDO root, other, child;
static struct Device rootDevice, otherDevice, childDevice;
static PDEVICE_OBJECT pdos[WH_MAX_PDOS];
static BOOLEAN reserved[WH_MAX_PDOS], mech1Works;
static KSPIN_LOCK publicationLock;
static ULONG nextTunnelGrant;
static WH_U32 pubQueued;
static ULONG interrupts = 1, cf8 = 0x12345678;
static ULONG portCalls, halCalls, writes, lastWidth, lastOffset;
static BOOLEAN sizingBar;
static UCHAR upstream[256], alternate[256], downstream[256];
static WK_PCI_TUNNEL caller;

static ULONG locationOf(ULONG bus, ULONG slot, ULONG function)
{
    return (bus << 8) | (slot << 3) | function;
}

static void KeAcquireSpinLock(KSPIN_LOCK *lock, KIRQL *old)
{
    assert(interrupts && !*lock);
    *old = 0;
    *lock = 1;
}

static void KeReleaseSpinLock(KSPIN_LOCK *lock, KIRQL old)
{
    assert(interrupts && *lock && !old);
    *lock = 0;
}

static ULONG WkCcSaveDisable(void)
{
    ULONG saved = interrupts;
    assert(!publicationLock);
    interrupts = 0;
    return saved;
}

static void WkCcRestore(ULONG flags)
{
    assert(!interrupts);
    assert(!flags || !sizingBar);
    interrupts = flags;
}

static void WhCopy(void *dst, const void *src, ULONG length)
{
    if (dst == caller.Data || src == caller.Data || src == &caller || dst == &caller)
        assert(interrupts && !publicationLock);
    memcpy(dst, src, length);
}

static void WhLog(const char *format, ...)
{
    (void)format;
    assert(interrupts && !publicationLock);
}

static UCHAR *spaceAt(void)
{
    ULONG location = (cf8 >> 8) & 0xffff;
    if (location == locationOf(2, 1, 0)) return upstream;
    if (location == locationOf(2, 2, 0)) return alternate;
    if (location == locationOf(4, 0, 0)) return downstream;
    return NULL;
}

static ULONG readPort(USHORT port, ULONG width)
{
    UCHAR *space;
    ULONG value = 0, offset;
    assert(!interrupts && !publicationLock);
    ++portCalls;
    if (port == 0xcf8) return cf8;
    space = spaceAt();
    if (!space) return 0xffffffff;
    offset = (cf8 & 0xfc) + port - 0xcfc;
    if (space == downstream && offset == 0x10 && sizingBar) return 0xfffff000;
    memcpy(&value, space + offset, width);
    return value;
}

static void writePort(USHORT port, ULONG width, ULONG value)
{
    UCHAR *space;
    ULONG offset;
    assert(!interrupts && !publicationLock);
    if (port == 0xcf8) {
        cf8 = value;
        return;
    }
    space = spaceAt();
    assert(space);
    offset = (cf8 & 0xfc) + port - 0xcfc;
    lastOffset = offset;
    lastWidth = width;
    ++writes;
    if (space == downstream && offset >= 0x10 && offset <= 0x24 && width == 4) {
        if (value == 0xffffffff) {
            if (offset == 0x10) sizingBar = TRUE;
            return;
        }
        if (offset == 0x10) sizingBar = FALSE;
    }
    memcpy(space + offset, &value, width);
}

static UCHAR WkCcInByte(USHORT port) { return (UCHAR)readPort(port, 1); }
static USHORT WkCcInWord(USHORT port) { return (USHORT)readPort(port, 2); }
static ULONG WkCcInDword(USHORT port) { return readPort(port, 4); }
static void WkCcOutByte(USHORT port, UCHAR value) { writePort(port, 1, value); }
static void WkCcOutWord(USHORT port, USHORT value) { writePort(port, 2, value); }
static void WkCcOutDword(USHORT port, ULONG value) { writePort(port, 4, value); }

static ULONG configRead(ULONG bus, ULONG device, ULONG function, PVOID buffer,
                        ULONG offset, ULONG length)
{
    (void)bus; (void)device; (void)function; (void)buffer; (void)offset; (void)length;
    ++halCalls;
    return 0;
}

static ULONG configWrite(ULONG bus, ULONG device, ULONG function, PVOID buffer,
                         ULONG offset, ULONG length)
{
    return configRead(bus, device, function, buffer, offset, length);
}

#include "../host/hpcitun.h"

static void setRegister(UCHAR *space, ULONG offset, ULONG value)
{
    memcpy(space + offset, &value, 4);
}

static ULONG getRegister(const UCHAR *space, ULONG offset)
{
    ULONG value;
    memcpy(&value, space + offset, 4);
    return value;
}

static void prepare(ULONG op, ULONG grant, ULONG offset, ULONG length)
{
    memset(&caller, 0, sizeof(caller));
    caller.Size = sizeof(caller);
    caller.Version = WK_PCI_TUNNEL_VERSION;
    caller.Operation = op;
    caller.Grant = grant;
    caller.Bus = 4;
    caller.Offset = offset;
    caller.Length = length;
}

static NTSTATUS request(WH_PDO *bridge)
{
    NTSTATUS status = tunnelRequest(bridge, &caller, sizeof(caller));
    assert(interrupts && !publicationLock && cf8 == 0x12345678);
    return status;
}

int main(void)
{
    WH_PUB_LOCATION at = { &root, 0, 4, 0, 0 };
    WH_PUB_BAR bars[6];
    WH_U32 count;
    ULONG grant, value, before;
    KIRQL old;
    rootDevice.DeviceExtension = &root;
    otherDevice.DeviceExtension = &other;
    childDevice.DeviceExtension = &child;
    root.Self = pdos[0] = &rootDevice;
    other.Self = pdos[1] = &otherDevice;
    child.Self = &childDevice;
    root.Bus = other.Bus = 2;
    root.Slot = 1;
    other.Slot = 2;
    child.Bus = 4;
    child.Index = 2;
    setRegister(upstream, 0, 0x12348086);
    setRegister(upstream, 0x18, 0x00280402);
    upstream[0x0e] = 1;
    memcpy(root.Config, upstream, sizeof(upstream));
    memcpy(alternate, upstream, sizeof(upstream));
    memcpy(other.Config, alternate, sizeof(alternate));
    setRegister(downstream, 0, 0x56788086);
    setRegister(downstream, 4, 0x80000000);

    assert(sizeof(caller) == 296);
    prepare(WK_PCI_TUNNEL_ACQUIRE, 0, 0, 0);
    assert(request(&root) == STATUS_NOT_SUPPORTED && !portCalls);
    mech1Works = TRUE;
    assert(request(&root) == STATUS_SUCCESS && caller.Grant);
    grant = caller.Grant;
    assert(request(&root) == STATUS_DEVICE_BUSY);
    assert(request(&other) == STATUS_DEVICE_BUSY);

    prepare(WK_PCI_TUNNEL_WRITE, grant, 4, 2);
    caller.Data[0] = 0x06;
    assert(request(&root) == STATUS_SUCCESS && caller.Moved == 2);
    assert(writes == 1 && lastOffset == 4 && lastWidth == 2);
    assert(getRegister(downstream, 4) == 0x80000006);
    prepare(WK_PCI_TUNNEL_WRITE, grant, 0x18, 4);
    setRegister(caller.Data, 0, 0x00060504);
    assert(request(&root) == STATUS_SUCCESS && caller.Moved == 4);
    prepare(WK_PCI_TUNNEL_READ, grant, 0x19, 2);
    assert(request(&root) == STATUS_SUCCESS && caller.Moved == 2);
    assert(caller.Data[0] == 5 && caller.Data[1] == 6 && !halCalls);

    before = writes;
    prepare(WK_PCI_TUNNEL_WRITE, grant, 0x18, 4);
    caller.Bus = 0x29;
    assert(request(&root) == STATUS_NOT_FOUND && !caller.Moved && writes == before);
    prepare(WK_PCI_TUNNEL_WRITE, grant, 0x18, 4);
    caller.Device = 1;
    assert(request(&root) == STATUS_SUCCESS && !caller.Moved && writes == before);
    prepare(WK_PCI_TUNNEL_READ, grant, 0, 4);
    caller.Device = 1;
    assert(request(&root) == STATUS_SUCCESS && caller.Moved == 4);
    assert(getRegister(caller.Data, 0) == 0xffffffff);
    setRegister(upstream, 0x18, 0x00030302);
    assert(request(&root) == STATUS_NOT_FOUND && !caller.Moved);
    setRegister(upstream, 0x18, 0x00280402);
    setRegister(upstream, 0, 0x56788086);
    assert(request(&root) == STATUS_INVALID_DEVICE_STATE && !caller.Moved);
    setRegister(upstream, 0, 0x12348086);

    at.Grant = grant;
    setRegister(downstream, 0x18, 0);
    setRegister(downstream, 0x10, 0x10000000);
    assert(!pubBars(&at, bars, &count) && count == 1);
    assert(bars[0].Base == 0x10000000 && bars[0].Length == 4096);
    assert(interrupts && !sizingBar && getRegister(downstream, 0x10) == 0x10000000);

    /* Release wins after preparation. Even a new grant must not let a PDO
     * prepared for the old grant into the table. */
    reserved[child.Index] = TRUE;
    prepare(WK_PCI_TUNNEL_RELEASE, grant, 0, 0);
    assert(request(&root) == STATUS_SUCCESS);
    KeAcquireSpinLock(&publicationLock, &old);
    assert(commitPublication(&at, &child, TRUE, NULL, NULL, 0) == WK_PCIPUB_WHY_BRIDGE);
    KeReleaseSpinLock(&publicationLock, old);
    prepare(WK_PCI_TUNNEL_ACQUIRE, 0, 0, 0);
    assert(request(&root) == STATUS_SUCCESS && caller.Grant != grant);
    KeAcquireSpinLock(&publicationLock, &old);
    assert(commitPublication(&at, &child, TRUE, NULL, NULL, 0) == WK_PCIPUB_WHY_BRIDGE);
    assert(!pdos[child.Index] && !pubQueued && !child.PublishedGrant);
    at.Grant = caller.Grant;
    assert(!commitPublication(&at, &child, TRUE, NULL, NULL, 0));
    assert(pdos[child.Index] == &childDevice && !reserved[child.Index]);
    KeReleaseSpinLock(&publicationLock, old);

    prepare(WK_PCI_TUNNEL_RELEASE, at.Grant, 0, 0);
    assert(request(&root) == STATUS_DEVICE_BUSY);
    KeAcquireSpinLock(&publicationLock, &old);
    assert(!WhPubStep(&child.Pub, WH_PUB_TAKE, &pubQueued));
    assert(!WhPubStep(&child.Pub, WH_PUB_INSTALL, &pubQueued));
    assert(!WhPubStep(&child.Pub, WH_PUB_WITHDRAW, &pubQueued));
    assert(!WhPubStep(&child.Pub, WH_PUB_TAKE_WITHDRAW, &pubQueued));
    KeReleaseSpinLock(&publicationLock, old);
    assert(pdoConfig(&child, &value, 0, 4, FALSE) == 4 && value == 0x56788086);
    assert(request(&root) == STATUS_DEVICE_BUSY);
    KeAcquireSpinLock(&publicationLock, &old);
    assert(!WhPubStep(&child.Pub, WH_PUB_RELEASED, &pubQueued));
    KeReleaseSpinLock(&publicationLock, old);
    assert(!pdoConfig(&child, &value, 0, 4, FALSE));
    setRegister(upstream, 0, 0xffffffff);
    assert(request(&root) == STATUS_SUCCESS && !root.TunnelGrant);
    assert(!halCalls);
    puts("PCI tunnel request, BAR and publication integration passed");
    return 0;
}
