# 0056 - Hosted PCI USB controller inventory

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (roadmap question 11), an independent pre-code review having checked the ABI, the lifetime rules and the storage provider call paths.

**Roadmap:** tasks 4.10 and 4.10-R, questions 567 to 569.

## Sources

Design records 0003 (hosted device tree), 0035 (numbered SCSI port detection)
and 0037, section 3.7 (first-walk PCI inventory). The consumer's requirement
is in rdc-usb-windows design record 0102 at commit
`b194bf571e861e56fa47f79f3c6680eac0ca50d9`. The storage examples below
come from rdc-usb-class-drivers at commit
`efa37e9a170d756a91887a9a85b3355e33e59335`,
`src/basic/storage/rdcumsnp.c` (NtPortCreate and the
NT initialization path) and `src/basic/uas/rdcuasfd.c`
(FdPortTake and FdPortGive), with the unit's `IOCTL_SCSI_GET_ADDRESS`
answer in `src/basic/uas/rdcuaspd.c`.

The Windows 2000 DDK 5.00.2195 declares CTL_CODE, FILE_READ_ACCESS and
METHOD_BUFFERED in devioctl.h. Its ntddk.h declares the buffered IRP system
buffer, device control lengths, and the IRP I/O status block. The host's
existing PnP wait is made at PASSIVE_LEVEL.

## Interface

Open `\\.\WDMHOST` for GENERIC_READ and send
`WK_IOCTL_HOST_CONTROLLERS` (`0x00226430`, FILE_DEVICE_UNKNOWN,
function 0x90C, METHOD_BUFFERED, FILE_READ_ACCESS) with no input.
The public header is `src/include/wkhostinv.h`.

The output starts with eight little-endian 32-bit words, in order: Size
(total bytes required), Version (1), HeaderSize (32), ControllerCount,
ControllerSize (44), PortCount, PortSize (28), Flags. The controller
array follows at HeaderSize and the port array follows immediately after
the controller array. Each row consists of little-endian 32-bit words.

- Controller row: Node, Bus, Device, Function, VendorId, DeviceId,
  BaseClass, SubClass, ProgIf, Kind, State. Node identifies the live tree
  node for this boot. The first PCI walk supplies known USB functions
  without a node, with Node unknown and State unclaimed. Current PCI
  nodes, including functions published after the first walk, take
  precedence at their BDF. Kind derives from USB class 0C/03 and ProgIf
  00/10/20/30 for UHCI/OHCI/EHCI/xHCI. Other USB programming interfaces
  have unknown kind. A started controller has a live function stack.
- Port row: ControllerNode, StorageNode, PortNumber, PathId, TargetId,
  Lun, DiskNumber. PortNumber is the decimal suffix of the recorded
  `\Device\ScsiPortN` name. The two node fields describe the origin
  observed at creation. Both are unknown when no live origin can be
  established. PathId, TargetId, Lun and DiskNumber are unknown in
  version 1. An unknown numeric field uses `0xffffffff`.
- Flags reports first-walk inventory overflow and name-record loss.
  The list is limited to devices known to this WDMHOST instance.

With fewer than 32 output bytes the request returns
STATUS_BUFFER_TOO_SMALL and zero bytes. With room for the header alone
it returns STATUS_SUCCESS and 32 bytes with the required Size. Retry
when the returned byte count is less than Size. A full response returns
exactly Size bytes with STATUS_SUCCESS. The snapshot can change between
requests. Nonzero input length is refused. The host zeroes every returned
byte before filling its fields. The v1 header and row prefixes keep their
meanings. Append compatible fields and grow their declared sizes and
strides. Clients check the sizes, skip trailing fields and refuse an
unknown Version. An incompatible format needs a new version and a
separate request code if v1 availability is to be preserved.

## What the evidence covers

The query holds the existing PnP lock while reading the PCI inventory and
tree, and takes the tree spin lock for the name list. It refuses a
reentrant call from the thread already holding the PnP lock. It asks no
hardware, calls no hosted driver and writes no registry data.

The name record captures the current START_DEVICE node when the node's
function driver creates a canonical numbered controller object on the
same PnP thread. The snapshot resolves that origin through the live
started ancestors to the nearest PCI USB controller. Failed, stopped
and departing nodes cannot establish a live association. An object with
deletion requested is omitted even when its deletion is deferred. The capture uses existing create and delete
hooks and preserves their boot and shutdown role checks.

UAS allocates a port per function during START_DEVICE. A client that
knows it is using that provider can join the disk's own SCSI address to
its port, subject to a fresh query and the address range of the disk's
interface. A port row alone describes the observed creation context.
A shared port created before any node exists can serve several
controllers. Its row carries unknown node fields. WDMHOST has no
per-target map for that provider and no mapping to the native class
driver's HarddiskN objects. It cannot supply conversion proof for those
disks from this snapshot alone.

## HOSTCTL and readings

`HOSTCTL controllers` prints controllers and ports.
`HOSTCTL controllers /machine` prints ASCII tab-separated decimal
records with CRLF endings. An H row carries Version, Flags,
ControllerCount and PortCount. C and P rows carry the fields of their
respective public rows in order. Unknown fields print as 4294967295.
Success exits zero. Failures exit nonzero. Command wording is draft.

Host tests check field sizes and offsets, exact and short buffer
responses, zeroing, port-name parsing, snapshot validation and output.
Build the NT images and check their imports. In the guest reading,
query Windows NT 3.1, 3.50, 3.51 and 4.0 on QEMU with hosted PCI USB,
multiple controllers, a UAS function, a shared port and removal/restart.
Reconcile disk-side SCSI addresses with live port rows and confirm
that shared ports stay unassociated.

## Questions and answers

- 567. Transport: buffered read-access IOCTL (Recommended) or registry
  snapshot. Take the IOCTL and negotiate with a successful size header.
- 568. Association: report live observed origin and preserve unknowns
  (Recommended), or infer from the driver or controller count. Take the
  observed origin, keeping shared ports unassociated.
- 569. Command: human output plus `/machine` TSV (Recommended), or human
  output alone. Take both.
