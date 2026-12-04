# 0026 - WINUSB's NT driver beside the driver host: one controller, one stack

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"; (maintainers: "Yes, covers rdc-winwdm (Recommended)"), roadmap question 11), an independent review of the record against the code in `dev` agreeing once the wording of its section 3.1 (WINUSB present when the lookup of its device fails otherwise than by the name not found) was mended (`AGENTS.md`, "How work is done"). A later change is agreed once an independent review agrees it. Questions 157 to 159 are decided by the recommended option under the maintainers' standing instruction and recorded as delegated (section 6), not as the maintainers' pick.

## 1. What this record is

Roadmap task 4.4: the WINUSB bridge kept beside hosted host controller drivers, either one on a controller, never both (maintainers: "Either, never both on one controller (Recommended)"); how the host keeps a controller to one stack. Design record 0003, section 3.11, made the first rule, and question 23 took its option (a): with WINUSB's `\Device\WinUsbDev` present as the host starts, no hosted driver is started on any PCI function of class 0C03. That keeps never both, but not either one: with WINUSB present no controller can go to a hosted driver, whatever WINUSB itself leaves out. This record replaces that rule with one that follows WINUSB's own settings.

## 2. What it rests on

- **The maintainers' rule** above (`AGENTS.md`, "One stack per controller").
- **WINUSB 1.4's NT driver, read as source** (`src/nt/src` of the WINUSB 1.4-pre tree the maintainers placed; GPL-2.0-or-later, maintainers: "Yes, USBNT too (Recommended)"; nothing of it is taken here, it is read for what it drives). File hashes (SHA-256): `ntos.c` `0a1d86b88564e52ea0982d616292ea9a25d8cf0f9835605b3487f0cddd2db714`, `usbcore.c` `92e0cac5dd3257e11d874dde074620d1eb092773315bea0e6868d4528734f668`, `tbt.c` `957fbbdf84b751f798f166f1168053be50fe5e0ec67f36ad70bd812e9f64b330`, `MANUAL-NT.md` `d966bd100cd98760e1d6772806beacfe4879eabfb8f6b0c2971099208afcbf1f`. What they say:
  - Its settings are read once at its start from `Parameters` under its service key, else from the service key itself, each a REG_DWORD, a value of all ones taken as absent (`ntos.c`, `ReadConfig` and `QueryDword`). Its service on NT 3.1 to 4.0 is `winusbnt` (`MANUAL-NT.md`, "Configuration").
  - At its start it scans PCI and takes a USB host controller of programming interface 00, 10, 20 or 30 unless that kind's bit of `DisableControllers` is set: 1 UHCI, 2 OHCI, 4 EHCI, 8 xHCI (`usbcore.c`, `UsbInit`; `MANUAL-NT.md`, "Configuration").
  - In the same scan it takes a Thunderbolt or USB4 host interface: any function of class 0C0340, and Intel functions its table of device IDs names, unless `DisableTbt` is set (`tbt.c`, `TbtProbe`, called from `usbcore.c`'s `NoteRouter`).
  - It claims no resources the host could see (record 0003, section 3.11).
- **rdc-usb-windows' drivers the host starts on such functions:** `rdcuxhci.sys` and `rdcuehci.sys` on USB host controllers, `rdcucm.sys` on Thunderbolt and USB4 host interfaces (its INF lists Intel's, `PCI\VEN_8086&DEV_15BF` among them) and as a bridge's upper filter (record 0003, section 1).

## 3. The design

### 3.1 Whether WINUSB is there

The host reads it once, before its PCI walk (`src/host/husb.c`, `WhWinUsbRead`), opening WINUSB's keys for reading only: WINUSB is present when `\Device\WinUsbDev` exists, as before, or its lookup fails with a status other than `STATUS_OBJECT_NAME_NOT_FOUND`; or when its service key `Services\winusbnt` exists with a `Start` other than 4 (disabled), or with none; or when that key or its `Start` cannot be read for certain (a failure other than the key or value not being there, or a `Start` that is not a REG_DWORD) (`src/host/htree.c`, `WhWinUsbPresent`). The second and third parts are new: a WINUSB installed to start after the host, or by hand, would otherwise find the host on its controllers. Whether its settings are honoured is section 3.3's. Question 158.

### 3.2 Which controllers are WINUSB's

With WINUSB present, the host reads its `DisableControllers` and `DisableTbt` as WINUSB reads them (section 2): from `Parameters`, else from the service key, all ones taken as absent (`WhWinUsbSetting`). A read that is neither absent nor a REG_DWORD (a failure, another type or size) makes that setting not set and stops there, so that a key the host cannot read never lets a value further on decide. The host then holds a PCI function to be WINUSB's (`WhWinUsbTakes`) when it is:

- a USB host controller (class 0C03) of programming interface 00, 10, 20 or 30 whose bit of `DisableControllers` is clear;
- unless `DisableTbt` is set: a USB4 host interface (0C0340); an Intel function whose device ID WINUSB's table of Thunderbolt and USB4 host interfaces names (`tbt.c`, `Generation`), of any class, but for the three IDs that table shares with the host interfaces' own bridges (`SharedIds`), which count only at class 0880, as in `TbtProbe`; and any Intel function of class 0880, beside the table, so that a host interface the table does not name yet goes to neither rather than to both. Question 159.

WINUSB's scan looks at every function with both rules (`UsbInit` calls `NoteRouter`, and so `TbtProbe`, for each function after its controller test), so a function either rule takes is WINUSB's.

No hosted driver is started on a function that is WINUSB's, and the host's log names it with its class (`... is WINUSB's by its settings: <driver> not started on it`); every other function is the host's as before. A setting not set leaves the controllers to WINUSB. With WINUSB absent the host takes every function, as before. Question 157.

### 3.3 WINUSB started before the host

WINUSB reads its settings once, at its own start; the host cannot learn which values it read. So the host honours them only when it has positive evidence that WINUSB has not started: the lookup of `\Device\WinUsbDev` failed because no object of that name exists (`STATUS_OBJECT_NAME_NOT_FOUND`) (`WhWinUsbLoaded`). When the device is there, or its lookup failed for any other reason, WINUSB may already have read other values, and both settings are taken as not set, logged: every controller WINUSB can take is left to it. For either one on a controller, then, the host has to start before WINUSB. A WINUSB that runs without its client device (its `DriverEntry` goes on when making it fails) is taken for not started; that case is not covered.

What changes against record 0003, section 3.11: a USB host controller of a kind WINUSB's `DisableControllers` leaves out, and a USB function of another programming interface (80, unspecified; FE, a USB device), are now the host's with WINUSB present and not yet started; Intel's Thunderbolt host interfaces, and the other functions of section 3.2's Intel rule, were the host's and are now WINUSB's unless its `DisableTbt` is set.

### 3.4 What it does not cover

- Changes after the host's start: the host reads once. Installing, enabling or starting WINUSB, or changing its settings, while hosted drivers drive controllers, can give a controller to both until the system is restarted; a change of who drives which controller is made by changing the settings and restarting the system.
- WINUSB's `MaxPciBus`: its scan stops there, so it leaves controllers on later buses. The host does not follow it: its hot plug (`PciHotPlug`) may find later functions, and that path is not read here; a controller past `MaxPciBus` stays WINUSB's for the host.
- Controllers that share ports: an EHCI controller and its UHCI or OHCI companions, and Intel's EHCI and xHCI pair whose ports WINUSB routes by its `IntelRouteToXhci` (it does so in `UsbInit` for an Intel xHCI whether or not it drives it), may be split between the two, each controller to one stack. Whether a device then reaches the stack its port is routed to is not read.
- Other functions WINUSB drives (SD card readers, I2C controllers, NVMe): no hosted driver of rdc-usb-windows is for them; the rule names USB host controllers and host interfaces.
- The WINUSB bridge itself is unchanged: its devices are WINUSB's as before (record 0003, question 25).

## 4. What changes, what stays

Changes: `src/host/htree.c` and `htree.h` (`WH_WINUSB`, `WH_REG_READ`, `WhWinUsbPresent`, `WhWinUsbSetting`, `WhWinUsbLoaded`, `WhWinUsbTakes`), `src/host/husb.c` (`WhWinUsbRead` in place of `WhUsbBridgePresent`), `src/host/hpnp.c` (the walk asks `WhWinUsbTakes`), `src/host/host.h`, `src/qa/htree_test.c`. Stays: the bridge, the walk, every function WINUSB's settings do not make its.

## 5. How it is tested

- **Host tests:** `htree_test`'s WINUSB checks: presence by the device; by a service key with `Start` 0, 1, 2 and 3, with none and with one not read; absence by `Start` 4 and by no key; a key not read; a setting from `Parameters` before the service key, all ones passed over, a read that is neither stopping at not set; WINUSB started by its device found or a lookup failed otherwise, not started by its name not found; each of the four controller kinds against all sixteen `DisableControllers` masks; USB4, Intel 0880 and Intel table IDs against `DisableTbt` not set, 0 and 1, and the three shared IDs: with `DisableTbt` not set all three as bridges and 1513 at class 0880, with 0 and with 1 1547 at class 0880 and 1547 or 1548 as a bridge; a table ID of class 0C0330 taken by either rule; functions WINUSB does not take (a device controller, an unspecified interface, another vendor's 0880 or table ID, an Intel bridge outside the table). Altered copies of each rule fail the test (`docs/testing/winusb-beside-the-host.md`). `WhWinUsbRead`'s calls, which only a guest runs, are not host-tested.
- **Guest readings, not taken:** NT 4.0 with WINUSB 1.4's `winusbnt.sys` installed and `qemu-xhci` with `usb-ehci`, the host set to start before WINUSB: with no setting both controllers are WINUSB's and the host logs each; with `DisableControllers` 8 in `Parameters`, the xHCI controller is `rdcuxhci.sys`'s and the EHCI WINUSB's, a mouse on each read through its own stack; with WINUSB's service set to `Start` 3 and not loaded, the host still leaves them; with WINUSB started before the host, its settings taken as not set and both left, logged. Listed for the release rounds.

## 6. Questions

157. **How the host knows which controllers WINUSB drives** (section 3.2; question 23 took (a) of its own options). (a) WINUSB's own settings read as it reads them, its rules for what it takes followed, honoured only while WINUSB has not started, and whatever cannot be read for certain counted as leaving the controller to WINUSB; (b) as record 0003 made it, no USB host controller while WINUSB is present; (c) a setting of the host's naming the controllers it may take. **Recommended: (a)**: either one on a controller as the maintainers' rule asks, by a setting WINUSB already has and documents, with nothing new to keep in step; (c) could give a controller to both. **Decided** under the maintainers' standing instruction: (a); delegated.
158. **A WINUSB that is installed but not loaded when the host starts** (section 3.1). (a) Present when its service is installed to start (any `Start` but 4), or its key cannot be read for certain; (b) present only when its device is there, as before. **Recommended: (a)**: the order the two start in is not the host's to know, and (b) gives a controller to both when WINUSB starts later. **Decided** under the maintainers' standing instruction: (a); delegated.
159. **Thunderbolt and USB4 host interfaces** (section 3.2). (a) Unless its `DisableTbt`: every USB4 host interface, every Intel function of class 0880, and every Intel function whose device ID WINUSB's table names, as `TbtProbe` takes them; (b) WINUSB's table alone, with its class rule; (c) as before: only 0C0340, by its class. **Recommended: (a)**: it never gives one function to both, a host interface the table does not name yet included; (c) gives Intel's Thunderbolt 3 host interfaces to both. **Decided** under the maintainers' standing instruction: (a); delegated.

## 7. Version 5 client interface for hosted video capture

**Status:** agreed under the maintainers' blanket decision (maintainers:
"Existing and future"; (maintainers: "Yes, covers rdc-winwdm (Recommended)"),
roadmap question 11), an independent review of the revised version 5
design agreeing. The four questions in section 7.8 are decided under the
maintainers' standing instruction and recorded there as delegated.
Sections 1 through 6 continue to govern controller ownership.
Section 7 records the design for the former NT WINUSB camera leg of
design record 0050, section 3.5. The leg is not applicable (maintainers: "anyone using WDMHOST or RDC USB Windows will not have WINUSB or USBNT installed").
The WDMHOST side remains merged. The version 5 provider will not be
built for this project. The provider implementation and joint guest
readings below describe the former plan.

### 7.1 Repository and controller scope

The separate WINUSB repository (ages2001/WINUSB) owns and builds the
NT provider, winusbnt.sys. In the WINUSB 1.4-pre source identified in
section 2, src/nt/src/SOURCES names the
winusbnt target and src/nt/src/MAKEFILE invokes the NT 4.0 DDK build
(build -cZ from src/nt/src). Version 5 is a change to that provider
source line. rdc-winwdm builds WDMHOST.SYS and consumes the provider as
a separate package. rdc-usb-windows retired its own legacy NT host.
The image's product version is independent of the client table version.
[WINUSB repository](https://github.com/ages2001/WINusb),
[Source provenance](../legal-provenance.md).

| Repository | Implementation sites |
|---|---|
| WINUSB, src/nt/src | winusbcli.h defines the ABI. ntcli.c extends DevIf, NtCliCreate, CliArrival, CliDetach and CliCancel with function registration, token lookup and rundown, isolated operations and the legacy exclusion check. usbcore.c extends Enumerate, UsbControl, UsbDevDetach and worker port handling for pre-bind ownership, staging and recovery. winusbnt.h holds the private attachment/pipe/scheduler state. usbhub.c supplies status and recovery for the actual parent hub port. hcehci.c extends UframeUpdate, IsoSubmit, cancellation and periodic-pipe accounting. |
| rdc-winwdm | src/host/hmain.c orders bridge startup and teardown around the match view. src/host/husb_bridge.h mirrors the client ABI and adds function PDO state. src/host/husb.c changes WhUsbBridgeStart and the publish/retire path for negotiation and separate function children. src/host/husb_urb.c routes descriptors, selection, controls, transfers, USBDI and recovery by PDO kind. src/qa/usb_bridge_test.c exercises the consumer through make check. |

The baseline provider header and implementation are src/nt/src/winusbcli.h
(SHA-256 bc8806707f0a4c5d3967d709e3eed41855565ecb215b671e5d3460d8d2d9f415)
and ntcli.c (f72b2af8b4ea0a122c4e4bee05e6929ddd1cc0cdba0265ad1adc8887783814f2).
The baseline EHCI scheduler is hcehci.c
(9a0a22c8ee2f5b0e652323254fc55ab1405034fbf9d639330f8fd9d3c64940ef).

The provider tests the actual enumerating controller and negotiated speed.
Only a high-speed Logitech Brio 100 (046D:094C) on WINUSB-owned EHCI
qualifies, directly or behind a high-speed hub without a transaction
translator on the camera path. UHCI and OHCI companions retain their
legacy paths. A Brio handed off to a companion, or enumerated below high
speed, follows legacy enumeration without a function offer. xHCI function
support is out of scope while deferred. The legacy xHCI path and the
controller ownership rules in section 3 still apply.

### 7.2 Discovery and binary interface

WDMHOST opens \Device\WinUsbDev, holds the file reference, and reads
WINUSB_DEV_EXT.Magic (0x56444E55 at byte 12) and If (byte 16) as before.
If points to the provider's immutable table, valid through unregister
and rundown while the file reference is held. This pointer path has no
output buffer. The separate current internal IOCTL retains its bounded
copy and reports the number of bytes copied in Size, with Version unchanged.

On x86 NT, ULONG, int and pointers are four bytes, USHORT and WCHAR are
two, and UCHAR is one. Structure alignment is at most four bytes.
All table entries and callbacks use UC_CALL (__cdecl). Version and Size
are ULONGs at bytes 0 and 4. The v3 prefix occupies 48 bytes. Its slots
at offsets 8 through 44 are Register, Unregister, GetInfo, GetDescriptor,
Control, Transfer, Claim, Submit, Cancel and Abort. The v4 prefix occupies
52 bytes, with SubmitIso at byte 48. UC_DEVINFO (96 bytes), UC_CLIENT
(12), UC_XFER (36) and UC_ISO_PACKET (16) retain their current layouts.

A complete provider reports (Version, Size) = (3, 48), (4, 52) or (5, 84)
for its respective table. Before reading a slot, test both the minimum
Version and Size >= FIELD_OFFSET(WINUSB_DEV_IF, slot) + sizeof(slot),
then check for a non-null pointer. Require all ten v3 slots for the
legacy bridge. Gate legacy isochronous support independently on version
>= 4 and a present SubmitIso slot. Require that slot and all eight
entries below for the v5 path. A short table, null v5 slot or failed
function registration leaves the usable legacy prefix active. Older
hosts and clients use their known prefix of a v5 table. WDMHOST registers
both kinds of client and unregisters both before releasing the file.
Register the legacy client first and try functions only after it succeeds.

The following declarations are the v5 suffix and its records.
Registration and unregistration share a slot. Bulk/interrupt and
iso submissions share a slot, selected by the iso argument. Pipe
and port operations share a slot, selected by Code.

~~~c
typedef struct {
    ULONG Registration, Attachment;
    UCHAR FirstInterface, Reserved[3];
} UC_FUNCTION_TOKEN;                       /* 12 bytes */

typedef struct {
    UCHAR FirstInterface, InterfaceCount, Class, SubClass, Protocol;
    UCHAR Reserved[3];
} UC_FUNCTION_ID;                          /* 8 bytes */

typedef struct {
    UC_FUNCTION_TOKEN Token;               /* 0 */
    UC_DEVINFO Device;                     /* 12 */
    UC_FUNCTION_ID Iad;                    /* 108 */
} UC_FUNCTION_INFO;                        /* 116 bytes */

typedef struct {
    ULONG Size;                            /* Required value: 20 bytes. */
    void *Context;
    int (UC_CALL *Interest)(void *ctx, const UC_DEVINFO *dev,
                            const UC_FUNCTION_ID *video);
    void (UC_CALL *Arrival)(void *ctx, const UC_FUNCTION_INFO *info);
    void (UC_CALL *Removal)(void *ctx, const UC_FUNCTION_TOKEN *token);
} UC_FUNCTION_CLIENT;                      /* 20 bytes */

typedef struct {
    UCHAR Interface, Alternate;
} UC_FUNCTION_ALT;                         /* 2 bytes */

typedef struct {
    UCHAR RequestType, Request;
    USHORT Value, Index, Length;
} UC_FUNCTION_SETUP;                       /* 8 bytes */

typedef struct {
    ULONG Flags, RequestedFrame, PacketCount;
    UC_ISO_PACKET *Packets;
    ULONG ResultFlags, ActualFrame;
} UC_FUNCTION_ISO;                         /* 24 bytes */

typedef struct {
    ULONG TotalBitsPerSecond, ConsumedBitsPerSecond, NameBytes;
    /* Followed, when requested, by NameBytes of UTF-16LE at offset 12. */
} UC_FUNCTION_BUS;                         /* 12-byte header */

typedef struct {
    ULONG Code;
    UCHAR Endpoint, Reserved[3];
} UC_FUNCTION_OPERATION;                   /* 8 bytes */

/* Append to WINUSB_DEV_IF in this order. */
int (UC_CALL *RegisterFunctions)(ULONG action,
                                  const UC_FUNCTION_CLIENT *client);   /* 52 */
int (UC_CALL *GetFunctionDescriptor)(const UC_FUNCTION_TOKEN *token,
    UCHAR type, UCHAR index, USHORT language, void *buf, ULONG length,
    ULONG *actual);                                                    /* 56 */
int (UC_CALL *SelectFunctionInterfaces)(const UC_FUNCTION_TOKEN *token,
    ULONG mode, const UC_FUNCTION_ALT *pairs, ULONG count);             /* 60 */
int (UC_CALL *FunctionControl)(const UC_FUNCTION_TOKEN *token,
    const UC_FUNCTION_SETUP *setup, void *buf, ULONG bufBytes,
    ULONG timeoutMs, ULONG *actual);                                    /* 64 */
int (UC_CALL *SubmitFunction)(const UC_FUNCTION_TOKEN *token,
    UC_XFER *x, UC_FUNCTION_ISO *iso);                                    /* 68 */
int (UC_CALL *QueryFunctionFrame)(const UC_FUNCTION_TOKEN *token,
    ULONG *frame);                                                      /* 72 */
int (UC_CALL *QueryFunctionBus)(const UC_FUNCTION_TOKEN *token,
    ULONG includeName, void *buf, ULONG capacity, ULONG *required);       /* 76 */
int (UC_CALL *FunctionOperation)(const UC_FUNCTION_TOKEN *token,
    const UC_FUNCTION_OPERATION *op, ULONG *portStatus);                 /* 80 */
~~~

| Field or argument | Values |
|---|---|
| Registration action | 1 register, 2 unregister. |
| Selection mode | 1 select all interfaces in the function, 2 change one interface of a selected function, 3 deselect (null pairs, zero count). |
| Iso Flags | Bit 0 = ASAP. Zero = explicit, including RequestedFrame zero. ASAP ignores RequestedFrame. |
| Iso ResultFlags | Bit 0 = ActualFrame valid. Other bits are zero. |
| Bus includeName | 0 = header only, 1 = header and complete counted name. |
| Operation Code | 1 pipe abort, 2 pipe reset-only, 3 pipe clear-only, 4 pipe reset-and-clear, 5 port status, 6 port reset, 7 port cycle. Endpoint is zero for port operations. Only code 5 takes a non-null portStatus. Its ULONG bits 0 and 1 indicate connected and enabled. |

Reserved bytes and unassigned input flag bits are zero. Unknown values,
missing required pointers or out-of-range lengths return UC_ERR_PARAM.
GetFunctionDescriptor and FunctionControl require a separate writable
ULONG for actual. Initialize actual and port/frame outputs to zero when
provided and use them on success. All data pointers name kernel storage
valid for the declared extent. Output ranges cannot alias another
argument's storage. QueryFunctionBus has the sizing rule in section
7.5. RegisterFunctions, descriptor, selection, control and recovery
calls are synchronous at PASSIVE_LEVEL. Frame/bus queries and submit
run through DISPATCH_LEVEL. The first submission on a newly selected
pipe runs at PASSIVE_LEVEL to provision its queue and DMA resources.
Cancel is PASSIVE_LEVEL and Complete runs through DISPATCH_LEVEL.

All ABI results are signed int in the UC namespace, including UC_XFER.Status
and UC_ISO_PACKET.Status. Existing values are UC_OK = 0, UC_ERR_NODEV =
-5, UC_ERR_NOMEM = -6, UC_ERR_PARAM = -7, UC_ERR_IO = -8, UC_ERR_BUSY =
-9 and UC_ERR_CANCELLED = -10. Legacy slots retain their result vocabulary
and mapping. Version 5 adds these values.

| Value | Meaning | WDM translation |
|---|---|---|
| UC_ERR_ACCESS (-11) | Request crosses function ownership or attempts a provider-owned mutation | STATUS_ACCESS_DENIED / USBD_STATUS_INVALID_PARAMETER |
| UC_ERR_SHORT_BUFFER (-12) | Output cannot hold the requested bus snapshot | STATUS_BUFFER_TOO_SMALL |
| UC_ERR_BAD_FRAME (-13) | Explicit start or last slot outside the allowed window | STATUS_UNSUCCESSFUL / USBD_STATUS_BAD_START_FRAME |
| UC_ERR_LATE (-14) | Explicit start within range but missed the scheduler lead time | STATUS_UNSUCCESSFUL / USBD_STATUS_ISO_NOT_ACCESSED_LATE |
| UC_ERR_NOT_SUPPORTED (-15) | Valid operation unavailable on the pipe/controller | STATUS_NOT_SUPPORTED / USBD_STATUS_INVALID_URB_FUNCTION |
| UC_ERR_TIMEOUT (-16) | Bounded hardware operation timed out | STATUS_IO_TIMEOUT / USBD_STATUS_TIMEOUT |
| UC_ERR_STALL (-17) | Device reports a stall | STATUS_IO_DEVICE_ERROR / USBD_STATUS_STALL_PID |

For function URBs, map UC_OK to STATUS_SUCCESS / USBD_STATUS_SUCCESS.
Map NODEV to STATUS_DEVICE_NOT_CONNECTED /
USBD_STATUS_DEV_NOT_RESPONDING, CANCELLED to STATUS_CANCELLED /
USBD_STATUS_CANCELED, PARAM to STATUS_INVALID_PARAMETER /
USBD_STATUS_INVALID_PARAMETER, NOMEM to STATUS_INSUFFICIENT_RESOURCES /
USBD_STATUS_INSUFFICIENT_RESOURCES, BUSY to STATUS_DEVICE_BUSY /
USBD_STATUS_ERROR_BUSY, and IO to STATUS_IO_DEVICE_ERROR /
USBD_STATUS_XACT_ERROR. If all packets fail after scheduling without a
whole-request transport error, return USBD_STATUS_ISOCH_REQUEST_FAILED
and STATUS_UNSUCCESSFUL. Otherwise a transport failure such as cancel
or disconnect takes precedence. With at least one successful packet and
no whole-request transport failure, set URB status to success. In all
cases preserve packet statuses, actual lengths and the count of failed
packets. For a
rejected late request mark all packet results late, zero actual counts
and set ErrorCount to PacketCount. Use usb.h, usbbusif.h and usbioctl.h from the NT
host DDKs for these WDM layouts, status values and dispatch contracts.
[Isochronous URB status and packet fields](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/usb/ns-usb-_urb_isoch_transfer).

### 7.3 Registration, attachment and compatibility

There is one function registration, separate from all legacy UC_CLIENT
slots. Both callbacks and Interest are required, as is Size = 20.
The provider copies the callbacks and Context and matches unregister by
the original registration address. A duplicate registration or a second
client returns UC_ERR_BUSY. An unknown unregister returns UC_ERR_NODEV.
The client keeps the registration address and callback context valid until
unregister returns.

The enumeration worker tries Interest once on each newly enumerated
eligible attachment before native binding or legacy arrival, after
validating the physical descriptor set and reserving resources for both
functions. Interest returns 1 to take both IADs, 0 to decline. WDMHOST
returns 1 only for a hosted video-function match, using a prebuilt match
view that the callback can consult without waiting, and publishes both
children even if audio has no hosted binding. Interest, Arrival and
Removal run at PASSIVE_LEVEL without provider locks held. They may copy
the borrowed callback records and queue work. They may not wait, invoke
provider entries or unregister. Register has no replay. Each accepted
attachment gets one arrival per function and one removal per announced
function, in arrival-before-removal order. WDMHOST checks the token and
its own departure state before publishing each queued PDO.

On acceptance the worker atomically reserves the entire physical
attachment for functions. Set the physical configuration and publish
the two tokens only after configuration succeeds. It skips native class binding and legacy
arrival for that
attachment. Legacy Register replay skips it as well. A physical ID still
appears in UC_FUNCTION_INFO.Device.Id and may appear in the provider's
own inventory. The legacy ID lookup refuses it with UC_ERR_NODEV at
GetInfo, GetDescriptor, Control, Transfer, Claim, Submit, SubmitIso and
Abort. Gate the provider's generic raw I/O and class bind paths against
the same ownership state. Physical configuration and recovery are owned by
the provider. Cancel finds already accepted requests by identity.

Registration and the pre-bind ownership decision serialize on the
enumeration worker. Once the legacy/native path wins an attachment, that
decision holds for its lifetime, including when a legacy client has taken
an advisory claim or has I/O pending. Registering later leaves that owner
in service. To qualify an already-present camera, register the v5
consumer, unplug the camera or remove its QEMU usb-host device, let
normal native and legacy departure finish, then reconnect it on
WINUSB-owned EHCI. The provider enumerates a fresh identity and makes
a new pre-bind decision. Declined, ineligible or invalid candidates use
the existing native and legacy enumeration path. After ownership commits,
a configuration or publication failure leaves the attachment closed until
detach. The provider never changes a live function attachment to legacy
ownership. If the host cannot publish either child, it withdraws any
sibling already published, stops issuing I/O and logs the failure.

Attachment is the physical nonzero, non-recycled ID for this attachment,
including one never published to a legacy client. Registration is a
nonzero, monotonically assigned registration ordinal. Neither counter may
wrap into reuse within a provider lifetime. Refuse allocation on
exhaustion. FirstInterface selects an IAD within that attachment. The
provider checks all three fields against the live registration, attachment
and function under its admission lock and acquires rundown before using
the state. It rejects a missing or stale key with UC_ERR_NODEV using
the scalar fields only. Unregister stops offers and I/O, drains the
registration and sends final removals for announced functions. The
physical attachment stays reserved and closed until detach.

The children use the original interface numbers. The Brio video IAD
has interfaces 0-1, triplet 0E/03/00 and MI_00. The audio IAD has
interfaces 2-3, triplet 01/02/00 and MI_02. WDMHOST gives each a
revision-qualified USB\VID_046D&PID_094C&REV_rrrr&MI_nn ID followed by
USB\VID_046D&PID_094C&MI_nn, plus USB\Class_cc&SubClass_ss&Prot_pp,
USB\Class_cc&SubClass_ss and USB\Class_cc compatible IDs, in that order.
The existing whole-device match cannot bind either child. HOSTCTL
retains its USB inventory layout.
[IAD enumeration and IDs](https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/support-for-interface-collections#enumeration-of-interface-collections-on-usb-devices-with-iads).

| Combination or existing workload | Path |
|---|---|
| v3 provider, v5 host | Legacy registration and whole-device PDOs. GetDescriptor, Control, Submit/Cancel and Abort work. Iso remains unavailable. |
| v4 provider, v5 host | Same legacy path, including ASAP SubmitIso at 52 bytes. |
| v5 provider, v3 or v4 client | Legacy callbacks and operations for legacy attachments, including already-owned cameras. Function-owned attachments are excluded at notification and operation entry. v4 clients keep ASAP SubmitIso. |
| Hosted USB audio on a legacy attachment | Whole-device IDs, SELECT_CONFIGURATION and SET_INTERFACE. ASAP streaming through v4 SubmitIso with legacy Cancel and Abort, including with a v5 host and a v4 provider. A driver with only a whole-device Brio match cannot bind an MI child. |
| Hosted mass storage (usbstor.sys) on a legacy attachment | Existing class/whole-device matching, bulk IN/OUT via Submit and mass-storage class control and stall recovery via legacy Control/Abort. |
| Hosted USB network miniport on a legacy attachment | Existing whole-device binding, vendor/class controls and queued bulk RX/TX plus interrupt status through the legacy Control/Submit/Cancel/Abort slots. A direct WINUSB client such as RLTKLAN keeps the same legacy path. |
| Other composite devices and separate hosted controllers | Keep native-bind-before-legacy-arrival ordering and whole-device identities for other VID/PIDs. Hosted controller and hub devices serve their own URBs under section 3. |

### 7.4 Descriptor, selection and transfer bounds

For an eligible VID/PID with an active function registration, read the
configuration at index zero by its nine-byte header, then issue a single
configuration GET_DESCRIPTOR with wLength equal to wTotalLength.
Require type 2, length 9, a nonzero configuration value and
9 <= wTotalLength <= 4096 before the second request. Require exactly
wTotalLength returned and matching header bytes on the second read.
The Brio's 2453 bytes fit. Use a separate 4096-byte, nonpaged,
page-aligned DMA-addressable buffer below 4 GB for function endpoint-zero data and
candidate reads. Keep the setup slot and scratch space in the existing
device page. Check that the entire DMA range is addressable and actual
<= requested. Copy IN data only after completion and validation.
Serialize use of setup and staging across enumeration, both functions
and recovery. The legacy path keeps its 2048-byte staging and existing
configuration selection. Cache the active physical configuration and two views in separate
nonpaged allocations of at most 4096 bytes apiece. Release provisional
storage on decline or allocation, read or validation failure. A truncated
legacy configuration can never be offered as a function.

Walk the exact returned extent by bLength. Require at least two bytes
before reading a descriptor header, 2 <= bLength <= remaining, and
the recognized type's minimum length before reading fields (9 for
configuration/interface, 8 for IAD, 7 for endpoint). Reject nested
configuration headers, duplicate interface/alternate pairs, duplicate
endpoints in one alternate, endpoint zero and reserved endpoint-address
bits. Check the configuration interface count against distinct numbers,
each alternate's endpoint count against its descriptors and each IAD
range against the set of interfaces, using widened first-plus-count
arithmetic. Require alternate zero for every interface, exactly the two
Brio IADs described above, no overlap or unowned interface, and no
endpoint address shared across distinct interfaces in any alternate.
Addresses can recur in the same interface's alternates. Bound the
parser at 2 functions, 4 distinct interfaces, 16 alternates per
interface, 30 distinct nonzero endpoint addresses total and 30 endpoint
descriptors per alternate. Reject malformed periodic intervals or
packet/multiplier fields before pipe creation. For a high-speed
periodic endpoint require bInterval in 1-16, a payload of 1-1024
bytes and a transaction multiplier encoding of 0-2. Refuse any
alternate the EHCI periodic scheduler cannot support.

Make each view from a copied configuration header, the function's IAD
and its interface/alternate descriptor runs in encounter order, including
their subordinate class and endpoint descriptors. Exclude descriptors
outside those runs and the selected IAD. Before each append require
bLength <= 4096 - used. Rewrite wTotalLength and bNumInterfaces once
the view is complete. GetFunctionDescriptor accepts configuration and
device types at index/language zero. For string type 3 allow string zero
(language zero), the physical device's advertised manufacturer, product,
serial and configuration strings, and the function's advertised
interface/IAD strings. Require an advertised language for nonzero
strings. Validate type and even bLength of at least two, within the
actual returned extent, using a maximum 255-byte string read. Other
descriptor types return UC_ERR_NOT_SUPPORTED. Unowned strings return
UC_ERR_ACCESS. Copy min(length, descriptor bytes), including header-only
reads, to a caller buffer of 0-4096 bytes. Only length zero permits null.

Selection mode 1 supplies one pair per member interface, mode 2 one
pair, and mode 3 none. A host SELECT_CONFIGURATION must match the
function view's configuration value before mode 1 is called. Validate membership, alternate existence and
array extent before changing any pipe. Serialize with endpoint zero.
Gate and drain pipes of the affected interfaces, save their old
selection and provision new pipe state. Commit selected alternates
and invalidate replaced WDMHOST pipe handles only after all changes
succeed. Rollback restores the old alternates and usable pipe descriptions.
An endpoint whose interface had switched starts at DATA0 and unhalted
after restoration, with an empty iso schedule. A rollback failure
closes the function to ordinary I/O until port recovery or departure.
Deselect releases host-visible handles and returns the interfaces to
alternate zero. WDMHOST gates new submissions before changing its
public selection and waits for calls already validating a pipe handle
to enter or abandon submission before invoking the provider. That
prevents a stale handle from submitting to a replacement pipe at the
same address. The provider owns the physical SET_CONFIGURATION.

FunctionControl requires setup.Length <= bufBytes <= 4096, valid
buffer storage for setup.Length and a timeout of at most 5000 ms
(zero selects 5000). Permit class/vendor interface or active-endpoint
recipients. Check the low byte of interface wIndex against the function,
preserving the high byte for UVC entities. Endpoint recipient wIndex must
name an active address with high byte zero. Permit standard read-only
GET_STATUS for the device, a member interface or an active endpoint,
with USB-defined direction, value, index and length. WDMHOST answers descriptors from the validated views, GET_INTERFACE
from the committed alternate (zero after deselection), and
GET_CONFIGURATION from the committed logical selection (zero when
unselected). It routes stall clears through recovery.
Reject generic device-wide, other-recipient and standard mutation
requests. Return an actual count on success, including a short IN.

SubmitFunction uses the existing nonpaged UC_XFER, buffer and Complete.
Id equals token.Attachment, Pad and Private initially equal zero/null,
and Endpoint must be active on the selected alternate for the function.
A null iso argument selects bulk/interrupt and a non-null one selects
isochronous. Len is 1 through UC_XFER_MAX (0x40000). For iso require
1 through UC_ISO_MAX (256) packets and a nonpaged array of PacketCount
times 16 bytes (4096 maximum). The host validates the variable URB
extent by division before reading the array, then verifies the transfer
buffer or locked MDL extent. The provider requires Offset <= Len and
Length <= Len - Offset before forming an end offset and ordered,
non-overlapping ranges. Zero-length packet slots are allowed. A packet
must fit the active descriptor's capacity, (wMaxPacketSize & 0x7ff)
times (1 + bits 12:11), with multiplier encoding 3 invalid. Sum actual
bytes only for successful packets, each bounded by its input Length.
Use the DMA-safe path with at most one UC_XFER_MAX-byte bounce buffer
per request and a limit of eight outstanding requests per attachment
shared by the two functions. At DISPATCH_LEVEL use already provisioned
resources and return UC_ERR_BUSY if unavailable. A request whose iTDs
cannot all fit in the pipe's 128-entry descriptor pool also returns BUSY.
Rejection before
acceptance produces no callback and retains no caller storage.

### 7.5 Frame and bus queries

Extend FRINDEX's 14-bit microframe count under the EHCI scheduler lock
with a 64-bit accumulator. Sample at least every second while running
(the register wraps in 2048 ms), including while no iso pipe is active.
If the hardware clock loses continuity, retire affected attachments
before establishing a new epoch. Use the low 32 bits of the accumulated
frame count (microframes divided by eight) for the current-frame URB
and USBDI QueryBusTime. A port reset leaves the controller clock running.

For explicit scheduling use the signed modular difference from the
current 32-bit frame (the half-wrap value is out of range). Apply
the difference to the full current frame epoch and use the first
service slot in the requested frame at the endpoint's reserved phase
(period 2^(bInterval-1) microframes). If the frame has no service slot,
the absolute frame difference is at least 900, or the last packet
would be at or beyond now + 900 frames, return UC_ERR_BAD_FRAME. A start
earlier than now + 16 microframes within that window returns UC_ERR_LATE.
Reject overlap or insertion before an already queued request on that
endpoint with UC_ERR_BUSY. For ASAP choose the first phase-aligned slot
at or after the queued tail and the lead threshold, targeting eight
frames of lead for an idle or late pipe. Return BUSY if the last slot
will not fit. Check resources and commit the entire schedule atomically
with admission. Explicit requests never shift to an ASAP slot. On
linking, ActualFrame is the low 32 bits after dividing the scheduled
start by eight. Set its valid bit even for frame zero and retain it on
later cancel or removal. Initialize both result fields to zero for each
request and leave them clear if no schedule was linked. WDMHOST writes
StartFrame in the URB only when valid.
[USB isochronous scheduling](https://learn.microsoft.com/windows-hardware/drivers/usbcon/transfer-data-to-isochronous-endpoints).

QueryFunctionBus snapshots under the controller's scheduler lock.
TotalBitsPerSecond is the high-speed line rate, 480000000.
ConsumedBitsPerSecond is the sum of reserved periodic payload rates
on that controller, capped at the line rate. Count each scheduled open
interrupt or iso pipe once, including legacy/native and split pipes.
For each use its effective maximum payload bytes per service opportunity
and opportunity period in microframes from the scheduler. Add
ceil(payload * 64000 / period) using 64-bit arithmetic. Update at
periodic schedule insertion, removal and replacement, including reset
and detach. Idle open reservations count. The estimate covers payload,
excluding protocol overhead, retries and bulk/control traffic. It
reports reservations independently of measured traffic and grants no
periodic reservation.
[USBDI bandwidth units](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/usbbusif/ns-usbbusif-_usb_bus_information_level_0).

Cache a stable controller identity at PASSIVE_LEVEL in UTF-16, of the
form WINUSB EHCI bb:dd.f (PCI bus, device and function in hexadecimal).
NameBytes is even, at most 128, excluding a terminator. Both queries
require resident token storage and caller-owned nonpaged writable
outputs. Require an aligned ULONG for required, a non-null four-byte
aligned bus buffer when capacity is nonzero and a nonwrapping range.
Require a similarly aligned non-null ULONG for the frame. Required
is zero until a snapshot size is known, then 12 for header-only or
12 + NameBytes for the name. A short buffer returns UC_ERR_SHORT_BUFFER,
sets required and writes no payload. Null with zero capacity is a sizing
request. Neither query waits for a worker or endpoint zero.

WDMHOST receives the snapshot in a resident 140-byte local buffer.
Validate the returned length and even NameBytes <= 128 before copyout.
USBDI level 0 needs 8 bytes. Level 1 needs FIELD_OFFSET(
USB_BUS_INFORMATION_LEVEL_1, ControllerNameUnicodeString) + NameBytes,
with no terminator. Validate the caller's nonpaged storage and use the
incoming BusInformationBufferLength as capacity. Report bytes written
in that ULONG and the required size in BusInformationActualLength if
supplied. On a short buffer write no payload, report zero written and
return STATUS_BUFFER_TOO_SMALL. Other levels return STATUS_NOT_SUPPORTED.
Internal GET_BUS_INFO uses the same header-only snapshot for bandwidth
and name length in USB_BUS_NOTIFICATION. Translate the port status bits
to USBD_PORT_CONNECTED and USBD_PORT_ENABLED.
[QueryBusInformation](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/usbbusif/nc-usbbusif-pusb_busiffn_query_bus_information),
[USB_BUS_INFORMATION_LEVEL_1](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/usbbusif/ns-usbbusif-_usb_bus_information_level_1),
[GET_BUS_INFO](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/usbioctl/ni-usbioctl-ioctl_internal_usb_get_bus_info).

### 7.6 Cancellation, recovery and removal

After successful submit the provider owns the request until exactly one
Complete callback. Completion may race the caller's return from submit. The caller retains and leaves untouched the transfer,
buffer, iso record and packets until then. The provider records the
original UC_XFER address, token, pipe generation, request kind and iso
record in its live-request record. Publish its reference in Private under
the queue lock. Cancel receives the same original UC_XFER for bulk and
iso. Look up that address in the live queue under the lock and confirm
its Private association before marking the request. Clear Private and
arbitrate completion under the lock before invoking Complete outside it.
Cancel of a request with a committed result is a no-op. Provider request
and device rundown references survive until the callback returns. The
host keeps its own IRP and cancel-worker references until both paths
finish. The caller may reuse the UC_XFER address only after completion
and after any Cancel calls for that submission have returned.

Cancel wins with UC_ERR_CANCELLED if it marks the request first. Unlink
a scheduled iso request's own iTDs, wait for the hardware to let them go
and preserve adjacent requests' reservations and starts. A bulk or
interrupt unlink may pause and rebuild the queue at the last completed
transaction, preserving the toggle and pending peers. Gate and drain
admits no replacement work. Pending transfers ended by selection, pipe
recovery, unregister or a present-device port reset complete with
UC_ERR_CANCELLED. Physical departure or committed cycle ends pending
transfers with UC_ERR_NODEV. The first terminal decision under the
admission/queue lock wins. Keep committed results and results of
completed packets, and mark unexecuted packets with the terminal
status and zero actual length. Never replay a drained URB.

Only submit has an individual provider Cancel. WDMHOST cancels a queued
synchronous IRP before entering the provider. Once entered, the provider
finishes the bounded synchronous action or its rollback. The host
completes a cancelled IRP without publishing returned data. A completed
hardware side effect still takes effect. Operations return UC_ERR_BUSY
during a temporary gate and UC_ERR_NODEV on removal or with a retired
key. The following rules govern each call.

| Request | Gate, cancellation and departure |
|---|---|
| RegisterFunctions | Serialize with offers. Unregister closes admission, drains requests, sends final removals and waits for callbacks before returning. Unregister cannot be cancelled after entry. |
| GetFunctionDescriptor | Cached reads pin their view. String reads use serialized, bounded endpoint zero. Discard copyback and return NODEV if departure wins. |
| SelectFunctionInterfaces | Drain only affected pipes. Finish the change or rollback after admission; on departure skip further hardware writes, discard pending state and return NODEV. |
| FunctionControl | On departure stop/drain endpoint zero. Let an already completing request finish. Return NODEV without copyback if departure wins. |
| SubmitFunction | Cancel by original UC_XFER using the terminal status and hardware rundown rules above. |
| QueryFunctionFrame, QueryFunctionBus | Take a short live reference, snapshot while admitted and release it on return. A departure that closes admission first returns NODEV. A committed snapshot can finish. |
| FunctionOperation, pipe codes | Gate the named pipe, drain and wait for callbacks, then perform recovery. Endpoint disappearance or physical departure prevents further hardware writes and returns NODEV. |
| FunctionOperation, port codes | Execute on the serialized enumeration worker with bounded hardware waits. Revalidate token and port at execution so queued work cannot act on a replacement device. Disconnect before the operation commits returns NODEV and enters normal departure. |

Abort drains the active endpoint and retains halt and toggle state.
Reset-only clears the host halt and reinitializes its queue while
preserving the data toggle, without issuing CLEAR_FEATURE. Clear-only
sends CLEAR_FEATURE(ENDPOINT_HALT) and synchronizes the host data toggle
to DATA0 after success, without resetting the queue or clearing a host
halt. Reset-and-clear performs both and opens the pipe only after both
succeed. A failed reset or clear leaves the pipe closed to new transfers
until recovery or reselection. For iso, clear-only is unsupported.
Abort, reset-only and combined recovery clear iso scheduling state
without an endpoint halt request or a data toggle.

Port status reads the real parent hub port or EHCI root port. Reset is
attachment-wide. Gate both functions, drain endpoint zero and all
pipes, and keep the saved descriptors, selections and public handles.
Reset the actual port and readdress the device. Verify speed and
device/configuration identity against the cached descriptors, then
restore physical configuration and both functions' selected alternates.
Rebuild pipes unhalted with DATA0 for non-iso and empty iso timelines.
Commit successful restoration for both functions at once, with their
existing tokens and pipe handles. Prior pending URBs have completed.
Clients reissue any class setup lost in the reset. If restoration fails
while still attached, leave both functions gated in a failed state.
Ordinary I/O and queries return UC_ERR_IO. Either function can request
port status, retry reset from the same saved state or request cycle.
A changed identity or speed retires the attachment. Return the actual
failure on the initiating request.

A port cycle commits departure of both old functions, using detach
rundown. Then reset the actual port and enumerate it afresh, making a
new ownership decision with new tokens and PDO instances on acceptance.
Return success only if reset and fresh enumeration succeed. Report
disconnection or hardware/enumeration failure to the old caller and
leave the old tokens retired. Cycle is logical removal and reattach
with a real bus reset. Power switching is not required.
[Pipe recovery](https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/how-to-recover-from-usb-pipe-errors),
[Reset port](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/usbioctl/ni-usbioctl-ioctl_internal_usb_reset_port).

At departure close admission and unpublish both keys before removals.
Wait for in-progress arrivals, stop endpoint-zero I/O and drain every
accepted transfer, active call and completion callback. Send removals
before releasing the provider's pipes, DMA, cache and attachment
context. A worker draining an attachment never waits on queued work
behind it or on its own cycle/reset job. Queued jobs revalidate when
they run. Notify the host without waiting for PnP. On the first function
removal, the host marks both PDOs gone before queuing retirement, and
frees contexts only after its own PnP, IRP, interface and cancel/completion
references have gone away. A cycle IRP holds its host reference through
return and never waits for final PDO destruction. Unregister observes
the analogous rundown. No waits or callbacks run with the admission
or scheduler locks held.

### 7.7 Verification ownership

- WINUSB owns the provider build, x86 ABI assertions and provider host
  fixtures for its enumerator, staging, EHCI scheduling, accounting,
  cancellation and port code. Cover 2048/2453/4096-byte configuration
  reads, oversize and short returns, malformed layouts, eligibility and
  companion handoff, early and late registration, legacy ID exclusion,
  active-alternate endpoints, frame zero and clock wrap, lead/horizon/
  overlap, cancellation with neighboring iTDs intact, accounting updates
  and root/hub reset success, failed restoration, cycle and detach.
  Record the provider revision and build.
- rdc-winwdm owns the MSVC 6.0 WDMHOST build and the src/qa consumer fixtures in
  make check. Exercise v3/48, v4/52, v5/84, truncated, mislabeled and
  null-slot tables, old consumers against the v5 prefix and v4 audio
  SubmitIso with the extended consumer. Check legacy audio, storage and
  network URB paths, function IDs and isolation, descriptor and URB
  bounds, selection/rollback, class requests, scheduled and ASAP
  translation, per-packet results, bus sizing, recovery and cancel/remove
  races.
- rdc-winwdm owns the joint guest record using separately built images.
  Record both revisions and hashes, the negotiated table, actual
  controller and speed. Run NT 4.0 then NT 3.51 per
  [AVStream step 4b](../testing/avstream-step-4b.md). Read both attachment
  orders, legacy I/O on unrelated devices and both Brio functions
  during capture and recovery. The provider implementation tests and
  joint guest readings furnish evidence beyond the host's fake table.

### 7.8 Delegated decisions

1. **Provider and ABI** (sections 7.1-7.2). (a) Build in WINUSB and use
   existing discovery with an append-only eight-slot suffix. (b) Use a
   new discovery entry and a second table. **Recommended: (a)**, to keep
   v3 and v4 clients and the host's v4 iso slot usable.
   **Decided** under the maintainers' standing instruction: (a); delegated.
2. **Ownership and already-present devices** (section 7.3). (a) Opt in
   before first binding, reserve both Brio functions and reattach a
   camera already bound through the legacy path. (b) Tear down the live
   owner at registration. **Recommended: (a)**, to let the existing
   owner finish and give each attachment one binding policy.
   **Decided** under the maintainers' standing instruction: (a); delegated.
3. **Controller scope and accounting** (sections 7.1 and 7.5). (a) Start
   with actual high-speed EHCI and report its periodic payload reservations.
   (b) Add the function API on every controller and synthesize a bandwidth
   answer. **Recommended: (a)**, to account for the controller that
   supplies the frame counter.
   **Decided** under the maintainers' standing instruction: (a); delegated.
4. **Recovery** (section 7.6). (a) Drain both functions, preserve handles
   on successful reset and retire both identities on cycle. (b) Make
   both operations force re-enumeration. **Recommended: (a)**, to give
   reset and cycle their respective WDM recovery semantics.
   **Decided** under the maintainers' standing instruction: (a); delegated.
