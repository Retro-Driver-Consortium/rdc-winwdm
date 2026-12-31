/* Pure parts of the driver host's Plug and Play manager (design record 0003):
 * the logic that decides, without calling the kernel, so that it runs in the
 * host tests as it runs in WDMHOST.SYS (src/qa/htree_test.c).
 *
 *   - which hosted driver a device's IDs select, and in what rank;
 *   - the order a PCI scan visits functions in, following bridges to every
 *     bus behind them rather than stopping at bus 3;
 *   - what a base address register pair decodes to, 64-bit BARs included,
 *     and whether NT 3.1 - 4.0 can use it;
 *   - the order a subtree is torn down in, children before parents;
 *   - the answer IoIsWdmVersionAvailable gives.
 *
 * No NT type is used here: the host passes its WCHAR strings as WH_WCHAR,
 * which has WCHAR's 16 bits on both compilers.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_HTREE_H
#define WINWDM_HTREE_H

/* Also read by the user-mode controller, which needs no kernel types. */
#define WH_WDM_MAJOR 1u
#define WH_WDM_MINOR 0x10u
#define WH_WDM_MINOR_OPTED 0x20u
#define WH_LEVEL_NONE 0u
#define WH_LEVEL_10  0x100u
#define WH_LEVEL_105 0x105u
#define WH_LEVEL_110 0x110u
#define WH_LEVEL_120 0x120u
#define WH_LEVEL_600 0x600u
#define WH_LEVEL_HOST (WH_WDM_MAJOR << 8 | WH_WDM_MINOR)

#ifndef WH_LEVEL_CONSTANTS_ONLY
#include "../kernel/wkcc.h"

typedef unsigned short WH_WCHAR;
typedef unsigned int WH_U32;
typedef WK_U64 WH_U64;

/* ------------------------------------------------------------ driver IDs */

#define WH_RANK_NONE 0xffffffffu
#define WH_RANK_COMPATIBLE 0x1000u

WH_U32 WhMultiLength(const WH_WCHAR *multi);   /* characters, both NULs included */
int WhIdEqual(const WH_WCHAR *a, const WH_WCHAR *b);

/* Prefixes are lowercase ASCII. Return the first character after a match. */
static __inline const WH_WCHAR *WhIdSuffix(const WH_WCHAR *id, const char *prefix)
{
    if (!id) return 0;
    for (; *prefix; ++prefix, ++id) {
        WH_WCHAR c = *id;
        if (c >= 'A' && c <= 'Z') c = (WH_WCHAR)(c + ('a' - 'A'));
        if (c != (unsigned char)*prefix) return 0;
    }
    return id;
}

/* The rank of the best of a device's IDs that a driver's list names: the
 * position of a hardware ID, or WH_RANK_COMPATIBLE plus the position of a
 * compatible ID, as Windows 2000's setup orders them; WH_RANK_NONE when no
 * ID is named. A lower rank is a better match. */
WH_U32 WhIdRank(const WH_WCHAR *driverIds, const WH_WCHAR *hardwareIds, const WH_WCHAR *compatibleIds);
/* A device ID made into one registry key name: '\' becomes '#', as the
 * host's AddReg keys have it. Returns the characters written. */
WH_U32 WhIdKeyName(const WH_WCHAR *id, WH_WCHAR *out, WH_U32 capacity);

/* A 32-bit hash of a key name, letters folded to upper case (FNV-1a), to
 * qualify a child's key with its parent's. */
WH_U32 WhKeyHash(const WH_WCHAR *text);

/* The value SymbolicName that Windows' USB hub driver leaves in the key of
 * each whole USB device, for a device ID USB\VID_vvvv&PID_pppp:
 * \??\USB#Vid_vvvv&Pid_pppp#INSTANCE#{the USB device interface's GUID}.
 * INSTANCE is what the device's key name KEY has after the device ID, or a
 * hash of KEY where that is longer than the 32 characters a driver reads or
 * holds the '#' that ends it, so it tells any two devices apart (design record 0216, section 2). Returns the
 * characters written without the terminator, 0 for any other ID (a hub, a
 * function of a composite device) or too small a buffer. */
WH_U32 WhUsbSymbolicName(const WH_WCHAR *deviceId, const WH_WCHAR *key, WH_WCHAR *out, WH_U32 capacity);
/* Room for the longest. */
#define WH_SYMBOLIC_NAME_CHARS 128

/* ---------------------------------------------------------------- PCI walk */

/* Reads one configuration dword; 0xffffffff where nothing answers. */
typedef WH_U32 (*WH_PCI_READ)(void *context, WH_U32 bus, WH_U32 slot, WH_U32 function, WH_U32 offset);
/* Called once per function present, in the walk's order. */
typedef void (*WH_PCI_VISIT)(void *context, WH_U32 bus, WH_U32 slot, WH_U32 function);

typedef struct {
    unsigned char Queued[32];          /* one bit per bus number */
    unsigned char Order[256];          /* buses in the order they are walked */
    WH_U32 Count;
} WH_PCI_WALK;

void WhPciWalkInit(WH_PCI_WALK *walk);
/* Adds a bus to walk (a root bus the HAL knows); a bus already queued is
 * not added twice. */
void WhPciWalkAddBus(WH_PCI_WALK *walk, WH_U32 bus);
/* Walks every queued bus and every bus a PCI-to-PCI or CardBus bridge on
 * them names as its secondary bus, each once; returns the functions seen. */
WH_U32 WhPciWalk(WH_PCI_WALK *walk, WH_PCI_READ read, void *readContext, WH_PCI_VISIT visit, void *visitContext);

/* ---------------------------------------------------------------- BARs */

#define WH_BAR_NONE 0
#define WH_BAR_IO 1
#define WH_BAR_MEM32 2
#define WH_BAR_MEM64 3

typedef struct {
    WH_U32 Kind;
    WH_U32 Prefetchable;
    WH_U64 Base;
    WH_U64 Length;
} WH_BAR;

/* Decodes one BAR from its value and the value read back after all ones
 * were written; for a 64-bit BAR the next register's value and read-back
 * are given too (ignored otherwise). Returns how many registers the BAR
 * takes: 0 for an unused register, 1, or 2 for a 64-bit BAR. */
WH_U32 WhBarDecode(WH_U32 value, WH_U32 sized, WH_U32 valueHigh, WH_U32 sizedHigh, WH_BAR *bar);
/* Whether a decoded BAR lies where NT 3.1 - 4.0 can use it: I/O below 64 KB,
 * memory wholly below 4 GB with a length a CM descriptor can carry. */
int WhBarUsable(const WH_BAR *bar);

/* ------------------------------------------------------------- teardown */

typedef struct {
    void *(*FirstChild)(void *node);
    void *(*NextSibling)(void *node);
    void *(*Parent)(void *node);
} WH_TREE_OPS;

/* The first node of root's subtree in post-order (its deepest first child,
 * or root itself), and the node after current, NULL after root. Children
 * come before their parent, so a removal or a power-down walked this way
 * reaches each node after everything below it. No recursion: the host runs
 * on NT 3.1's 12 KB kernel stacks. */
void *WhPostOrderFirst(const WH_TREE_OPS *ops, void *root);
void *WhPostOrderNext(const WH_TREE_OPS *ops, void *root, void *current);

/* --------------------------------------------------------------- version */

/* The WDM version the host reports on NT 3.1 - 4.0 (maintainers: "Report
 * 1.10 (Recommended)"): Windows 2000's. */
typedef struct {
    void *Context;
    int (*Write)(void *context);
    int (*Flush)(void *context);
} WH_LEVEL_MARK_OPS;
int WhLevelStartOptIn(int requested, int ignore, const WH_LEVEL_MARK_OPS *ops);
unsigned WhLevelImplemented(int optedLevel);
unsigned long WhLevelNtDdi(unsigned level);
const void *WhLevelApproximateTable(int optedIn, const void *table);
int WhLevelOptIn(int requested, int ignore, int written, int flushed);
int WhLevelNeedsMark(int optedIn, unsigned chosen, unsigned host);
int WhLevelRemoveMark(int marked, int tried, int found);
/* The USBDI version and USB version Windows 2000 reports, which the host's
 * USBD stand-in gives so that a driver sees one system. */
#define WH_USBDI_VERSION 0x300u
#define WH_USB_VERSION 0x110u
int WhWdmVersionAvailable(unsigned major, unsigned minor);

/* The override of the level a hosted image is told (design record 0006,
 * section 3): a value as wdm.h writes the version (0x100, 0x110, 0x120),
 * the image's own, else the system-wide one, else automatic (the host's
 * level). It only lowers; on NT a system-wide 1.0 is not honoured (section
 * 4.1, question 51); ignore (IgnoreLevels, or the mark of a start that did
 * not finish) leaves every image automatic. */
enum { WH_WHY_AUTOMATIC, WH_WHY_OWN, WH_WHY_SYSTEM, WH_WHY_CAP };
#define WH_NOTE_OWN_NOT_UNDERSTOOD    1u
#define WH_NOTE_SYSTEM_NOT_UNDERSTOOD 2u
#define WH_NOTE_NOT_RAISED            4u     /* the value was above the host's level */
#define WH_NOTE_SYSTEM_10             8u     /* a system-wide 1.0, not honoured */
#define WH_NOTE_IGNORED               16u    /* a value there was ignored */
#define WH_NOTE_NO_MARK               32u    /* the mark could not be written and flushed */
typedef struct {
    int Have;                          /* the value is there */
    unsigned Value;
} WH_LEVEL_VALUE;
unsigned WhLevelChoose(WH_LEVEL_VALUE own, WH_LEVEL_VALUE system, unsigned host, int ignore,
                       unsigned *why, unsigned *notes);
/* A registry value as a level setting (REG_DWORD is 4): not found is none; found as a
 * REG_DWORD of exactly four bytes it is its value; found as anything else it is there
 * and not a level (0), so that the choice ignores it and says so. */
/* The same with the maximum reported level (WdmMaxLevel, record 0006 section
 * 13; src/include/wkvercap.h): the host's level is first lowered to cap when
 * cap is a level at or below it, and every choice, the automatic one and a
 * value above it, is made against that. A cap that is not a level, or is
 * above the host's, changes nothing and says so in *capNotes (WKVC_NOTE_).
 * With ignore the cap is ignored with the other settings (WH_NOTE_IGNORED).
 * why is WH_WHY_CAP for an image that the cap alone lowered. */
WH_LEVEL_VALUE WhLevelValueOf(int found, WH_U32 type, WH_U32 bytes, WH_U32 value);
unsigned WhLevelChooseCapped(WH_LEVEL_VALUE own, WH_LEVEL_VALUE system, unsigned host, WH_LEVEL_VALUE cap,
                             int ignore, unsigned *why, unsigned *notes, unsigned *capNotes);
/* The level after the mark LevelsPending was asked for (record 0006, section
 * 12): the chosen one only when the mark was written and flushed; else the
 * host's, automatic, noted. */
unsigned WhLevelAfterMark(unsigned chosen, unsigned host, int written, int flushed,
                          unsigned *why, unsigned *notes);
/* The length of a library's entry name under Drivers: its file name without
 * the last extension, so that foo.bar.sys is foo.bar (record 0006, section
 * 12), as HOSTCTL level names it. */
unsigned WhLibraryEntryLength(const char *file);
/* IoIsWdmVersionAvailable's answer at a level. */
int WhLevelAvailable(unsigned level, unsigned major, unsigned minor);

/* ------------------------------------------------- WINUSB beside the host */

/* One controller, one stack (maintainers: "Either, never both on one
 * controller (Recommended)"; design record 0026). WINUSB's NT driver drives
 * the controllers its own settings do not leave out and claims no resources
 * the host could see, so the host takes a controller only where WINUSB is
 * absent or its settings leave that controller out. Whatever the host cannot
 * read for certain counts the way that leaves the controller to WINUSB. */
#define WH_WINUSB_NOT_SET 0xffffffffu  /* a value WINUSB's own reading takes as absent */
typedef struct WH_WINUSB {
    int Present;                       /* WhWinUsbPresent's answer */
    WH_U32 DisableControllers;         /* bit 0 UHCI, 1 OHCI, 2 EHCI, 3 xHCI; WH_WINUSB_NOT_SET: none */
    WH_U32 DisableTbt;                 /* not 0: no Thunderbolt or USB4 host interface; WH_WINUSB_NOT_SET: 0 */
} WH_WINUSB;
/* What one registry read gave: absent (the key or value is not there), a
 * REG_DWORD value, or anything else (another type or size, a failure). */
#define WH_REG_ABSENT 0
#define WH_REG_VALUE 1
#define WH_REG_UNKNOWN 2
typedef struct {
    int Kind;
    WH_U32 Value;
} WH_REG_READ;
/* Present when its device \Device\WinUsbDev is there as the host starts, or
 * its service key is there with a Start other than 4 (or none), or the key
 * or its Start could not be read, so that a WINUSB started after the host is
 * not missed. serviceKey is a WH_REG_ kind (VALUE: the key is there). */
int WhWinUsbPresent(int deviceFound, int serviceKey, WH_REG_READ start);
/* One setting as WINUSB reads it: from Parameters, else from the service key
 * (WINUSB 1.4, ntos.c, ReadConfig and QueryDword), all ones taken as absent.
 * A read that is neither absent nor a REG_DWORD gives WH_WINUSB_NOT_SET and
 * stops there, so that a key the host cannot read never lets a value further
 * on decide. *fromService is set when the service key's value is taken. */
WH_U32 WhWinUsbSetting(WH_REG_READ parameters, WH_REG_READ service, int *fromService);
/* Whether WINUSB may already have started, and so read its settings before
 * the host: its device was found (WH_REG_VALUE) or its lookup failed other
 * than by the name not being there (WH_REG_UNKNOWN). Only a name not found
 * (WH_REG_ABSENT) says it has not. Its settings are honoured only then. */
int WhWinUsbLoaded(int deviceKind);
/* Whether WINUSB drives the PCI function of this vendor, device ID and class
 * code (base class << 16 | subclass << 8 | programming interface), so that
 * no hosted driver may: a USB host controller of a kind its
 * DisableControllers does not leave out; unless DisableTbt, a USB4 host
 * interface (0C0340), any Intel function of class 0880, and any Intel
 * function whose device ID WINUSB's table of Thunderbolt host interfaces
 * names but for the three it shares with their bridges. */
int WhWinUsbTakes(const WH_WINUSB *winusb, WH_U32 vendor, WH_U32 device, WH_U32 classCode);

/* ------------------------------------------- published PCI functions */

/* A function a bridge's filter publishes to the host (design record 0037;
 * src/include/wkpcipub.h for the request, its states and reasons). */

/* Whether a request's buffer is one the host takes: its length and Size the
 * structure's, Version 1, the location within bus 255, device 31, function
 * 7. 0 or WK_PCIPUB_WHY_LAYOUT. */
struct WK_PCI_PUBLICATION;
WH_U32 WhPubLayout(const struct WK_PCI_PUBLICATION *request, WH_U32 length);

/* Whether a bridge on bridgeBus whose secondary and subordinate bus numbers
 * read as given forwards bus: secondary not 0, above the bridge's own bus,
 * not above subordinate, and bus between them, both ends included. */
int WhPubRangeHas(WH_U32 bridgeBus, WH_U32 secondary, WH_U32 subordinate, WH_U32 bus);

/* What the host read before a publication writes anything (section 3.3,
 * checks 1 to 7). */
typedef struct {
    int BridgeStarted;
    WH_U32 BridgeBus, Secondary, Subordinate;   /* the bridge's, as read now */
    int Busy;                          /* a node or a queued request at the location */
    WH_U32 Dword0;                     /* the function's configuration dword 0, read now */
    WH_U32 Header;                     /* its header type byte (0Eh) */
    WH_U32 Command;                    /* its Command register */
    int HaveDriver;                    /* a hosted driver's INF names one of its IDs */
    int WinUsbTakes;                   /* WINUSB's NT driver takes it by its settings */
} WH_PUB_FACTS;
/* The first check that fails, in the record's order, as a WK_PCIPUB_WHY_
 * reason; 0 where all pass. */
WH_U32 WhPubCheck(const WH_PUB_FACTS *facts, WH_U32 bus, WH_U32 identity);
/* Check 1 alone (the bridge started, the bus in its range), which a
 * publication makes before it reserves the location: 0 or the reason. */
WH_U32 WhPubCheckBridge(const WH_PUB_FACTS *facts, WH_U32 bus);

/* The configuration space of the function being published, one dword at a
 * time; the caller masks interrupts around WhPubBars, as the walk's sizing
 * does. */
typedef struct {
    int (*Read)(void *context, WH_U32 offset, WH_U32 *value);    /* 0: the access did not complete */
    int (*Write)(void *context, WH_U32 offset, WH_U32 value);
    void *Context;
} WH_PUB_CONFIG;
typedef struct {
    WH_U32 Index;                      /* the BAR's register, 0 to 5 */
    WH_U32 Base, Length;               /* below 4 GB (WhBarUsable) */
    WH_U32 Prefetchable;
} WH_PUB_BAR;
/* The memory BARs of a type 0 header (section 3.3, check 8): each sized
 * (all ones written, read, the value written back) and read back again; an
 * I/O BAR is neither written nor carried, an unimplemented register passed
 * over. 0 with the BARs in out (at most 6) and their count, or the reason
 * with the register's index in bits 16 to 23 (WK_PCIPUB_WHY_CONFIG where an
 * access did not complete), each register sized so far written back. */
WH_U32 WhPubBars(const WH_PUB_CONFIG *config, WH_PUB_BAR *out, WH_U32 *count);

/* A published PDO's publication (design record 0037, section 3.1), changed
 * only by WhPubStep, which the host calls under its publication lock. Queue
 * is one of WH_PUB_QUEUE_; Published: a publication was committed there once
 * (0 for the walk's PDOs); HaveNode: its node pointer is set (from the
 * install to the node's last release); Cancel: a withdrawal came while the
 * work had it in flight; Withdrawn: a withdrawal was accepted for its node. */
#define WH_PUB_QUEUE_NONE 0u
#define WH_PUB_QUEUE_PUBLISH 1u        /* committed, for the PnP work to take */
#define WH_PUB_QUEUE_WITHDRAW 2u       /* accepted, for the PnP work to take */
#define WH_PUB_QUEUE_PREPARING 3u      /* reserved by a publication being prepared in its request */
#define WH_PUB_QUEUE_INFLIGHT 4u       /* taken by the PnP work, its node not installed yet */
typedef struct {
    WH_U32 Queue;
    int Published, HaveNode, Cancel, Withdrawn;
} WH_PUB_ENTRY;
/* The steps: a request's reservation, commit and cancellation (section
 * 3.1, (i) to (iii)); the work's take of a publication, its install of the
 * node, its drop of one whose bridge is not started, its take of a
 * withdrawal; a withdrawal request; the node's last release. */
enum { WH_PUB_RESERVE, WH_PUB_COMMIT, WH_PUB_CANCEL, WH_PUB_TAKE, WH_PUB_INSTALL, WH_PUB_DROP,
       WH_PUB_TAKE_WITHDRAW, WH_PUB_WITHDRAW, WH_PUB_RELEASED };
/* One step; *queued counts the entries queued to publish or withdraw (what
 * the PnP work is found by). 0 where the step is taken; a refusal's reason
 * (WK_PCIPUB_WHY_BUSY: reserved, queued, in flight, or with a node, for a
 * reservation; being prepared, for a withdrawal; WK_PCIPUB_WHY_NOT_PUBLISHED:
 * a withdrawal with nothing published to withdraw); WK_PCIPUB_WHY_LAYOUT for
 * a step its state does not allow, which changes nothing. */
WH_U32 WhPubStep(WH_PUB_ENTRY *entry, unsigned event, WH_U32 *queued);
/* The state a query answers for an entry (NULL: no PDO at the location). */
WH_U32 WhPubState(const WH_PUB_ENTRY *entry);

/* The NTSTATUS a refusal is answered with (the Windows 2000 DDK's
 * ntstatus.h values), 0 for reason 0. */
WH_U32 WhPubStatus(WH_U32 reason);

/* A published function's instance ID and key name, Pci.<bus>.<device>.
 * <function> in decimal; returns the characters written (12 at most). */
WH_U32 WhPubKeyName(WH_U32 bus, WH_U32 device, WH_U32 function, WH_WCHAR *out, WH_U32 capacity);

/* A grant's root and target are packed BDFs. The live identity, header
 * and bus-number registers must still describe the granted bridge. */
int WhTunnelRange(WH_U32 root, WH_U32 identity, WH_U32 live, WH_U32 header, WH_U32 numbers);
int WhTunnelContains(WH_U32 root, WH_U32 numbers, WH_U32 target);
/* The largest naturally aligned PCI width within the remaining bytes. */
WH_U32 WhPciAccessWidth(WH_U32 offset, WH_U32 remaining);

/* W2 (section 3.6): whether bus lies inside the range of one of the bridges
 * the walk found (each packed bus << 8 | device << 3 | function), read now
 * through read at offset 18h. */
int WhPubBusForwarded(const WH_U32 *bridges, WH_U32 count, WH_PCI_READ read, void *context, WH_U32 bus);

/* How a configuration access to a bus is made (section 3.6): by the HAL, by
 * mechanism 1, or not at all (WH_ROUTE_NONE: the HAL is asked, as for any
 * bus it does not know, and answers nothing). walked: the walk reached the
 * bus; forwarded: a walked bridge forwards it now (asked only where the bus
 * is not walked); hal: the HAL has a handler for it; hidden: the HAL shows
 * the function as empty and mechanism 1 found it; legacyConfig: the HAL has
 * no PCI handler at all; mech1: mechanism 1 is in use (one processor, and it
 * reads as the HAL does). The hosted drivers' four calls are served by the
 * host exactly where the answer is WH_ROUTE_MECH1. */
#define WH_ROUTE_NONE 0u
#define WH_ROUTE_HAL 1u
#define WH_ROUTE_MECH1 2u
WH_U32 WhPciRoute(WH_U32 bus, int walked, int forwarded, int hal, int hidden, int legacyConfig, int mech1);

/* The count of held removals (hbus.c's surpriseWaiting): a node's hold set
 * to hold (the WH_WAIT_ values of host.h) counts once, whatever hold it had
 * before; its release uncounts it once. Each returns the node's new hold. */
WH_U32 WhWaitHold(WH_U32 wait, WH_U32 hold, WH_U32 *count);
WH_U32 WhWaitRelease(WH_U32 wait, WH_U32 *count);

/* The first walk's inventory (design record 0037, section 3.7): every
 * function the first walk saw, each with the bridge it lies behind, so that
 * a later start of new drivers (the boot provider's request, record 0035)
 * matches them against what was found then, with no walk of its own. Parent
 * is the index of the bridge entry whose secondary bus, as the first walk
 * read it, is the function's bus, where that bridge came first in the walk;
 * WhInvMayConfigure finds the parents again over the whole inventory, so
 * that the order the walk took (root buses queued before the buses behind
 * bridges) does not matter. Root marks the buses the walk began from. */
#define WH_INV_MAX 256u
#define WH_INV_ROOT 0xffffffffu
typedef struct {
    WH_U32 Location;                   /* bus << 8 | device << 3 | function */
    WH_U32 Parent;
    WH_U32 Secondary;                  /* a bridge's secondary bus, 0 for any other function */
} WH_INV_ENTRY;
typedef struct {
    WH_INV_ENTRY Entry[WH_INV_MAX];
    WH_U32 Count;
    unsigned char Root[32];            /* one bit per bus the walk began from */
    int Overflow;                      /* a function was left out of a full inventory */
} WH_INV;
/* Marks a bus the walk began from (bus 0, a bus the HAL has a handler for). */
void WhInvRoot(WH_INV *inventory, WH_U32 bus);
/* Adds a function the walk visits, in the walk's order (a bridge before the
 * buses behind it): its index, the index it had where it is there already,
 * or WH_INV_ROOT when the inventory is full. header is its header type byte,
 * secondary the bridge's secondary bus number (passed over otherwise). */
WH_U32 WhInvAdd(WH_INV *inventory, WH_U32 location, WH_U32 header, WH_U32 secondary);
/* Whether the host may make configuration accesses of its own to entry
 * index after the first walk: not where any bridge it lies behind, however
 * far up, has a hosted driver running on it (driven answers for a bridge's
 * location), since that driver may own what is below it (record 0037,
 * section 3.7). Each bridge above is found over the whole inventory, as the
 * bridge whose secondary bus is the bus below it; a bus with no such bridge
 * that is not a bus the walk began from is refused, and so is a chain
 * longer than the inventory (a cycle). Once a function was left out of a
 * full inventory, a bridge above any function may be the one left out, so
 * every function is refused. */
int WhInvMayConfigure(const WH_INV *inventory, WH_U32 index, int (*driven)(void *context, WH_U32 location), void *context);

#endif /* WH_LEVEL_CONSTANTS_ONLY */
#endif
