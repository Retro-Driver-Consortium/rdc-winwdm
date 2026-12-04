# 0056 - Hosted PCI USB controller inventory

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' decision on proposed design records (roadmap question 11), on the independent reviews' agreement with version 1. Version 2 is proposed, pending independent review.

**Roadmap:** tasks 4.10 and 4.10-R, questions 567 to 572.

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

The Windows 2000 DDK 5.00.2195 declares CTL_CODE, FILE_READ_ACCESS,
FILE_WRITE_ACCESS and METHOD_BUFFERED in devioctl.h. Its ntddk.h declares the buffered IRP system
buffer, device control lengths, and the IRP I/O status block. The host's
PnP lock uses a synchronization event and KeWaitForSingleObject with
a relative timeout, as declared in the same header.

## Version 1 interface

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

Clients probe with the largest header they know. The first 32 bytes are
a stable prefix. With fewer than 32 output bytes the request returns
STATUS_BUFFER_TOO_SMALL and zero bytes. When capacity is at least 32
but less than Size, the request returns STATUS_SUCCESS and exactly the
first 32 bytes, including the required Size and the actual HeaderSize.
This also applies when the header has grown beyond the probe's capacity.
Retry with a buffer of Size bytes. A full response returns exactly Size
bytes with STATUS_SUCCESS. The snapshot can change between requests.
Nonzero input length is refused. The host zeroes every returned byte
before filling its fields.

Compatible additions append fields and grow HeaderSize or the row
strides while keeping Version at 1. Clients validate sizes and strides,
skip appended fields and refuse an unknown Version. An incompatible
format needs a new version and a separate request code if v1
availability is to be preserved.

## Control-device access

The read-only inventory is intentionally available to any user who
can open the control device for GENERIC_READ. The snapshot contains PCI
identity, host node numbers and port numbers, with no kernel pointers.

Eject, restart and rescan require FILE_WRITE_ACCESS. Their buffered
requests use codes 0x0022A414, 0x0022A418 and 0x0022A41C respectively.
The former FILE_ANY_ACCESS codes are rejected. Use HOSTCTL and WDMHOST
from the same build for these commands. HOSTCTL opens the device for
GENERIC_READ | GENERIC_WRITE for the three node commands. WH_IOCTL_LEVELS
reads the reported levels. The level-setting commands write the
registry under its existing access checks.

## What the evidence covers

The query runs at PASSIVE_LEVEL and waits up to one second for the PnP
lock. A timeout returns STATUS_DEVICE_BUSY and zero bytes. A reentrant
call from the PnP owner fails immediately. Under the PnP lock, the host
stages controller rows once in a nonpaged array bounded by the live PCI
node count plus the first-walk entry count. It samples the PCI class
once per candidate because a hosted driver's config write can refresh
the PDO cache without the PnP lock. The count, row fill and port
association use the staged rows. If the staging allocation fails, the
query returns STATUS_INSUFFICIENT_RESOURCES and zero bytes. The tree
spin lock protects the name list while the host counts and fills port
rows. The version 1 query asks no hardware, calls no hosted driver and writes no
registry data.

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
They also cover a PCI class changing after capture and the node request
access bits.
Build the NT images and check their imports. In the guest reading,
query Windows NT 3.1, 3.50, 3.51 and 4.0 on QEMU with hosted PCI USB,
multiple controllers, a UAS function, a shared port and removal/restart.
Reconcile disk-side SCSI addresses with live port rows and confirm
the v1 port row for a shared port created in DriverEntry has unknown
node fields. For v2, compare its disk rows with each registered slot. On one guest, verify that a
non-administrator with a read handle can query the inventory but cannot
send the three node requests. Check that the former request codes fail,
that HOSTCTL can send the new requests with a write handle and that an
inventory query times out while PnP holds its lock for over one second.

## Questions and answers

- 567. Transport: buffered read-access IOCTL (Recommended) or registry
  snapshot. Take the IOCTL and negotiate with a successful size header.
- 568. Association: report live observed origin and preserve unknowns
  (Recommended), or infer from the driver or controller count. Take the
  observed origin, keeping shared ports unassociated.
- 569. Command: human output plus `/machine` TSV (Recommended), or human
  output alone. Take both.

## Version 2

The deployed v1 client requires Size to end at the last port row. Use
WK_IOCTL_HOST_CONTROLLERS_V2 (0x00226434, function 0x90D, buffered,
read access, no input) for the third array. Keep the existing request
and v1 wire reply. The v2 reply has Version 2 and appends DiskCount
and DiskSize to the header (40 bytes). Its controller and port rows
keep their v1 strides and contents. The disk rows follow the port
array, with 28-byte rows of seven 32-bit words, in this order:
ControllerNode, StorageNode, PortNumber, PathId, TargetId, Lun and
DiskNumber. The stable prefix and short-reply rules apply to both
requests. A v2 client falls back to v1 on an unsupported request.
Machine output appends DiskCount to the v2 H line and emits D rows in
wire order. V1 output keeps its existing columns.

Read the NT class disk's own address, using the canonical whole-disk
name \Device\HarddiskN\Partition0 and IOCTL_SCSI_GET_ADDRESS. The
NT 4.0 DDK src/storage/inc/NTDDSCSI.H and Windows 2000 DDK 5.00.2195
ntddscsi.h declare the IOCTL and its eight-byte SCSI_ADDRESS. The documented metadata request is directed
to a class device and returns the port, path, target and LUN. The
same kit's ntddk.h declares IoGetDeviceObjectPointer, the IRP builder
and IoCallDriver. Open for FILE_READ_ATTRIBUTES to avoid mounting a
file system. When the class driver answers GET_ADDRESS itself, the
reply gives its cached address information.
The DDK's CONFIGURATION_INFORMATION defines DiskCount as the count of
hard disks so far. Device type, flags and driver name use the DDK's DEVICE_OBJECT
and DRIVER_OBJECT declarations. Verify the object's name using the
object manager's ObQueryNameString export, which the host also uses
for registry names. The NT export catalogs cover both new imports.
A SCSI port or its unit objects alone can supply addresses. The
class object's name supplies the native disk ordinal. The address contract
is described in [IOCTL_SCSI_GET_ADDRESS](https://learn.microsoft.com/windows-hardware/drivers/ddi/ntddscsi/ni-ntddscsi-ioctl_scsi_get_address).

Scan at PASSIVE_LEVEL only, up to the configuration's DiskCount
capped at 256 ordinals, including gaps. Scan only when the host has a
live, uniquely numbered port with a registered unit or a known dedicated
origin and a number representable by SCSI_ADDRESS. Skip the scan if ScsiPortCount exceeds the address
range. Flag 4 reports either scan limit. Hold the PnP and spin locks
only while taking the topology snapshots. One CriticalWorkQueue item
at a time performs the scan. WDMHOST PnP work uses DelayedWorkQueue. The caller waits up to one second for this
work and returns STATUS_DEVICE_BUSY on timeout. After dispatch returns,
a pending class IRP gets a 100 ms completion wait. On timeout the worker
requests cancellation and omits that ordinal. The nonpaged request,
IRP and referenced file remain owned until completion and the worker
have both released them. Later scans skip an ordinal with an outstanding
request. The scan stays busy until the worker finishes. Per-disk
opens and the closing file dereference have no deadline, and dispatch
and cancellation can themselves block. A stalled disk stack can hold
one critical worker that NT also uses for cache-manager work and leave
v2 scans returning STATUS_DEVICE_BUSY for the rest of the boot. The
one-scan gate limits this exposure to one worker. PnP work is queued
separately. The Windows 2000 DDK's ntddk.h declares IoAllocateIrp,
IoSetCompletionRoutine, IoCancelIrp
and ExQueueWorkItem. Query only the native Disk or ScsiDisk base object
with the exact canonical
name, no verify-volume flag and no attached filter. The software open
and address request need readings on the stock NT class drivers.
Take the existing timed PnP wait to snapshot live origins before and
after the scan. Suppress duplicate disk addresses and discard rows on
changed ownership, a registration change during the shared-port scan,
or retirement of the port number. The original port rows describe all
recorded ports, including shared ports with unknown ancestry. Omit
disk rows when the class object is unavailable, the address fails
or is incomplete, or the live controller and storage origin is
unavailable. A disk count limit, filtered disk, unavailable name or
class response may leave disks unreported. A port retired by WDMHOST
is ineligible for the remainder of the boot, since a native disk
object may retain its former address. The join uses this boot's
current observations. A creation origin establishes controller ownership
only for the known dedicated `rdcuas.sys` provider. The image name is
the hosted loader's normalized basename and its START_DEVICE creation
must be observed. A provider using a different image basename cannot
use the dedicated join. A port that publishes shared units uses only the
per-unit join even if it has a creation origin. A disk row supplies
no persistent media identity. The class device may not exist for a unit
that arrived after the legacy
class driver's enumeration.

Read one full and one 32-byte v2 response with multiple disks and
controllers. Check the client and driver compatibility pairs, retry
and capacity handling, formatting and stale/ambiguous associations
on the host. On each target NT, compare the disk number and address
with the class disk's own observations, including gaps, two LUNs,
shared ports, port reuse, and arrival/removal. Record any class
driver that refuses or forwards the address query. Task 4.10-R checks
that the FILE_READ_ATTRIBUTES open of Partition0 mounts no file system
and reads no media, and that ordinal gaps do not hide later disks
within the scan limit. With the storage registration service present
and a nonzero ScsiPortN, check that the stock NT 3.1, 3.50, 3.51 and
4.0 class drivers answer IOCTL_SCSI_GET_ADDRESS themselves, returning
the correct port, path, target and LUN without forwarding the request
to the shared port. Check that the shared disks still enumerate,
mount and receive late drive letters.

### Version 2 questions and answers

- 570. Which transport? A separate v2 request with a third array and v1
  fallback (Recommended), or a stride that embeds variable disk
  data in each v1 port row. Take the separate request.
- 571. Which source supplies the disk identity? The class name and its
  own SCSI address joined to a live observed port (Recommended), or
  private class extensions or inferred disk ordinals. Take the
  class identity and require a unique live port.
- 572. Which disks print? Human disk lines and D records in /machine
  (Recommended), or human output alone. Take both.
- Which ownership evidence covers the shared port? Take the recommended
  per-unit registration by the provider, with ownership checked against
  its hosted function device. Keep observed creation origin for known
  dedicated UAS ports. Walking a disk's lower stack cannot identify a
  unit when the provider exposes only one port object for all slots.

### Shared port registration

`WK_IOCTL_HOST_STORAGE_UNIT_V1` (0x00222438) is a kernel-only buffered
internal device control on `\Device\WdmHost`, following the host's
internal control and optional routine-discovery conventions. It takes
one port device pointer as input and returns exactly one native pointer
to the version 1 update routine for a recorded shared port. The optional
call supplies the provider's function and port device objects, path,
target, LUN and publish/withdraw operation.
WDMHOST finds the node by its live function attachment captured from
AddDevice and verifies that the same driver owns the recorded port.
The update uses the tree lock alone and makes no calls into the provider.
The provider makes the call within its slot lifetime. WDMHOST clears
records on port deletion and stack removal. Host checks exercise caller
identity, duplicate and conflicting units, capacity, withdrawal and
both removal paths. The table is capped at 256 registrations.
A registered slot describes the current function under the class ordinal. A subsequent device using that slot can have different
media. Ineligible and conflicting associations produce no disk row. Shared slot addresses come from the class's cached inquiry address.
A request forwarded to the shared port has no unit address of its own.

## Late ScsiDisk class alias

Proposed amendment (recommended option, lane decision). The NT 3.51
storage reading in task 4.10-R found a usable drive with no inventory
disk row. The storage provider can load the stock ScsiDisk class under
the volatile service name RdcUsbDiskClassAlias. On a name collision it
can retry with a positive decimal suffix. The ScsiDisk service omits an
explicit ObjectName on that load, so the I/O manager names the driver
object after the alias service. The canonical whole-disk device still
belongs to ScsiDisk. The inventory's owner check previously accepted
only \Driver\Disk and \Driver\ScsiDisk.

In rdc-usb-function-drivers at
`f3bf98089e972df20f3aa3f9f04c97ce8a09de2b`, see
`src/basic/storage/rdcumsnp.c` (NtScsidiskService, NtLoadClassAlias
and NtIsClassDisk). NtLoadClassAlias uses the unnumbered name when
NtAliasNumber is zero and adds the decimal suffix for subsequent
numbers. The provider checks the native service's image and owner
defaults and loads the stock image through its alias link to
the system drivers directory. The class-rig rdcumsc.sys image
(SHA-256
`848310c18240de27f0fd9050d270fa3a30cc5a877aeab33ea271b18b701cd5ad`)
contains the corresponding service, owner and image-link names. In
that image, VA 0x1fce1 loads the alias service name and VA 0x1ff36
loads the alias driver object name.

The NT 3.51 SCSIDISK.SYS image (19,952 bytes, SHA-256
`5d72b37d870d64396fbb057283729c307544c9273b9e8dad15117f8fb8922ae7`)
uses DiskCount to form the Partition0 name and increments the same
field at VA 0x1234e after successful creation. DriverEntry installs the
device-control dispatch at VA 0x12136. That dispatch reaches the
0x41018 case at VA 0x11bba. The success path at VA 0x11bef copies
the four cached address bytes and completes with eight bytes. This path
also covers a removable disk and never forwards GET_ADDRESS to the port.

Accept the case-insensitive, counted \Driver\RdcUsbDiskClassAlias name
with either no suffix or a canonical positive ULONG suffix. Continue to
check the canonical Partition0 object name, disk type, initialization
and verify flags, and the unfiltered base object. Keep the same
read-attributes open, buffered metadata request, deadlines and
before/after ownership checks. The driver name uses the existing
kernel-object trust model. The inventory does not use the alias to
infer a disk address or a controller association.

Log at most 16 per-disk breadcrumbs per scan, including an alias match.
The per-disk budget bounds work in the host logger even when the
256-ordinal scan finds many gaps. The guest reading (third run of lane C,
`docs/testing/wwusb4-usb-readings.md`) established that the earlier NT 3.51 run
used the alias (`inv: disk 1: class alias \Driver\RdcUsbDiskClassAlias`) and
confirmed the disk row on NT 3.51 and NT 4.0. Keep the v1 and v2 formats and output wording.

### Inventory diagnostics

Recommended option, lane decision. Each summary logs its first count
tuple and later changes to that tuple. A poll of stable counts adds no
summary lines. The disk worker owns the scan summary state under the
single-worker gate. The caller compares the join counts under the PnP
lock and logs after releasing it. Successful v2 replies with no ports
can report zero counts. The worker publishes its final candidate count
before signaling completion, and the caller computes the join before
forming the reply. Ineligible calls queue no worker and use zero disk
counts. A failed wait or reply adds no join summary.

Report an address wait timeout separately from an unsuccessful wait
or a failed IOCTL completion. Read the output Length for diagnostics
only after a successful completion with a full-size reply. Keep the
disk acceptance checks and both guest matching breadcrumbs. The host
test checks summary suppression and counted alias rejection. The guest
reading covers the class IOCTL and ownership join.
