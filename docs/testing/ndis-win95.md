# The NDIS translator for Windows 95: host tests, altered copies and the image

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was run for the Windows 95 translator of design record 0030 (roadmap task 6.3; sections 3.5, 3.7 and 3.8; questions 266 to 272): `WKNDIS95.SYS` (`src/ndis/wkn95.c`, `wkn95.h`, `wkn95vmm.asm`, `wkndis95.inf`) and what the host gains for it, the device nodes of `src/ndis/wkndisnode.c`, the interface's `Find` and `WINWDM.386`'s request for nodes (`src/kernel/vxd_loader.c`). Host only: no guest was run, and nothing of it has run on Windows 95. What a guest is to read is listed at the end.

## 1. The translator's host test

`src/qa/wkn95_test.c` builds `src/ndis/wkn95.c` for the build host (GCC, `-Wall -Wextra -Werror`) over a fake of what Windows 95 gives the translator: `NDIS.VXD`'s names, the VMM's `Get_VMM_Version` and `Get_DDB`, CONFIGMG's tree of device nodes with each node's software and hardware values, and a fake host interface. One processor, as Windows 95 has: the host's callbacks are made by the test from outside the system's NDIS, and every call of the fake NDIS that gives the system something (send, request and reset completions, frames, statuses, resources) counts a fault when it is made outside a handler or the timer, or with the translator's lock held; the translator's timer runs only when the test fires it. What it checks is listed at the head of the file: the NDIS 3.0 registration with its nine handlers and the four interrupt handlers NULL, no interrupt being registered; a node's address from its id, in either case, nothing else taken; the host refused without `WDMKIT`'s descriptor, on a VMM before 4.0, without its signature, version or `Find`; the node found as section 7 has it (before it, by the instance's mark in its software or hardware branch, question 267) (`NDIS_STATUS_ADAPTER_NOT_FOUND`, error log reasons 2, 3 and 4); a failed claim given back to the host, so that twelve failed initializations in a row, more than the host's eight instances, leave none held and the next one succeeds; the adapter found by the node's address and claimed with its number, exactly; sends copied whole from a packet of two buffers and completed to the system only from the timer and in the order given, though the host completed them out of order; a 65th send refused for resources and `NdisMSendResourcesAvailable` given once one completes; a send the host refuses failed at once; the driver version answered 3.0 without the host, MAC options `8000008Fh` given to the system as `0Fh`, a query and a set completed from the timer with their statuses, the host's `NDIS_STATUS_ADAPTER_REMOVED` given as `NDIS_STATUS_FAILURE`, a stale completion ignored; a frame indicated with its whole look-ahead and its transfer copied from the byte after the header at the offset asked, a transfer past the end cut to the frame, a runt not taken, the seventeenth frame waiting dropped, nothing indicated while the block has no filter; media connect not given to NDIS 3.1, a reset start given, the status completion given once; a reset passed and completed from the timer with no addressing reset, one in progress answered done; after `Withdrawn` sends and requests failed; the halt releasing the claim before anything else, then completing, in order, a send still out (failed), a send whose completion was queued (its own status) and another still out (failed); every allocation given back. The halt's giving of queued frames, statuses and request or reset completions is not exercised; only sends are.

`make check` (`src/Makefile`, on the build host under Linux): `wkn95_test: 1509 checks, 0 failures`.

## 2. The host's device nodes

`src/qa/wkndis_test.c`, the host's test over its test kernel (`docs/testing/ndis-host.md`, section 3), has the scenario `win95-nodes` (20 percent switch chance, 4 seeds): before `WkNdisNodes` an adapter's start invalidates no relations and its `BusRelations` answer is passed down unchanged; after it, the start invalidates the bus PDO's relations once and the answer holds one child with the relations' reference taken; the child answers `WKNDIS\ADAPTER` as its device id and hardware ids, `02004C4F4F50` (the fake miniport's address) as its instance id, its description, itself as its target relation, leaves its compatible ids as they came, succeeds its start and power and refuses a create, its start not reaching the bus below; `Find` gives the adapter's number and an exact claim of it sends; a stop and a start keep the same child; a child removed while still reported is kept until the adapter's removal deletes it, and one no longer reported (the adapter surprise-removed) is deleted at its own removal; `Find` answers not found once the adapter is gone; nothing left over. The test kernel gained `IoInvalidateDeviceRelations`, `ObfReferenceObject` and `ObfDereferenceObject` with a count per object, and an IRP with a query parameter (`src/qa/wkndis_kern.c`); its stand-in header the IRP parameters, relation, id and text types and `DEVICE_RELATIONS` (`src/qa/wkndis_host/ntddk.h`). `src/qa/ndis_pure_test.c` gained the checks of `WkNdisFindAddress`: a free adapter of the address before a held one, its number, none for an address no ready adapter has.

`make check`: `ndis_pure_test: 110 checks, 0 failures`; `PASS: wkndis_test: 822 scenario runs, 0 scenarios failing` (24 seeds), `ok   win95-nodes: 4 seeds` among them, every scenario of `docs/testing/ndis-host.md` passing as before. `make check` ran to exit 0, every other test of the Makefile passing.

## 3. Altered copies

Each copy changes one rule in a copy outside the tree, is built with the tree's test, and must fail it. Of `src/ndis/wkn95.c`, against `wkn95_test` (1509 checks in the unaltered test):

| Copy | Result |
|---|---|
| completions given from the host's callback, not the timer | 9 failures |
| sends completed as they finish, not in the order given | 6 failures |
| MAC options not cut to NDIS 3.1's bits | 2 failures |
| media connect passed to NDIS 3.1 | 1 failure |
| the claim not exact | 2 failures |
| the halt leaving sends out | 1 failure |
| the mark left in the key | 2 failures |
| two nodes with the mark trusted | 3 failures |
| the driver version asked of the miniport | 3 failures |
| a transfer from the frame's start, not the look-ahead's | 2 failures |
| a full table not reported when room comes back | 2 failures |
| the hardware branch not read for the mark | the test killed by signal 11 (inferred: the initialization it expects failed, and a later step used the instance never made) |
| a host without `Find` taken | 3 failures |
| the removal status passed to NDIS 3.1 unchanged | 3 failures |
| a reset in progress passed on as a failure | 1 failure |
| a failed claim not given back to the host | the test killed by signal 6 (inferred: the host's instances used up, the initialization that should succeed failed, and a later step used the instance never made) |

`16 of 16 altered copies caught`. Of `src/ndis/wkndisnode.c`, against `wkndis_test 24 win95-nodes`, and of `ndispure.c`'s `WkNdisFindAddress`, against `ndis_pure_test`:

| Copy | Result |
|---|---|
| children reported with no request for them (on NT too) | `win95-nodes` failing |
| the relations' reference not taken | `win95-nodes` failing |
| the instance id not the whole address | `win95-nodes` failing |
| a child still reported deleted at its own removal | `win95-nodes` failing |
| children not deleted with the adapter | `win95-nodes` failing |
| a restarted adapter given a new child | `win95-nodes` failing |
| a gone adapter's child still reported | `win95-nodes` failing |
| a held adapter found before a free one | `ndis_pure_test`: 2 failures |

`8 of 8 altered copies caught`. Both sets were run on the source as committed, the failed claim's release included.

## 4. The images and their imports

Built on the Windows build host from this branch's tree with MSVC 6.0, by `build_msvc.py`'s group `ndis`, into a folder of its own: `python -I -B src/installer/build_msvc.py --src <the tree's src> --out <a folder> --msvc <MSVC600> --w2kddk <the 2000 DDK> --nt4ddk <the NT 4.0 DDK's ddk folder> --nasm <nasm.exe> ndis`: `build_msvc: ndis done`, no warning under `-W3 -WX` (a first run stopped at MSVC 6.0's warning of a `const` qualifier in `findHost`, answered by a cast), and again, with the same result and the same import counts below, from the source as committed after the failed claim's release was added. It builds `WKNDIS.SYS` with `wkndisnode.c` among its objects, then `WKNDIS95.SYS`: `wkn95.c` and `ndispure.c` with the driver flags, the local fill routine, `wkn95vmm.asm` by NASM, linked as the other kernel images with the 2000 DDK's `ndis.lib`.

`scripts/check-imports.py` on both: `ok ...WKNDIS95.SYS: 23 imports, list wkndis95.sys.allow`, every one of `ndis.sys`; `ok ...WKNDIS.SYS: 36 imports, list wkndis.sys.allow`, the two new ones `ntoskrnl.exe!IoInvalidateDeviceRelations` and `ntoskrnl.exe!ObfReferenceObject`, both among the names `WINWDM.386` and `WDMHOST.SYS` supply (`src/kernel/vxd_hio.c` and `vxd_obj.c`; `src/host/hkernel2.c` and `hkernel.c`). `WKNDIS.SYS`'s export table, read from the image: 64 names, `WkNdisNodes` the last after `WkNdisAnchor`. Each of the 23 names of `WKNDIS95.SYS`'s list appears in the Windows 95 DDK's `DEBUG/NDIS.VXD` (SHA-256 `bf63b0031933ef69ddf6db891dc5b74c72986e177f11cd527304a12bc6d17143`) as a string, all within one run of names from `NdisAcquireSpinLock` to `WRITE_REGISTER_ULONG` that holds the kernel's and HAL's names beside NDIS's (`KeAcquireSpinLock`, `READ_PORT_UCHAR`), read as its table of the names it gives an image of the NT format (inferred from that content); that is the debug build of the DDK, not the system's retail file, and not read on a system.

## 5. Not run yet

No guest: the translator, the device nodes and the INF are not read on Windows 95 (task 6.7's round, record 0030, section 5). What that round is to read for this work, the record's section 7 lists: the value `WkNdisAddress` read from the node's key (section 7 here), the `int 20h` links in an image `NDIS.VXD` loaded, `EthDB` at D8h in `NDIS.VXD`'s block, the sends completed from the halt, `NdisSetTimer` called from `WINWDM.386`'s side; then traffic through the system's own TCP/IP. No installer places `wkndis95.inf` or `WKNDIS95.SYS` yet (task 7.4). The NT translator (task 6.4) is not part of this work.

## 6. The record at the halt (question 285)

Record 0030, section 3.7, after its independent review: the halt marks the instance halted before it cancels its timer, and frees the record only when the timer's function is not running and either the cancel stopped the firing set or none is set (`mpHalt` and `timerFunction` in `src/ndis/wkn95.c`); otherwise the record is kept and the late firing returns at once.

Cases added to `src/qa/wkn95_test.c`, `halting`, the fake `NdisMCancelTimer` able to miss a firing (it answers `FALSE` and leaves the firing set): nothing set and the cancel stopping nothing, the record freed; a send's completion queued and the cancel missing the firing, the record kept, the completion given by the halt, and the late firing giving nothing; the halt made from inside the timer's function (from the fake `NdisMIndicateStatus`) with the cancel missing nothing set, the record kept for the function still running; the same with a status posted first, so that the timer is set again while its function runs and the cancel stops that firing, the record still kept.

The halt made from inside a status the timer's function gives after a frame, with a status completion still queued: once the halt returns, the function gives the system nothing more (no completion of the frame's batch, no status completion; the timer's pass of `drain` checks the halt after each call into the system); and the halt inside the completion of the frames' batch, with a status completion still to give, which is not given. The halt inside the status completion, with the send resources still to announce, has the same check and no case of its own. The test records what the system had been given when the halt returned and requires it unchanged at the end.

Run: `wkn95_test: 1795 checks, 0 failures`.

Altered copies of `src/ndis/wkn95.c`, each outside the tree, built with the tree's test (GCC, `-Wall -Wextra`) and run:

| Copy | Result |
|---|---|
| the record always freed at the halt | 3 failures |
| the record never freed | 3 failures |
| the record kept only for a firing set, not for one running | 2 failures |
| a cancel that stopped a firing freeing the record while the function runs | 1 failure |
| the timer's pass not stopping once the halt has run, or after it (the new case) | 1 failure |
| a firing after the halt draining as any other | 0 failures: equivalent; after the claim's release no callback comes, so the halt's own drain leaves nothing for a late firing to give |

Not read: what `NDIS.VXD`'s `NdisMCancelTimer` answers for a firing it did not stop (record 0030, section 7).

## 7. The node found by `WkNdisAddress` (question 520)

Record 0030, section 3.8, after the guest rig's reading of Windows 95 OSR2 (record 0030, section 7): `NDIS.VXD` refused `NdisWriteConfiguration`, so the translator's mark (question 267) was never found and the adapter failed its initialization with reason 2. `WINWDM.386` now writes `WkNdisAddress` into an installed `WKNDIS\ADAPTER` node's software key when it makes the node, and the translator reads it by `NdisReadConfiguration`, else takes the one adapter the tree's `WKNDIS\ADAPTER` nodes name; the parse of a node's id takes the parent-qualified form `WINWDM.386` gives it (`WKNDIS\ADAPTER\8A74049E&525400123456`), which the code before did not, so that the mark, had it been kept, would not have been matched to that node either. `WKNDIS95.SYS` imports `NdisReadConfiguration` in place of `NdisWriteConfiguration` (`scripts/imports/wkndis95.sys.allow`), the name in the Windows 95 DDK's `DEBUG/NDIS.VXD` as section 4 reads the others, and no longer links CONFIGMG's `Read_Registry_Value`.

Host tests (`make check` on the build host, GCC, under Linux):

- `src/qa/wkn95_test.c`: the fake configuration reads the node's software key and has no write; each of two nodes' values names its own adapter, claimed exactly; the value's length counted with or without its NUL; with no value, or a malformed one, one adapter's node in the tree (its id qualified), or two nodes of one address, give that adapter; no value with two adapters' nodes, no node at all, a value of 11 or 13 digits with two adapters' nodes, and a configuration that does not open, fail with reason 2 and no `Find`; with no value, a walk of the tree cut short by CONFIGMG (a child, sibling, parent or device id refused at each of seven places, the fake answering `CR_NO_SUCH_DEVNODE` for none as CONFIGMG does) claims nothing, and the same refusal with the value there does not stop the claim; the configuration closed every time; the id parse with and without the qualifier, a qualifier of a bad digit or of 6 digits refused, and the twelve-digit parse by itself. A failed initialization the test expected to claim is reported, not halted. `wkn95_test: 1929 checks, 0 failures`.
- `src/qa/vmm_pnp_test.c`: `WkPnpNdisNodeAddress` gives the twelve digits in upper case for `WKNDIS\ADAPTER` in either case, and nothing for another device id, a longer or shorter one, an instance id of 11 or 13 digits or a bad digit, a NULL id or too small a buffer. `PASS: 56 Plug and Play checks`.
- `src/qa/vmm_pnplife_test.c`: a model child answering `WKNDIS\ADAPTER`'s ids under the model controller, through the enumerator: with no `Driver` value in its hardware key, `Driver` asked and nothing written; with one, `WkNdisAddress` written once, REG_SZ, into the software branch, its value the twelve digits of the node's id and the debug line naming it; a `MODEL\CHILD` child asked nothing and given nothing. `PASS: 965 Plug and Play lifecycle checks`.

Altered copies, each run and put back: the `Driver` check bypassed in `WkPnpEnumHandler` (the lifecycle test fails 1 check); the fallback to the one adapter's node taken out (`wkn95_test` fails 3); the qualifier's skip taken out (fails 13); the NUL-counted length not taken (fails 1).

Not run: any guest. Task 6.3-R's reading on Windows 95 OSR2 is to show the value in the node's key and the adapter claimed; record 0030, section 7, lists the rest.

## 8. The value in either form (question 990)

Record 0030, sections 3.8 and 7. On Windows 95 retail (4.00.950), on QEMU, with two hosted PCI `e1000` adapters by the route A PCI guest rig of branch `wt/ndis6pci95` (record 0120 there), the package built with MSVC 6.0 at that branch's commit `67a6383631481b91406d697265d2575f3c68bf43` (`WINWDM.386` SHA-256 `c30f04c758be0e2ad7c695cbfa24c6ae1d9e083ea9f198e80013bbc6d46d8a66`, `WKNDIS.SYS` `d68e446c0d9380b5a39aa8a624f9851083bd836acb4b0c93bf4900f71ee258f0`, `WKNDIS6.SYS` `7fb63096eeb1612dcc8290f5135d61a1a7e798b1822f05597da1d7648ffd58d1`, `WKNDIS95.SYS` `a1fbacc0ee2420075d3683d730328667082477c94ce2a1091dd7571d4832280a`, the translator before question 990) and Windows 7's Intel PRO/1000 `E1G60I32.SYS` 8.4.1.1 (NDIS 6.0, the vendor's file, SHA-256 `677f7b32c7a45c26f2f0db67ffb526e9742e4b3a8beaea7b814cbca2f56d6d5a`) on QEMU `e1000`, the second adapter hot-added at slot 8 during Windows' set-up, both on one IRQ (the e1000 at slot 8 started first, so that the node bound to TCP/IP, `WKNDIS\ADAPTER\A7340395&525400123456`, is the host's adapter number 1, and the other node left without a driver), the network did not start: the logon was Windows' own, not the network's, and every ping failed at once with Winsock error 10043; one adapter passed, and two passed on OSR2. `WINWDM.386` had written `WkNdisAddress` into the installed node's software key.

Diagnostic readings, single, on QEMU, with a copy of `WKNDIS95.SYS` built outside the tree that wrote what `NdisOpenConfiguration` and `NdisReadConfiguration` gave to the debug port (port E9h), the same two-adapter legs:

- Retail: the configuration opened; `WkNdisAddress` asked as a string with the keyword in 16-bit characters: success, `NdisParameterString`, `Length` 13, `MaximumLength` 13, the bytes `525400123456` and a NUL in 8-bit characters; asked as an integer, `5449A840h`, and as a hexadecimal integer, `00123456h` (the low 32 bits of each); `DriverDesc` the same form, `Length` 23; either keyword given in 8-bit characters: `NDIS_STATUS_FAILURE`. The value was not taken (16-bit form only), the tree's nodes named two addresses, and the initialization failed with reason 2.
- OSR2 (4.00.950B): `WkNdisAddress` as a string: `Length` 24, `MaximumLength` 26, 16-bit characters and a NUL not counted; `DriverDesc` `Length` 44; a keyword in 8-bit characters not found; the value taken and the adapter claimed (reason 0).

The translator now takes the string in either form, told apart by its length in bytes (24 or 26 for 16-bit characters, 13 with the NUL for 8-bit ones, never an even length for those), by `Wkn95ValueAddress` (`src/ndis/wkn95.c`), reading no byte past `Length`, and takes no `Length` above `MaximumLength`.

Host tests (`make check` on the build host, GCC, under Linux, the NSIS tests left out): `src/qa/wkn95_test.c`'s fake configuration gives the value in 8-bit characters as retail does, the NUL counted, and, in both forms, with `MaximumLength` the whole buffer and the byte after the string not a NUL; with two adapters' nodes each node's 8-bit value claims its own adapter by its number, exactly; the 8-bit forms of the values of 11 and 13 digits, the 8-bit form with the NUL not counted (12 bytes), and a `Length` above `MaximumLength` in either form claim nothing (reason 2); `Wkn95ValueAddress` takes 13 bytes of 8-bit characters and 24 and 26 bytes of 16-bit ones, upper and lower case, all six bytes compared, and refuses 0, 11, 12, 14, 22, 25 and 28 bytes, a 13th byte or character not a NUL (a 13th digit, or a NUL character whose high byte is not 0, included), a high byte not 0 in the 16-bit form, a bad digit in either form and no buffer, and gives the same answer with bytes that are not NULs after the length (the test's buffers run past it, so that no read beyond `Length` is shown by code inspection, not by the test). `wkn95_test: 2808 checks, 0 failures`; with the interrupt build `wkn95_test: 4211 checks, 0 failures`; `make check` ran to exit 0.

Altered copies of `src/ndis/wkn95.c`, each outside the tree, built with the tree's test and run: the 8-bit form not taken (6 failures); a 13th byte of the 8-bit form taken without its NUL check (2 failures); 12 bytes taken as 8-bit characters (4 failures); the 16-bit form's high bytes not checked (1 failure); `MaximumLength` passed for the length (5 failures); a `Length` above `MaximumLength` taken (5 failures).

The image: `build_msvc.py`'s group `ndis` with MSVC 6.0, `build_msvc: ndis done`; `scripts/check-imports.py`: `ok ...WKNDIS95.SYS: 23 imports, list wkndis95.sys.allow`, no import added. `WKNDIS95.SYS` SHA-256 `c04743b5b4bcaadac8e475413e837e548abdf6e7356a43f40336376f16bdb8dc`.

Guest readings, single each, on QEMU, by the same rig and package but this `WKNDIS95.SYS` (an earlier build of the same change, which also took 12 bytes as 8-bit characters and did not compare `Length` with `MaximumLength`, read the same three legs with the same results):

| System, leg | Result |
|---|---|
| Windows 95 retail, two `e1000` adapters on one IRQ | 23 of 23 checks: both adapters ready, TCP/IP bound to the node, pings of 32, 982 and 1472 bytes answered through adapter 1 (50 of 50 each, and 30 of 30 each after a disable and an enable restart), the WINWDM device-stack shutdown pass completed |
| Windows 95 OSR2, two `e1000` adapters | 23 of 23 checks, as before |
| Windows 95 retail, one `e1000` adapter | 21 of 21 checks, as before |

The known symptom recurred in each of the three legs. Pings of 8000 bytes received 0 of 20 replies before the enable restart and 0 of 10 after it. The cause remains open.

Not read: two adapters' nodes both installed on retail, each with its own value (the host test covers it); OSR1, OSR2.1 and OSR2.5.
