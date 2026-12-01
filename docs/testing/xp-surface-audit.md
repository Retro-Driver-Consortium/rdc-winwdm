# XP kernel and HAL surface audit

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Task 1.7 implements the audit in question 583 (maintainers). This is a
host-only source and binary inventory. It reads no driver in a guest.

## Inputs

| Input | SHA-256 |
|---|---|
| WDK 7.1.0 7600.16385, lib/wxp/i386/ntoskrnl.lib | 95c14ce81802ec061817ea3300bbff38fbefccb38654a6fca684ded9c4875bed |
| WDK 7.1.0, lib/wxp/i386/hal.lib | 69582dfc17d889fbdb02add4f0e4f28300402860f9a2f50ed7c3e811e9c6b76a |
| WDK 7.1.0, lib/wxp/i386/wdm.lib | 20a009f9c34b3bbf464b82d51846ed10a063fda7958ed023d381b26f9926e887 |
| XP DDK 5.1.2600.1106 archive | 32ff9a3936911f5ba6a2edc77eb7dc2ccf01b09eb79c86ab6a72ee6fbd438bee |
| XP DDK, inc/ddk/wdm/wxp/wdm.h | 1d14187a396f66b9b74d50acaa7b6367fa9f28b5c48b79788f6895b9e16c6ba9 |
| XP DDK, inc/ddk/wxp/ntddk.h | c33710ea20379bc2c57770b7bb8fb7fc924a2756eb1ee9624cb8fa8efebbdb86 |
| WDK 7.1.0, inc/ddk/ntifs.h | e550436a26e8df53460434778a26073dcfab00b462c7f426fb40bcc4217e3fc2 |
| XP Professional SP3 x86 volume-license ISO, en_windows_xp_professional_with_service_pack_3_x86_cd_vl_x14-73974.iso | fd8c8d42c1581e8767217fe800bfc0d5649c0ad20d754c927d6c763e446d1927 |
| XP SP3, I386/DRIVER.CAB | 9f0aec7a42679bcb9fc8a6006d48df8fc8a923803ec37d5a1d832add4769ab9c |
| XP SP3, I386/SP3.CAB | 0342bd87770400b214003e18abb6026adec6d28943cb6e10582557377415256a |

The XP DDK archive has no ntifs.h in its extracted header set. Its wdm.h and
ntddk.h decide eligibility. The WDK 7.1 ntifs.h supplies additional reference
lines for IFS names, including names with no positive hit in the XP headers.
See [References](../references/README.md) for the kits and
[the AVStream inventory](avstream-inventory.md) for the media.

| NT baseline | NTOSKRNL.EXE SHA-256 | HAL.DLL SHA-256 |
|---|---|---|
| 3.10.511.1 | 3a73765d37b3254ae711a9043cdcd03ba1d22a3ca6b12737775224dbc99a305f | 301e7d13fb7c120657be7d911996aeeefe2ec4e6b944fbc6db163ecffb12d872c |
| 3.50.807 | 53fbab64fc65db823540bb6987ffeac0b869b09744739c94eb5cdd1ecf3eea58 | 14204502601c03bbfffa24a7688926b80cf38b21b0bfafaced2614c7a2eb05f5 |
| 3.51.1057.1 | 16a0f9e28f3e8fba93ff5383cb477667a0dc11b5726ca36805c5545836f20fe1 | 29b9283b47a1a451e3143ee9d2aab2409215cdf81aa86b8b87b4c59e7a4e351c |
| 4.00.1381 | 50732823246e25e6165cc309aeb6291b062e3c7f2c5cffeb6ee7c21d3b5869af | 63de7f6ce3504f26519ca0ebec5de8ffe01a533020aedc6bcff3d4989aa452a5 |

For 98 FE, 98 SE, Me, and the measured 2000 releases, the module-qualified
kernel and HAL catalogs come from [the system catalogs](../../scripts/imports/systems/README.md).
Their original input hashes are in [the catalog record](ndis-51-catalogs.md).

## Method

1. Use 7-Zip to extract I386/DRIVER.CAB, I386/SP3.CAB, I386/*.SY_ and
   I386/*.SYS from the ISO. Extract both cabinets' .sys entries under
   DRIVERS/DRIVER and DRIVERS/SP3, expand each .SY_ under DRIVERS/loose
   and put the loose .SYS entries there too. Distinct versions in the
   base and service pack cabinets both count. Byte-identical copies count
   once, under the first relative path in case-insensitive order.
2. Put the NT image pairs under NT/{nt31,nt35,nt351,nt40} and run from the
   repository root:

       python3 -I -B src/qa/xp_surface.py audit --libraries WDK/lib/wxp/i386
           --wdm-h XPDDK/inc/ddk/wdm/wxp/wdm.h --ntddk-h XPDDK/inc/ddk/wxp/ntddk.h
           --ntifs-h WDK/inc/ddk/ntifs.h --drivers DRIVERS --nt NT --imports IMPORTS.csv
       python3 -I -B src/qa/xp_surface.py worklist --out docs/testing/wdm-120-surface/xp-worklist.csv --top 40

   The first command is shown wrapped. WDK and XPDDK are the extracted kit
   roots. IMPORTS.csv is an optional full named and ordinal import inventory
   for NTOSKRNL.EXE, HAL.DLL and NDIS.SYS. The source-of-demand names and
   image paths for the XP surface rows are also in the tracked CSV.
3. Subtract the WDK 7.1 wdm.lib's module/name pairs from the kernel and HAL
   libraries. Match declarations, macro spellings and aliases against the
   two XP headers, retaining source line numbers. A spelling in wdm.h
   qualifies. For names found only in ntddk.h, the classification rule in
   xp_surface.py excludes file-system, cache-manager, security and process
   internals. IFS-only names are out of scope. A public spelling can
   qualify even when the header implements it as a macro, as for
   PsGetCurrentProcess. Demand uses the actual import's module and
   name. A name is demanded if
   it is WDM-usable and at least one distinct x86 PE32 image imports that
   module/name pair.
4. Use WINWDM.386's loader tables and WDMHOST.SYS's override, native and
   fallback order, with the four NT kernel/HAL pairs. The NT 3.x IRP
   overrides in WhNt3IrpOverride take precedence over system exports.
   For 98 and Me use the WKW120 generator's per-system binding sets and its data alias
   (mkw120sys.py, wkw120list-xp98.txt). For 2000 use the stub generator's
   overrides and binding sets with each release's catalogs. The CSV
   records system for native resolution, exact for an ordinary project
   binding with no reduced contract identified, partial for an option or
   a reduced binding, and missing for an unresolved name. These
   designations are from host inspection.

The reduced VMM bindings include PCI-only bus-data access (vxd_pci.c),
limited bus, vector and address translation (vxd_irq.c), ignored resource
reporting and error-routing calls and a shared process object (vxd_hio.c),
the DPC target no-op (vxd_sched.c), and logging without XP debug filters
or a hard-error UI (vxd_obj.c). The contiguous allocation and free pairs
use cached allocations (vxd_mem.c, hwdm.c, and
[the moderate names record](wdm-120-moderate-names.md), question 369).
The NT host's in-stack queued locks use ordinary spin locks (hkernel.c).
Its debug bindings log or return fixed results and its fallback DPC
importance setter ignores the request (hkernel.c, hkernel2.c). System
exports retain precedence where the loader passes through to them.

## Results

[The XP surface](wdm-120-surface/xp-surface.csv) records each of the
1,110 extra module/name pairs. Of these, 203 are WDM-usable and 148 are
demanded. The input sweep read 718 distinct x86 PE32 images and skipped
15 DOS or other non-PE32 files. None of the x86 images had a delay-import
directory. Across the three measured import modules
the sweep found 1,446 distinct kernel, 88 HAL and 229 NDIS imports.
Pipe-separated paths identify the importing images for each row.

[The task 1.8 work list](wdm-120-surface/xp-worklist.csv) contains every
demanded partial or missing binding per backend, ordered by image count
and then by name. System bindings already resolve through the host and
are counted separately from exact project bindings. The XP levelcheck
validates the class, demand count, image list and all backend fields.

| Backend | Exact | Partial | Missing | System | Highest-demand missing names (images) |
|---|---:|---:|---:|---:|---|
| WINWDM.386 | 33 | 15 | 100 | 0 | `SeAccessCheck` (19), `IoQueryDeviceDescription` (15), `ZwOpenFile` (15) |
| NT 3.1 | 18 | 12 | 65 | 53 | `PsGetCurrentProcessId` (20), `KeSetTargetProcessorDpc` (13), `PsGetCurrentProcess` (12) |
| NT 3.50 | 17 | 12 | 57 | 62 | `PsGetCurrentProcessId` (20), `KeSetTargetProcessorDpc` (13), `PsGetCurrentProcess` (12) |
| NT 3.51 | 16 | 11 | 46 | 75 | `PsGetCurrentProcessId` (20), `PsGetCurrentProcess` (12), `IoReportDetectedDevice` (9) |
| NT 4.0 | 13 | 10 | 43 | 82 | `PsGetCurrentProcess` (12), `IoReportDetectedDevice` (9), `RtlVerifyVersionInfo` (9) |
| 98 FE | 1 | 0 | 123 | 24 | `HalGetBusDataByOffset` (27), `KeNumberProcessors` (26), `PsGetCurrentProcessId` (20) |
| 98 SE | 1 | 0 | 122 | 25 | `HalGetBusDataByOffset` (27), `KeNumberProcessors` (26), `PsGetCurrentProcessId` (20) |
| Me | 1 | 0 | 120 | 27 | `HalGetBusDataByOffset` (27), `KeNumberProcessors` (26), `PsGetCurrentProcessId` (20) |
| 2000 RTM | 0 | 0 | 26 | 122 | `PsGetCurrentThread` (16), `PsGetCurrentProcess` (12), `RtlVerifyVersionInfo` (9) |
| 2000 SP1 | 0 | 0 | 26 | 122 | `PsGetCurrentThread` (16), `PsGetCurrentProcess` (12), `RtlVerifyVersionInfo` (9) |
| 2000 SP3 | 0 | 0 | 26 | 122 | `PsGetCurrentThread` (16), `PsGetCurrentProcess` (12), `RtlVerifyVersionInfo` (9) |
| 2000 SP4 | 0 | 0 | 26 | 122 | `PsGetCurrentThread` (16), `PsGetCurrentProcess` (12), `RtlVerifyVersionInfo` (9) |

## Refreshed lists

- The XP-level kit entry in References now points to its recorded XP DDK
  5.1.2600.1106 archive under "The stream class".
- The source for WDM readiness is wdm120-state.csv. Six formerly all-missing
  host rows have opt-in bindings on every NT release. The seventh partial
  row, KeQueryRuntimeThread, has a conditional binding on identified NT 4.0
  kernels, as recorded in wdm-120-s6.md. NT 3.x remains missing for that
  name. The eighth row, PoRequestShutdownEvent, is exact in the readiness
  list and has a host binding on all four releases. The corresponding
  entries in wdm120-new.csv also agree with that record.
- The source for WKNDIS.SYS coverage is ndis-51-level/inventory.csv. All
  22 names in ndis51-new.csv are supplied in that inventory.
