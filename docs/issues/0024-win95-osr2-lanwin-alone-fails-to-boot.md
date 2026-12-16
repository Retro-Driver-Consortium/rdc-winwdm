# 0024 - Windows 95 OSR2 fails to boot with LANWIN alone

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Open, unexplained; removed with networking in v1.4 (record 0172).

**Observed.** On Windows 95 OSR2 under QEMU, LANWIN 1.1 was installed from its own INF. The control runs used no rdc-winwdm stub. Windows did not finish loading normally. Job `n95time-w95osr2-1` came up in Safe mode. Jobs `n95time-w95osr2-2` and `n95time-w95osr2-3` returned to the Startup Menu after the failed start.

**Logged start.** In QEMU job `n95time-w95osr2-diag1`, the failing Logged start's `BOOTLOG` ends at `DEVICEINITSUCCESS = VDEF` after all `Device_Init` calls succeeded. The base OSR2 log continues with `Initing hsflop.pdr` and `Init_Complete`. The screen stays at "Completed updating files, continuing to load Windows...". No port E9h output was observed.

**Comparison.** The VxDs were extracted from each edition's `WIN95_02.CAB` with 7z and disassembled with Capstone. Retail Windows 95 has a 99,084-byte `NDIS.VXD` (SHA-256 `f532d3c2869af149e21e842d19cc29f08918bc682959a938f1f74f5b9f66b874`). Its `NDIS.SYS` export table registered through `_PELDR_AddExportTable` has 188 names and lacks `NdisGetCurrentSystemTime`. Windows 95 OSR2 has a 116,301-byte NDIS 4 `NDIS.VXD` (SHA-256 `fee533e48213d50adbec074c8ee75bb9784ac964cd1f5de0372b4d468dd347b2`). Its `NDIS.SYS` export table has 220 names, including `NdisGetCurrentSystemTime` and NDIS 4 calls such as `NdisMSetAttributesEx`, `NdisIMRegisterLayeredMiniport` and the `NdisMWan*` routines. Its `NdisGetCurrentSystemTime` calls `VTD_Get_Real_Time` (VxD 5, service 7), keeps the low doubleword, shifts it left by 3 and adds a base.

`VXDLDR.VXD` is byte-identical on retail and OSR2 (SHA-256 `27b1305d434acad4558950b17de131288d084b1bc520b276f3b3d4000c53dcbe`). OSR 2.5 was not read. Windows 95 retail with the stub loaded LANWIN and passed traffic in QEMU jobs `n95time-w95rtm-4` and `n95time-w95rtm-5`; job `-5` ran the `RDCN95.SYS` now shipped (SHA-256 `d5dacb4b6f36e6ebe72c104d4a77a13f006d5713378e89567793cc79289c297a`, design record 0151, section 5).

**Hypothesis.** LANWIN's 2-second wait may fail to end when it uses OSR2's own `NdisGetCurrentSystemTime`. QEMU guest legs `n95time-w95osr2-diag2` through `n95time-w95osr2-diag5` did not get as far as adopting `RDCN95.SYS` before LANWIN's first start. The rig could not decline the restart prompt and still read the test floppy. In Safe mode, Windows asked whether to run a text-based program and the rig did not answer. Whether substituting the stub's clock lets LANWIN 1.1 start on OSR2 remains untested, and the clock hypothesis is unproven.

**Setup scope.** Setup places `RDCN95.SYS` and runs `HOSTCTL ndis95 scan` only on Windows 95 retail with the NDIS component selected. Setup skips both steps on OSR2. HOSTCTL itself still permits `adopt` and `scan` on OSR2 when the retail template is present. See [design record 0151](../design/0151-windows-95-ndis-time-stub.md).

**OSR2 route for this release.** Use LANWIN6 on rdc-winwdm's NDIS 6.20 layer. The QEMU guest reading `lw6on95-w95osr2-1` (an emulator reading, single) passed 20 of 20 checks.
