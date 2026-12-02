# WDM 1.20 XP step 4: Bus data, translation and resource ownership

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

This checkpoint covers [0063](../design/0063-wdm-120-xp-standard.md),
sections 3.1 and 5 step 4. It supplies the 98-family offset-zero write
and applies the Windows 95 holds required by question 594. The two
protected bus-data imports assigned to step 2 remain in its record.
The step 4 manifest covers 11 pairs and 130 audited import occurrences.

## Current bindings

| Profiles | Exact or native provider | Existing default provider pending qualification | Held in both modes |
|---|---|---|---|
| 95 retail and OSR2 | None newly qualified. | PCI mechanism 1 for HalGetBusDataByOffset and HalSetBusData; legacy HalGetInterruptVector and HalTranslateBusAddress; hosted block for IoGetConfigurationInformation. | HalAssignSlotResources, IoAssignResources, IoQueryDeviceDescription, IoReportDetectedDevice and both resource-report calls. |
| NT 3.1 | Native HalGetInterruptVector, HalTranslateBusAddress, IoGetConfigurationInformation and IoQueryDeviceDescription. | HalGetBusDataByOffset, HalSetBusData and IoReportResourceUsage via host wrappers. | HalAssignSlotResources, IoAssignResources, IoReportDetectedDevice and IoReportResourceForDetection. |
| NT 3.50, 3.51 and 4.0 | NT 3.1 native set plus HalAssignSlotResources and IoAssignResources. | Same three wrappers as NT 3.1. | IoReportDetectedDevice and IoReportResourceForDetection. |
| 98 FE, 98 SE and Me | Exact HalSetBusData wrapper; native HalAssignSlotResources, HalGetInterruptVector, HalTranslateBusAddress, IoGetConfigurationInformation and IoReportResourceUsage. | None. | HalGetBusDataByOffset, IoAssignResources, IoQueryDeviceDescription, IoReportDetectedDevice and IoReportResourceForDetection. |
| 2000 RTM, SP1, SP3 and SP4 | All 11 in their native module catalogs. Runtime addresses on the adopted path are owed. | None. | None in the cataloged profiles. |

This checkpoint supplies no new option-only provider. The Windows 95
loader excludes IoReportResourceUsage and IoReportResourceForDetection
from both binding modes. The internal record 0064 implementation
still runs in the host fixture. The loader keeps its pre-existing
Windows 3.x path. Applying the record 0064 amendment to Windows 95 is
separate work.

On 98 FE, SE and Me, WKW120.SYS forwards HalSetBusData to the running
HAL's HalSetBusDataByOffset with offset zero. The wrapper preserves the
other arguments and returns the native byte count. The boot import
already belongs to the HAL import allowlist. The supplement adds the
HAL detector WKD00127.SYS after the existing detector numbers and
registers its wrapper when the native pair is absent. The XP detector
is outside the 466-name level gate. The 2000 stub
uses the native HalSetBusData. The ABI is in the XP DDK ntddk.h,
lines 19843-19864.

## Import comparison

The [provider matrix](wdm-120-surface/xp-step4-capabilities.csv) and
[per-import comparison](wdm-120-surface/xp-step4-comparison.csv) show
the original audit, the starting bindings, and the current default
and option bindings. The 466-name surface is unaffected by the
11 pairs; its protected controls are carried forward from step 2.

The [image comparison](wdm-120-surface/xp-step4-images.csv) recomputes
each affected image over its imports in the 148 demanded XP pairs.
Against both the original audit and the starting comparison, the
only losses are DRIVER/eqn.sys, SP3/parport.sys and SP3/rocket.sys on
95 retail and OSR2, because of the IoReportResourceUsage hold. The
98-family HalSetBusData addition satisfies that import for
SP3/i81xnt5.sys. Its other XP imports still prevent a full bind in
this comparison. There is no reported-level promotion. Linked PE
imports and actual starts need a separate reading.

## Remaining implementation

- On Windows 95, qualify both PCI routes against XP and the running
  PCI owner. Establish the bridge-header write behavior and the bus,
  window and IRQ ownership checks for translations. Build the
  configuration and description query paths from the CONFIGMG and
  hosted trees. A native assignment and enumeration path requires
  evidence of system-wide arbitration and rollback. The held report
  names remain governed by question 594 for this step.
- On NT, qualify the native and hosted fallbacks for the two bus-data
  wrappers, including missing offset exports, non-PCI routing and
  empty-slot and short transfers. Read IoReportResourceUsage with the
  real driver and device and verify the resource map transaction.
  Confirm the native slot and assignment entry points on the
  running HAL and kernel, especially the NT 3.1 refusals. Hold
  detection and detected-device registration until native enumeration
  and arbitration are available.
- On 98/Me, verify a prefix read before offering any offset read.
  The offset API constrains the access range in device-specific PCI
  configuration space, so a prefix read needs both byte-count and
  access-range evidence. Establish the appropriate resource and
  tree services for the other held names.
- Complete the Windows 95 and NT qualification before moving any
  existing default to the option table. In the original XP extra
  image comparison after the report hold, gating HalGetBusDataByOffset
  alone would lose 19 more default-bindable images per 95 edition.
  HalSetBusData, HalGetInterruptVector and HalTranslateBusAddress
  also have default-bindable users, including i81xnt5.sys, mxport.sys
  and dgapci.sys. Use the step 3 rule before landing the remaining
  changes.

The access-range restriction is documented in
[HalGetBusDataByOffset](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddk/nf-ntddk-halgetbusdatabyoffset).

## Checks and guest readings owed

Host checks cover the PCI bridge bus numbers and absent functions,
narrow writes and invalid bus types. The record 0064 arbiter fixture
exercises shared and exclusive claims, conflicting replacement,
override, failed allocation and rollback. The supplement fixture
checks the offset-zero arguments and short and refused writes. The
2000 stub fixture returns modeled native HAL addresses in both
modes and refuses a missing slot arbiter. The alterations accept an
EISA offset read in the production PCI source and remove the HAL
detector entry from the generated inventory; both are caught.

Build vmm, w120, wkw120vxd and tests for the changed paths and probes.
Use host, nt and class for the legacy NT and protected-image readings
and w32 for guest loading tools. Check the linked WINWDM.386,
WKW120.SYS, WKW120.VXD, WWXPBUS.SYS, WWXPRES.SYS and WWXPDET.SYS
against their allowlists. Build and deploy the matching detector set with WKW120.VXD.

- On 98 FE, 98 SE and Me, show that WKD00127.SYS first finds the
  native HalSetBusData absent and that the VxD then registers the
  missing HAL pair. With WdmApproximate off and on, load WWXPBUS.SYS
  with QEMU EDU at 00:06.0 and 00:1f.0 unused. Compare its
  offset-zero counts with the native offset write and with the same
  fixture on XP. Confirm that HalAssignSlotResources,
  HalGetInterruptVector and HalTranslateBusAddress retain their
  native providers, and record the exact names of any failed imports.
- On both 95 editions, use kitload WINWDM.386 and run
  `LOADTEST WWXPRES.SYS` and `LOADTEST WWXPDET.SYS` with the option
  off and on. Require an unresolved import naming IoReportResourceUsage
  and IoReportResourceForDetection, respectively, and a pending
  DriverEntry status.
  Read eqn.sys, parport.sys and rocket.sys for the expected refusal.
  Run WWXPBUS.SYS and the step 2 WWXPPCI.SYS as controls against XP.
  For translation qualification, read a device behind a bridge with
  distinct I/O and memory windows, a shared IRQ and an invalid bus,
  plus addresses outside each window and above 4 GB. Record the
  CONFIGMG assignment and start resources before comparing address,
  address space, vector, IRQL, and affinity.
- On NT 3.1, 3.50, 3.51 and 4.0, record which module resolves each
  native pair and which calls route through host wrappers, with the
  option off and on. Read native versus hosted PCI transfers on bus 0
  and behind a bridge, absent slot and function, offset and count
  edges, and non-PCI behavior. Compare assignment and description
  callbacks, report conflict with and without override, failed
  resource publication, rollback, and release against native XP.
- On 2000 RTM, SP1, SP3 and SP4, adopt the probe and use the option
  off and on. Verify the IAT addresses of all 11 pairs against the
  running HAL and kernel and run the offset-zero probe. On a scratch
  device, read slot assignment and resource claims, conflict and
  rollback on the adopted and native paths.
- Request the rdc-usb-windows rigs to replay the default-load and
  start checks of rdcuxhci.sys and rdcuehci.sys on Windows 95 retail
  and OSR2. Replay the protected class and storage cases of 0063
  section 8.4 with their dependencies, including USBSTOR.SYS and
  usb8023.sys, and record import resolution separately from starts.

No MSVC build or guest reading is recorded in this checkpoint.
