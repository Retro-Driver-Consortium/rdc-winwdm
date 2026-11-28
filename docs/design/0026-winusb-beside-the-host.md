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

## 7. Proposed version 5 client interface for hosted video capture

**Status:** proposed. Section 7 is pending agreement. The agreement in
sections 1 through 6 applies to controller ownership.

### 7.1 Scope and negotiation

Extend the NT client table of the separate WINUSB provider and its consumer
in WDMHOST for the first host leg of design record 0050, section 3.5. The
first qualifying controller is EHCI. Scope the new path to the high-speed
Logitech Brio 100 (046D:094C) with valid video and audio interface
associations. Keep whole-device enumeration and the existing transfer path
for legacy clients and all other devices. The controller ownership rules
above still apply.

The version 4 source reading used WINUSB's `src/nt/src/winusbcli.h` (SHA-256
`bc8806707f0a4c5d3967d709e3eed41855565ecb215b671e5d3460d8d2d9f415`) and
`ntcli.c` (`f72b2af8b4ea0a122c4e4bee05e6929ddd1cc0cdba0265ad1adc8887783814f2`).
The client discovery uses the device extension magic 0x56444E55 and a
cdecl table. Version 3 ends at Abort and version 4 adds SubmitIso.
Append version 5 entries to that prefix, retaining calling conventions,
entry offsets, existing structure sizes and legacy semantics. A consumer
checks both Version and Size before accessing an appended entry, then
checks the entry pointer. A provider truncates the internal interface
query to the caller's output buffer size and reports the copied size.
Establish the version 5 function path only when both sides support all
mandatory entries.

Proposed entries in append order:

| Entry | Contract |
|---|---|
| RegisterFunctions, UnregisterFunctions | Register an interest callback and function arrival/removal callbacks at PASSIVE_LEVEL. Report the physical ID, separate function token and the IAD identity. Callbacks only publish or queue work. Unregister drains callbacks and leaves an already claimed attachment gated until it is removed. |
| GetFunctionDescriptor | Return the function's configuration view, or a permitted physical device or string descriptor. Report the bytes actually copied and permit header-only configuration reads. |
| SelectFunctionInterfaces | Set or release the function's selected alternates. Validate the supplied interface/alternate pairs before changing any endpoint. Return the final status after rollback if a step fails. |
| FunctionControl | Execute a setup packet with the same buffer, length, timeout and actual-count contract as Control, validating its recipient against the function. |
| SubmitFunctionTransfer, SubmitFunctionIso | Submit bulk/interrupt or isochronous I/O using the function token. Reuse UC_XFER completion and Cancel. Add a caller-owned frame request/result only for the isochronous entry. Retain it and the packet array until completion. |
| QueryFunctionFrame, QueryFunctionBus | Return the 32-bit frame or snapshot the controller name and bandwidth using the token. Callable through DISPATCH_LEVEL. |
| FunctionPipeOperation | Abort, reset-only, clear-only or reset-and-clear on an active endpoint of the function. Complete at PASSIVE_LEVEL. |
| FunctionPortOperation | Get port status, reset or cycle the physical port mapped from the function token. Run hardware operations at PASSIVE_LEVEL. |

Synchronous configuration and control operations run at PASSIVE_LEVEL.
Submission and completion retain the existing IRQL and ownership rules.
A successful submission transfers ownership until one completion callback.
A synchronous rejection transfers no ownership and produces no callback.

The provider's version 4 `usbcore.c` (hash in section 2) caps configuration
reads and endpoint-zero staging at 2048 bytes. The Brio declares 2453
bytes (0x0995). The new path needs an endpoint-zero staging buffer and
cached active configuration that can accommodate that response. Preserve
the device page's existing scratch area. The provider must reject truncated
or malformed descriptor data before offering function children. Another
version 4 limitation is that generic endpoint lookup in `ntcli.c` takes
the first matching endpoint address across all alternates. The new path
must use the endpoint descriptor of the interface's active alternate.

### 7.2 Function ownership

Registration for the new path is an explicit opt-in. The provider offers
the attachment for function use before native class drivers bind those
interfaces. WDMHOST's interest is based on a hosted video-function match.
A camera already owned when WDMHOST registers requires a new attachment
before it can enter this path. Version 3 and 4 clients keep their existing
registration and can continue operating on legacy attachments. On a
version 5 attachment, the provider enforces the function boundaries and
prevents generic whole-device operations from bypassing them. A function
token identifies the physical attachment generation and an interface
association's first interface. It expires on detach or cycle.

Validate each association's contiguous range against the configuration and
require an alternate zero for each interface. Reject overlapping ranges
and endpoint addresses shared by different functions. Keep the interface
numbers from the original descriptors and supply a configuration view
containing only the function's descriptors, with its own wTotalLength
and bNumInterfaces. The host reports the revision-qualified and short
VID/PID/MI hardware IDs and compatible IDs derived from the association's
class, subclass and protocol. For the Brio the video PDO is MI_00 for
interfaces 0-1, and the audio PDO is MI_02 for interfaces 2-3. A whole-device
ID cannot bind a driver to either. HOSTCTL keeps its existing USB inventory
layout. [Enumeration of IAD interface collections](https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/support-for-interface-collections#enumeration-of-interface-collections-on-usb-devices-with-iads),
[Configuration selection for USB functions](https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/how-to-select-a-configuration-for-a-usb-device).

The provider owns the physical configuration and serializes endpoint zero
for both functions. Each function's SELECT_CONFIGURATION chooses from
that configured device and sets only its interfaces. Deselect drops the
function's handles and returns its interfaces to alternate zero. Neither
operation issues a physical SET_CONFIGURATION that could reset the other
function. Alternate changes drain and invalidate the affected endpoints
only, and a failed selection must leave the previously usable selection
intact or report the function unavailable if rollback fails. Interface
recipient controls use the low byte of wIndex for ownership, preserving
the high byte for a UVC entity. Endpoint recipient operations check the
active endpoint set. Device-wide standard mutations belong to the
provider. Departure closes admission for both PDOs and drains outstanding
transfers before destroying their contexts.

### 7.3 Frame, bus and recovery operations

Add a scheduled isochronous submission with a distinct ASAP flag and a
requested 32-bit USB frame (one millisecond). On completion it returns
the controller's actual scheduled frame and a separate validity flag.
Frame zero is meaningful. The EHCI scheduler uses its extended FRINDEX
counter in microframes. Convert the frame at the controller boundary,
check lead time, periodic-ring horizon, the end of the last packet and
endpoint overlap under the scheduler lock. Map an out-of-range start to
USBD_STATUS_BAD_START_FRAME and an in-range start missed before it could
be scheduled to USBD_ISO_NOT_ACCESSED_LATE. An ASAP submission reports
the position actually chosen by the scheduler. The results use the existing asynchronous ownership and
cancellation contract. High-speed packet capacity uses the selected
descriptor's transaction multiplier. Expose the same EHCI frame clock via
the current-frame URB and USBDI QueryBusTime. Sample the hardware often
enough to extend the counter across register wrap. Keep the full 32-bit frame epoch when
converting from microframes. The version 4 SubmitIso
limits and entry remain available. [Isochronous URB](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/usb/ns-usb-_urb_isoch_transfer),
[USB bus interface](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/usbbusif/).

Provide the controller identity and bandwidth through USBDI bus
information levels 0 and 1. Level 0 returns the bandwidth fields and
level 1 adds the counted controller name. Account for caller buffer
length and report the size needed for short buffers. The internal
GET_BUS_INFO request uses the same provider snapshot for its bandwidth
and controller name length fields. Keep the data
queryable without waiting for endpoint zero or a worker. Record the
meaning and source of the provider's bandwidth accounting. [QueryBusInformation](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/usbbusif/nc-usbbusif-pusb_busiffn_query_bus_information).

Keep pipe abort, host-only reset, device-side clear stall and combined
reset/clear distinguishable. Reset-only clears the host's halted state,
retains the toggle, and never sends CLEAR_FEATURE. A pipe with pending
transfers must be drained first. Isochronous recovery clears the
scheduler's pipe state without sending endpoint halt requests. Run port
work on the provider's serialized enumeration worker. A port reset gates
and drains both functions, restarts the physical device, and restores
its active configuration, alternate settings and pipe state without
changing the public handles. On failure leave the affected attachment
closed to new I/O until recovery or departure. A port cycle retires the
old tokens and enumerates a new attachment through normal removal and
arrival callbacks. Report hardware disconnection and reset failures to
the caller. [USB recovery operations](https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/how-to-recover-from-usb-pipe-errors),
[Reset port IOCTL](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/usbioctl/ni-usbioctl-ioctl_internal_usb_reset_port),
[Pipe URB functions](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/usb/ns-usb-_urb_header).

### 7.4 Verification

Exercise the host path in `src/qa` through `make check`, with version 3,
4 and 5 tables, including a short version 5 table. Use a synthetic Brio
descriptor fixture with video 0-1 and audio 2-3. Cover malformed
associations, simultaneous function selection, function ID and endpoint
isolation, alternate changes and rollback, class controls, disconnect
during publication and departure of both functions. Check explicit and
ASAP starts, wrap, late submissions, packets in flight, cancellation,
current frame, bus information sizing, the distinct reset operations,
provider failures and configuration restoration after port reset. Check
the actual provider scheduler and recovery paths in its host fixtures
and build both components with their NT toolchains. The physical
camera reading has its own acceptance criteria.
[AVStream step 4b](../testing/avstream-step-4b.md).
