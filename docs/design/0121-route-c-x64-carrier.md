# 0121 - Route C on Windows XP x64 and Server 2003 x64: the vendor image inside a carrier the system loads

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed. Agreed under the maintainers' blanket decision once an independent review agrees it (`AGENTS.md`, "How work is done"). Questions 950 to 959 are decided by the recommended option under the maintainers' standing instruction (delegated). It answers the maintainers' decision that NDIS 6 PCI and USB miniports run on every supported system but Windows 3.x, for the two x64 systems of route C (record 0089, section 3). The WPA child offers the x64 row on XP x64 and Server 2003 x64 with any service pack, by version and bitness alone (maintainers' request; record 0117, section 9.5); the readings are at SP2, and earlier service packs are unread (release 2 task 6.36). Replaced by record 0172: rdc-winwdm keeps only WDM and KMDF from v1.4.

## 1. The problem

`WKN6.SYS` (route C, record 0089) reads the vendor's Windows 7 image, maps it into pool with the binder (`kernel/pebind.c`), binds its `NDIS.SYS` imports to the layer, and calls its entry with the route's own driver object. On x64 an image in pool cannot run safely. The x64 kernel unwinds a frame, for an exception or a stack walk, through the frame's `RUNTIME_FUNCTION`. The kernel finds that entry only for an address inside a module the system loaded: its inverted function table, which `MmLoadSystemImage` fills, or its loaded-module list. The Server 2003 x64 kernel (XP x64's) exports no call that registers a table for other memory: `RtlAddFunctionTable`, `RtlInstallFunctionTableCallback` and `RtlInsertInvertedFunctionTable` are absent from `scripts/imports/systems/w2k3-x64/ntoskrnl.exp`. So the x64 build refuses every vendor image today. The image this route is for, the RTL8157 Windows 7 x64 driver `rtump62x64.sys` 7.61.20.1102 (SHA-256 17c4c0d5e6fed432aa6fe030900c163fda46ee5ddc646bd62073db69b93f1d18), has 509 unwind entries, 49 of them with exception or termination handlers. Record 0088's rule (refuse an image whose unwind data names a handler, section 4.1) would refuse it on its own.

## 2. The options weighed

| Option | Cost |
|---|---|
| (a) **A carrier** (chosen, section 3): `WKN6.SYS` writes an image of its own, the carrier, with the vendor image's layout and none of its bytes. The system loads the carrier with `ZwLoadDriver`. `WKN6.SYS` then binds the vendor image into the carrier's own memory at the vendor's RVAs. | A file and a volatile service key written at each start. One loaded module the vendor image's size, non-paged except the vendor's `PAGE` sections. A nested driver load during `WKN6.SYS`'s `DriverEntry`. The vendor's sections become writable. The vendor's `INIT` code stays resident. The headers in memory are the carrier's. |
| (b) Let the system load the vendor image as its own driver, with its `ndis.sys` import renamed to the layer's image (record 0089's first proposal). | Changes bytes of the vendor's binary: a local copy rewritten on the user's machine. `AGENTS.md` forbids that ("patch no binary that is not this project's own") but for the maintainers' one exception for WKWDFX. Every import must then resolve in the system loader: `WKN6.SYS` would become an export driver serving all of `NDIS.SYS` 5.1 and 6.20. A name the system lacks fails the load with no name logged: `KeGetCurrentProcessorNumberEx` of this very image, absent from 2003 x64, would stop it. The vendor would get its own driver object, which changes the glue of record 0089. |
| (c) Let the system load the vendor image unchanged and patch its import address table afterwards (from a load-image notify routine, before its entry runs). | Not possible. The system loader resolves `ndis.sys` against the native `NDIS.SYS`, which lacks the NDIS 6 names. The load fails during import resolution, before any notify routine or entry runs. |
| (d) A filter on the system loader's import resolution. | No documented hook exists. Patching the kernel's loader is stopped on x64 by Kernel Patch Protection (bug check 0x109) and is forbidden here anyway. |
| (e) Keep the pool mapping and add an entry to `PsLoadedModuleList` or the inverted function table. | Undocumented kernel structures whose layout and locking differ between builds. Record 0088, section 4.1, already declined it. |

(a) leaves the vendor's binary untouched and needs no undocumented structure. Every routine it calls is documented and exported by the 2003 x64 kernel (`scripts/imports/systems/w2k3-x64/ntoskrnl.exp`): `ZwLoadDriver`, `ZwUnloadDriver`, `ZwCreateKey`, `ZwSetValueKey`, `ZwDeleteKey`, `ZwWriteFile`, `ZwSetInformationFile` and `RtlLookupFunctionEntry`, and `ObReferenceObjectByName` with `IoDriverObjectType`, exported by the 2003 x64 kernel though declared in no WDK 7.1 kernel header (the form of ReactOS's `sdk/include/ndk/obfuncs.h` is declared locally). It keeps the binding of record 0089 (one driver object, the per-image resolver choice, the WDF table) unchanged. Only the place of the image changes. (question 950)

## 3. The carrier

**What it is.** `src/ndis/wkn6carrier.c`, a pure function host-tested on its own (`WkN6CarrierPlan`, `WkN6CarrierWrite`, `WkN6CarrierMatches`, `WkN6CarrierIsCarrier`, `WkN6CarrierIsMapped`, `WkN6CarrierCheckCode`), builds the carrier from the vendor file's headers. It is a PE32+ native image with:

- the vendor's `SectionAlignment` and preferred `ImageBase`, and the vendor's `SizeOfImage` plus one aligned trailer (below), at most 2 GB, in a file of at most 128 MB (`WKN6C_FILE_MAX`, the size the loader reads back to know a carrier file as its own; only a sub-page layout makes the file as large as the image);
- one section header per vendor section, with the vendor's name and RVA, a virtual size that reaches the next section (the last, the vendor's image size) so that no gap between the vendor's sections is left unmapped where the copy writes, and no raw data, so the loader zero-fills it. The characteristics are the vendor's with `MEM_READ` and `MEM_WRITE` added and `MEM_DISCARDABLE` removed, so `WKN6.SYS` can write the image. A section named `INIT...` is renamed `WKINIT`: Windows frees `INIT` sections after the carrier's own entry returns, before the vendor image is placed. `PAGE` sections keep their names, so `MmLockPagableCodeSection` and `MmPageEntireDriver` called by the vendor behave as under a native load;
- the vendor's exception directory (RVA and size) as its own. The system's function table for the carrier therefore names, at load, the very bytes where the vendor's `.pdata` will lie;
- one more section, the trailer, after the vendor's last page. It holds the carrier's whole code: a 15-byte entry that stores its unload routine in the driver object (`DRIVER_OBJECT.DriverUnload`, offset 0x68 on x64) and returns success, and a one-byte unload routine. It also holds one relocation block of `ABSOLUTE` entries naming the trailer's 4 KB page, so the image is relocatable whatever the loader's rule for an empty directory, and an identity mark: "WKN6CAR1", then the vendor's image size, first section RVA, exception directory, time stamp and checksum;
- no imports, and a PE checksum.

A vendor image whose sections are not in order, not aligned, past its image size, whose first section starts below the carrier's headers or past them as aligned to the vendor's `SectionAlignment` (the system maps sections right after the headers: such a carrier would leave a hole its loader refuses; the console names this refusal on its own line), or whose exception directory lies below its first section (the copy starts there) is refused. The writer takes only a plan made from the same file. A vendor `SectionAlignment` below a page is supported by writing the carrier with every section's raw data present (zeros, file offset equal to RVA, as Windows requires of such images). The RTL8157 image is page-aligned (sections at 0x1000; 8 sections, carrier headers 0x2B0 bytes).

**At run time** (`ndis/wkn6load.c`, x64 builds, and host builds with `WKN6_LOAD_CARRIER`), after the vendor file is read:

1. The carrier's names come from the route's own service name (the last part of its registry path). A name of 1 to 64 characters of letters, digits, `_`, `-`, `.` is used as it is. Any other name is used as its first 40 characters, each other character as `_`, then `~` (outside the plain alphabet, so no plain name is ever such a name) and the name's 64-bit FNV-1a in 16 hexadecimal digits (record 0127, section 4.1); such a name is no longer refused. The key also holds `WkCarService` (`REG_SZ`), the route's own service name, written last. Below, `<service>` stands for that name. The file is `\SystemRoot\System32\Drivers\<service>_wkc.sys`; the key is `...\Services\<service>_wkc`, volatile, with the mark value `WkN6Carrier` (`REG_DWORD`, "CAR1"), `ImagePath` naming the file, `Type` 1, `Start` 3 and `ErrorControl` 1. The system names the driver it loads from that key `\Driver\<service>_wkc` (questions 951, 952).
2. The carrier is built in pool first. The carrier is found by its driver object, looked up by name with `ObReferenceObjectByName` and referenced; the reference is held while this start uses the carrier, so its image cannot be unmapped under the copy or the vendor's code, and dropped when the carrier is unloaded. The object's `DriverStart` and `DriverSize` give the image. A lookup that fails other than with "not found" refuses the start before anything is written. A driver found under the name is used or unloaded only if the key at the carrier's name is the carrier's (below) and its image is a carrier of the project's (`WkN6CarrierIsMapped`: the trailer section last, with the carrier's own rights and extent before any of its bytes is read, its code and mark at the entry); any other driver of that name refuses the start and is left alone. A carrier whose headers, mark, whole section table and trailer match the one just built is reused (a stop and start of the route whose earlier unload failed). A carrier that does not match is unloaded first, its reference held through the unload; if it will not unload, the start is refused and nothing is written over it (question 958).
3. Otherwise the file is created new (`FILE_CREATE`). A file already at that name is written over only if it is a carrier of the project's (its trailer's code and mark, `WkN6CarrierIsCarrier`); any other file refuses the start. The check and the write (or a later delete) go through one handle, so no other file can take the name in between; a write that fails deletes the file it was writing. Both opens are write-through (`FILE_WRITE_THROUGH`), so the carrier is on the disk before the vendor's entry can run: a crash right after a cached write could otherwise leave an empty or zeroed file, which is not provably the carrier's, is never reclaimed, and would refuse every later start until removed by hand. The console names why a file at the name is refused (its open, size or read status, or not a carrier); a key whose delete fails is logged and kept, as it is volatile. The key is made volatile, its mark written first. A key already there is the carrier's only if it has the mark, its `ImagePath` names the carrier's file, its `WkCarService` names this route's service (compared without case), its `Type` is 1 and it has no `ObjectName` (the system names the driver a key loads from those two: `Type` chooses `\Driver\` or `\FileSystem\`, `ObjectName` overrides the name, so only such a key loads and unloads the driver object the route looks up); another driver's key, even one whose `ImagePath` names a file at the carrier's name, has no mark and refuses the start. A key this start made and could not fill is deleted. Then `ZwLoadDriver` loads it. The carrier's entry runs at once; it touches nothing but its own driver object.
4. A write that fails rolls back only what this attempt made or took (the file it created or a carrier file it reclaimed, the key it made or a marked key it took), each again only if it is the carrier's own by the tests above. Every other removal of the key and file goes through one check: a driver lookup that succeeded finds no driver of the carrier's name. A failed load (`STATUS_IMAGE_ALREADY_LOADED` included), a load that reports success but leaves no driver of the name (as Microsoft documents for a safe-mode start), a mismatch after the load, an unload: each takes that check, so a failed lookup or a carrier still loaded keeps the key and file for a later stop. A file the system still maps (another holder kept the image after the unload) cannot be deleted: it is logged and kept, and the next start writes it over once it can.
5. After the load the carrier's driver object is looked up again; its image must match the plan, the mark, the section table and the trailer, or the vendor is refused. Then a carrier of the project's (`WkN6CarrierIsMapped`) is unloaded with its reference held; no driver of the name means the key and file go; a lookup that fails or an image not known to be a carrier is left alone with the key and file. Every unload checks first that the key is still the carrier's and that the driver object the name finds is still the one the start holds, the object `ZwUnloadDriver` will resolve from the key.
6. The binder maps and binds the vendor file into a pool buffer, relocated to the carrier's base, with `WKPB_SYSTEM_UNWIND`: the binder then does not refuse unwind entries with handlers (question 953). `WkN6CarrierCheckCode` checks the image where and as the system will use it, from the carrier's own headers (whose exception directory the system registered at the load), first over the bound bytes in pool, so a refused table never reaches the carrier, then once more over the bytes copied in. The vendor's bytes from its first section to its image size are copied into the carrier between the two, and the buffer is freed. The check: the vendor's entry, every function, chained function and handler lie in the copied range inside a section marked `IMAGE_SCN_MEM_EXECUTE` (`IMAGE_SCN_CNT_CODE` alone does not make a page executable); every unwind information block and chained entry lies in the copied range; the table is 4-byte aligned and sorted without overlap, as the system's binary search needs; each unwind record is version 1 with only defined flag bits, and its operation codes are decoded: each a version 1 operation the Server 2003 x64 unwinder knows (codes 6 and 7 are spare there, with no slots, and are refused) with valid operand information, its operand slots inside the record's count (the slot counts of the system's unwinder); a function's own record (not one reached through a chain) without `UNW_FLAG_CHAININFO` that names a frame register sets it with `UWOP_SET_FPREG`, as the unwinder's prologue scan expects; a record with `UNW_FLAG_CHAININFO`, or one reached through a chain, need not (the unwinder takes its frame register directly, with no prologue scan), and a chained record names no frame register or its primary's. Anything else refuses the vendor before its entry runs, and the carrier is unloaded (question 959). A table copied in and then refused, or not answered in step 7, is cleared again before the unload, so a carrier that will not unload keeps the empty table it was loaded with; once the lookup has answered, the vendor's code may run and its table stays.
7. Check, not assume: `RtlLookupFunctionEntry` is asked for the vendor's first unwind entry. It must answer the entry inside the carrier, with the carrier's base as the image base, or the vendor is refused and the carrier unloaded (question 956). The debug console line `WKN6: carrier unwind lookup ok` records it for the readings.
8. The vendor's entry is called as on x86. On a clean stop (`WkN6SysStop` succeeds) the carrier is unloaded with `ZwUnloadDriver` (its unload routine is the trailer's one-byte return), the reference is dropped, and its key and file are deleted by the check of step 4. The system gives each driver it loads from a key an `Enum` subkey (its legacy device instance), and a key with a subkey is not deleted, so the `Enum` subkey of the carrier's own key goes first (record 0127, section 4.1). The legacy device instance `Root\LEGACY_<SERVICE>_WKC` stays, as for any legacy driver; the next load of the same carrier in the same start of the system makes the `Enum` subkey again. An unload that fails keeps the key and the file, so the next start reuses the carrier and a later stop can unload it. When a native withdrawal is still pending, the carrier stays loaded and referenced with the image, as the pool image does on x86 (record 0089, section 3); `WKN6.SYS` itself then stays loaded, so no new start can reuse a carrier whose vendor image is still live (question 954). The system calls `WKN6.SYS`'s unload routine before it unmaps the route's image, which happens once the driver object's last reference goes, so the nested `ZwUnloadDriver` is not inside the system's unload of `WKN6.SYS`; that path is host-tested only, since the route's work device keeps `WKN6.SYS` loaded after its adapter is removed (record 0089's open item) and no reading has unloaded it.

Each step writes its line to the debug console (port 0xE9) for the readings: the plan, the load status, reuse, refusals, the code check, the lookup, the unload, what is kept.

**Why `ZwLoadDriver`.** The undocumented alternative is `ZwSetSystemInformation` with `SystemLoadGdiDriverInSystemSpace`, which maps an image without a driver object. Loading a second driver from a `DriverEntry` that PnP called is the open risk of this path: if a reading shows the nested load blocking, that fallback is the one to weigh, and it would need its own record. `rdcumsc.sys` already loads a second image from a volatile `Services` key with `ZwLoadDriver` on XP (function drivers' record 0029, section 11.3). The NT 3.5x volatile-key stop of record 0092 does not concern XP x64 or Server 2003 x64.

**The x86 build** keeps the pool mapping read on Windows XP SP3. x86 frames are unwound from the stack's registration records, so it needs no function table (question 955).

## 4. The kernel names of a Windows 7 image

The RTL8157 x64 image imports one kernel name absent on 2003 x64, `KeGetCurrentProcessorNumberEx`. The 6.00 supplement of records 0083 and 0088 serves it (`w120/wk600nt.c`), as it did in the XP readings of record 0089. Those builds attached the supplement through a lane-local file. `src/ndis/wkn6w600.c` now attaches it in the tree. Built with `WKN6_W600`, the loader's kernel resolver asks `MmGetSystemRoutineAddress` first, then the supplement (`Wk600NtLookupSupplement`, then `Wk600Exports`), so a native export always wins. The supplement's cache is set on the first ask, at `PASSIVE_LEVEL`, and released on a clean stop (question 957). The NDIS 5.0 build of route B keeps its own `WKN6_KERNEL_LOOKUP` hook. The x86 XP image (`build_x64.py` image `wkn6xp`) takes record 0089's WDM 6.00 name table (`WKN6_XP_TABLE`, section 3a there) instead; the x64 image (`wkn6x64`) carries no table, so the supplement attached by `wkn6w600.c` is its second source.

## 5. What stays

The glue (`ndis/wkn6sys.c`), its admission, start watch, withdrawal and level rules; the per-image resolver choice; the WDF table; the x86 and 2000 builds; record 0088's refusal of handlers for an image in pool, which still holds for `WKS600L.SYS`.

## 6. How it is tested

The WDF import and Setup checks below describe the earlier native-name pair. See [the amendment](#7-amendment-amd64-wdf-binding) for the current checks.

- Host: `wkn6carrier_test` builds carriers from PE32+ fixtures, page-aligned and sub-page: headers, sections, trailer code and relocation, mark, checksum, and every refusal. It then runs the loader's carrier path (`wkn6load.c` with `WKN6_LOAD_CARRIER` and `WK_PE64`) over fakes of the registry, the file system, `ZwLoadDriver` (which maps the written carrier into host memory as the loader would), the object manager (the carrier's driver object named while loaded, its image kept mapped by references or another holder) and `RtlLookupFunctionEntry`. It covers a clean load and unload, reuse, a stale carrier, a failed load, a mismatched module, a failed lookup, a refused bind, a pending withdrawal that keeps the carrier, another driver's file, key or loaded image at the carrier's names, rollback of only what an attempt took, cleanup only on confirmed absence, and `WkN6CarrierCheckCode` on its own and through the loader. `pebind64_test` covers `WKPB_SYSTEM_UNWIND`'s accepting a handler and still relocating. Each new case was seen to fail with its fix undone.
- Builds: WKN6.SYS amd64 with WDK 7.1 (`wnet/amd64`), `build_x64.py` image `wkn6x64` (`build/WKN6X64/WKN6.SYS`), test-signed; `scripts/check-imports.py`: the image matches its list `wkn6x64-wkn6.sys.allow`, held to the w2k3-x64 catalog (its `ndis.exp` the kit's view) but for the two `wdfldr.sys` binding calls.
- Setup: `WKN6.SYS` imports `wdfldr.sys` through the system loader, so the WPA child's x64 row places the amd64 own KMDF pair in the native `System32\Drivers` and registers WkWdf01000 when the system has neither, and refuses beside DESKTOP's own KMDF route, whose private loader the import cannot reach (record 0117, section 9.2, question 1041).
- Guest, emulator readings (task 6.29-R): Windows XP x64 SP2 (or Server 2003 x64 SP2) with the RTL8157 Windows 7 x64 driver behind the usb-rtl8157 QEMU model. Each reading carries the package, vendor driver, `WKN6.SYS` and QEMU hashes. It must show the carrier load and unwind lookup lines, registration, DHCP and pings; a 1 MiB transfer where the rig carries it.

xHCI98: not applicable, its host controller driver hosts no vendor image.

## 7. Amendment: amd64 WDF binding

**Status:** proposed, pending independent agreement under the maintainers'
blanket decision. Draft wording for the maintainers.

The amd64 WKN6.SYS import audit now checks the Server 2003 x64 system
catalog and the kit's NDIS exports without a wdfldr.sys exception.
WKN6.SYS routes the vendor image's WDF imports to the own boot pair
through WkWdfH (record 0101, amendment). The WPA child uses the framework
provisioned by DESKTOP Setup, as described in record 0117's amendment.
The carrier and unwind path in sections 3 and 4 still serve the vendor
image. The new guest checks are listed under
[Planned readings](../testing/ndis6-x64-readings.md#planned-readings).

## 8. Amendment: version 2 unwind information in route C

**Status:** finding and proposed admission criteria, pending independent
agreement under the maintainers' blanket decision.

Microsoft's [x64 exception handling](https://learn.microsoft.com/en-us/cpp/build/exception-handling-x64)
describes the version 1 record, its aligned array of 16-bit unwind
slots, and instruction scanning for epilogs. The unwinder simulates the
rest of a recognized epilog and returns no language handler on that path.
For a body address it can return the handler selected by the unwind
flags. See also [x64 prolog and epilog](https://learn.microsoft.com/en-us/cpp/build/prolog-and-epilog).

The variant described in record 0127, section 2, sets Version to 2. The
public LLVM header `llvm/Support/Win64EH.h` identifies epilog as opcode
6, spare as 7, and the far XMM save as 9. Its `UnwindCode` layout gives the
16-bit slot format. The following descriptor semantics come from the
retail PE reading in record 0127, section 2, and are pinned by the
synthetic fixtures in wkunwv1_test. Each epilog descriptor occupies one
slot in CountOfCodes. The leading descriptor gives the size in CodeOffset
and uses OpInfo bit 0 to mark an epilog at the end of the function.
Subsequent leading opcode-6 slots give distances back from the function
end, `(OpInfo << 8) | CodeOffset`. A zero distance is padding counted in
CountOfCodes. The alignment slot after an odd CountOfCodes is separate.
A version 2 record can have no
epilog descriptors. The first refusal in record 0165, section 8.3, is
such a record: its only slot is UWOP_ALLOC_SMALL.

The WKN6 path sets the carrier's PE exception directory before the
system loads the carrier. It binds and relocates the image into pool,
validates the unwind data, copies the bound bytes, validates again, and
asks RtlLookupFunctionEntry to confirm discovery. The system loader
publishes the directory, and the system unwinder consumes its records.
NT 5.2 exports no RtlAddFunctionTable for this use. Record 0127,
section 2, records that the observed NT 5.2 unwinder ignores Version
and can loop on a skipped opcode 6 because its skip count is zero.
Relaxing the version check would expose the vendor's codes to that
unwinder.

Keep the version 1 requirement for the directory the system sees.
Record 0127's carrier-owned WKUNW table is the translation path to
evaluate for route C. It prepares separate version 1 records, dropping
the leading epilog slots, correcting CountOfCodes and locating the
aligned handler or chain tail again. The repository's rule against
patching another party's binary applies to rewriting that party's
unwind bytes in the loaded copy (record 0127, section 3). A carrier-owned
table leaves those bytes in place and uses the existing interop design.

The untracked Netwsw04.sys host reading gives carrier plan 0, bind 0
with placeholder addresses, and carrier code check 5 with the vendor
table. The existing translator produces a 188948-byte WKUNW table for
10019 entries. The same host carrier validator returns 0 with that
table before and after the copy. The frame model reports no differences
at its tested positions, including 15 points inside the described epilogs.
Handler selection outside those epilogs was checked by a separate
untracked retail scan.

The scan walked all 10,019 exception entries, following chains to their
handler flags. Of the 1,395 entries with an exception or unwind handler,
only one uses version 2. The other 1,394 already use the version 1 scan.
The version 2 entry has 64 instruction starts at or beyond the end of the
prologue, including both call returns, 0x1FB185 and 0x1FB18F. The scan
applied the version 1 epilog rules of record 0127, section 2, at every
eligible start outside the version 2 epilog interval. It found exactly
one handler-selection site.

| Function RVA | Version 1 scan starts at RVA | Version 2 epilog starts at RVA | Handler RVA |
|---|---|---|---|
| 0x1FB0A4 | 0x1FB185 (call return) | 0x1FB189 | 0x4390 |

The version 2 record at RVA 0x25C6AC declares both handler flags. At
0x1FB185 the version 1 scan recognizes the stack release and return as
an epilog and suppresses the handler. The version 2 metadata puts the
start at the return instruction, leaving 0x1FB185 in the body. The
handler data format and the scope of the call at 0x1FB180 remain
unverified.

Keep route C's refusal on XP x64 and Server 2003 x64 until the native
unwinders are read at both instruction addresses, 0x1FB185 and
0x1FB189. Use the version-2-aware Windows 11 x64 RtlVirtualUnwind with
the retail version 2 table as the reference. On XP x64 and Server
2003 x64, use their native RtlVirtualUnwind with the translated table.
Compare the returned handler, the handler data it identifies and the
recovered frame for each address, using the same unwind flags and
equivalent input contexts. The synthetic host tests exercise the
carrier's refusal of raw version 2 and 3, and the existing translator's
one-slot interpretation, output counts and rejection of malformed
records.
