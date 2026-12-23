# 0101 - rdc-winwdm's own KMDF: an own `wdfldr.sys` and a framework built from Microsoft's MIT-licensed Windows Driver Frameworks source, serving KMDF 1.9 and 1.11 clients on every supported system

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"; (maintainers: "Yes, covers rdc-winwdm (Recommended)"), roadmap question 11), an independent review agreeing with the record as commit `4dbfaae6` left it. Its questions (780 to 792) are decided by the maintainers (section 13): every one by option (a), except question 788, decided (b) against the recommendation (the own route Setup's default from the merge), and question 782 with a CPU-instruction check added. Code is written for step 1 of section 11: the framework image, its host checks, its import inventory (step 3) and its first Windows XP reading ([kmdf-own-framework-step1.md](../testing/kmdf-own-framework-step1.md)); the own loader is written on branch `wt/kmdfldr`; the other steps of section 11 are not written yet. A later change is agreed once an independent review agrees it.

**Roadmap:** task 6.20 and its reading task 6.20-R (the fragment of lane `ownkmdf` adds them).

The x86 package includes the private pair, WKWDFH.SYS and WKWDFB.SYS.
Its manifest records the size and SHA-256 of each file. The x86 MSVC
wkwdfh group builds the two service images, both checked by imports-package.
Pass the same build sequences and owner bounds to manifest generation
and release staging. DESKTOP Setup offers the own route on NT 4.0 and on
x86 Windows 2000 through Vista. An amd64 payload can also serve XP x64
and Server 2003 x64, as described in section 9.

On Windows 2000 through Vista, Setup claims the demand-start WkWdfH image
in the installed kit and the WkWdfBoot image in System32\Drivers.
WkWdfBoot is a boot-start kernel service in the Boot Bus Extender group,
before the adopted device services. It publishes Boot\Ready before the
stubs choose either pair. WDMHOST publishes its separate boot capture
on NT 4.0 and on NT 3.1 through 3.51 when the route control key exists.
The native services serve x86 Windows 2000 through Vista and NT 5.2 amd64.

### CONTRACT-ADDENDUM

Setup retires an old build when the boot captures the configured
ActiveBuild and there is no PendingRoute or pending KMDF rename. It
removes the retired build's folder and Builds\<build> metadata on a
subsequent Setup or maintenance run. A moved service file retains its
ownership receipt while that file still occupies its fixed path.

Setup stages the new owner in the new build folder and the boot publisher
beside its fixed system path. It checks both owner ranges against the
configured, captured and proposed builds before arming either delayed
replacement, then publishes ActiveBuild last. Either rename may take
effect by itself after an interruption. The boot publisher speaks the
same Boot\Ready protocol across builds and can run before Session Manager
applies the delayed replacements. Setup reads the pending rename list to
keep both sources intact. Before queuing the renames, it verifies and
holds the staged and fixed files against their respective receipts. It
uses each staged receipt to recognize the moved file on retry. These
renames require NTFS, where moving the file preserves its identity.

The owner-only development installer predates the boot publisher. Setup
can remove that installation using its original receipts. An in-place
upgrade on Windows 2000 through Vista requires both fixed service
images to match receipts, so the owner-only installation must be removed
before installing the new package. Removal can require a restart and
retry when the running boot still references the private pair.

Setup's helper and HOSTCTL serialize registry changes with the
WINWDM_WKWDFX writer mutex. Uninstall and Setup maintenance removal use
the journal to remove both claimed service files and registrations. If
the running boot still references the private pair, removal clears the
own selection and waits for a restart before removing the files.
On XP, Server 2003 and Vista, Uninstall keeps both WdmApproximate values,
the WDM 6.00 templates and their receipts until KMDF removal succeeds.
On native NT 5.x x86 and amd64 (record 0173), the first removal pass
flushes the retirement intent and detaches the selection before
disabling WkWdfBoot. After flushing the disabled Start value and the
retired phase, it requests deletion through SCM even while the publisher
is resident. In the same retired phase, the pass verifies WkWdfH against
its registration and image receipt, flushes its disabled Start value,
and requests deletion when SCM has an entry for it. A registry-only owner registration is disabled in the
same pass and cleaned up after restart. WkWdf01000 is a registration for
the library mapped by the owner. Its claimed values are removed with the
pair after restart.

The publisher, owner and private pair stay under their receipts until
the boot capture is gone. The next pass accepts services whose keys SCM
has already removed and settles the verified files. A retry before
restart still reports the running boot and preserves its files. An
interrupted removal can resume from the detaching, retiring or retired
phase. The Windows journal test exercises a resident owner and publisher
marked in the first pass, then removed by SCM during one restart.
The guest readings of step 9 remain pending.

## 1. What this record is

The maintainers decided that rdc-winwdm carries a KMDF of its own (maintainers: "Commit to own KMDF now"), in v1.3 (maintainers: "Inside v1.3"): an own `wdfldr.sys` and an own framework library built from the Windows Driver Frameworks source that Microsoft publishes under the MIT License, answering the client tables of KMDF 1.9 (396 entries) and 1.11 (432 entries) on every system v1.3 supports: Windows 95, 98 First Edition, 98 Second Edition and Millennium Edition, NT 3.1, 3.50, 3.51 and 4.0, Windows 2000, XP, Server 2003 and Vista, x86, and x64 where the WDM 6.00 stubs of record 0087 are x64 (XP, Server 2003 and Vista; Windows 2000 is x86 only). They asked earlier (maintainers: "Can we just provide whatever kmdf 1.11 drivers ask for?"). The route of records 0071, 0084, 0086, 0087, 0095, 0099 and 0100, Microsoft's own framework files (the bundled 1.9 coinstaller, the user's finished Windows 7 pair for 1.11), stays as the fallback.

This record gives the study's findings (sections 2 to 6), the design (sections 7 to 10), the plan (section 11), how it will be tested (section 12) and the questions (section 13). The study's working files (the compile trial, the name inventory script and its table) are kept in the lane's scratch and are not tracked; what they found is stated here so that it can be checked again from the named sources.

The maintainers' rule on exactness applies to every function the framework answers (maintainers: "We should try to be made exact as far as possible for all the functions for all the supported OS"): a row is exact only after a guest reading on that system; a class C verdict names the missing system facility.

## 2. What it rests on

- **The source.** https://github.com/microsoft/Windows-Driver-Frameworks, licence `LICENSE` (the MIT License, "Copyright (c) 2015 Microsoft"); the files themselves carry "Copyright (c) Microsoft Corporation" and no licence line of their own, the repository's `LICENSE` giving the terms. The clone read here is at commit `b6191d9543441329154da32f7ab9bdd97228dd3c` (the last change is to a PowerShell script; the last source release is commit `3b9780e`, "Windows Release win-10.0.22621.1"). The repository holds 22 commits, the first source release `058a020` and seven more source releases; the one the maintainers chose as the base (section 8, question 781) is commit `d9c6040` ("Windows Release win-10.0.10586.0"). The repository carries KMDF and UMDF 2 source and the public headers of KMDF 1.15 and 1.17 (at `d9c6040`) and 1.15 to 1.33 (at `3b9780e`); it carries no `wdfldr.sys` source, no build files, no message or WPP configuration files and four private headers the source includes and does not hold (`wdfdevicepri.h`, `wdfiotargetpri.h`, `wdftriage.h`, the generated `DriverFrameworks-KernelMode-KmEvents.h`).
- **ReactOS 0.4.16** (read-only reference; version 0.4.16, commit `822e8647792a2c43f033e3e00ed273d59f163c7b`, the archive whose SHA-256 is `978d2f7770cda793df05929f01e5ea2ff4939140982fa1a5bdb4e12c941e91d9`): `sdk/lib/drivers/wdf` holds (1) a `wdfldr.sys` of its own (`wdfldr/wdfldr.c`, `library.c`, `class.c`, `common.c`, `registry.c`, `wdfloader.h`, 3321 lines), each file's header "LICENSE: GPL-2.0-or-later", and (2) Microsoft's framework at the release of commit `d9c6040`, changed in 260 of 465 files (about 5,500 changed lines, whitespace aside) to build with GCC and against ReactOS's Windows Server 2003 level kernel, linked with ReactOS's downlevel Vista kernel library `ntoskrnl_vista` and built as version 1.17 (`__WDF_MINOR_VERSION=17`). ReactOS's changed copies of Microsoft's files carry Microsoft's header and no licence line of ReactOS's own.
- **The fallback's records**: 0071 (KMDF 1.9 on Windows 2000), 0084 (KMDF on the 9x systems), 0086 (WDM 6.00 and KMDF on NT 3.1 to 4.0), 0087 and 0088 (the adopted-driver stub on 2000 to Vista, x86 and x64), 0095 (`WKWDFX`'s journalled install), 0099 (KMDF 1.11 on 2000 to Vista), 0100 (Setup's KMDF page, the bundled 1.9 coinstaller); the study of the 1.11 coinstaller's MSDelta packages (lane `kmdf11-delta`).
- **Records 0003, 0024, 0039, 0042, 0044, 0047, 0055**: the host, the dependency loader and `DllInitialize`, the 98 family's `_PELDR_AddExportTable` route, the option machinery, the unload rule, the hosted `ZwLoadDriver`.
- **xHCI98** (read-only): nothing to take. It hosts no framework; Microsoft's KMDF drivers appear there only as test material the user supplies.

## 3. The bind contract

Read from `shared/inc/private/common/fxldr.h`, `kmdf/src/dynamic/version/version.cpp` and `kmdf/src/librarycommon/fxlibrarycommon.cpp` at both commits, and from the client stubs of the Windows Driver Kit 8.1 (`wdfdriverentry.lib`, KMDF 1.9 and 1.11, x86).

1. **What a client imports.** The stub linked into every KMDF client references four names of `wdfldr.sys`: `WdfVersionBind`, `WdfVersionUnbind`, `WdfVersionBindClass` and `WdfVersionUnbindClass` (stdcall, `@16`, `@12`, `@12`, `@12`), in the 1.9 stub and the 1.11 stub alike. The client calls nothing else of the loader; every framework call goes through its own function table.
2. **`WdfVersionBind(DriverObject, RegistryPath, BindInfo, &Globals)`.** `WDF_BIND_INFO` is `{ ULONG Size; PWCHAR Component; WDF_VERSION Version { Major, Minor, Build }; ULONG FuncCount; WDFFUNC *FuncTable; PLIBRARY_MODULE Module; }`. A 1.9 client sends `Version` 1.9 and `FuncCount` 396, a 1.11 client 1.11 and 432; `FuncTable` points at the client's own array of function pointers in its image (for clients up to 1.13; from 1.15 at a pointer the library sets). The second form of the structure (`WDF_BIND_INFO2`, `WDF_STUB_VERSION` 25 and later) is not sent by 1.9 or 1.11 clients.
3. **Finding and starting the library.** The loader finds the library for the major version (Microsoft's under `HKLM\System\CurrentControlSet\Control\Wdf\Kmdf\KmdfLibrary\Versions\1`, value `Service`), starts it, and the library's `DriverEntry` calls back `WdfRegisterLibrary(LibraryInfo, RegistryPath, LibraryDeviceName)` with `WDF_LIBRARY_INFO { Size; LibraryCommission; LibraryDecommission; LibraryRegisterClient; LibraryUnregisterClient; WDF_VERSION Version; }` and the name of the library's control device (`\Device\KMDF<n>`). The library also imports `WdfLdrDiagnosticsValueByNameAsULONG` (the loader's diagnostics value, `DbgPrintOn`); `WdfRegisterClassLibrary` and `WdfLdrQueryInterface` are the loader's other exports (ReactOS's `wdfldr.spec` lists the eight).
4. **Registering the client.** The loader calls `LibraryRegisterClient(BindInfo, &Globals, &Context)` with `*Context` pointing at a `CLIENT_INFO`. The two commits differ here. At `d9c6040`, the base (question 781), the structure is `{ ULONG Size; PUNICODE_STRING RegistryPath; }`: `FxLibraryCommonRegisterClient` accepts it only when `Size` equals its own `sizeof(CLIENT_INFO)` and the registry path is not empty (`IsClientInfoValid`), takes the client's service name from the path to read the client's verifier settings, and sets `*Context` to its per-client globals; a context that fails the check is passed over silently and the bind still succeeds, without those settings. At `3b9780e` the structure has a third member, `PDRIVER_OBJECT DriverObject`, which that release's library reads; a loader built with that size fails the `d9c6040` library's size check. The own loader and library therefore share one definition, pinned to `d9c6040`'s two members, and a host test holds the loader's size and offsets to the library's and shows the library consuming the context (the client's settings read by its service name), not only returning its own. ReactOS 0.4.16's `WdfVersionBind` passes a null context (it builds the structure and does not pass it); the own loader passes it.
5. **The library's checks.** A client whose minor version is above the library's is refused with `STATUS_OBJECT_TYPE_MISMATCH` and an event-log entry (`WDFVER_MINOR_VERSION_NOT_SUPPORTED`); at `3b9780e` the check is a call of `WdfBindClientHelper`, whose body is in neither tree, at `d9c6040` it is written inline. A table count at or below the library's highest released size must be one of the released sizes (383, 386, 387, 396, 432, 438, 444, and at `3b9780e` 446, 448, 451, 453, 454, 458); above it, it must equal the library's own count. Clients up to 1.13 get `FuncCount` pointers copied into their table; from 1.15 their pointer is set to the library's table. The library allocates the client's `WDF_DRIVER_GLOBALS` and keeps the `WDF_BIND_INFO` pointer.
6. **Unbinding.** The client's unload calls `WdfVersionUnbind(RegistryPath, BindInfo, Globals)`; the loader calls `LibraryUnregisterClient`, which deletes the client's framework driver object (its `WDFDRIVER`, `FxDriver`; the I/O manager's `DRIVER_OBJECT` is not the library's) and frees the client's framework globals; the loader may unload the library once it has no client.
7. **The table order.** The framework's function table (`kmdf/inc/private/fxdynamics.h`, `WDFFUNCTIONS`) at both commits holds, in its first 396 and first 432 slots, the functions of the Windows Driver Kit 8.1's `wdffuncenum.h` for 1.9 and for 1.11 in the same order, name for name, except slots 88 and 89, which the later header names `WdfDeviceStopIdleNoTrack` and `WdfDeviceResumeIdleNoTrack` and the 1.9 and 1.11 headers `WdfDeviceStopIdle` and `WdfDeviceResumeIdle`: the same entry points under the later name. The indices are append-only (record 0086, section 5.4), so one library serves both clients by the copy of item 5.
8. **What version a client sees.** `WdfDriverIsVersionAvailable` answers TRUE for major 1 and any minor up to the library's own minor (`__WDF_MINOR_VERSION`); `WdfDriverRetrieveVersionString` gives "Kernel Mode Driver Framework version 1.<minor>..." from the same constant. Behaviour that differs between client versions is chosen by the client's own version from its bind information (`FX_DRIVER_GLOBALS::IsVersionGreaterThanOrEqualTo`, about 40 sites gated on 1.9, 1.11, 1.13 and later), not by the library's minor. So what a client is told about the framework's version (the two calls above) is the library's own minor, 1.11 (question 783), while how the framework behaves for the client follows the client's version.

## 4. The compile trial and the toolchain

The trial compiled `shared/support/fxstring.cpp` (which includes the whole private header set) from both commits' code, and constructs taken from the framework, with the kits the lanes hold: MSVC 6.0 (`cl` 12.00.8804), the Windows Driver Kit 7.1's compiler (`cl` 15.00.30729.207, `link` 9.00, `tracewpp.exe` and `mc.exe` in the kit, x86 and amd64), its headers (`inc/api`, `inc/ddk`, `inc/crt`) and the Windows Driver Kit 8.1's headers (no compiler; the kit's `shared` folder lacks the SDK headers `sdkddkver.h`, `basetsd.h` and `sal.h`, so it does not stand alone). No compiler of Visual Studio 2015 or later is held, so the Windows Driver Kit 10 headers were not usable. What was found:

- **The language.** The kernel-mode framework is classes, single and multiple inheritance, virtual functions and class-specific `operator new` and `delete` with pool arguments: no templates, no exceptions, no run-time type information, no `__try` (none in the kernel-mode trees), no static constructors (its globals are plain data). Beyond C++98 it uses variadic macros (`FxVerifierBugCheck` 45 sites, `FX_VF_FUNCTION_PROTOTYPE`, `__Print`; and the WPP form of `DoTraceLevelMessage`, 1,840 sites), enumerations with a base type (8 declarations) and two opaque enumeration declarations (`enum FxDriverObjectUmFlags : USHORT;`). WDK 7.1's compiler takes the variadic macros and the based enumerations and refuses only the two opaque declarations (a one-line change each). MSVC 6.0 refuses all three forms, and cannot read the WDK 7.1 headers the framework needs; it was not chosen (question 782).
- **The headers.** With WDK 7.1's headers the framework lacks (a) the SAL 2 annotations of the Windows 8 kits (`_In_`, `_Must_inspect_result_`, `_Acquires_lock_` and about 600 more), which a header of empty macro forms answers; (b) the Windows 8 and 8.1 declarations it uses: the `EX_TIMER` family (`ExAllocateTimer`, `ExSetTimer`, `ExCancelTimer`, `ExDeleteTimer`, `EXT_CALLBACK`, `EXT_SET_PARAMETERS`), the runtime power framework types (`POHANDLE`, `PO_FX_DEVICE`, `PO_FX_COMPONENT` and the `PoFx` routines), `IO_REPORT_INTERRUPT_ACTIVE_STATE_PARAMETERS`, `KeGetCurrentProcessorIndex`; at `3b9780e` also `POOL_FLAGS` and `ExAllocatePool2`, `KeQuerySystemTimePrecise` and `MdlMappingNoExecute`, used unconditionally by the primitives headers; (c) the private and generated headers of section 2 and the companion and reflector headers of UMDF (`WudfRdNonPnP.hpp`, `FxCompanionLibrary.hpp`, `wdfcompaniontarget.h`), which the kernel-mode library includes and does not use. With the SAL header and the Windows 8 declarations the translation unit got through every system header; what stopped it next was the framework's own include order (the trial at that point compiled ReactOS's copy, whose includes ReactOS reordered for GCC; Microsoft's own order at `d9c6040` is the port's starting point). A first full object file is step 1 of section 11.
- **What a C++ kernel image needs from its build.** No run time of the compiler is linked (`/Zl`, the linker's `/NODEFAULTLIB`), so the build gives what the compiler's code calls: run-time type information and exceptions off (`/GR-`, `/EHs-c-`), the buffer-security check off (`/GS-`) for both images (with `/GS` the system's loader initialises `__security_cookie` from the image's load configuration on newer systems; the older systems' loaders and the routes' own PE loaders do not, so a `/GS` image would run with the cookie's fixed default), `_purecall` supplied (a bug check with the framework's own code), the global `operator new` and `delete` not used (every framework class has its own pool forms; the link must show no unresolved global form), the C run-time names the compiler emits (`memcpy`, `memset`, `memcmp`) and, in the x86 image only, its 64-bit arithmetic helpers (`_alldiv`, `_allmul`, `_allshl` and their kin) bound to the kernel's exports, which NT 3.1 to 4.0 and NTKERN carry, or to the route's supply (`WINWDM.386`'s tables on Windows 95); the amd64 image needs no arithmetic helpers. Step 1 of section 11 holds the linked image to an import list with no unresolved name and no run-time library name.
- **The size.** The 167 kernel-mode source files ReactOS builds hold 139,825 lines (with comments), and the private headers 89,351; `wdfldr.sys` is 3,321 lines in ReactOS's C.

The toolchain decided (question 782, (a)) is WDK 7.1's compiler and linker for the framework image: the compiler generation Microsoft's own KMDF 1.9 was built with, x86 and amd64 from one kit, and the only held compiler that reads the framework's language with two edits. The own `wdfldr.sys` is C and builds with MSVC 6.0 like every other x86 kernel image (record 0028); MSVC 6.0 emits no amd64 code, so its amd64 build, like every amd64 C image of the kit, is made with WDK 7.1's amd64 compiler by `build_x64.py` (record 0088); the framework's amd64 build is `build_kmdf.py`'s, with its C++ settings, as the x86 one (section 11, steps 1 and 8). With it the maintainers chose a build check: WDK 7.1's compiler has no option that limits its code to an older processor, so the linked x86 image is disassembled and held to rdc-winwdm's minimum CPU, the 386/387 baseline of `src/installer/check_i386.py` (the same set as the `-march=i386` driver flags of `src/Makefile`; the gate's use is described in `docs/testing/wpa-programs.md`); an instruction above it fails the build. The compiler's interlocked intrinsics emit `cmpxchg` and `xadd` (486 instructions) and, for 64-bit operations, `cmpxchg8b` (Pentium) inline, so the port turns the intrinsic forms off and compiles each interlocked operation as an out-of-line call to the system's routine or, where a system lacks it, to a 386-safe routine of the route's supply; the check then rejects any such instruction left in the image, so that the image stays within the baseline of the oldest processor any supported system runs on (a 386 under NT 3.1 to 3.51 and Windows 95). The check is run on the linked image by name (`check_i386.py WDF01000.SYS`): its folder form selects only images linked by the GNU and Watcom tools and would pass over an image linked by Microsoft's linker. Microsoft's linker leaves switch jump tables inside the code section, which a linear disassembly decodes as instructions; the check finds them from the image's base relocations (two or more four-byte-aligned relocated dwords at consecutive offsets of an executable section, each holding an address in an executable section) and, before decoding, fills them in a copy with `NOP`, together with the bytes from each table to the next function entry the linker map names (in the output of WDK 7.1's compiler the switch's index table and padding), so that decoding restarts exactly at every function entry; an obligation of step 1, with its host test, narrows that span to bytes the code references as an index table, so that a 486 instruction placed after a table and before the next entry is caught; `build_kmdf.py` runs it with the map and fails the build on any finding; host tests show the linked image accepted and altered copies rejected that carry a 486 instruction (`BSWAP`) at the start of the code and at a function entry directly after a jump table. Microsoft's linker of WDK 7.1 refuses a native subsystem version below 5.00, so the image says 5.00; steps 6 and 7 read that the routes' loaders do not refuse it, or patch the header after the link, as an obligation of those steps. `PAUSE` (`F3 90`) is allowed: before the Pentium 4 a processor executes it as `NOP` with an ignored prefix, so it runs on a 386. The scan shows only that no such instruction is in the image; it says nothing of atomicity. With `NO_INTERLOCKED_INTRINSICS` the kit's headers make the interlocked operations calls of the kernel's routines (`InterlockedIncrement`, `InterlockedDecrement`, `InterlockedExchange`, `InterlockedCompareExchange`, `InterlockedExchangeAdd`, `ExfInterlockedCompareExchange64` and the `ExInterlocked` list forms), which on each NT system give that system's own atomicity and ordering, uniprocessor or multiprocessor. Where a system lacks one, the route supplies it, and step 3 of section 11 names, for each operation and system, the route that supplies it and how its atomicity and full-barrier ordering hold: on a uniprocessor system (the 9x systems; NT 3.x on a 386) a read-modify-write with interrupts disabled; on a multiprocessor system the processor's locked instruction (`lock cmpxchg`, `lock xadd`, present on every multiprocessor x86 these systems run on), chosen by the route at run time; the 64-bit compare-exchange uses `cmpxchg8b` only where the processor reports it, the route first testing the EFLAGS ID bit for CPUID and then CPUID's CX8 bit, and otherwise (a 386, a 486 without CPUID, or no CX8) a spinlock of the route's held around the operation, as the kernel's own spinlock form `ExInterlockedCompareExchange64` does. Each supplied routine has host tests (step 3 of section 11); the framework image itself stays within the baseline.

## 5. What the framework needs from the kernel

Every kernel and HAL routine the kernel-mode source calls (names of the kernel's prefixes followed by a call, comments removed, user-mode folders excluded), at both commits, set against the export catalogs of the systems' own files (NT 3.1, 3.50, 3.51 and 4.0 from the guests' media; Windows 2000 SP4 and the 98 family from `scripts/imports/systems`) and against the static imports of Microsoft's `wdf01000.sys` 1.11 (7601.17803, 181 names, record 0086, section 2):

| | `d9c6040` (1.17) | `3b9780e` (1.33) |
|---|---|---|
| Kernel and HAL names called | 222 | 244 |
| also imported by Microsoft's 1.11 | 115 | 116 |
| exported by NT 3.1 / 3.50 / 3.51 / 4.0 | 75 / 84 / 92 / 99 | 76 / 85 / 93 / 101 |
| exported by Windows 2000 SP4 | 127 | 130 |
| exported by 98 FE / 98 SE / Me | 104 / 107 / 110 | 105 / 108 / 111 |
| looked up at run time (`MmGetSystemRoutineAddress`) | 27 | 4 |

Most of the names no catalog holds are header forms that compile to other calls or to nothing (`IoMarkIrpPending`, the `MmGetMdl` macros, `ObReferenceObject`, `IoAcquireRemoveLock`, the safe-integer and safe-string helpers of `ntintsafe.h` and `ntstrsafe.h`, `IoCreateDeviceSecure` from the kit's static `wdmsec.lib`). The rest are routines of later systems. The difference between the two commits is the point of question 781: the later release calls 22 names the earlier does not, and the earlier none the later does not, among them `ExAllocatePool2` (Windows 10 version 2004) at every allocation, the `EX_TIMER` routines, `KeQuerySystemTimePrecise`, `IoOpenDriverRegistryKey`, `IoQueryFullDriverPath`, `IoGetInitiatorProcess` and the directed power-down `PoFx` routines, and it calls directly what the earlier looks up at run time and tolerates missing (`PoFxRegisterDevice` and the other runtime power routines, `KeRegisterBugCheckReasonCallback`, `KeSetCoalescableTimer`, `KeQueryMaximumProcessorCountEx`, `IoUnregisterPlugPlayNotificationEx`, `RtlQueryRegistryValuesEx`).

Windows 95 has no column: it carries no kernel exports of the NT form, and `WINWDM.386`'s tables supply every name a hosted image imports (record 0084, section 3.2), so its row is the 98 family's supplement and WINWDM's own tables, counted with step 3 of section 11.

What rdc-winwdm already supplies: every static import of Microsoft's 1.11 framework and loader on NT 3.1 to 4.0 (record 0086, section 5.1, "the host supplies ... every audited name"), the 98 family's and Windows 95's names of record 0084, section 3.3, and the Windows 7 additions of the 6.00 level (records 0083, 0086, 0087). Because the own framework is built here, its imports are chosen here: a name a system lacks and rdc-winwdm does not supply is either supplied (exact, class B) or taken out of the framework's static imports and looked up at run time, as the earlier release already does for 27 names. Each image of the route is held to an import list with a `# systems:` line (`scripts/imports/README.md`), so the build fails a name a target lacks. An allow-list match shows only what the image imports and the systems' own catalogs; it cannot show that a route supplies a missing name under the right module, calling convention and data meaning. So the final imports of both images are also resolved, by a host test, against each route's own resolver tables (`WINWDM.386`'s tables, the `WKW120` supplement, `WDMHOST.SYS`'s table, the adopted-driver stub's supply), data imports included (the `DATA` rows of `scripts/imports/README.md`), together with every name the framework looks up at run time and what each route answers for it. The two gates are kept apart in the import list itself: a row a route supplies where the system's own catalog lacks it carries the note `hosted: <route>...` (the routes named), and step 1 extends `scripts/check-imports.py` (and `scripts/imports/README.md`, which defines the note) so that the `# systems:` check passes over a hosted row for the systems those routes serve and requires instead that each named route's resolver table holds it, read from a listing of that table generated from the route's source (the LE and VxD routes have no PE export table to read), with host tests of a hosted row passing and failing, while every other row stays held to the native catalogs. `scripts/check-imports.py` reads only PE32 images at this base; the amd64 images need its PE32+ reading, added in step 8 or taken from the branch that adds it. The full per-name table is derived by step 3 of section 11 from the first linked image; the source-level count above is its upper bound. That table lists only the difference: the names the own build calls that a system does not already have from itself or from rdc-winwdm's existing supply. For each such name, a run-time lookup (as `d9c6040` already does for 27 names) or a change that keeps the image within Microsoft's 1.11 import set comes before new supply work (the maintainers' later direction: reuse what exists, a first image running a real driver on XP to Vista quickly, then 2000, NT and the 9x systems).

## 6. Licence

- The framework's files are under the MIT License, "Copyright (c) 2015 Microsoft" (the repository's `LICENSE`). The MIT License lets the files be copied, changed and distributed with the copyright notice and the permission notice kept; a work that combines them with this repository's GPL-2.0-or-later code is distributed under GPL-2.0-or-later, the MIT parts keeping their notice. No legal opinion beyond this is written here; `docs/legal-provenance.md` records the facts.
- Each imported file keeps Microsoft's header lines; a file the port changes gets, in the commit that changes it, the second notice of question 785 (decided (a)) under Microsoft's header. The repository's `LICENSE` text is added to `licenses/` (`licenses/Windows-Driver-Frameworks.txt`), installed with the kit beside the other notices, and named in `README.md`'s licensing statement (a draft for the maintainers).
- ReactOS's `wdfldr` files say "GPL-2.0-or-later" in their own headers, so the maintainers' rule for ReactOS 0.4.16 lets their function bodies be adapted (maintainers: "Adapt compatible files (Recommended)"), each adapted file with its own entry in `docs/legal-provenance.md` and its notices kept. ReactOS's changed copies of Microsoft's framework files carry no licence line of ReactOS's own and stay reading only: the port of section 8 is written here from Microsoft's files.
- This is not a framework file of Windows (`AGENTS.md`, "No framework file of Windows is copied"): no binary of Microsoft's is used or shipped by the own route; the source is Microsoft's published source under its licence, recorded like the WPA supplicant's upstream files. The fallback route's Microsoft files stay under records 0086 and 0100.
- The coding rule "C. No C++ syntax" (`AGENTS.md`, "Coding style") does not fit the framework, which is C++: the maintainers decided a named exception for the imported framework and its port only (question 784, (a)), every file written new here staying C.

## 7. The design: what is built

1. **`WDFLDR.SYS`, the own loader** (C; x86 with MSVC 6.0, amd64 with WDK 7.1's amd64 compiler): the eight exports of section 3, item 3, and the mapped-loader initializer, adapted from ReactOS's `wdfldr` (its library list, client list and class-extension tables), with these differences: it passes the `CLIENT_INFO` of section 3, item 4; it finds the library from the kit's own registry key, never from Microsoft's `Control\Wdf` key, so that the fallback route and a system's own KMDF are untouched (section 9). **The route interface** (`src/include/wkwdfldr.h`, branch `wt/kmdfldr`): with no host table the loader loads the library as Microsoft's loader does, by `ZwLoadDriver` on the kit's service `WkWdf01000`, which the hosted routes must recognise in steps 6 and 7; a route that maps the images itself (the adopted-driver stub on 2000 to Vista, and `WDMHOST.SYS` on NT 3.1 to 4.0, section 9) gives the loader a table of two routines, `LoadImage` and `UnloadImage`, through `WdfLdrQueryInterface` with the kit's interface type `{030f3f9a-fb9c-4e93-98c3-f3a736872336}`, and the loader then never calls `ZwLoadDriver`. The loader does not import `ZwUnloadDriver`, which the 9x systems lack, so without a table, or with a table whose `UnloadImage` is empty, the library stays loaded after its last client until Windows ends. **Registry names** (drafts for the maintainers, question 786): the kit's root `HKLM\System\CurrentControlSet\Control\WkWdf`, under it, as Microsoft's layout has it, `Kmdf\<Component>\Versions\<major>` with the value `Service`, `Kmdf\<Class>\Versions\<cmajor>\<bmajor>` for a class library, and `Kmdf\Diagnostics`; a library with no `Service` value is the service `WkWdf01000`, a class library with none `Wk<class><cmajor><bmajor>`; Setup's route value (section 9) is written under the same root. A client whose minor is above the library's (question 783: 1.11, as the library reports it in its `WDF_LIBRARY_INFO`) is refused by the loader before `LibraryRegisterClient` is called, with `STATUS_OBJECT_TYPE_MISMATCH`, the status Microsoft's library gives (section 3, item 5): the loader logs the refusal with the client's name and returns the status, the client's table is left untouched, and the library's own event-log entry for that case is not written on this route. No client above 1.11 is let in by name: the level above 1.11 is on for every client or for none (question 783). The x86 ABI check of step 1 covers, beside the loader's two exports, the library's callbacks in `WDF_LIBRARY_INFO` (their calling convention and the structure's size and offsets).

   The loader publishes a per-service record before calling the route and releases its mutex across the load. A notification event and waiting references keep the record valid until each waiter has seen the result. Registration can arrive on a system worker (ReactOS 0.4.16, `ntoskrnl/io/iomgr/driver.c`, lines 2109-2143). Provider callbacks run outside the mutex with their records reserved. Commission and class initialization run on the registering thread and must not re-enter the loader. The loader stays resident. A client unbinds its classes before unregistering, and a failed unregister keeps its binding. A failed decommission pins the image and refuses new binds to it. A host table can change only when it owns no load or mapping. Private registry opens request a kernel handle through the host compatibility path (record 0045, section 3.6). Only an absent key or value selects the default service. The default library and class services use the forms WkWdf<NN>000 and Wk<class><NN><NN>. Wk is the case-insensitive prefix reserved for private overrides. A Service value must be a `REG_SZ` value (`REG_EXPAND_SZ` is a type mismatch; nothing is expanded) holding a single name of at most 96 characters with that prefix, made of ASCII letters, digits, underscore, hyphen and period: the alphabet the loader's case folding compares exactly as the registry compares key names, so two spellings of one key never get two records. Registration takes that same identity as a bare name or as the path a driver's entry point receives, `\Registry\Machine\System\<set>\Services\<name>`, where `<set>` is `CurrentControlSet` (the name `ZwLoadDriver` was given, which the hosted routes pass on) or `ControlSet` with three digits (the name NT gives a driver it loads, the symbolic link resolved: the XP reading of the own pair failed every bind until this form was accepted). Nested and foreign paths are refused.

   A bind that meets a retiring provider waits for teardown and looks up the service again after successful unload. A failed wait neither consumes an unpublished result nor removes an in-progress load. A registration still running when its load returns leaves a pinned record and is refused without unloading the provider. A bind from inside a load or teardown callback (commission, class initialization, the class deinitializer, the decommission, the route's `UnloadImage`) of the service being loaded or retired, on that callback's own thread, is refused at once, whether that thread started the load or teardown or is the registration's thread (a native load may run the provider's entry point on a system worker), as it would wait for an event set only after the callback returns; a callback must not wait synchronously for another thread that binds that service. The mutex is never retried after an unlocked call: the VMM refuses a wait from outside its threads while a scheduler pass runs, and a retry in place would keep the pass from ending. A thread refused the mutex then returns at once and touches nothing; the records its operation reserved (a load, a registration, a teardown, a counted waiter, a busy client) stay reserved and are never freed, the waiters of its event are woken and refused, and the export returns `STATUS_INVALID_DEVICE_STATE` whatever the operation had reached, an unbind whose client was already unbound included (a class unbind, whose ABI returns nothing, logs it). Mutex ownership is carried apart from status values, so no status a route, the kernel or a provider returns is taken for a lost mutex. Records dropped under the mutex release their provider references and memory after it.

   On the host-table route the host retains each image via the token until UnloadImage, or until shutdown where that callback is absent. For native loads and standalone registrations the system retains the image. Before publishing, the loader takes a file reference through the provider's named control device (LibraryDeviceName or the class object name), using IoGetDeviceObjectPointer, and releases it when dropping the record. A refused lookup of a supplied device fails registration. If the device has no name or the route does not support the operation, the provider must be resident: its service is never stopped or unloaded while registered. The loader itself never calls ZwUnloadDriver. The Windows 2000 DDK declares the reference operation, and the tracked import catalogs, NT export survey and WINWDM VMM tables supply the x86 reference and original stdcall dereference names. WDMHOST supplies ExAllocatePoolWithTag on NT 3.1.

   The linked x86 check matches the nine export RVAs to their decorated MSVC map symbols. The amd64 check reads the PE32+ entry point, exports and imports against the loader's amd64 allow list. The repository has no amd64 kernel export catalogs for XP x64, Server 2003 x64 or Vista x64. Resolution on those systems remains a guest reading.

2. **`WDF01000.SYS`, the own framework library** (C++, WDK 7.1): Microsoft's kernel-mode framework from commit `d9c6040` (question 781), its `version.cpp` and `fxlibrarycommon.cpp` as the library side of section 3, built with minor 11, reporting 1.11 (question 783). The user-mode folders, the companion library and the UMDF reflector parts are not built. Names: the two files keep the names of the framework files they stand in for (`AGENTS.md`, "Names"), and are installed only in the kit's own folder, never in `SYSTEM32\DRIVERS` (question 786).
3. **The port** (section 8): the changes the kits and the systems need, each a commit of its own on top of the unchanged import.
4. **A conformance client** (`WKKMDFT.SYS` of lane `kmdf-nt` grows, or a sibling): built once against the 1.9 headers (WDK 7.1) and once against 1.11 (WDK 8.1's headers and libraries, linked with WDK 7.1's linker), calling every DDI of its table in a scripted order and writing what it observed, so that the same binary runs on Microsoft's framework and on the own one (section 12).

## 8. The port

- **The base** (question 781, decided (a)): the release of commit `d9c6040` (KMDF 1.17's code, version 10.0.10586.0), the release ReactOS imported: it serves the 1.9 and 1.11 tables (section 3), looks up 27 later routines at run time instead of importing them, writes the minor check inline, and ReactOS has run it on a Windows Server 2003 level kernel with a downlevel library like rdc-winwdm's 6.00 supply. A fix of a later release is taken by its commit, named in the port's commit message, where a reading or a review shows it is needed.
- **The import.** The files of the chosen commit under `src/kmdf/upstream/` exactly as they are in Microsoft's repository at that commit (`kmdf/`, `shared/` without the user-mode folders, `publicinc/wdf/kmdf/1.17` for the library's own build), one commit, with each file's SHA-256 in `docs/legal-provenance.md`; Microsoft's repository stores the files of that release as ASCII with LF line endings, but for one, `shared/inc/primitives/common/mxtimer.h`, stored with CRLF; git stores them here as LF (`.gitattributes`, `text=auto eol=crlf`, the working tree giving them CRLF), so each imported file's git object is Microsoft's but for `mxtimer.h`, whose git object is its LF form and whose working-tree form is Microsoft's bytes. Ten of them hold form feeds, a control byte the text rule forbids: they are imported unchanged under a named exception in `scripts/check-text.py`'s `EXCEPTIONS` table, the form feed allowed in those ten files and nothing else relaxed (question 792, decided (a)). Each file's SHA-256 is recorded both as Microsoft's repository holds it and as the working tree holds it (CRLF), so that a check hashes the git object against the first (for `mxtimer.h`, the checked-out file against it), or the checked-out file against the second. The 22 MB clone is not copied: only what the library builds.
- **What the port changes**: the two opaque enumeration declarations; the include-order and case fixes the build needs (the files name headers in mixed case); a compatibility header with the SAL 2 forms and the Windows 8 and 8.1 declarations of section 4, written here from the public documentation of those routines (structure layouts and constants are facts; no Microsoft header is copied); the four missing private headers written here from their use (the structures they declare are read where the framework uses them; `wdftriage.h`'s are read only by a debugger, and their layout is checked against the public triage definitions of the 1.17 headers; a host test holds each written structure's size and offsets to the uses); the event and tracing forms of question 789; each Windows 8 and later routine either looked up at run time (as the earlier release does for the power framework) or supplied by rdc-winwdm's supply of the system (section 9); `RtlGetVersion`'s result as the route reports it (records 0084 and 0086); the `NumEntries` switch left as it is.
- **A waiting DPC cancel** (`src/kmdf/port/rdckmdfdpc.h`): on the NT 5 kernels `KeRemoveQueueDpc` answers TRUE when the DPC was queued at its first, unlocked look, also when another processor has just taken it off the queue and is about to run it, and the framework's `FxDpc::Cancel` flushes the DPC queues only on FALSE, so `WdfDpcCancel` with `Wait` TRUE could return while the callback runs. `fxdpc.cpp` is compiled with the port's macro for its one `KeRemoveQueueDpc` call, which also flushes after a TRUE when `Wait` is set; the file itself is not changed, a cancel without `Wait` answers at once as Microsoft's file does, a waiting cancel above `PASSIVE_LEVEL` (outside the routine's contract) whose DPC is answered TRUE gets the kernel's answer with no flush (one answered FALSE meets the framework's own flush, as in Microsoft's file), and `src/qa/kmdf_dpc_cancel_test.c` builds `FxDpc::Cancel`'s own body over a kernel that answers TRUE that way.
- **USB transfer limits for the 98-family PELDR build.** The Windows Driver Kit 7.1 x86 build uses the XP and later default of `0xffffffff` from `inc/api/usb.h`, whereas the Windows 2000 DDK `inc/usbdi.h` uses `PAGE_SIZE`. The Me native OHCI driver reserves transfer descriptors when opening a pipe according to its requested maximum transfer size. On the MT7612U QEMU model the device accepted `SET_CONFIGURATION(1)` and the native stack then returned `STATUS_INSUFFICIENT_RESOURCES` and `USBD_STATUS_REQUEST_FAILED` while opening the pipes. The PELDR build (section 11, step 7) force-includes `src/kmdf/port/rdckmdfusb.h` for the translation unit that defines `FxUsbDevice::GetDefaultMaxTransferSize`. The port header defines `USBD_DEFAULT_MAXIMUM_TRANSFER_SIZE` as `(16UL * 1024UL)` (16 KiB). The framework can then request the vendor driver's 8,200-byte bulk transfer. The limit applies to requests the framework constructs. Caller-supplied URBs retain their values, and the regular build uses the DDK default. `src/qa/kmdf_usb_default_test.c` compiles the getter both ways. The trace images log each bulk request that is longer than any earlier one on its pipe, with its pipe, requested length and direction, and its completed length with both statuses; the run-time traffic reading on 98 SE and Me reports the largest request on each pipe and its completion status from that log.
- **Tracing by target** (question 789): the in-flight recorder is the framework's own memory and works on every system; WPP's emission goes through the framework's `FxWmiTraceMessage`, which calls `WmiTraceMessageVa` (documented from Windows XP), and its registration through the generated WPP calls (`IoWMIRegistrationControl` and the WPP control callbacks); when tracing is turned on (question 789, before any DDI is called exact) those generated calls are inventoried, and `WmiTraceMessage` and `WmiTraceMessageVa` are looked up at run time, so that on a system that exports neither WPP emits nothing while the in-flight recorder still records; `IoWMIRegistrationControl`, which WPP's registration and the framework's WMI provider both call, and `IoWMIWriteEvent` stay static imports, placed by step 3's inventory like any other name (supplied by the route where a system lacks them); the framework's manifest events need `EtwRegister`, which the kernel exports from Vista, so they are looked up at run time and absent below Vista. When tracing is turned on after the first image, the imports of both images are checked again (section 5).
- **Routines of later systems the framework uses only for features 1.9 and 1.11 clients cannot reach** (directed power-down, the companion target, the driver-path query) are compiled out, each named in the port's notes: a 1.11 client's table holds no entry that reaches them.

## 9. Where it runs: the routes, per system

The fallback route uses the existing hosted loaders. Step 6 owes recognition of the private service and a call to the mapped loader's `DllInitialize` before exposing its exports to the framework or clients. The client's import of `wdfldr.sys` is bound, by the route's loader, to the own `WDFLDR.SYS` or to Microsoft's, by one setting (question 787).

| System | Loader of the client and the framework | Names the framework lacks | Microsoft's framework |
|---|---|---|---|
| Windows 95 | `WINWDM.386`'s loader (record 0084, section 3.2) | WINWDM's tables and the 6.00 supply (record 0083) | not installable natively |
| 98 FE, 98 SE, Me | `WKW120.VXD`'s table under `wdfldr.sys` (record 0084) | the supplement (records 0042, 0083, 0084) | not installable natively |
| NT 3.1, 3.50, 3.51, 4.0 | `WDMHOST.SYS`'s dependency loader (records 0024, 0086) | the host's fallbacks and 6.00 table (record 0086) | not installable natively |
| Windows 2000 (x86), XP and Server 2003 (x86, x64) | the adopted-driver stub `WKW600L.SYS` / `WKS600L.SYS` (records 0087, 0088, 0099) | the stub's 6.00 supply | 1.9 by the vendor's own coinstaller; 1.11's coinstaller cannot run there, so the fallback lays the user's finished pair (record 0099) |
| Windows Vista (x86, x64) | the adopted-driver stub | the stub's Windows 7 additions | 1.9 and 1.11 by the vendor's own coinstaller |

On the systems that carry or can install Microsoft's framework (Vista, and Windows 2000 to Server 2003 for 1.9 clients with a coinstaller), the own route serves only drivers the user adopts through the stub (beside, not instead, `AGENTS.md`): Microsoft's `wdfldr.sys` and its `Wdf01000` service are never replaced, and the own loader keeps its library under the kit's key and a service name of its own (question 786). How the binding is done: on Windows 2000 to Vista the adopted-driver stub maps the client with its own PE loader and resolves each import itself (record 0087, section 3.1, (b)); for an import of `wdfldr.sys` it asks the kit's owner driver `WKWDFH.SYS` (below), whose linked PE loader code maps the own `WDFLDR.SYS` from the folder of the active build (below) once and binds the client to that image's exports, so the module list of the system's loader, which may hold Microsoft's `wdfldr.sys` loaded for other drivers (on Vista whenever an inbox or vendor KMDF driver has started), is never consulted and the two images never share a name in it; when the own `WDFLDR.SYS` asks for its library (`LoadImage`, section 7, item 1), the owner driver maps `WDF01000.SYS` the same way. A driver the user has not adopted is loaded by the system and binds Microsoft's framework, as before. On NT 3.1 to 4.0 and the 9x systems no Microsoft framework is loaded unless the user chose the fallback route, and the route setting decides which pair the loader binds. A reading on Vista with Microsoft's framework loaded and serving another driver proves it (section 12).

**The own route on NT 3.1 to 4.0.** `WDMHOST.SYS` maps the own `WDFLDR.SYS` from the folder of the build captured for the boot through its dependency loader (records 0024 and 0086), calls its `DllInitialize` with the private service path `WkWdfLdr`, and then, before the loader's exports are published to any client, gives it the host table through `WdfLdrQueryInterface`. Its `LoadImage` accepts only the path the loader builds for the library, `\Registry\Machine\System\CurrentControlSet\Services\WkWdf01000` (letter case aside; no `ControlSetnnn` spelling and no class library's service: the kit ships none, and the owner driver on 2000 to Vista refuses them alike), then matches the service key with the lookup of the hosted `ZwLoadDriver` of record 0086, section 5, maps `WDF01000.SYS` from the captured build after the size and SHA-256 check and runs its `DriverEntry` with that service path. Its `UnloadImage` is NULL, so the library stays loaded until Windows ends. The framework looks `RtlGetVersion` up with `MmGetSystemRoutineAddress` and calls it without a NULL check (`globals.cpp`, `FxLibraryGlobalsCommission`), which NT 3.1 to 4.0 do not export and the host's lookup answers only at 6.00; the verified library image's own `MmGetSystemRoutineAddress` therefore answers that one name with the host's version provider at every level (the first NT 4.0 reading with the table stopped with `0x1E` at a call to address 0 there). The table is served at every WDM level, not only at 6.00: before it, the loader's `ZwLoadDriver` import reached the host only at 6.00 and was the system's own routine below it (record 0086, section 5, before its amendment), and the system cannot load the own library, so a client's bind at the default level failed (`STATUS_OBJECT_NAME_NOT_FOUND`, the NT 4.0 reading of lane `kmdfpack`). Any other name, a missing or mismatched service key and a boot without the own route captured are refused and logged; none is handed to the system's routine. A refused table install fails the loader's initialisation and leaves the loader in the same state as a failed `DllInitialize`: mapped, its name reserved, its exports not published. The 9x loaders answer the loader's `ZwLoadDriver` themselves whenever a route is set.

**Amendment: the own route on NT 3.1 to 3.51.**
Status: proposed until an independent design review agrees it.

*What each release lacks.* NT 3.1 and 3.50 export no
`RtlCaptureStackBackTrace`; NT 3.51 exports it and the framework binds the
system's routine there. On NT 3.1 and 3.50 the verified framework library
imports it from the host when the kernel and host tables lack it: the
host's routine captures no frame, returns zero and writes zero through a
hash pointer when the caller gives one (the tag tracker gives none,
`fxtagtracker.cpp`), as on Windows 95 (record 0123). `KeInitializeMutex`
and `KeReleaseMutex` are exported by all three releases; only NT 3.1 has
the level check that the own loader's level-zero mutex fails (below).

*Processors.* The own route is served on NT 3.1, 3.50 and 3.51 with any
number of processors (question 1690). The own framework imports
`KeFlushQueuedDpcs` and looks `KeSetTargetProcessorDpc` up at run time
(`globals.cpp`, `MmGetSystemRoutineAddress`); it stores that lookup and
uses it only inside an `ASSERT`, which the own framework's `DBG=0` build
compiles to nothing, so what it needs on more than one processor is a
correct `KeFlushQueuedDpcs`.

Facts as read (the export tables of the retail kernels, the media, the
NT 3.1 DDK's `ntddk.h`): NT 3.1's `NTKRNLMP.EXE` and NT 3.50's export
neither `KeSetTargetProcessorDpc` nor `KeSetAffinityThread` nor
`KeFlushQueuedDpcs`; NT 3.50 exports `ZwSetInformationThread` and NT 3.1
only `NtSetInformationThread`; both export `PsCreateSystemThread`,
`KeDelayExecutionThread`, `KeInsertQueueDpc` and `KeNumberProcessors`.
The NT 3.1 DDK's `KDPC` has no `Number` or `Importance` field (`Type`,
`Size`, `DpcListEntry`, `DeferredRoutine`, `DeferredContext`,
`SystemArgument1` and `2`, `Inserted`), and that DDK declares no x86
`KPCR`. Both multiprocessor kernels read the processor's control region
through `fs:[1Ch]` (its self pointer, `SelfPcr` of the NT 4.0 DDK's
`KPCR`) and `fs:[20h]` (`Prcb`) throughout. Inferences from those facts,
checked at run time as below: `fs:[1Ch]` is the self pointer on NT 3.1 and
3.50 as on NT 4.0; `ThreadAffinityMask` (information class 4) binds a
thread on both releases as on later ones. An inference the start does not
check, on which the flush rests: an untargeted DPC inserted at
`DISPATCH_LEVEL` goes to the inserting processor's queue, behind every DPC
already queued there, and runs in order (a `KDPC` with no processor number
leaves no other queue to name). No documented service
of NT 3.1 or 3.50 names the current processor or targets a DPC, so the
host reads the self pointer, an undocumented layout on those releases,
and trusts it only after the check below.

On NT 3.1 and 3.50 with a read active mask of more than one processor,
WDMHOST at its start creates one system thread per active processor
(`PsCreateSystemThread`, the kernel's routine). Each thread binds itself
to its processor's bit: on NT 3.50 `ZwSetInformationThread(NtCurrentThread(),
ThreadAffinityMask, &mask, sizeof(KAFFINITY))`, on NT 3.1
`NtSetInformationThread` with the same arguments, called only from that
system thread, whose previous mode is kernel mode; both are resolved
through `WhSystemRoutine`, so `WDMHOST.SYS` gains no import. Each bound
thread then raises to `DISPATCH_LEVEL`, reads `p = fs:[1Ch]`, requires
`*(ULONG *)(p + 1Ch) == p` (the region's self pointer pointing at itself)
and records `p`. The host waits a bounded time for every thread and
requires every bind status to be a success, every self check to hold and
`N` distinct values of `p` for `N` active processors. Each thread also takes
priority 31, the highest, and requires that setting it a second time answers
31: a driver's own realtime thread that does not block would otherwise keep
the flush off its processor for ever. Any failure makes
the per-processor flush unavailable: the host refuses the own route with
`State` = `refused processors` and logs the failed check (the bind
status, the self pointer, the priority, a duplicate processor or the timeout). The
threads stay bound for the boot and never change their affinity.

The host's `KeFlushQueuedDpcs` (`hwdm600.c`) on those systems runs under
the existing flush lock and asks each bound thread in turn: the thread
raises to `DISPATCH_LEVEL`, reads `fs:[1Ch]` again and requires it to
equal its recorded `p`, inserts its untargeted marker DPC, which goes to
that processor's queue behind every DPC already queued there, and lowers;
the caller waits for every marker's event. A thread that finds another
`p` lowers, waits the shortest delay and looks again; after 16 such looks
it logs the processor once and from then on also binds itself to its
processor's bit again before each look. The routine returns nothing, so it
has no way to report a queue it did not drain, and a caller let go without
that processor's marker would free memory a queued DPC still uses: only
the marker ends the wait. After 4096 such binds, about a minute, the
system stops with a bug check (0x1E, parameters `STATUS_NOT_SUPPORTED`,
the processor, its recorded `p` and the last bind's status) rather than
hang with the flush lock held; a thread the kernel keeps on its processor,
as the check at the start found it, never comes to that. This is the
contract of the targeted markers on NT 3.51, where the host places them
through the kernel's target routine (record 0090, section 3.3); on one
processor the flush is the plain single-processor barrier; where the mask
could not be read it is withheld. The host's `KeGetCurrentProcessorNumber`
(`hkernel2.c`) on NT 3.1 and 3.50 with more than one processor answers
the index `k` whose recorded `p` equals `fs:[1Ch]` (the verified map), so
that the answer is right on a multiprocessor NT 3.1 too; before the map is
verified, and with one processor, it answers as before. The verified
library's lookup (`kmdfLibrarySystemRoutine`, `hload.c`) answers
`KeSetTargetProcessorDpc` with the kernel's export on NT 3.51, with the
host's routine of `hwdmwdf.c` on NT 3.1 and 3.50 with one processor, and
with NULL on NT 3.1 and 3.50 with more than one processor, never with a
routine that would not target.

Where processors are concerned, the host refuses the own route only for an
active mask it could not read and for a failed check above, with a logged
reason (NT 3.1's critical region is a refusal of its own, below). HOSTCTL, the NT3
wizard and WKWDFX count no processors of their own: they make no pre-check
of the processor count and refuse only on a published `refused
processors` for the running boot. WKWDFX reads it under the publication
guard before an install and ends it with a code of its own
(`WKWDFX_PROCESSORS`), nothing written; `/SETUP status` and the removal
stay available.

No guest reading covers NT 3.1 or 3.50 with more than one processor, and
none is owed: NT 3.1's x86 media carry only vendors' multiprocessor HALs
(`HALAST`, `HALCBUS`, `HALNCR`, `HALOLI`, `HALSP`, `HALWYSE7`), none of
them an Intel MPS HAL, and QEMU emulates none of their machines; NT 3.50's
`HALMPS.DLL`, retail and Service Pack 3, halts on QEMU with "HAL: APIC not
verified" and "This HAL.DLL requires an MPS versions 1.1 system" (with
`-smp 2` and the CPU models `pentium,-pse`, `pentium,+apic`, `pentium2`,
`pentium3` and `qemu32`): its I/O APIC check accepts only 16 redirection
entries, and QEMU's I/O APIC has 24. The multiprocessor service on those
two releases rests on the host tests and on the run-time check above
(maintainers).

*Capture and the host's decision.* WDMHOST skips boot publication when the
route control key is absent and keeps Microsoft's path when a successful
capture selects anything other than the own route (on NT 3.x a captured
`off` is Microsoft's path, `h600pure.h`). A failed publication, read or
own-build capture refuses the bind and logs the status, as on NT 4.0, and
nothing falls back to Microsoft's pair after a refused own capture.
`Boot\Route` is the selection the publisher captured, written before the
host's checks. The host's decision is one REG_SZ value, `State`, of a
volatile key `Host` under the route root that the host makes for itself
(so that it exists when the publisher failed and `Boot` was never made),
written whole in one call on NT 3.1 to 4.0: `own` (the own route captured
and the host eligible for it), `microsoft`, `off` (NT 4.0 only, as its
capture can say), `refused processors` or `refused region` for a missing
capability (the processor condition of "Processors", the critical region
of "NT 3.1's mutex"), `refused 0x<status>` for a refused capture, and
`failed 0x<status>` when the verified own loader or the
framework library later fails to load, link or initialise. The host
writes it after the last step of its start that can fail its load, after
its DPC and APC capabilities are known and after the publisher has
finished (made `Boot\Ready` or failed), before any hosted driver links;
its presence therefore marks a boot whose publication is over. `State` is
the last decision the host wrote successfully: when a rewrite fails the
host logs it and deletes the value; when the deletion fails too, the
earlier value can stay, and both failures are in the host's log. No
reader therefore takes `own` for more than a report. The key is volatile, so a decision ends with the
boot. `HOSTCTL kmdf status` keeps its `Running route` line (the captured
selection) and adds, on NT 3.1 to 4.0, `Host state: <State>`, read whether
or not `Boot\Ready` exists, or "Host state: unknown (the host did not
publish its state this boot)". No decision is taken from `State = own`:
HOSTCTL and Setup count no processors and refuse only on `refused
processors`. The host alone reads the active mask and checks its
per-processor threads; a system on which an install succeeded can still be
refused at the next start, and `State` then says so.

When WDMHOST skips publication because the route control key
`SYSTEM\CurrentControlSet\Control\WkWdf` is absent, it creates no key
under it (no `Host` either, which would create the route key) and writes,
whole in one call, the REG_SZ value `State` = `unconfigured` in a volatile
key of its own beside it, `SYSTEM\CurrentControlSet\Control\WkWdfHost`,
which it creates and which is gone at the next start; a failed write is
logged. That marker says that this boot's host start is over and
published nothing; the publication guard's bootstrap (below) reads it.

*NT 3.1's mutex.* On NT 3.1 only, WDMHOST binds the verified own loader's
`ntoskrnl.exe` imports of `KeInitializeMutex`, `KeReleaseMutex` and
`KeWaitForSingleObject`. `KeInitializeMutex` makes an initially signalled
synchronization event in the loader's `KMUTEX` storage and records its
address (up to four; a fifth fails the loader's initialisation, logged).
The first wait on the level-zero mutex otherwise stops the kernel with
`0x0d`. The Windows 2000 DDK `wdm.h` declares the `KEVENT` and `KMUTEX`
storage, the `LONG` returns of `KeSetEvent` and `KeReleaseMutex`, and the
`Wait` argument both accept. A kernel mutex disables normal kernel APCs
while it is held, and the loader's held sections call out (image loads,
registry queries, callbacks) where an APC on the same thread could reach a
loader entry point that waits on the same lock before any owner check. The
bound `KeWaitForSingleObject` therefore enters a critical region before it
waits on a recorded event and leaves it when the wait does not succeed;
the bound `KeReleaseMutex` sets the event without the `Wait` form and then
leaves the region; any other object goes to the kernel's routine. NT 3.1
exports no `KeEnterCriticalRegion`. The only entry the host has there is
the identified one of `hio120.c`, which decrements the current thread's
kernel APC disable count at an offset identified per kernel build and
verified at the host's start (`docs/testing/wdm-120-s4.md`): an
undocumented layout, used because no documented service of NT 3.1 gives
normal kernel APC exclusion at `PASSIVE_LEVEL` (raising to `APC_LEVEL`
would also forbid the registry and image calls the held sections make).
The leave is the kernel's own `KeLeaveCriticalRegion`. The host takes the
pair only when that check passed for the running kernel, never the
approximate stand-in of the WDM 6.00 option; otherwise it refuses the own
loader before binding anything or calling `DllInitialize`, with a logged
reason, and the own route is refused. The event provides neither
recursive acquisition nor mutex ownership and cannot return
`STATUS_ABANDONED_WAIT_0`. The loader uses that status only to release and
reject an abandoned acquisition.

The loader drops `gLock` around image loads and unloads, provider object
calls, framework and class callbacks, registry queries during binds, and
waits on image records. A same-thread bind to a service already loading or
retiring is refused by the image record's owner or registrar check.
`DllInitialize` initializes the lock before the host installs its table.
The HOST and CHECK interfaces each take it once for internal state access.
The loader image and the framework library's mutex imports are unchanged.

*Names on the kit's volume.* WKWDFX uses the NT 3.x namespace for its
native staging calls and gives every `RegQueryInfoKeyA` output a place,
which NT 3.1 and 3.50 need. Every file and folder that the kit, WKWDFX
and Setup create or read on NT 3.x has an 8.3 name, so that the own KMDF
installs on NT 3.1's FAT, which has no long names (question 1693); long
names stay only where the system itself needs them. The earlier long
forms were the staged files `<name>.KMDFNEW` (`STAGED_SUFFIX` of
`wkclaim_win.c`, and `wkclaim.c`), the staged build folder
`<folder>.WKNEW` and the wizard's and Setup's log `%TEMP%\WINWDM-SETUP.LOG`
(`kmdfnt3w.c`, `install.c`; `nativeparse.c` lists it). The new forms: a
staged file is `<stem>.KNW` of its final name (the stems of the own set
are unique: `WDFLDR`, `WDF01000`, `WKWDFH`, `WKWDFB`, `OWN`, `WKS600L`,
`WKS600U`); a folder is made at its own name, which is 8.3, and never
renamed ("Flushes" below); the build folders
`x86-<sequence>` are 8.3 for a sequence of 1 to 9999 (1 by default), and
that is the x86 limit: `package_own_kmdf.py` refuses a larger sequence and
WKWDFX refuses an x86 manifest above it. `wkclaim.c`'s staging of
Microsoft's pair writes `<stem>.KNW` in place of `TARGET.KMDFNEW` too.
New writes use only the 8.3 forms, on every system. Every reader,
classifier, leftover sweep and recovery checks both the 8.3 form and the
earlier long form for a build an earlier release staged, so that nothing
of it is lost. This release's builds were never at a long name, so theirs
are not looked at for them, and something else that has such a name beside
the kit's folder never stands in a removal's way: a flag in the build's
record, set in its first writing, says that this release staged it.
On a volume of 8.3 names a long form cannot exist, and its lookup is
answered with an invalid name rather than with a missing file: that is
taken for its absence only when the path holds a name that is not 8.3 and
the volume itself says that it takes no name longer than 12 characters
(`GetVolumeInformation`); on any other volume, for an 8.3 name, and for
every other error (access, input and output) the lookup is a failure as
before.
WKWDFX makes no long-name check of the kit's volume and the wizard none:
WKWDFX's exit code 14, which that check returned in
no release, now belongs to `retire9x` (record 0180). On NT 3.x (`GetVersion` major below 4) the wizard's and Setup's log
is `%TEMP%\WWSETUP.LOG`; NT 4.0 and later keep `WINWDM-SETUP.LOG`; every
reader of the log name knows both: `nativeparse.c`, and HOSTCTL's report,
which on NT 3.x takes the long one an earlier release left while there is
no `WWSETUP.LOG`. The wizard's private
folder (`KMS<five hexadecimal digits>.STG`) and everything in it, the
helper's reports (`R<n>.LOG`) included, have 8.3 names already.

*The route WKWDFX writes.* On NT 3.1 to 4.0, the systems whose capture is
the boot publisher of `wkwdfboot.c`, WKWDFX's own install (`/SETUP install
/SOURCE=own`) reads the route under the writer mutex and the publication
guard (below) and asks the legacy
question with that publisher's own predicate (`WkWdfLegacyRoute`,
`wkwdflegacy.h`, one source for WKWDFX and WDMHOST's publisher; the publisher
of Windows 2000 and later, `WKWDFB.SYS`, keeps its own code for the same
question and drops no `RouteSetBy`, which is never written there, so that its
image stays the released one), so that WKWDFX and the capture
cannot disagree: a registration that predicate takes for Microsoft's
(`KmdfLibrary\Versions\1` naming `Wdf01000`, and the `Wdf01000` service key
present) is Microsoft's, and anything it takes for none, malformed or
partial forms included, is none. Route absent and no legacy: `Route` =
`own`, journalled as written by WKWDFX (below). Route absent and legacy: `Route` =
`microsoft`, journalled as written with that value, the own build
published beside it, and the helper says that Microsoft's framework stays
selected. The journal's `set_route` field, which held 1 for an `own` it
wrote, holds the value written (1 `own`, 2 `microsoft`); a record of an
earlier build reads as before, and an earlier WKWDFX refuses a record
holding 2 as invalid data rather than misreading it. Ownership of the
value is a second value of the control key, `RouteSetBy` = `wkwdfx`,
written with `Route`; the boot publisher deletes it, and flushes, before
it promotes any `PendingRoute`, so a selection the user made with `HOSTCTL
kmdf route`, the same value included and after any switch away and back,
is the user's; a promotion interrupted between the two leaves the route
unowned, which keeps it. WKWDFX's fresh install makes the route
visible last: the build's folder and images complete at their final names,
the build's volume flushed after the last rename (`FlushFileBuffers` on
the volume, since record 0095 allows a rename to be lost after its file
was flushed), then the build's registration, flushed, so that a surviving
registration always names files that are on disk (a reset between its
values is the phase "install, registering" below); then the journal's
flag that the build may now be selected, flushed; then `ActiveBuild`,
flushed (an
upgrade flushes the volume the same way before its `ActiveBuild`), then the journal record with
`set_route`, flushed, then `RouteSetBy`, flushed, then `Route`, flushed;
so every `Route` = `own` a capture can read names a complete build, and a
service start or a reset before the `Route` write finds no own selection
(the capture keeps its previous route) and the journal says what to undo
or finish. Every route-wide read, decision and write of WKWDFX (these
cases, the fresh install, a retry, `maintain`, detach, rollback) runs
under the publication guard below, its bootstrap included, so that no
promotion can run between its reads and its write: the guard is taken
first (the service database lock, then `WDMHOST`'s state, then the
snapshot), and only then are `Route`, `PendingRoute` and `RouteSetBy`
read, the route decided and written; no route-wide read that a decision
uses comes before the guard. One question is asked before it, under the
writer mutex: whether the removal of a first install cut before its
selection needs the guard at all. `PendingRoute` is read first there. When
it is absent none can be promoted while the mutex is held (every writer of
one takes that), so the reads of `Route` and `RouteSetBy` after it hold;
when anything the removal would change is there, the guard is taken and
the values are read again. With the host running and this boot's
snapshot complete the publisher has finished for the boot, and otherwise
the service database lock keeps it from starting. A retry or a
rollback that finds the journal resolves each cut by what it finds: `RouteSetBy` with
`Route` absent and no `PendingRoute` is finished by writing `Route` (or
undone by deleting `RouteSetBy`, in a rollback); `RouteSetBy` with
`Route` absent and a `PendingRoute` present that parses valid by the boot
publisher's own rules (the same function the publisher uses) gives way to
the user's selection, and `RouteSetBy` is deleted, which leaves the route
yielded (below); a malformed `PendingRoute` there is not yielded but its
own status (below), and WKWDFX writes nothing; `RouteSetBy` with `Route` the
value written is complete; a journal that says WKWDFX is writing a route,
with no `RouteSetBy`, no `Route` and no `PendingRoute`, is WKWDFX's own
write cut before its marker (a promotion revokes a marker only while a
`PendingRoute` exists, and leaves `Route` written or `PendingRoute`
intact), and the retry finishes it, marker first, or a rollback drops it;
a retry that finds another route reports the route that stays selected;
otherwise no `RouteSetBy` (a promotion revoked it, or it was never
written) means WKWDFX owns nothing, and it writes no route and
no marker, even with `Route` absent and `PendingRoute` intact after a cut
promotion, which the next boot's publisher finishes. Detach deletes an
owned `microsoft` route with its marker when the value is still the one
written, and keeps an unowned one; a marker left without its route and
without a journal is stale and is deleted by detach and by any later
helper run. A ledger of an earlier build has no
`RouteSetBy` and no `set_route` of 2: its `set_route` of 1 is read as
before, and nothing claims a selection the user made. Rollback, which undoes an
install attempt, deletes only what that attempt's journal says it wrote
and never a promoted route. Detach, the removal of the own build, is a
separate rule (it runs under the publication guard below), since an own selection is not the user's to keep once its
build goes: it deletes `PendingRoute` = `own` and `Route` = `own`, whoever
wrote them, each flushed, before it drops `ActiveBuild`, as the detach
path does today, and keeps an unowned `Route` = `microsoft` and any other
route. With `Route` absent, the next capture falls back to a surviving
legacy registration and selects Microsoft's pair (`wkwdfboot.c`); without
one, the boot runs without a framework until the user selects one. An explicit
`microsoft` is kept and not journalled. A route the predicate cannot read,
an explicit `off` or another value, and an existing `PendingRoute` refuse
a fresh install with nothing written (the last: "A KMDF route change is
pending. Restart Windows, then retry."). A retry of an install cut while it
registered completes the registration first, says so, and then refuses
without selecting the build. A `RouteSetBy` left without its route is
deleted before any of this, at the start of every run, and reported. Rollback deletes a
`Route` only when the journal says WKWDFX wrote it,
`RouteSetBy` is still there and the value is still the one written, and
delete `RouteSetBy` with it; a selection that was there before, or that a
promotion made, is never touched. On the other
systems the own install's route write is as before.

*HOSTCTL.* `HOSTCTL kmdf route own|microsoft` runs on NT 3.1, 3.50 and
3.51 as on NT 4.0: its version gate admits the three, its check of
Microsoft's pair takes NT 4.0's branch for them (the hosted pair that
`HOSTCTL kmdf register 1` left in `%SystemRoot%\System32\Drivers`, never
the `WdfLdr` service lookup of Windows 2000 and later), and it takes the
writer mutex and writes `PendingRoute`, which the next boot's capture
promotes. The switch to Microsoft's route is refused unless the host's
configured level is WDM 6.00 (record 0086, section 5); the switch to the
own route is refused only when `State` says `refused processors` for the
running boot; HOSTCTL counts no processors of its own. With this boot's snapshot
(`Boot\Ready`) it works as now. Without one, the publisher refused the
boot; an invalid `PendingRoute`, or a valid `PendingRoute` or `Route` of
`own` whose build registration is missing, recurs at every start. Every `PendingRoute`
HOSTCTL writes, the repair's included, is flushed before it says that the
route is set. Without a snapshot,
a healthy selection can still be switched while the host is stopped: under
the writer mutex HOSTCTL takes the Service Control Manager's database lock,
checks that `WDMHOST` reports exactly `SERVICE_STOPPED` (or is not
registered), writes and flushes `PendingRoute` with every normal check,
Microsoft's pair and the WDM 6.00 level included, and then releases the
lock. HOSTCTL repairs a broken selection by one rule, under the writer
mutex: the selection must be broken
(a malformed `PendingRoute`, or an effective selection of `own` whose
build registration is missing, the effective selection being a valid
`PendingRoute` where there is one, as the publisher reads it, and `Route`
otherwise; an absent `Boot\Ready` alone, as before a
host's first start, is not), and no capture may run beside the write:
either `State` is present and not `own` (the host's publication for this
boot is over), or HOSTCTL holds the Service Control Manager's database
lock (`LockServiceDatabase`, which makes every start of a service fail
while held) and `WDMHOST` reports exactly `SERVICE_STOPPED` under it, the
lock released only after the write is flushed; WDMHOST is started only by
the Service Control Manager or at boot, and the publisher runs only in its
start. Otherwise HOSTCTL changes nothing and prints "Restart Windows with
WDMHOST registered, then retry." The repair writes only `PendingRoute`
(and deletes an invalid one), never the build folders, the ledger or the
registrations, and the boot publisher promotes a valid `PendingRoute` =
`microsoft` before it reads the build of the route it replaces, so a
missing own registration does not stop it. As a repair of a broken
selection, `microsoft` is accepted without Microsoft's pair or the WDM
6.00 level: it only clears the own selection, and KMDF clients then bind
no framework until one is installed, which HOSTCTL says. A healthy
selection keeps every normal check, the pair and the level included, with
the host stopped or running. `KitRoot` keeps its `\??\` form in the registry, and only the
host translates it at the native open, so HOSTCTL's parser is unchanged.

*Setup.* Explorer Setup does not run on NT 3.x. The Program Manager wizard
(`nt3-4\SETUP.EXE`) offers "KMDF framework (optional)" on its Reported
levels page on NT 3.1, 3.50 and 3.51, unticked on a first run (section
16), with the kit's own pair only; Microsoft's route stays
the manual one of `HOSTCTL kmdf register` and `HOSTCTL kmdf route`
(question 1691). Run directly on NT 4.0 the wizard does not offer it:
NT 4.0's component is Explorer Setup's (`nt3-4\nt4\SETUP.EXE`) (question
1692). The box is shown unavailable, with its reason, only when the host
published `refused processors` for the running boot, when the kit's
folder cannot be found, or when the media's `nt3-4\kmdf\` lacks the
framework's files; neither the kit volume's names nor the processor count
is checked. Another KMDF installation is found by the helper's run, not on
the page (below).

*The wizard's helper runs.* Setup takes the helper and `OWN.MET` from its
media's `nt3-4\kmdf\` and checks them against the SHA-256 values
compiled into it by the build (the kit's copies, to which
`check_release.py` and `check_media.py` hold them). Uninstall carries the
same two files inside its own image, as Explorer Setup's uninstaller
carries its helper (record 0100, section 3): the build links them into
`UNINST.EXE` as resources with their SHA-256, and Uninstall writes them
out into its private folder and checks them there. The kit therefore keeps
no copy of the helper, and Uninstall's helper is always of Uninstall's
own build; an upgrade replaces `UNINST.EXE` with the rest of the kit's
files (record 0177), each flushed through its handle before its move,
before it installs a new build. After the last file's move Setup
writes `KIT.VER`, flushes it, and then flushes the kit's whole volume
(`FlushFileBuffers` on the volume, `\\.\X:`, which writes out the
directory entries a FAT volume keeps in memory as well as the files), and
reads `UNINST.EXE` back and checks it; only then does it run any helper
step that writes KMDF state. A failure of the volume flush or the check
stops Setup before KMDF is touched. An Uninstall older than this release
(which knows nothing of KMDF) therefore never meets an own installation
this Setup made; one this release's helper refuses as newer stops,
keeping the kit, with "Run the newer Setup again, then retry." Its helper runs keep Explorer Setup's protections
(record 0100, section 3) with services NT 3.1 has. It takes the Windows
folder's full form and opens every folder from the drive's root down to it
as itself (`FILE_FLAG_BACKUP_SEMANTICS`), with listing access, sharing
reading and writing but not deletion, checks each through its handle to be
a plain folder, and holds them all until the run ends, as Explorer Setup's
`KmdfPinStageParents` does on Windows 2000 and later; no folder on that
path can then be renamed, removed or replaced. In the held Windows folder
the private folder `KMS<five hexadecimal digits>.STG` (8.3) is made and
opened in one `NtCreateFile` call (create only, a security descriptor
giving full control to SYSTEM and the Administrators group only, held for
listing and deletion without sharing deletion), a name taken tried with
the next number up to sixteen times and any other status stopping Setup;
its owner is checked through that handle on a volume that keeps access
rights, and a folder that fails a check is removed through its handle
while empty. An interrupted run leaves its folder behind; no run takes an
existing name, and the wizard's log names a folder it could not remove so
that an administrator removes it (`rd /s`) when no Setup runs.

Each file is made in the private folder create only, sharing nothing,
written through that handle and closed; it is then opened again for
reading only, sharing reading only, and held so while the helper runs, so
that the helper's own opens for reading, sharing reading, succeed and
nobody can write or delete the file. Each file inherits the private
folder's rights (SYSTEM and the Administrators group only). At the end the
pins are closed and each file is opened for deletion sharing nothing, its
identity (volume serial number and file index,
`GetFileInformationByHandle`) and SHA-256 compared through that handle
with what was recorded when it was made, and deleted through it. Between the close and the open only SYSTEM and the administrators
can change the folder (on a volume with access rights), the boundary
Explorer Setup has (record 0100, section 3); on a volume without access
rights any user can already replace Windows' own files and the folder
protects nothing more, as there. The helper's and `OWN.MET`'s SHA-256 are
read through the held handles and must match the compiled values; WKWDFX checks the
pair against `OWN.MET`. Every helper run is started by its absolute path
in the private folder, with the held Windows folder as the current folder
and no console (`DETACHED_PROCESS`), and names its sources and its report
by full path. Each report is a new file the helper makes (`R<n>.LOG`,
`/LOG=`); after the run the wizard opens it for reading and deletion
sharing nothing, checks through that handle that it is a plain file of at
most 16 KB, reads it once into its log and its failure message, and
deletes it through that handle. The first run is `WKWDFX trust` on the kit
folder, `KMDF`, `UNINST.EXE` and the folders above them; its exit code
carries the result, so it needs no console. Its result contract gains a
code of its own for an inspection that failed (`WKWDFX_TRUST_UNCHECKED`:
the volume, an owner, an identity or the rights could not be read), so
that `WKWDFX_TRUST_NOACL` means a volume confirmed to keep no access
rights and `WKWDFX_TRUST_OPEN` rights confirmed to let others change the
kit; the wizard records `fat`, `acl` or `unchecked` in `KmdfTrustWarning`
under the kit's settings key (`HKLM\SOFTWARE\WINWDM`), warns and goes on
(maintainers: "Stricter, warn on FAT"). Explorer Setup maps the new code
to `unchecked` as well. The private folder's files are deleted through
their deletion handles (`NtSetInformationFile`, the disposition class) and
the folder through its own, never by path; then the held folders are let
go.

*Records, upgrade and recovery.* WKWDFX gains a read-only command,
`WKWDFX /SETUP status /SOURCE=own /DEST=<kit folder>`, which under the
writer mutex reads the own ledger and journal, checks that the ledger's
destination is that kit folder and that each build it names has its
folder and images with the sizes and SHA-256 of its registration, and
prints the selected route, the active build, the pending operation and
its side of the commit point, and who owns the installation; its exit
code says installed, absent, another owner, damaged, a malformed pending
route (below), or which operation is pending (install, upgrade, removal),
a retirement still pending counting as its operation. The own installation in the kit folder
belongs to the kit, whoever laid it, and the wizard never runs a removal
to undo an attempt of its own. The wizard's receipt is the REG_SZ value
`KmdfOwnSetup` under the kit's settings key, each change written and the
key flushed (`RegFlushKey`) before the next step: `install`, `adopt`,
`installed`, `removing`, `restart`, `upgrade`, `wanted`. A run that finds a receipt it did not
expect decides from `/SETUP status`, never from the receipt alone. Every
keep run (Setup with the box ticked), an `installed` receipt included,
runs `/SETUP status` and dispatches by the phase it reports, never by the
receipt and the kit's version alone: an upgrade starts with the receipt
`upgrade` and the kit's new version already committed, so a reset before
its `ActiveBuild` leaves both behind it, and one while `maintain` runs
leaves `installed`. An install pending is installed
again; an upgrade before or after its commit point goes by the table
below; an earlier build that a deferral or a restart answer left is
reported as an upgrade after its commit point; an installation installed
and current needs nothing more, so no step that needs the guard runs for
it.

*Recovery by operation.* A pending upgrade has a commit point, the flushed
write of `ActiveBuild` naming the new build; the helper reads the value
itself to decide the side, so a write that did not reach the registry is
on the earlier side. What a resumed run does depends on the pending
operation, its side, and whether the caller keeps the framework (Setup
with the box ticked) or removes it (Setup with the box cleared,
Uninstall):

| Pending | Keep | Remove |
|---|---|---|
| install | `/SETUP install` again, which finishes it (record 0095) | `/SETUP remove`, which undoes it and then removes what is installed |
| upgrade, before the commit point | `/SETUP install` again, which undoes the attempt, also one for another build than the media's, and installs the media's; an attempt for the media's own build that is whole and registered, with no undo of it recorded, is not repeated but selected | `/SETUP remove`, which undoes it and then removes the old build |
| upgrade, after it | `/SETUP install` again, which finishes it; then `/SETUP maintain` | `/SETUP remove`, which finishes it and then removes both builds |
| removal | `/SETUP remove` again, then a fresh install | `/SETUP remove` again |

Uninstall never publishes a build: every pending kind ends in `/SETUP
remove`. A run with the box cleared runs the removal before any install,
an upgrade included.

*Publication guard.* The writer mutex does not reach the boot publisher,
so every helper step that deletes or retires a build a capture could
select (one that `ActiveBuild`, `Route`, `PendingRoute` or a snapshot
names, or ever named, as the journal records), and every step that reads
the route for a decision or writes it (the fresh install, a retry,
`maintain`, detach, a rollback's route-wide undo), first secures the boot's
view, in this order: it
takes the Service Control Manager's database lock (`LockServiceDatabase`,
under which no service can start, one created meanwhile included) and
holds it for the whole step; it asks for `WDMHOST`'s state under the lock;
then it reads the snapshot. With `WDMHOST` running, the snapshot must be
complete (`Boot\Ready`) and readable, and every build it names is kept
until a restart (exit code 6 for that build). A running host without a
snapshot proceeds in one case only, the bootstrap of a first install on
NT 3.x: the route control key `SYSTEM\CurrentControlSet\Control\WkWdf` is
absent and `WkWdfHost\State` reads `unconfigured` (the host's marker,
"Capture and the host's decision"). Then the running host's start is over
and published nothing, and no start can run while the lock is held, so no
capture overlaps the step and no build is captured this boot; the step
goes on without a snapshot, creates the route key and writes as a first
install does. Any other running host without a readable snapshot (the
marker absent, or the route key present) ends the step with its own exit
code, `WKWDFX_GUARD`, and changes nothing, with one exception in the
answer only: when what the helper reads under the lock, writing nothing,
is an install that gave way to a malformed `PendingRoute` (below), the
publisher fails at every start for that very value and a restart cures
nothing, so the step ends with that state's exit code and names HOSTCTL's
repair. A complete snapshot that names no own build (Microsoft's route
captured) holds none and none can be captured while the lock is held, so
an earlier build is retired then as with the host stopped.
With `WDMHOST` reporting exactly `SERVICE_STOPPED`, or not registered at
all (a wizard installation whose host the user has not registered yet),
no capture can begin while the lock is held; a snapshot that a start
published before failing is still read, and every build it names is kept
as above, and an unreadable one refuses the step. Any other service state
ends the step with `WKWDFX_GUARD` too. `WKWDFX_GUARD` means nothing was
changed; the wizard claims nothing new by its receipt (below) and says "WDMHOST is
running without a KMDF snapshot. Restart Windows, then retry." Exit code 6
keeps its one meaning: the removal's detach is complete and flushed and a
build the running boot captured stays until a restart. `maintain` that
must keep the earlier build for the running boot ends with its own code,
`WKWDFX_DEFERRED`: the new build is selected, the earlier one stays; the
wizard keeps `installed` and says "Restart Windows, then run Setup again
to retire the earlier KMDF build." On `WKWDFX_GUARD` the wizard writes
back the receipt it found before a refused removal (`installed` for one it
had marked `removing`), keeps `upgrade` for a refused upgrade and writes
`wanted` for a refused first install (`install` when the status had found
one begun). A build no capture could ever select (staged or
registered but never named by `ActiveBuild` or a route, as the journal
shows: the flag that the build may be selected, which WKWDFX flushes
before it writes `ActiveBuild`, is absent; a journal of an earlier build,
or one whose flag cannot be read, counts as selectable) is outside the guard for its own artifacts only: the rollback
that deletes that build's journal-claimed folder and files and its
registration needs only the writer mutex, and makes no route-wide change
(no `Route`, `PendingRoute`, `RouteSetBy` or `ActiveBuild` is touched, so a
`microsoft` selection that was there stays); any route-wide change stays
under the guard. So
an interrupted first install is undone even while a host started before
the route key existed keeps running without a snapshot.

*Retirement.* Retiring a build (`maintain`; the rollback of an upgrade
after its commit point; a removal) first writes a retirement record in
the journal naming the build, flushed, before it deletes anything of that
build. The record stays until the build's files and folder are deleted,
the volume flush after those deletions has succeeded, and its registration
is deleted and flushed; only then is it cleared, and the clearing flushed.
`/SETUP status` and the guard's acquisition go by that record, never by
the absence of the build's registration key, so a build whose
registration is gone while a reset brought back its files is still being
retired. Slot zero, the original build, whose ledger also owns the shared
registration, does the same and never returns before its final volume
flush; its retirement does not delete the shared registration, and its
record, which stays, is marked retired before the retirement record is
cleared. An earlier release wrote neither the retirement record nor that
mark. Its slot-zero record is judged by what is left of the build: with no
registration key, no claim of an image in the build's folder and no folder
under its final or staged names it is retired, and the next run that
retires builds marks it so, after the volume flush; with anything left (a
deletion that a reset took back among it) it is still being retired and
the retirement runs again. The receipts of service images that Windows
2000 and later keep outside the build's folder do not count as left.

*Flushes.* A step counts as done only after its key's flush succeeded. A
recovery that finds the new `ActiveBuild` keeps both builds and the
journal until a flush of the key succeeds on a retry; a detach deletes no
build until its own flush succeeded; record 0095's order otherwise
governs. `/SETUP status` and every retry judge an
installation by one function of the journal's phase, which lists what
each phase requires and what it may lack:

| Phase | Required | May be missing or partial |
|---|---|---|
| install, staging | the journal | the folders (made at their own names; an earlier release's build folder at `<build>.WKNEW`) and staged files (`<stem>.KNW`, or an earlier release's `.KMDFNEW`), whole or partial, at the names the journal reserved |
| install, named | the journal, the build's folder and images, each at its staged or final name | any move that the volume flush did not yet make durable; no registration (it is written only after that flush) |
| install, registering | the journal, the build's folder and complete images, durable after the volume flush | any subset of the build's registration values that match the plan value for value (a value that does not match is damage); `ActiveBuild` is never changed in this phase |
| install, registered | the journal, the build's folder and complete images, its registration | `ActiveBuild`, `RouteSetBy`, `Route` |
| install or upgrade, route written | everything of the build, `ActiveBuild`, `Route` | `RouteSetBy` (a promotion may have revoked it, and none is written over a `microsoft` route that was there before) |
| install, route yielded | everything of the build, `ActiveBuild`, a `PendingRoute` that parses valid by the boot publisher's own rules, `Route` and `RouteSetBy` absent | the journal's route decision: written, for a route or for none (a retry that found the user's `PendingRoute`), or still unset (a retry cut before its decision was journalled) |
| upgrade, before `ActiveBuild` | the old build complete, the journal | the new build as under install, staging, named, registering or registered |
| upgrade, after `ActiveBuild` | the new build complete, the journal | nothing of the old build until its retirement starts |
| retiring a build (`maintain`, an upgrade's rollback after its commit point, a removal) | the journal's retirement record naming the build, flushed | the build's files, folder and registration, each deleted or not yet (slot zero's shared registration stays) |
| removal, detaching | the journal with the removal's phase | the own `Route`, `PendingRoute` and `ActiveBuild`, each deleted or not yet |
| removal, detached | the journal, the flushed detach | the build's images being deleted, its folder, its registration and record once removed |

On FAT a file's or folder's index is the place of its directory entry, so
a rename changes it, and a reset that takes the rename back restores the
earlier one. A folder is therefore made at its own name and never renamed:
the build's record first says, flushed, which folder is about to be made
(its name was free then), and after the making holds the folder's identity
in place of that. A folder found under a flushed intent is the install's
when it is empty (an empty one that somebody else made there in between
cannot be told apart and goes with the undo, unless it has named
streams); one
with something in it, or anything that is not a
folder, was made by somebody else meanwhile and stays, whatever is in it,
and the undo goes on without it. A making that finds
the name taken withdraws the intent. Only an empty folder is ever removed.
An image's publication cut between its rename and the last writing of its
claim leaves it at its final name under a claim still staged, with another
index on FAT. Before a build is undone or retired such a claim takes the
identity the file has now, if the file is the image's own bytes (size and
SHA-256), at the name the claim reserved, in the folder the record's
identity names, with the folders above it held, and nothing is left at the
staged name, on FAT only; the retry then goes on as for any published
image. While the staged file is there the rename was not made: the claim
stays on it. While the images are being placed anything else at a final
name is somebody else's, whatever its bytes: it is no damage, and the undo
leaves it. An undo that finds the claimed staged file there marks the claim
withdrawn, flushed, before it deletes that file: from then on the claim is
that file's alone, so that a retry after a cut takes neither a copy of the
image nor a link to it at the final name for the image. A staged file that
is held open defers its claim before the final name is looked at. Once the
images' volume was flushed a published claim is its final name's alone.
While a build is undone or retired, what is at a name whose claim no longer
holds is left there, a folder that is not the one recorded included, with
all that is in it. (An earlier release renamed its folders. On FAT one of
those under another index can be the install's, cut before the new index
was recorded: the undo then names it and waits for it to be deleted by
hand.) The
build's record says that its retirement ended before its record of
retirement goes, so that a cut between the two changes nothing in that.
Where a
rename keeps the index (all but FAT) a file of the image's bytes under
another index is never the image.

A file at a staged name counts as the install's only while the record says
that the images are being placed: a flag set in its first writing and
cleared, flushed, once the volume flush after the last image succeeded. A
later file of such a name beside a completed build is somebody else's and
stays. An undo first deletes what is the build's at the staged names
without a claim, or under a published claim whose rename was lost, flushes
the volume and says so in the build's record, flushed; only then do the
claims' files go, so that nothing put at a staged name afterwards is ever
taken for a part of an image. The same step settles an earlier release's
build, whose record does not tell whether its images were all placed: its
whole registration does, and then nothing is looked for at the staged
names. An unclaimed file is opened once, with its folders held, and judged
and deleted through that handle: at a staged name the image's own bytes or
a file shorter than the image, which has no digest to check and is taken
by its place, a name the journal reserved in a folder the install made and
holds by its identity. Setup warns where others can write to the kit's
folder, or where its volume keeps no access rights, and goes on.

The bound of all this: a reset at any point, with nobody else writing in
the `KMDF` folder, is always finished or undone in full. Another's file or
folder there is left wherever the volume can tell it from the build's.
Where it cannot, the undo takes it for the build's: a folder with neither
children nor named streams, made at the reserved name between the flushed
intent and the retry (on a volume that does not say whether there are
streams, FAT and HPFS apart, such a folder is left and waited for); at a
staged name while the images were being placed, a file without named
streams that is shorter than the image or an exact copy of it; and on FAT,
where an index is only a directory entry's place, a folder that took the
deleted one's entry, an exact copy of an image that took the entry of the
published one, and an exact copy at the final name after a cut publication
whose staged file somebody removed. All of these names are the framework's
own, in its own folder.

Before the volume flush that precedes `ActiveBuild`, each folder and image
the journal claims is checked at its staged name or at its final name,
whichever holds it, and may be absent where a move may have been lost: a
final folder with one image at its final name and the other staged or
absent is the same phase, and the retry finishes or undoes it from the
journal. Deletion keeps its evidence too: a rollback or a retirement keeps
the journal's claims and the build's record until the deletions' volume
has been flushed successfully (`FlushFileBuffers` on the volume, as
above), so that a file a reset brings back is still claimed by the next
retry. What a phase requires is checked whole (sizes and SHA-256 for images);
what it may lack is checked for what is there; a pending operation is
reported resumable only when the survivors fit its phase, and anything
else is damaged. The route-yielded row is a finished install: status
reports it installed, with the user's pending route, and the wizard
writes `installed`. A retry in "install, registering" rewrites the full
registration, and flushes it, before anything else; a rollback there
deletes the subset. A `PendingRoute` in the route-yielded position that
does not parse valid by the publisher's rules is a status of its own,
"damaged: the pending KMDF route is malformed", with its own exit code,
whose repair is HOSTCTL's (`HOSTCTL kmdf route ...`); WKWDFX writes
nothing for it.

*The wizard's steps.* The framework's step comes last but one: after it only
the driver host's start is set (record 0190, section 3), whatever the step
answered. The user's choice is on record before anything of the step can
fail: a run that keeps the framework and finds no receipt writes `wanted`,
a first installation before `KIT.ID`, by which the next run would know the
kit and be a maintenance run, any other run before the volume flush and the staging.
- *Fresh install.* `install` is written, then `WKWDFX /SETUP install
  <private folder> <kit folder> /SOURCE=own` runs. Exit 0: `installed`.
  Exit codes that change nothing: with another owner's installation the
  receipt goes; the route refusals and usage leave `wanted` (below), so that
  the next run still installs what the user chose; when the install was to
  repeat or finish an upgrade the receipt stays `upgrade`, since the earlier
  build is still installed and the kit's is owed. The guard's refusal, a malformed pending route
  and the host's refusal of the processors leave the same and are shown with
  their reason. Over an install the status had found begun, all of these
  leave `install`, since something of the kit's is there. `install` is written before the helper runs, so it claims
  nothing either: when the status answers another owner it goes, and with
  the box cleared and with Uninstall the status is asked before a removal. Any other exit keeps `install` and reports the
  failure; the next run resumes by the table. A failed KMDF step ends the
  wizard with exit code 1, the rest of the kit installed; another
  installation ends it with exit code 2.
- *Adoption.* With no receipt, an installation `/SETUP status` reports
  installed and checked for exactly this kit folder (a pair laid by hand
  with the documented command of earlier releases) is taken over:
  `adopt`, and then the kit's build is installed as an upgrade is
  (`upgrade`, `installed`), since the pair laid by hand can be an earlier
  one; the install changes nothing when the two are the same. A run that
  finds `adopt` does the same after `/SETUP status`. An installation of another owner or
  folder is found at the helper's run (`/SETUP status` or `/SETUP install`
  answering exit code 5), not when the page is shown: the wizard leaves
  the framework out and that installation as it is, says "Another KMDF
  installation is present.", keeps the rest of the kit and ends with exit
  code 2.
- *Upgrade.* Before the kit's refresh commits the kit's new version
  (`KIT.VER`), a run that keeps the framework writes the receipt
  `upgrade` over `installed` or `adopt`, also when the framework's step is
  left out (the host refused the processors at this start, a file is missing
  from the media). With no receipt it writes `wanted`, the user's choice,
  which claims no installation: the next run's box is ticked by it and the
  status decides. It goes when the status answers another owner, and with
  the box cleared and with Uninstall, which remove what the status says was
  begun. So a
  run cut between the two, which finds the kit current, still installs the
  new build. After the refresh the new pair is staged and `/SETUP
  install` publishes the new build beside the old; on exit 0 the receipt is
  `installed` and `/SETUP maintain` retires the old build (a restart answer
  leaves it to the next run, as on NT 4.0). A refused or failed install
  leaves the old build and its registration as they were, no removal runs,
  and `upgrade` stays, so that the next run tries again. A failure can
  come before any change, after an earlier build's retirement or after the
  new build's selection, so the wizard says that the upgrade could not be
  finished, and the helper's report where. The helper's
  refusals of a newer build (Microsoft's route selected, a route change
  pending) are shown with their text.
- *Removal* (a maintenance run that clears the box, or Uninstall).
  `removing` is written and `WKWDFX /SETUP remove /SOURCE=own /DEST=<kit
  folder>` runs. Exit 0: the receipt goes. Exit code 6 comes after the
  helper has flushed its removal intent and detached the next boot's
  selection (the own `Route`, `ActiveBuild` and `PendingRoute`, flushed),
  so that the next boot captures no own build: `restart`, the captured
  build, its registration and the kit kept (an image of it that is missing or
changed does not stop the detach, or every start would capture it again;
the run after the restart judges each file by its claim), and "Restart Windows, then run Setup or Uninstall again
  to finish removing the KMDF framework." Any other failure keeps the
  receipt. A removal begun stays one: with the receipt `removing` or
  `restart` a run that is told nothing (the box as the page shows it, clear,
  or a plain `/S`) finishes the removal and installs nothing; ticking the box
  or `/KMDF=OWN` finishes it and installs the framework again. An upgrade
  that takes the framework off writes `removing` over `install`,
  `installed`, `adopt` or `upgrade` before it commits `KIT.VER`, so a cut
  between the two does not keep it. `wanted` stays until the step, which asks
  the status: an install left begun is removed, an installation in the kit
  folder that Setup never adopted (or an upgrade of one) is left alone, and the receipt goes. On a
  kit already current the step writes `removing` when it comes to the
  helper's removal; after a cut before that, as with `wanted`, the next run
  shows the box ticked again. The helper refuses a
  removal as another owner's for another kit's framework and for a ledger
  newer than itself; the run then asks `/SETUP status`, which names another
  owner only when the ledger is another kit folder's, or when there is none
  and a registration stands that no ledger records; it reads a newer ledger,
  or one that names no folder, as damaged. Another owner's: nothing there is
  on record as this kit's (Setup cut off before the helper ran leaves such a
  receipt), and the receipt goes; else it stays, with "Run the newer Setup again, then retry." Explorer Setup
  treats its record `KmdfOwnSetup` the same way. Uninstall runs the KMDF removal first, before it unregisters the
  driver, clears any setting or deletes any kit file; on exit 6 or a
  failure it stops there, so the kit, its group and Uninstall itself stay
  for the retry.

*Tests.* Host tests check: route selection; the stack-capture result; the
library's lookup of `KeSetTargetProcessorDpc` (native on NT 3.51, the
host's on NT 3.1 and 3.50 with a read one-processor mask, NULL there with
more than one); eligibility on NT 3.1 and 3.50 with one processor, with
two whose per-processor threads verified, with each failed check (a bind
status, a self pointer, a duplicate processor, the timeout) and with an
unknown mask, and on NT 3.51 with two and with an unknown mask; the
verification verdict, its retry bounds and the processor-number map; the
flush through the bound threads, every processor's marker waited for, a
thread long off its processor included; `KeGetCurrentProcessorNumber` from the map;
the `WkWdfHost` marker written only when the route key is absent and never
creating it; `State` for each decision and each later loader and
library failure, a failed write, and HOSTCTL's report of each and of its
absence, with and without `Boot\Ready`; the NT 3.1 loader's three
bindings, the region entered before a wait on a recorded event and left
on a failed wait and on release, other objects passed through, the
overflow, and the refusal without a verified region; WKWDFX's 8.3 names
(the staged forms created, both forms read, an earlier release's long-name
staged leftovers found and removed, the x86 sequence limit in
`package_own_kmdf.py` and in WKWDFX), the log name on each version, the
shared legacy predicate (Microsoft's, none, malformed),
`off` and a pending route refused, a journalled `microsoft` removed on
rollback and a pre-existing one kept, and `/SETUP status` in each state;
`HOSTCTL kmdf route` on each NT 3.x version, the repair without a
snapshot, a level below 6.00 for Microsoft's route, and a published
`refused processors` honoured with no processor count of HOSTCTL's own;
the wizard's held folders, private folder, hash refusals, trust codes,
its availability (offered whatever the kit volume and the processor
count, unavailable on a published `refused processors`), its exit codes 1
and 2, and each receipt transition above with every helper exit code,
interrupted at each step and run again, a keep run with an `installed`
receipt dispatching by `/SETUP status` among them; the guard's bootstrap:
a first install with `WDMHOST` running and no route key proceeds with the
marker, and ends with `WKWDFX_GUARD` without it and with the marker but
the route key present; the phase "install, registering" with each subset
of the registration, retried and rolled back; the route-yielded row with a
valid and with a malformed `PendingRoute`, `Route` absent, the route
decision written and unset; a reset after each step of a retirement, for
slot zero and for an upgrade slot. Altered copies show each guard
firing: a helper or `OWN.MET` of other bytes, a wait wrapper that skips
the region, a decision left unwritten, an eligibility check that admits
NT 3.50 with two processors without a verified flush, a self check
skipped, duplicate processors accepted, a flush that skips a processor, a
lookup that answers the host's target routine on two processors, the
`unconfigured` marker written while the route key exists, a guard that
proceeds without a snapshot and without the marker, a route read before
the guard, a staged name written in its long form, a reader that ignores
an earlier long form, a retirement record cleared before the volume flush,
a status taken from an absent registration, a registration value that
differs from the plan accepted, a malformed `PendingRoute` classified as
yielded, a keep run that dispatches by the receipt alone, a failed upgrade that runs the removal, a rollback that
deletes a pre-existing `microsoft`, an Uninstall whose carried helper is not checked, a repair taken
without `State` while the host runs, a promotion that
keeps `RouteSetBy`, a removal that keeps `Route` = `own` without its
build, an offline repair without the database lock, a build retired
without the publication guard, an Uninstall that unregisters the driver
before the KMDF removal succeeded, a detach that drops `ActiveBuild` before
the own routes, a repair accepted for a healthy selection. Reset cases
in the host tests: after the journal's flush, after `RouteSetBy`'s, after
`Route`'s, and after a promotion has deleted `RouteSetBy` and before it
writes `Route`; recovery never writes back a revoked `RouteSetBy`, and a
ledger of an earlier build leaves a `microsoft` selection as it is; and
both sides of an upgrade's `ActiveBuild` write with each caller of the
table, and an `ActiveBuild` write that did not reach the registry; a
service start attempted between the guard's check and a build's
retirement; a healthy stopped host keeping the pair and level checks, also with a
stale `Route` = `own` under a valid `PendingRoute` = `microsoft`; a start
that publishes a snapshot and then fails inside the guard's window; the guard with `WDMHOST` not registered; a promotion between a retry's
route reads, to another value and to the same one; a reset on either
side of the selectable flag's write and of `ActiveBuild`'s; an
interruption before a promotion writes `Route`, giving the route-yielded
row; an `ActiveBuild` set whose flush
failed, retried at once and after a reset; a reset after the journal's
flush and before the marker; a service start and a reset at each step of
the fresh install's order up to the `Route` write, and a reset that keeps
the registry writes and loses an unflushed rename; direct Uninstall after
a reset in a first install's staging with `WDMHOST` set to start at boot;
`maintain` answered by `WKWDFX_DEFERRED`; the receipt written back after
`WKWDFX_GUARD`; interruption at each transition of the phase table, with
and without a `microsoft` route that was there before; a reset after each
move of a build's folder and images and one that loses one of them; a
reset between a rollback's or retirement's deletions and their volume
flush; direct Uninstall of a staged build keeping a `microsoft` selection
that was there before; a healthy selection switched with the host stopped
and no snapshot, keeping the pair and level checks; a guard refusal with
`WDMHOST` running without a snapshot, kept apart from exit code 6, both
with `WDMHOST` set to start at boot; status and retry for each row of the
phase table, partial staged files included; Setup stopping when the
volume flush fails; `/SETUP status` and a retry after each
staged creation and each retirement deletion; the fallback move of
`UNINST.EXE` with a failed flush. The surface check covers the
replacements and their link scope.

*At an early start.* A `WDMHOST` that starts with Windows (record 0190)
reads the route at that start, and loads keyboard, pointer and USB
controller drivers there; every other driver waits for the `SOFTWARE` hive.
The framework's images are opened by the kit's drive path (`\DosDevices\C:`
on NT 3.1 to 3.51, `\??\C:` on NT 4.0, otherwise the same code on all
four). A KMDF driver of those three kinds therefore needs the kit's drive
letter at that moment, and fails to load when it is not there yet. That has
not been read on any of them, and it is not claimed to work. WDMHOST tries
to load a KMDF driver that waits when the `SOFTWARE` hive is there, or after
five minutes without it.

*Readings.* Before this change: NT 3.1 with KMDF 1.9 and 1.11 clients, and
NT 3.50, 3.51 and 4.0 with a 1.9 client, each with a test client over a PCI
test device and a WKWDFX built locally from this source; on NT 3.1, 3.50
and 3.51 the first removal run cleared the selection, asked for a restart
and left the files in place. Required before this amendment's task is
ticked, recorded in `docs/testing/kmdf-nt3-own-route.md` with the guest
configuration, job identifiers, the hashes of the wizard, the kit's
helper and the pair, the selected route and the host's `State`, and what
survived each step: on NT 3.1 (the kit on NTFS with the system on FAT,
and the system and the kit both on FAT, installed, uninstalled and
installed again), 3.50 and 3.51, install through the
wizard, a KMDF 1.9 and a KMDF 1.11 client bound, `HOSTCTL kmdf route` to
Microsoft's pair and back where that pair is present, removal through
Uninstall, the restart and the second run that removes the files; an
install, an upgrade over an installed kit and a removal each interrupted
(the guest reset) at the helper's run and completed by the next run; an
interrupted upgrade resumed by Uninstall directly and by Setup again;
Uninstall answered by exit code 6 and run again after the restart, with
the kit still in place between and `WDMHOST` set to start at boot, the
second run succeeding; direct Uninstall of a wizard installation with
`WDMHOST` not registered; an upgrade from the previous release over a
reset after the refresh, then direct Uninstall; removal after the route was promoted to
the same value and after a switch away and back; an upgrade over a pair laid by hand; a refused capture (a removed build
registration) followed by the HOSTCTL repair; on NT 3.51 with two
processors, a client bound and a probe that queues DPCs on both
processors and sees the flush drain them; and NT 4.0's
Explorer Setup path as a regression reading. The failure paths no guest
brings about on demand (an unverified NT 3.1 APC layout, a failed
decision write, a staging replacement, a failed per-processor check) are
host tests and altered copies, said so in that record. NT 3.1 and 3.50
with more than one processor are not read on a guest, for the reason
"Processors" gives, and that record says so. The user guide states what the kit does, not
what was read.

**Cold Plug and Play on the 98 family.** In single Windows 98 Second Edition and Me readings on the MT7612U QEMU model, the first native Net DriverEntry returned 0xc00000a3 before IFSMgr could open the own loader. After IFSMgr became ready, one CM_Setup_DevNode(CM_SETUP_DEVNODE_READY) on the exact adopted node following record 0113 section 3.2 step 4 returned success on each system. The node stayed at problem 2 and no fresh DriverEntry ran. The retry was removed.

**Setup on 98 SE and Me.** Record [0146](0146-setup-own-kmdf-98-cold-payload.md) amends section 11, steps 7 and 9: Setup installs the kit's 98-family pair, its provider detector, the metadata and the selection on 98 SE and Me, and the kit's one `WKW120.VXD` carries that build in its cold table. Hand staging stays a test-builder procedure.

**Amendment to section 11, step 7: verified cold mapping on the 98 family.**
Agreed by independent design review as a gated design. Enablement requires
both gates below to close: provider acquisition at the early native entry
and final rundown after partial registration or native reference.

- **When the cold route runs.** At `Device_Init`, WKW120 captures the route
  and `ActiveBuild` and selects the matching compiled-in metadata. Its init
  order is 0x16210000, ahead of CONFIGMG at 0x16400000 (record 0039,
  sections 2 and 3.5, and `src/kernel/wkw120vxd.asm:53`). Record 0050,
  section 4.1, identifies NTKERN's `_PELDR_LoadModule2` path through DOS
  on SE and Me at `SYSSTATE_PREDEVICEINIT` (0x10000000). The hooks of
  record 0083 section 3.3 correlate a successful fresh load from the
  recognized NTKERN call site with its entry lookup by module, VMM thread
  and VM. The Windows 98 DDK `VXDLDR.H` supplies the handle and usage
  queries. The hook requires no existing named handle before the load and
  one usage afterwards. An uncertain or displaced observation supplies no
  proof. WKN6R, after the Net key and companion have been validated, calls
  the vendor entry through the optional WKW120 bridge. The bridge matches
  the observed entry and the native driver object's `DriverInit` (the
  NTKERN thunk on Me), consumes the observation, and opens a scope for the
  synchronous call. The scope closes when the vendor returns. WKW120
  passes the scope explicitly from VersionBind to the provider acquisition
  and DOS reader. Both require the same thread and VM, the observed early
  state and IFSMgr unready. Before the first INT 21h, the reader checks the
  V86 translation area or verifies the area it set up. DOSMGR descriptor
  presence is traced for diagnosis. It grants no admission. The XP DDK's
  Windows Me `inc/win_me/vmm.h` and `v86mmgr.inc` give the init-state
  constants, `Exec_VxD_Int` and the V86 translation services.
  Pair DOS I/O, driver-object
  allocation and image entry calls are excluded from `Device_Init` and
  `Init_Complete` workers. With IFSMgr ready and no cold pair attempt yet,
  the first own bind keeps the existing PELDR path. Later binds reuse a
  resident pair. The legacy route keeps its loader. The original native start
  must finish synchronously.

- **What the binder takes.** Record 0050, section 4.1, describes starting
  from the original file for each private bind. The file read is in the
  caller. In `src/w120/wkw120stub.c:1454`, `DriverEntry` calls
  `readImage` to get `file` and `fileSize`, then passes them to
  `WkPbImageSize` at line 1462. It passes the same inputs to `bindAvs`
  at line 1491, which rebuilds the private KS bind with `WkPbBind` at
  line 1281. `WkPbImageSize` and `WkPbBind` in
  `src/kernel/pebind.c:105` and `:346` take bytes and a byte count.
  The core copies sections to the supplied destination, relocates and
  binds through the supplied resolvers (`src/kernel/pebind.c:305-343`).
  Add a cold KMDF wrapper with input `{buffer, length, metadata}`. It gets
  the destination and module-qualified resolver context from the pair
  transaction. Its only source of image bytes is the verified buffer.
  The wrapper and its resolver callbacks make zero path opens and load
  zero detectors. The expected length, SHA-256, entry RVA and image extent
  for each image are compiled into WKW120 in a read-only table keyed by
  build. `ActiveBuild` selects an existing table entry and cannot supply
  or modify its fields. An unknown build is refused on the cold route.
  A valid own build with registry metadata can still use the
  IFSMgr-ready route. On that route, `wkLoadOwnKmdf` frees the hash buffer and passes the
  path to PELDR while the deny-write handle stays open
  (`src/kernel/wkw120vxd_plat.c:3846-3888`). The Windows Me
  `inc/win_me/vxdldr.h` in the XP DDK declares filename inputs for
  `_PELDR_LoadModule`, `_PELDR_LoadModuleEx` and `_PELDR_LoadModule2`.

- **Reading and preparing the pair.** Adapt `wkAvsReadDosImage` in
  `src/kernel/wkw120vxd_plat.c:3584-3649`, which currently builds a path for
  a leaf under the Windows drivers directory. Before any transfer setup or
  DOS open, validate the captured build directory as a local drive-rooted
  path with a single drive-letter colon, backslash separators and ordinary
  ASCII 8.3 components (one to eight stem characters and, if present, a
  one- to three-character extension). Reject device names case-insensitively,
  including with extensions (such as `CON`, `NUL`, `AUX`, `PRN`,
  `COM1` through `COM9` and `LPT1` through `LPT9`), device namespaces,
  UNC, drive-relative paths, dot or dot-dot components, empty components,
  wildcards, whitespace, extra colons and all non-8.3 forms. Validate the
  build identifier as one component. Construct the two paths by appending
  only the fixed leaves `WDFLDR.SYS` and `WDF01000.SYS` to that directory.
  Keep the bounded read loop, read-only deny-write open and V86 transfer
  setup and restore. Require the full byte count, successful close and
  matching SHA-256 on both images before either map. Keep the verified file
  buffers privately owned, nonpaged and immutable until consumed.

  Cap the peak nonpaged cost attributable to starting a cold pair at
  2 MiB. Before allocating either input, check the combined two file
  buffers, two mapped extents, page rounding, alignment slack and bounded
  transfer and transaction scratch, including the provider detector, with
  overflow-checked arithmetic.
  Account for any further staging allocations within that cap. The
  16 MiB per-file ceiling of the current DOS reader does not provide a
  pair budget. The cap bounds demand. Each allocation can still fail.
  Give each image a separate, zeroed, nonpaged destination whose actual
  base satisfies the validated PE section alignment and the 64 KiB
  image-base alignment. Keep the owning allocation for cleanup. Check
  bounded PE32 x86 headers and section table, alignment, non-overlapping
  raw and virtual spans, directory extents, relocation blocks and fixup
  targets, import descriptors, thunk tables, IAT slots and terminated
  module and import names. Require the selected image extent and an
  executable entry in its mapped section at the selected RVA. Reuse
  checked copies and RVA walks from the binder and add the missing range
  checks before using them. Reject nonzero displacement without usable
  relocations.

- **Binding and module identity.** Map WDFLDR first, retain its private
  base and extent, validate its export table and stage its required
  exports. Map WDF01000 from its already verified buffer with the same
  wrapper. For each image apply relocations to the private destination
  using actual base minus preferred base before writing any resolved IAT
  slot, as the binder core orders these steps
  (`src/kernel/pebind.c:332-341`). Complete both maps before either image
  entry. Resolve WDF01000's `wdfldr.sys` imports, including registration and
  diagnostics, from that private WDFLDR extent. Use system and supplement
  providers by module and name (records 0039 and 0109). Route
  `ntoskrnl.exe!IofCallDriver` to the supplement's KMDF USB wrapper only in
  the private WDF01000 IAT, preserving the scope of `wkKmdfOpenCallWindow`
  and `wkKmdfMap` (`src/kernel/wkw120vxd.c:940-973`). WDFLDR uses its
  normal providers. Use no temporary PELDR override table for the cold
  pair. Record private bases and extents for module-information queries
  and private tokens for both mappings. Apply PELDR module services only
  to native handles.

  **Open gate - provider acquisition at the early native entry.** The
  build inventories the PE imports of both images by module and name.
  Private framework imports from WDFLDR are resolved inside the pair. A
  data-only `WKDPROV.SYS` detector carries the remaining imports under
  the native kernel and HAL names, including the supplement's already
  registered names. Other provider modules and ordinal imports fail the
  build. Before either pair file is read, the native scope admits a
  bounded read of the exact generated detector for the selected build.
  WKW120 checks the detector's length and SHA-256 from the DOS read.
  While holding that read-only deny-write DOS handle, WKW120 calls
  `_PELDR_LoadModuleEx` with the same absolute filename and KEEP_INIT.
  PELDR resolves the filename again through its own loader. It receives
  neither the verified byte buffer nor the DOS handle. The DOS sharing
  mode requests write exclusion. Whether that also excludes replacing
  the directory entry on the early loader path is unqualified. The
  digest alone therefore establishes the bytes WKW120 read. The
  detector step remains a qualification gate for this build-only route.
  WKW120 requires all bound slots and holds the detector reference, whose providers are the boot-resident NTKERN,
  HAL and supplement. The cold resolver reads the completed table and
  never calls the loader. Any unavailable slot closes the gate and
  releases the reference. If PELDR returns a failure with a nonzero
  handle, or an owned reference cannot be released, keep the handle
  without publishing any provider address and refuse another acquisition. Close the gate with SE and
  Me cold traces correlating WKW120's 0x16210000 initialization and the
  subsequent synchronous native entry. Inventory every required
  module/name or ordinal for both images. Trace where and when each
  provider was acquired, show that its address and lease stay valid
  through pair rundown, and show zero detector or module loads during
  lookup. Withhold one required lease at that early entry and show refusal
  before binding, with no image entry or publication and no leaked lease.

- **Entry and registration.** Today `wkKmdfEnsureLoader` starts WDFLDR via
  the passive driver-object bridge (`src/kernel/wkw120vxd.c:1085-1100`).
  WDFLDR's `WkLoadImage` calls `ZwLoadDriver` when no host table is
  installed. The bridge then checks the service in `wkKmdfServiceCall`
  (`src/kernel/wkw120kmdf.c:136-164`) and maps WDF01000 by path in
  `wkKmdfService` (`src/kernel/wkw120vxd.c:1231-1266`).

  After both cold maps succeed, start WDFLDR once through that passive
  bridge with its own driver object and service key. Call the private
  instance's `WdfLdrQueryInterface` with `GUID_WK_WDFLDR_HOST` before
  forwarding the first client bind. The existing ABI
  (`src/include/wkwdfldr.h:73-101`) supplies a required
  `LoadImage(ServicePath, Handle)` and optional
  `UnloadImage(ServicePath, Handle)`. Its output handle is an opaque host
  token. There is no image pointer, file handle or callback context
  argument. `WdfLdrQueryInterface` checks the size, required callback,
  passive level and loader readiness, copies the callbacks, accepts an
  identical table and refuses a replacement while the host owns images
  (`src/kmdf/ldr/wdfldr.c:1455-1476`). `WdfVersionBind` selects the
  service via `WkLibraryService` and calls `WkReferenceLibrary`. The latter
  reserves the library record, and `WkLoadImage` calls the host outside
  the lock with the registry service path and token output slot. The
  installed host callback's return is the load result
  (`src/kmdf/ldr/wdfldr.c:547-561`, `:808-840`, `:970-977`).

  The existing callback signature supports the handoff. Add a cold host
  callback backed by the serialized WKW120 pair transaction, plus the
  token ownership checks and failure containment. Install it with NULL
  `UnloadImage`. It accepts only the exact private `WkWdf01000` service
  registry path, claims the already bound second map for the active
  transaction once, starts it with its own bridge driver object and the
  same service path, and returns that map's private token only after
  successful entry. The callback validates the token against the expected
  image and transaction before returning success, and the owner checks it
  before publishing the pair. The loader stores the opaque token. Update
  the host contract comment when implementing the callback to describe
  the pre-mapped handoff and the failure handling proved by the rundown
  gate. The callback has no filename conversion or load fallback.

  Framework `DriverEntry` calls `WdfRegisterLibrary` through its private
  IAT (`src/kmdf/upstream/src/framework/kmdf/src/dynamic/version/version.cpp:374`).
  `WdfRegisterLibrary` matches the reserved service identity and publishes
  library info only after commission succeeds. `WkReferenceLibrary`
  detects registration that outlives the load or a successful load with
  no library info, and returns failure. `WdfVersionBind` requires a
  successful reference before it can call `LibraryRegisterClient` and
  requires successful client registration before publishing client globals
  (`src/kmdf/ldr/wdfldr.c:825-859`, `:872-925`, `:970-1025`). A
  partial registration may still pin the provider. Only start and
  registration calls belonging to the initializing transaction can use
  the provisional maps, including direct framework calls back to the
  started loader. They must not wait on their own transaction. The
  adopted driver's entry and device start must still finish for
  ConfigMgr problem 0.

- **Ownership and rundown.** WKW120 serializes first-start publication
  and owns one pair for the boot. Concurrent passive callers already
  waiting on a transaction share its result. Hold references for admitted
  calls, bound clients and callbacks. Each devnode removal unbinds and
  drains that client's work before dropping its references. A successful
  pair's maps, driver objects and provider leases stay resident through
  shutdown after the last client leaves. At `System_Exit`, `WkW120KmdfExit`
  records the KMDF residency diagnostics before the log handler runs
  (record 0093). The loader treats NULL
  `UnloadImage` as no hosted unload (`WkCanUnload`,
  `src/kmdf/ldr/wdfldr.c:571-573`). Free file buffers after the maps consume
  them or when staging aborts. Rollback closes admission, drains calls and
  registration work, clears callable targets and module records and
  removes failed registration and references before reclaiming storage.
  Stop the entered framework before stopping the loader. Free the driver
  objects and images in reverse start order, then release provider leases.
  Framework entry cleans its control device on refused registration.
  The bridge's `wkKmdfStop` checks for outstanding driver-object
  references (`src/kernel/wkw120kmdf.c:60`).

  **Open gate - final rundown after a partial registration or native
  reference.** `WkReferenceLibrary` can pin an unfinished registration
  (`src/kmdf/ldr/wdfldr.c:825-840`). Neither the NULL unload callback nor the
  current bridge establishes that every reference is gone. Close the gate
  with fault readings on SE and Me after partial registration and with a
  held native reference. Trace admission closure, last callback and object
  reference, registration state, driver objects, mappings and leases
  through final client removal and orderly shutdown. Demonstrate either a
  private registration abort and native-object drain before reverse-order
  reclamation, or safe retention of the refused pair behind a closed
  admission gate until shutdown, with no further client use and no
  premature release. Reachable code and its dependencies must stay mapped.

- **Refusal.** Return the original failure through the adopted devnode's
  synchronous entry. An unestablished early reader context or failed DOS
  transfer, open, seek, read or close returns
  `STATUS_DRIVER_UNABLE_TO_LOAD`, with the failed operation and carry/AX
  when available. Length or digest mismatch returns
  `STATUS_INVALID_IMAGE_HASH` (`WK_KMDF_BAD_HASH`). An invalid path returns
  `STATUS_OBJECT_PATH_SYNTAX_BAD`. Malformed PE data returns
  `STATUS_INVALID_IMAGE_FORMAT`. A pair over budget, unavailable allocation
  or unusable allocation alignment returns `STATUS_INSUFFICIENT_RESOURCES`.
  A provider temporarily unavailable at early entry returns
  `STATUS_DEVICE_NOT_READY`. A required unresolved import or export
  returns `STATUS_ENTRYPOINT_NOT_FOUND` with the module and name or
  ordinal. An unsupported service returns `STATUS_NOT_SUPPORTED`.
  Preserve a failure returned by either image entry, host installation,
  registration or commission. Successful entry without completed
  registration returns `STATUS_DRIVER_INTERNAL_ERROR` as in
  `WkReferenceLibrary`. Complete or contain rollback before answering.

  The boot-cache policy caches only failures known permanent for the fixed
  boot build and route, such as an invalid selected path or build record,
  length or digest mismatch, invalid PE image, declared pair over budget,
  a confirmed missing pair import or export, or an incompatible service
  in the fixed pair configuration. Classify by cause. A rejection
  specific to a client must not poison the pair. Share a transient
  allocation, DOS or provider-readiness failure with the transaction's
  existing waiters without caching it for later devnodes. A later
  independent, eligible cold entry may start a
  transaction only after complete rollback. If references force retention,
  keep admission closed under the rundown policy. A failed attempt never
  retries the same native entry, uses a ConfigMgr restart, switches
  builds, or falls through to IFSMgr or PELDR. A client-specific rejection
  after healthy pair registration unwinds only that client.

- **Readings owed.** Add failing-before host regressions for the
  IFSMgr-unready native entry. Include DOSMGR alone unready with no
  established just-used route, and verify refusal without DOS I/O.
  Exercise the proven native transfer context, V86 setup and restore
  failures, DOS open/seek/read/close carry and AX, and incomplete reads.
  Assert zero pair DOS calls at `Device_Init`. Reject device names
  (including extension variants), namespaces, UNC, traversal and non-8.3
  paths before opening either file. Exercise wrong lengths, same-size
  wrong digests and attempted metadata overrides. Replace each backing
  file after verification and show that both maps still use the verified
  bytes, with zero binder or callback opens or name-based loads.

  Exercise aggregate cap and overflow rejection before input allocation,
  misaligned bases, invalid section and directory ranges, and second-map
  allocation failure after the first map succeeds. On second-map failure
  require release of both inputs, the first map and provider leases, with
  no callable targets, image entry or token publication. Force a nonzero
  relocation delta and a relocation fixup targeting an IAT slot, and
  verify the final slot contains the resolver's address. Check the
  WDF01000 IAT targets for private WDFLDR exports and the
  `IofCallDriver` override, and the absence of that override in WDFLDR
  or a global PELDR table. Inject a missing early provider lease and an
  unresolved import after partial mapping. Assert lookup cannot start a
  detector.

  Check the order of both entries, host-table installation, callback
  token and completed registration. Inject host installation failure,
  a non-private service, a wrong or stale token, an attempted
  name-to-filename fallback, failure of either entry, failed commission
  and missing or incomplete registration. Check rollback, reference
  retention, a permanent refusal reused on the next devnode and a
  transient refusal followed by a later eligible devnode after full
  rollback. Prove there is no retry of the original entry after readiness
  changes. Exercise concurrent starts, one removal while the other
  devnode keeps working, and final rundown and shutdown. Use the
  IFSMgr-ready and legacy paths as controls.

  Repeat cold boots on SE and Me on the MT7612U QEMU model with the
  official unmodified NETR28U.SYS. Record image and proof hashes, VMM init
  state, IFSMgr and DOSMGR state and how they were determined, the
  evidence of the DOS route NTKERN just used, V86 setup and DOS carry/AX,
  each map and image entry result, registration and client bind, native
  `DriverEntry`, ConfigMgr problem and miniport initialization. Require
  first-start problem 0 and successful initialization in the success
  fixtures, and the original failure status with no second entry in the
  refusal fixtures. Wi-Fi qualification still requires the model
  readings of record 0122, section 6.2.

- **First Edition.** Keep the cold KMDF pair path gated to positively
  identified SE and Me. Use record 0109's native build detection to keep
  FE and an undetermined 4.10 build on their existing paths. This gate is
  separate from record 0050's existing early reader for an adopted
  target image. Read FE separately with the routed First Edition stub
  and a native NDIS 5.0-compatible client. Trace that it stays off the
  cold pair path and reaches problem 0 with completed I/O on its
  supported existing route. Keep a pre-IFSMgr refusal visible if the
  existing pair cannot start at that point. **Open question - cold FE
  KMDF support.** Qualify the existing path for FE cold KMDF clients, or
  propose a separate extension with FE qualification and agreement.

**The owner of the pair on Windows 2000 to Vista.** On those systems the fallback route resolves `wdfldr.sys` through the system's `\Driver\WdfLdr` and may call `ZwLoadDriver` (branch `wt/kmdf11-2k`); the own route uses neither. The adopted-driver stub is installed per adopted service, and its images differ (a client that imports `usbd.sys` and one that does not get different stub images, records 0087 and 0088), so no one stub image can own the pair. The owner is a kit driver of its own, `WKWDFH.SYS` (a draft name), which every stub variant reaches at run time, not by a static import, so that a stub loads without it. Obligation of step 5, with its reading: the Microsoft route stays reachable when `WKWDFH.SYS` is missing, corrupt or fails to load, and the choice between the owner driver and that fallback is made once per start of Windows, never per stub, so that one system never runs adopted clients on both pairs at once (question 787): the first stub of the boot that reaches the point of binding fixes the boot's fallback decision before any bind of that boot succeeds, in the boot's volatile subkey (below) by the same create-new election as the route copy (the stub whose create of the decision's subkey returns a new key decides, and writes "own pair" when it reached the owner driver's table, "Microsoft's pair" when it could not, then creates the decision's `Ready` subkey; every later stub, of either variant, waits a bounded time for that `Ready` and follows the decision); after the decision is fixed as the own pair, a stub that then fails to reach the owner driver refuses its bind with a logged status and does not bind Microsoft's pair; after it is fixed as Microsoft's pair, every later stub binds Microsoft's pair even when the owner driver has become reachable; when the decision is Microsoft's pair and that pair cannot serve the client (Microsoft's framework not installed, or its version below the client's), and when a stub can neither create nor read a valid decision, the stub refuses its bind with a logged status; the decision, like the route, holds until the next start of Windows, and `HOSTCTL kmdf status` prints it. Read with `WKWDFH.SYS` removed and with it failing its initialisation, the Microsoft route binding in both, with two stub variants (one importing `usbd.sys`, one not) in each case, both on the same pair; with the owner driver reached by the first variant and then made unreachable (a test switch of the owner driver's control device) before the second variant binds, the second refused and logged and the first unaffected; with the owner driver missing and Microsoft's framework not installed, both refused and logged; apart from the reading of a failed private-pair bind. It is a service of the kit's own (`WkWdfH`, a draft name), its image `WKWDFH.SYS` in the kit's folder: a stub that needs it calls `ZwLoadDriver` on that service (the I/O manager loads one copy and answers a later call `STATUS_IMAGE_ALREADY_LOADED`, which the stub takes as success), then opens the control device the driver creates and takes its table of routines by an internal device control, so every stub finds the one resident instance; the driver has no `DriverUnload`, so the system never unloads it and it stays resident after the service whose stub loaded it has unloaded, and it gets a driver object of the I/O manager's like any service. A failure of any of these steps sends the stub to the Microsoft route only as the boot's fallback decision allows (the obligation above). These behaviours are read in step 5 before any DDI reading. `WKWDFH.SYS` takes the route in force for the boot as every loader does: the value read is the selection fixed at the start of Windows (step 9 of section 11, obligation (b)), so that a switch made before the first reader still waits for the next start; on the NT systems the boot publisher creates a volatile subkey of the kit's key (`REG_OPTION_VOLATILE`, so gone at the next start; supported from NT 3.1). It promotes any pending route and copies the selection into that subkey (the route and, when that route is the own one, the active build, checked to exist before anything is written, a Microsoft route needing none) and only then creates the subkey's `Ready` subkey, while every other reader in that boot, a stub of either variant, the owner driver or the NT host, finding the subkey already there, waits a bounded time for `Ready` and reads the copy; any reader that cannot create or open the subkey, write or read a valid route (and, on the own route, a valid active build), or create or find `Ready` refuses its bind with a logged status, so that no reader in that boot binds on a route the others do not see; on the 9x systems, whose registry has no volatile keys, the one loader of the boot (the VxD) reads the route once at its start and, when it is the own route, the active build (checked to exist), and keeps them in its memory, `HOSTCTL kmdf status` asking the VxD for them; so that a route changed after the first reader takes effect only at the next start of Windows; the readings start a stub of the other variant late, after a `HOSTCTL kmdf route` change, and show it on the boot's route; so a resident pair keeps the route it started with until Windows starts again, and on the NT systems it writes that value, with the active build it mapped, into a value under that volatile subkey, which `HOSTCTL kmdf status` prints as the running route (on the 9x systems `status` asks the VxD for its copy). One private loader instance per system, held by that owner driver, owns the own pair, and keeps the obligations `src/include/wkwdfldr.h` lists for a route that maps the pair (one loader instance per mapped copy, its `DriverEntry` called once with a driver object and registry path the route owns; the host table given after that `DriverEntry` and before any bind; every image `LoadImage` maps bound back to the same instance, with `DriverEntry` completing registration before the load returns, on either the loading thread or a worker; a failed `LoadImage` leaving nothing mapped; `UnloadImage` only after the loader has decommissioned the library): (1) the owner driver, with the stub's PE loader code linked into it, maps `WDFLDR.SYS` once, and `WDF01000.SYS` once at that loader's request, and binds the framework's imports of `wdfldr.sys` (`WdfRegisterLibrary`, `WdfLdrDiagnosticsValueByNameAsULONG`) to that same mapped `WDFLDR.SYS`, never to an image the system loaded; (2) each of the two images gets a real driver object of the I/O manager, since the framework's `DriverEntry` calls `IoCreateDevice` with the one it is given: the owner driver calls `IoCreateDriver` (exported by the kernel from Windows 2000, read in the catalogs of `scripts/imports/systems/w2k-rtm` and later; undocumented, so its behaviour is read in the step 5 readings on each system before any DDI reading) with the names `\Driver\WkWdfLdr` and `\Driver\WkWdf01000` and an initialisation routine of its own, which calls the mapped image's `DriverEntry` with that driver object and the kit's service path (`IoCreateDriver` passes no registry path); when that `DriverEntry` fails, `IoCreateDriver` makes the object temporary and releases it, and the owner driver unmaps that image (item 4); the objects are never deleted after success, the pair staying until Windows ends; the owner driver's installation (by Setup, step 9) and its initialisation (its `DriverEntry` doing nothing but creating its control device; all work at the first bind) and this creation path belong to the lane of step 5; (3) a mutex of the owner driver, shared by every stub variant through its exports and taken at `PASSIVE_LEVEL`, serialises the mapping of `WDFLDR.SYS` and its `DriverEntry`, and the loader's event for the service lets concurrent first binds wait outside the mutex and use the result of one load; (4) rollback is per image: a failure of `WDFLDR.SYS`'s own initialisation unmaps it, its driver object released by `IoCreateDriver`, and leaves the instance not loaded, so that the next bind retries from the start; a failure of the library's `DriverEntry` releases only the library's image and object, `WDFLDR.SYS` staying resident and loaded, so that the next bind retries the library alone; and a failed bind of one client leaves every bound client as it was; (5) the owner driver's table gives a NULL `UnloadImage` (not a routine that does nothing: the loader takes any routine as leave to decommission the library and drop its registration), so the pair stays mapped after the last client unbinds, until Windows shuts down, as Microsoft's own framework stays loaded on these systems, so that a client unloaded and loaded again binds to the same library. The readings of section 12, item 8, on XP and on Vista, cover two adopted clients on different stub variants (one importing `usbd.sys`, one not) bound at once while Microsoft's framework serves a driver not adopted, the first one's service unloaded while the second stays bound and keeps working, the first loaded again, and a bind made to fail part way.

Because the own route needs no Microsoft file, the 1.11 problem of records 0086, section 5.2, and 0099 (the coinstaller holds only MSDelta patches against Vista and Windows 7 bases) does not arise on it.

**Choosing the route at install time** (question 787, decided (a): one route per system). Setup's KMDF component (record 0100) offers "RDC framework (KMDF 1.9 and 1.11)" first, selected by default, and "Microsoft's framework files" as the fallback (the bundled 1.9 coinstaller with its licence page, or the user's 1.11 pair), which the user may still select (wording drafts for the maintainers). The choice is written as one value under the kit's key, read by each route's loader at its start; `HOSTCTL kmdf route own|microsoft` changes it afterwards, and `HOSTCTL kmdf status` prints it. The own route is Setup's default on every system from the merge (question 788, decided (b) by the maintainers, against the recommendation to keep the fallback the default until a system's readings pass). The default does not make a DDI exact: the exactness rule still counts a row only after its reading on that system (section 12), and until those readings pass the fallback is one selection or one `HOSTCTL kmdf route microsoft` away. A silent install with no route given took the own route until section 16, which leaves the component unticked on a new installation; record 0100's switches for the fallback (`/KMDF=1.9 /ACCEPTMSLICENSE`, `/KMDF=1.11 /KMDFDIR=`) select the Microsoft route.

**Switching and recovery.** The loaders take the route from the boot's capture (section 9, the owner of the pair) and keep the library loaded until Windows ends (section 7, item 1; the owner driver's `UnloadImage` is NULL, section 9), so a switch takes effect at the next start of Windows on every system. `HOSTCTL kmdf route` writes the value only after checking that the destination pair is installed: the own pair's two images with the SHA-256 Setup recorded for them, or for Microsoft's route the files record 0100 installs (the 1.9 coinstaller's or the user's 1.11 pair). A default install has no Microsoft pair, so a switch to it is refused with a message naming Setup's KMDF component, which installs it. A refused or failed switch leaves the value and the working route as they were. `HOSTCTL kmdf status` prints the configured route and active build and the route captured for the running boot with, on the own route, its captured build, on every system. An upgrade installs the new pair into a new folder of the kit's (named by the pair's build) and the pair's metadata (file sizes, SHA-256, and for the 9x VxD the entry point offsets and image sizes) into a registry subkey named by the same build, then writes one registry value naming the active build, the last write of the upgrade; the hosts, `WKWDFH.SYS` and the 9x VxD find the images and the metadata only through that value as captured for the boot (on NT the copy in the volatile subkey published at startup; on 9x the VxD's copy taken at its start), never through a separately written `ImagePath`. `WKWDFH.SYS` is part of each build: the first install copies it directly; an upgrade, the file being resident, replaces it by the system's pending rename at the next start, armed before the last write, and each build's owner driver must work with its own build and with the build after it (the active build is captured for the boot with the route, by the boot publisher on NT and by the VxD at its start on 9x: a running boot retains the captured build across the last write. The next boot captures the published build, and the owner compatibility checks cover every owner image that can load after an interrupted upgrade), and the new driver with the build before it, so that an interruption on either side of the last write, or between arming the rename and the last write, leaves a working pair; step 9's interrupted-upgrade readings cover it. An upgrade interrupted before that write leaves the old pair, its metadata and the route value working; Setup removes the old folder and metadata during maintenance under the CONTRACT-ADDENDUM retirement rule. The upgrade keeps the route value; every loader input (the image folder, the image an NT host or `ZwLoadDriver` path loads, the 9x VxD's offsets, sizes and hashes) is read through that one value, no `ImagePath` or other key naming a build; step 9's readings include an upgrade interrupted during staging (after the first image of the new pair is written, and after the new metadata is written) and one interrupted around the selection change (just before and just after the last write), each followed by a start of Windows with a client bound; step 9 of section 11 carries the Setup, packaging and upgrade work.

`WKWDFB.SYS` writes `BootEntry` (`REG_DWORD`, 1) to its non-volatile
service key, using the registry path supplied to `DriverEntry`, before
publishing the boot capture. Start with a fresh service key or clear the
marker before a boot reading to identify entry on that boot. On publication
failure, the publisher records `BootFailStep` (`REG_SZ`) and `BootFailStatus`
(`REG_DWORD`, the original NTSTATUS) in the same key, including failures
before the volatile `Boot` key exists. Successful publication deletes both
failure values. The values reach disk only when the SYSTEM hive is next
flushed; a boot that stops before Session Manager initialises the registry
leaves none. These best-effort diagnostics leave the publisher's return
status and volatile `Boot\LastStep` and `Boot\LastStatus` values unchanged.

### Owner lookup of native exports

**Status:** proposed, pending independent agreement.

The Vista SP2 x86 `hal.dll` version 6.0.6002.18005 (SHA-256
`b6d9de353b13e61eaccdc41eb73043919b7f3cb232756233f0d732071023afe8`)
forwards `ExAcquireFastMutex` and `ExReleaseFastMutex` to
`ntoskrnl.ExiAcquireFastMutex` and `ntoskrnl.ExiReleaseFastMutex`. Both
targets are direct exports of `ntoskrnl.exe` version 6.0.6002.18005
(SHA-256 `45c9cb0604b9da7ba15e8824ff4b446064ab40ffa8412679a49ec16eaf36f7fc`).
The private `WDF01000.SYS` imports the HAL names. The direct-only lookup
stops the reproduced bind at `ExReleaseFastMutex` before framework entry.

The owner follows named forwarders only within its already identified
kernel and HAL mappings. The mapped PE export reader bounds each forwarder
string to its export directory. The module token matches `ntoskrnl` or
`hal` with ASCII case folding, and the symbol matches exactly. The lookup
refuses malformed strings, ordinal targets, unknown modules and chains
longer than eight forwarder hops, including loops. Private `WDFLDR.SYS`
exports, the supplement image and other users of the existing reader
retain direct-only lookup. The owner's fallback order, binder and
status handling stay as before.

The mapped-export host fixture reads direct and forwarded native exports,
unknown modules, ordinal targets, malformed strings and loops, and checks
that private lookup still refuses forwarders. An offline replay run outside
the tree bound the private pair against the extracted Vista SP2 x86 export
tables. A Vista guest reading is owed.
**Reporting Windows' built-in KMDF.** When the kit's route key is absent on
Vista or later and the Microsoft library mapping and service are present,
check the 32-bit DESKTOP Setup record for `KmdfVersion` and both registry
views of the HOSTCTL ownership ledger for a binary `Version1` or `Service`
record. Setup writes `1.9` or `1.11` on NT 4.0 and can leave a `cleanup`
record during removal. Only absence of these records permits
`Configured route: Microsoft KMDF built into Windows` (wording approved by the maintainers).
An explicit route keeps its existing wording. A Setup or HOSTCTL record
or a failure reading the evidence keeps the confirmed Microsoft route.
The built-in result is a display value only. It still yields exit code 1
with `Active build: none` because the kit has published no running boot
snapshot. Host tests cover both reporting paths, registry views, optional
record read failures, the major-5 boundary and missing registration.

### amd64 Setup on NT 5.2

The amd64 kit payload uses `KMDF/amd64/`. Its `WKOWN002` manifest uses
machine `0x8664` and has size and SHA-256 entries for the pair, demand-start
owner, boot-start publisher and both adopted stubs, in that order. The
x86 manifest keeps its four entries. The package defaults to build sequence 1
and verifies the embedded owner bounds 1 through 2. The owner service
opens the fixed installed path `<kit>\KMDF\amd64\WKWDFH.SYS`. Upgrades
stage its replacement in the build folder for the pending rename. New
boot publisher registrations on either architecture use the REG_SZ
`System32\Drivers\WKWDFB.SYS`. Ownership checks also accept the
REG_SZ `\SystemRoot\System32\Drivers\WKWDFB.SYS` on WkWdfBoot. The
publisher's file name is a short (8.3) name, as every boot-start image
must be: the Windows 2000 to Server 2003 loader (`ntldr`) reads only
short names on a FAT volume, so a boot-start image with a longer name is
never loaded there and its service stays stopped without an event. The
publisher was first named `WKWDFBOOT.SYS`; the Windows 2000 readings on a
FAT32 system volume found it never entered, while XP and Server 2003 on
NTFS loaded it (the cause as taken from those readings, the renamed
publisher's Windows 2000 reading on FAT32 to confirm it). No release
carried the earlier name, so Setup does not recognise it.
NT 5.2 amd64 accepts the own installer
route. Vista amd64 route D is deferred to the next release.

Setup keeps the amd64 journal under `Software\WINWDM\KmdfOwnSetup64` and
uses `amd64-<sequence>` for the installed pair, manifest, stubs and build
registry key. Setup extracts both adopted stubs by full path into the held
private folder without changing the current folder. It verifies both adopted
stub variants, checks the system's existing kit stub copies and refreshes
those copies before publishing `ActiveBuild`. Each existing adoption retains
its variant and service path.
An in-use copy that blocks refresh prevents publication. An upgrade retains
the captured build until the same conditions as x86 permit retirement.
Removal checks the two own carrier names under `System32\Drivers` and
defers verified carriers in use until restart.

The 32-bit helper `WKWDFX.EXE` turns WOW64 file system redirection off for
the own install, maintenance and removal commands, so that `System32` names
the native folder. With redirection off the system folder holds the 64-bit
DLLs, so the helper loads and resolves every DLL function those commands
take at run time (the security functions of `advapi32.dll`, taken from the
copy its registry imports already loaded, and the service control
functions) before it turns redirection off; inside, only file, registry and
already-resolved calls run. Loading `advapi32.dll` by its system path with
redirection off stopped XP x64 and Server 2003 x64 Setup at a "Machine Type
Mismatch" dialog.
XP x64 and Server 2003 x64 also refused the helper's handle-based rename
(`FILE_RENAME_INFORMATION`) with `STATUS_INVALID_PARAMETER` when its buffer
was the name's offset plus the name's length (12 plus the name). The helper
passes the structure's size plus the name's length (16 plus the name), as
Microsoft's own callers do, the bytes past the name zero. A probe on both
systems, run as the helper runs, found that form the only one they accept: the
12-byte form and the 64-bit layout (24 plus the name, or rounded to 8) were
refused, and Windows 11's WOW64 accepts both 32-bit forms and refuses the
64-bit layout. The rename still goes through the handle Setup verified.

A directory Setup makes for the own route (the `KMDF` folder, the owner's
folder and each build's folder) is created under a staging name, claimed
with its identity, then renamed. On a FAT volume the file index follows the
directory entry, so the rename changes the identity: the claim is rewritten
with the identity read through the same handle after the rename, as a
published file's claim is. Removal still deletes a claimed directory only
when its volume and file index match the claim, and names the failing step
(the open and its Win32 error, the identity read and compared, or the
deletion's NTSTATUS) when it keeps one. The NT 4.0 removal on a FAT16 system
volume kept the build folder of a first install, the identity changed by
the rename the likely cause; the next NT 4.0 reading names the step.

## 10. What stays

Every default but one, Setup's KMDF route, which becomes the own route (question 788); the fallback route's code, records and Setup page, the fallback selectable there; WDM levels and the 6.00 option; the system's own export first; no system file placed or replaced; Microsoft's KMDF keys and files on 2000 to Vista untouched. The own route ships no binary built by Microsoft (the fallback route's bundled 1.9 coinstaller stays under record 0100, outside this route); Microsoft's source is tracked and its built form shipped under its MIT notice (section 6).

## 11. The plan: phases, families and lanes

Steps, each a branch from `v1.3` (or from the previous step), every merge reviewed as the repository's rules have it:

1. **Import and first image** (lane `kmdfsrc`, effort about 3 to 5 weeks, risk medium): the unchanged import; the compatibility header, the missing private headers, the two language edits; `src/installer/build_kmdf.py` driving WDK 7.1's compiler (a single-tool build, like `build_x64.py`); `WDF01000.SYS` linking with no unresolved name, against an x86 import library for `wdfldr.sys` that `build_kmdf.py` makes from a pinned export definition (`WdfRegisterLibrary@12`, `WdfLdrDiagnosticsValueByNameAsULONG@8`, stdcall, as `fxldr.h` declares them), a host check holding that definition to the exports and calling convention of `WDFLDR.SYS` (step 2), so that the framework's link does not wait on the loader's build; its import list; the CPU-instruction check of section 4 on the linked x86 image (question 782), run by that script; host tests of the bind checks (minor, table sizes, copy length, the `CLIENT_INFO`) compiled from the library's own sources on the host.
2. **The loader** (lane `kmdfldr`, in parallel with step 1, about 1 to 2 weeks, risk low): `WDFLDR.SYS` adapted from ReactOS's files, MSVC 6.0, with its host tests (registry read, the library list, a client bound and unbound against a host-test library double) and its import list.
3. **The import inventory per system** (part of step 1): the linked image's imports set against every system's catalog, listing only the names not already supplied on a system (section 5), each marked looked up, kept to Microsoft's 1.11 import set, or owed (exact or class); owed names, the last resort, go to the lanes that own each system's supply, so that no system answers a name another does not (record 0086, section 3.1). The inventory also lists the substitutions made inside the image, which no import shows, each with its behaviour per target and the DDI scenarios that read it before the DDI is called exact: `WdmlibIoCreateDeviceSecure`'s fallback (the behaviour of the Windows Driver Kit 7.1's x86 `wdmsec.lib`, the copy Microsoft's own KMDF 1.9 image links, with its device-class state and the differences a missing facility forces; a class `DeviceCharacteristics` value left in force as Microsoft's KMDF 1.9 image leaves it, `FILE_DEVICE_SECURE_OPEN` not set again after the call; a class `Security` value held to its length before the kernel's capture reads it, a safety difference that changes nothing for a well-formed value), `USBD_QueryUsbCapability` and the USB client routines following `usbdex.lib`'s path for a stack without the Windows 8 contract, the DSF query left out, telemetry left out, `AuxKlibGetBugCheckData` answering `STATUS_NOT_SUPPORTED`, and the later kernel routines looked up at run time with their fallbacks. For each owed interlocked routine (section 4) the inventory also records the route that supplies it, the argument for its atomicity and full-barrier ordering on that system, and the host tests the owning lane adds. What the first image ships, its inventory per system and its first reading on Windows XP are recorded in [kmdf-own-framework-step1.md](../testing/kmdf-own-framework-step1.md).
4. **The conformance client and its rig** (lane `kmdfconf`, about 2 to 3 weeks): section 7, item 4; the rig runs one client binary on Microsoft's framework and on the own one and compares the two logs.
5. **First family: Windows XP SP3 x86** (about 2 weeks after steps 1 to 4, risk low to medium): Microsoft's 1.9 runs there natively and the adopted-driver stub exists, so every DDI of the 1.9 table is read against Microsoft's own framework on the same system; then Server 2003 and Vista (the 1.11 reference: Microsoft's 1.11 installs natively there, and the 1.11-only entries are read against it), a real driver running on XP to Vista first; then Windows 2000 SP4 (the maintainers' later direction, section 5).
6. **NT 4.0, then 3.51, 3.50, 3.1** (about 3 to 5 weeks, risk medium: small kernel stacks, the host's supply): under `WDMHOST.SYS`, the route of record 0086 with the own pair; obligation, with its reading: the host's loader takes the framework image whose header says native subsystem 5.00 (WDK 7.1's linker writes no lower), or the build patches the header after the link. The host recognises a KMDF library service today through Microsoft's `Control\Wdf\Kmdf\KmdfLibrary\Versions` key; this step makes it recognise, when the route value names the own route, the kit's `WkWdf01000` through `Control\WkWdf\Kmdf\KmdfLibrary\Versions\1`, whose value `Service` names `WkWdf01000` (section 7, item 1; the key is per major version, so a 1.9 and a 1.11 request both resolve to it, as Microsoft's loader resolves by major), find its image in the folder of the active build (section 9), and give the library's `DriverEntry` the `WkWdf01000` service path; a host test and a reading show the library's `WdfRegisterLibrary` arriving with the registry path of the service the loader requested, and a request for Microsoft's `Wdf01000` never served by the own pair; the vendor KMDF 1.9 AX88179 build as the first real client on these systems. Stack use is measured, not assumed: the conformance client records `IoGetRemainingStackSize` (or the route's equivalent) in every callback and at the deepest framework path of each DDI, on each system; a path that leaves less than a margin set from Microsoft's framework on XP is moved off the caller's stack (the framework's own work items, or `KeExpandKernelStackAndCallout` of the 6.00 supply where it is exact) before the DDI is called exact.
7. **Windows 95, then 98 FE, 98 SE and Me** (about 4 to 8 weeks, risk high: no NT object manager, the 98 family's loader and NTKERN's state at `Device_Init`, record 0084, section 4, and the 9x kernel stacks, measured as in step 6): the 98 and Me bridge (`WKW120.VXD`) accepts today only the `Wdf01000` service path and gives the framework that path at `DriverEntry`, and `WINWDM.386`'s loader on Windows 95 likewise; this step makes both accept the kit's `WkWdf01000` when the route value names the own route, find its image in the folder of the active build (section 9) and give its `DriverEntry` that path, with the same test as step 6 (the registration matching the service requested) and the same subsystem-version obligation for PELDR and `WINWDM.386`'s loader; the own pair removes the need to discover Microsoft's images' layout (record 0084, question 716), since the own images' layout is known at build time. The VxD still needs each image's entry point offset and image size for the exact installed pair, since PELDR keeps no PE headers in memory (record 0084, the 98 SE reading). The build reads them from the linked images and writes them, with each image's file size and SHA-256, into the metadata Setup installs with the pair (the registry subkey of the active build, section 9); Setup writes the images and the metadata as section 9's upgrade has it (the metadata in the registry subkey of the active build), and checks the files' SHA-256 against the metadata at install and upgrade, as `HOSTCTL kmdf route` does at a switch; PELDR gives the VxD no independent extent of a mapped image (it returns the entry address; the route subtracts the recorded offset and checks that the pages of the recorded range are present), so a check after mapping cannot see a larger or different file. The VxD therefore checks the exact file before it asks PELDR to map it: PELDR reads the file itself at that point, so the file system is up, and the VxD opens the file with the file system's ring-0 calls, opened without write or delete sharing and kept open until PELDR has mapped it, so that the bytes checked are the bytes mapped, compares its size and SHA-256 with the active build's metadata, and maps it only when both match, refusing and logging otherwise. The step's guest readings include an image replaced behind Setup's back, once with a different size and once with the same size and different bytes, each refused before mapping.
8. **x64** (XP x64, Server 2003 x64, Vista x64; about 2 to 3 weeks, risk medium): first a porting milestone: the port's structures held to amd64 layouts (the module list of `rdckmdfaux.c` and every size and offset the x86 build asserts), and how the unwind information (`.pdata`) of a privately mapped image is found by the kernel's exception dispatch on each named kernel (the system's loader registers it only for images it loads), settled by a reading before any bind test; then WDK 7.1's amd64 compiler for both images, the framework and an amd64 `WDFLDR.SYS` (an x64 client cannot bind the x86 loader), the loader's amd64 import library for the framework's link, `scripts/check-imports.py` reading PE32+, the x64 stub of record 0088, test signing as that record has it; a bind test of the x64 pair (an amd64 1.9 and 1.11 client bound and unbound on the own pair) before any x64 DDI reading. The amd64 library build is available with `build_kmdf.py --arch amd64`.
9. **Setup, packaging and upgrade** (with the lane that carries record 0100's Setup page): the own pair and its metadata in the kit, the route page with the own route the default (question 788), `HOSTCTL kmdf route` and `status` as section 9 has them, the upgrade of both images together, the uninstall; read with step 5 on XP first, then with each family. Obligations of this step, each with its reading: (a) the package check, before a build is published, holds the build's own `WKWDFH.SYS` to the build's metadata (the range of builds it serves); Setup, at install and upgrade, establishes that the installed `WKWDFH.SYS` and any pending one already armed are compatible with the new build (each build's metadata names the range of builds its owner driver serves), and refuses or re-arms otherwise; the check runs in both directions and over every point at which Setup can be interrupted: every owner driver that can load at the next start of Windows after an interruption at any point of Setup's sequence (the installed one, and any armed by a pending rename) serves every build that can still be selected at that start (the active build, any pending one, and the new build once published), so that, for example, an upgrade from A to C whose owner driver C serves only builds B and C is refused (or sequenced so that pair C is published before owner C can load), since an interruption after arming the rename of owner C and before publishing pair C would otherwise start owner C with pair A; read for an upgrade that skips a build (A to C) and for two upgrades before one start of Windows, each also interrupted after arming the owner driver's rename and before publishing the new pair (Setup stopped at that point by a test switch, then Windows started), the owner driver that loads serving the selected pair, or the bind refused with a logged status when Setup refused the upgrade; (b) the route selection is fixed when Windows starts, not at the first reader: on the NT systems a kit component that starts at boot captures it (on 2000 to Vista a boot-start service of the kit's; on NT 3.1 to 4.0 `WDMHOST.SYS`, which starts at boot), on the 9x systems the VxD at its start, and `HOSTCTL kmdf route` writes only a pending value that this capture promotes at the next start; read with a switch made before any reader of the boot has run, beside the late-stub reading of section 9.

Steps 1, 2 and 4 run in parallel; 5 needs 1, 2 and 4; 6, 7 and 8 can run in parallel after 5 has read the first DDIs; 9 starts with 5.

**Prerequisites.** The records this plan cites for the routes are not yet merged into `v1.3` at the base of this record; each step starts from `v1.3` once its prerequisites are merged there (record numbers as on those branches; main renumbers clashes at the merge): tasks 6.16 to 6.18 (branches `wt/wdm6-9x`, `wt/wdm6-nt`, `wt/ndis6`) and 6.19 and 6.19-R (branch `wt/kmdf11-2k`, its fragment `fragments/kmdf11-2k/docs/roadmap.md`, KMDF 1.11 on 2000 to Vista; no commit of that branch holds 6.19, 6.19-R and record 0099 yet (its head `0a240626` does not), so the first merge that depends on them waits for that commit, which is then named here by its SHA, and the combined fragments are checked with `scripts/check-lists.py` before it), without which `scripts/check-lists.py` fails on the phase 6 numbering; records 0083 and 0084 (`wt/wdm6-9x`, `wt/kmdf-9x`) for step 7; records 0086 and 0095 (`wt/wdm6-nt`, `wt/kmdf-nt2`) for step 6; record 0087, the adopted-driver stub (`wt/wdm6-nt`), for step 5; record 0088 and `build_x64.py` (`wt/wdm6-xp2`) for steps 5 and 8; record 0099 (`wt/kmdf11-2k`) for steps 5 and 8; record 0100 (`wt/kmdf-setup`) for step 9. Steps 1, 2 and 4 are host work and need none of the records, but tasks 6.16 to 6.19-R must be in `v1.3` before any step's branch merges, since the list check runs at every merge. The lanes `kmdf-nt`, `kmdf-9x`, `kmdf11-2k` and `kmdf-setup` keep the fallback route and hand their loader work to steps 6 to 8. Effort figures are the study's estimate, for planning only; the exactness readings of every DDI on every system are the long part and are counted in 6.20-R, not here.

## 12. How it will be tested

- **Host** (`make check`): the bind checks of section 3, the public bind gate told apart from the library's internal count switch: a 1.9 client with 396 entries and a 1.11 client with 432 bound through the loader and their tables filled; a 1.13 client with 438 refused by the minor check before any write, a 395 or 433 count refused, and after each refusal the client's table and the library's globals checked unchanged; the internal switch's released sizes exercised through the library's copy routine alone; the `CLIENT_INFO` of `d9c6040` (its size and offsets shared by loader and library, the context consumed by the library); the loader's library and client lists, the table order of section 3, item 7 (the framework's `WDFFUNCTIONS` against the 1.9 and 1.11 enumerations, read from the kits by a script and never tracked), each image held to its import list with `# systems:` lines, the x86 framework image held to the 386/387 baseline by `src/installer/check_i386.py` (an altered copy carrying a 486 instruction caught).
- **Loader host tests**: the production loader runs with inline and worker-thread registration, including competing first binds to one service and retry after a failed load. Injected failures cover allocation, registry reads, registration, client and class binding, unregister and decommission. The production loader calls the extracted framework commission, registration, unregister and decommission for both client table sizes. The x86 check compares the decorated loader exports with the framework and client imports and verifies the mapped initializer's argument size.
- **Guest** (emulator readings, single readings unless repeated; every result with the package's SHA-256, each image's, and those of the client binary and the reference log where they are not in the package): on each system of section 9, (1) the conformance client built for 1.9 and for 1.11 on the own framework, every DDI of its table called and its observations logged; (2) the 1.9 binary on Microsoft's 1.9 on Windows XP SP3 and on Microsoft's 1.11 on Windows Vista, and the 1.11 binary on Microsoft's 1.11 on Vista (Microsoft's 1.9 refuses a 1.11 client, section 3, item 5), and for amd64 the same-architecture references, Microsoft's 1.9 x64 on XP x64 or Server 2003 x64 and Microsoft's 1.11 x64 on Vista x64 (an amd64 binary is never compared with an x86 reference); the logs compared field by field: each line of the client's log names its DDI, scenario and fields, and the comparable fields (status, outputs that do not depend on the host, the order and IRQL of callbacks) are compared, while host-dependent fields (the version the framework reports, times, addresses) are named in the rig's list and masked; each DDI has scenarios for success, for each documented failure, and for its object's lifecycle (created, used, deleted, its parent deleted first), and a DDI is exact on a system when every scenario's comparable fields equal Microsoft's reference; a difference is a finding, fixed or recorded with its reason; (3) the vendor KMDF clients the lanes already read (the AX88179 1.9 build and the 1.11 builds of record 0099) on the own framework; (4) the route switch (`HOSTCTL kmdf route`) both ways, a pending write changing neither the running boot's route nor anything of the other route, the promoted selection read after the next start from the boot's copy and agreeing with that system's capture (step 9, obligation (b)), the other route's files and keys left untouched, and Setup's choice: a default install (and a silent one with no route given) selects the own route on each system, the fallback selected in Setup or by record 0100's switches selects Microsoft's route (question 788); (5) a client above the reported minor refused by name; the version-query DDIs with their expected results stated, not compared blindly: `WdfDriverIsVersionAvailable` (a 1.9 table entry) called by the 1.9 binary for version 1.11 answers FALSE on Microsoft's 1.9 and TRUE on Microsoft's 1.11 and on the own framework, and `WdfDriverRetrieveVersionString` differs by design, each a listed expected difference rather than a finding; (6) on the systems where the fallback route runs (the 9x systems, NT 3.1 to 4.0, Windows 2000, XP and Server 2003), each binary on the fallback route where that route serves its version (the 1.9 binary on the bundled 1.9, the 1.11 binary on the user's 1.11 pair) as a second comparison, a difference there being a finding of either route until it is placed; (7) unload: a client unloaded with a timer, a work item, a DPC and a pending request of each queue kind, the framework's dispose order read, and the library unloaded after its last client where the route unloads libraries (the fallback route's; the own route keeps the pair until Windows ends) (records 0047 and 0048; on the 9x systems the images stay until Windows ends); (8) on XP and on Vista, Microsoft's framework loaded and serving a driver not adopted while the own pair serves two adopted clients on different stub variants (one importing `usbd.sys`, one not), the first client's service unloaded (the owner driver staying resident) while the second stays bound and keeps working, the first loaded again, a new client bound after every earlier client has unbound, and a bind made to fail part way, that client refused and logged and the others unaffected, and the boot's fallback decision read with two stub variants as section 9's obligation of step 5 lists it (the owner driver missing or failing, the owner driver made unreachable after the decision is fixed, no fallback pair) (section 9, the owner of the pair); (9) the terminal DDIs, `WdfVerifierKeBugCheck` in both tables and `WdfCxVerifierKeBugCheck` in 1.11's, each in a guest run of its own whose outcome is read from the bug check's code and parameters by the debugger or the crash dump, the class-extension call with a fixture that provides a class extension's globals; (10) class extensions: no class extension of the 1.9 or 1.11 era exists on these systems (the class extensions of that framework are Windows 8's), so `WdfVersionBindClass` answers `STATUS_INSUFFICIENT_RESOURCES` for an unregistered class, as read with Microsoft's KMDF 1.9 on XP SP3 and 1.11 on Vista SP2 (`src/qa/kmdfconf/rig/kconf_leg.py`, `CLASS_BIND`, and `src/qa/kmdfconf/kconf.c`) and a client with a class bind entry is refused by name, which a test client shows. Real-device readings only after the maintainers' word.

## 13. Questions

780. **Where the own KMDF serves** (task 6.20). (a) On every system of section 9, as the route for the drivers rdc-winwdm serves there (on 2000 to Vista only adopted drivers; Microsoft's framework untouched for the rest); (b) only where Microsoft's framework cannot be installed by the vendor's own package (the 9x systems, NT 3.1 to 4.0, and 1.11 clients on 2000 to Server 2003). When it becomes the default is question 788. **Recommended: (a)**: it is the maintainers' scope (every supported system) with the fallback they kept, and it never replaces a system's own framework. **Decided** (maintainers): (a), on every system.

781. **The source release the port starts from** (section 8). (a) Commit `d9c6040` (KMDF 1.17's code), later fixes taken by commit where needed; (b) the last source release, commit `3b9780e` (KMDF 1.33's code), the Windows 10 routines it calls unconditionally supplied or looked up. ReactOS's changed copy is not an option: it stays reading only (section 6). **Recommended: (a)**: 22 fewer later-system names and the later routines it uses looked up at run time and tolerated missing (27 lookups against 4) (section 5), ReactOS's evidence that it runs on a Server 2003 level kernel, and it is closer in time to the 1.11 behaviour the clients were tested against. **Decided** (maintainers): (a), commit `d9c6040`.

782. **The framework image's toolchain** (section 4). (a) WDK 7.1's compiler and linker (`cl` 15.00.30729.207, `link` 9.00), x86 and amd64, for the framework image only, `WDFLDR.SYS` and every other image staying on MSVC 6.0; (b) MSVC 6.0 with a header set of rdc-winwdm's own and the framework's variadic macros, based enumerations and 1,840 trace calls rewritten; (c) MinGW-w64's GCC, as ReactOS builds it. **Recommended: (a)**: the trial shows it reads the framework with two edits; (b) needs a rewrite of thousands of lines of Microsoft's code and a header set for four systems' worth of declarations; (c) returns a kernel image to the toolchain the maintainers moved away from (maintainers: "MSVC now"). **Decided** (maintainers): (a), WDK 7.1's compiler for the framework image only, after they asked (maintainers: "If we use wdk7.1 what about the older OS?"), with the build check that the image holds no instruction beyond rdc-winwdm's minimum CPU, the 386/387 baseline of `src/installer/check_i386.py` that the `-march=i386` driver flags of `src/Makefile` and that gate already hold, added at their choice: the linked image is disassembled and an instruction above that baseline fails the build (section 11, step 1).

783. **The version the own framework reports** (section 3, item 8). (a) 1.11: `WdfDriverIsVersionAvailable` TRUE up to 1.11, the version string 1.11, clients of 1.13 and later refused, as on a Windows 7 with the 1.11 update; (b) the code's own 1.17, so that 1.13 to 1.17 clients bind too. **Recommended: (a)**: it is what the reference system answers to a 1.9 or 1.11 client, and v1.3's scope stops at 1.11. **Decided** (maintainers): (a), the framework reports 1.11. Above 1.11 there is no list of drivers allowed in (maintainers: "We should not have this allow list. It should either support everything at that level or not."): while the 1.13 to 1.17 level is off, the loader refuses every client above 1.11, logging its name; the level is switched on only once all of it (its 12 DDIs, the sites gated on the client's version, the `EX_TIMER` routines and the second form of the bind information) is exact and read on these systems, and then every 1.13 to 1.17 client may bind, switching the level on also raising the version the framework reports to 1.17 (1.11, question 783's answer, holds until then). A client whose kernel imports are not supplied still fails the ordinary import check, logged; that is not a list.

784. **C++ in rdc-winwdm** (section 6; `AGENTS.md`, "Coding style"). (a) An exception for the imported framework and its port only (`src/kmdf`), every file written new here staying C, the loader included; (b) the framework translated to C. **Recommended: (a)**: the framework is 230,000 lines of Microsoft's C++; translating it would make every later fix of Microsoft's a re-translation and every reading a reading of new code. **Decided** (maintainers): (a), a named exception for the imported framework and its port only.

785. **The notice of a framework file the port changes** (section 6). (a) Microsoft's header kept unchanged and a second notice added under it, "Changes: Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. SPDX-License-Identifier: GPL-2.0-or-later" (draft wording), the unchanged files keeping Microsoft's header alone, byte for byte (the MIT terms recorded in `docs/legal-provenance.md` and `licenses/`); (b) the port's changes also under the MIT License, so that the framework's folder stays under one licence. **Recommended: (a)**: the maintainers' rule is that all code of this repository is GPL-2.0-or-later (maintainers: "All code RDC-winwdm is GPL 2 or later."), and the MIT notice is kept as its licence asks. **Decided** (maintainers): (a), Microsoft's header kept and a GPL-2.0-or-later notice for the changes (the wording a draft).

786. **Names and keys of the own pair** (sections 7 and 9). (a) The files keep the names they stand in for (`WDFLDR.SYS`, `WDF01000.SYS`) in the kit's own folder, the library's service and registry under names of the kit's own (`WkWdf01000`, the kit's key), never Microsoft's `Wdf01000` service or `Control\Wdf` key; (b) names of the kit's own for the files too (`WKWDFLDR.SYS`, `WKWDF01.SYS`), the client's `wdfldr.sys` import bound to them by the loaders. **Recommended: (a)**: the stand-in rule of `AGENTS.md`, "Names", and the loaders bind by the import name either way; the keys of their own keep the fallback and a system's own KMDF untouched. **Decided** (maintainers): (a).

787. **How the route is chosen** (section 9). (a) One route per system, chosen in Setup's KMDF component and changed by `HOSTCTL kmdf route`; (b) a route per system with a per-driver override, `HOSTCTL kmdf route SERVICE`. **Recommended: (a)**: an override means two framework libraries of major version 1 loaded on one system at once (each with its own control device, globals and loader state), on the 9x systems and NT 3.1 to 4.0, where the route's loader would then host both, and no reading covers that; on 2000 to Vista the two coexist already, but there the system's own loader holds Microsoft's and the adopted-driver choice already selects per driver between them (section 9). (b) can follow if a reading needs it. **Decided** (maintainers): (a), one route per system.

788. **Setup's default before a system's readings pass** (section 9). (a) The fallback stays the default on a system until the own route's readings there pass, the own route offered as a test choice; (b) the own route the default from the merge. **Recommended: (a)**: the exactness rule counts a row only after a reading on that system. **Decided** (maintainers): (b), against the recommendation: the own route is Setup's default on every system from the merge, Microsoft's framework files staying selectable as the fallback (section 9); a DDI is still called exact on a system only after its reading there (section 12). **Reversed in part** (section 16): the own route stays the one a ticked component takes, but the component is unticked on a new installation.

789. **Tracing and the in-flight recorder** (section 8). (a) WPP through WDK 7.1's `tracewpp.exe` with a configuration written here, the in-flight recorder as Microsoft's (so `!wdflogdump` reads it), the framework's ETW events through `mc.exe` where the system has ETW (XP and later) and compiled to nothing below, built in step 1 after the first image runs; (b) tracing compiled out, as ReactOS does. **Recommended: (a)**, staged: the first image of step 1 with tracing out, (a) before any DDI is called exact, since the recorder is part of what the framework does for a client's debugging. **Decided** (maintainers): (a), staged: the first image with tracing out, tracing before any DDI is called exact.

790. **Where KMDF 1.11's own source differs from the 1.17 code's behaviour for a 1.11 client** (section 12). (a) Microsoft's 1.11 on Vista (and 1.9 on XP) is the reference; every observed difference is fixed in the port or recorded with its reason, case by case; (b) the 1.17 behaviour accepted as it is. **Recommended: (a)**: the maintainers' exactness rule. **Decided** (maintainers): (a), Microsoft's 1.9 on XP the reference for the 1.9 client and Microsoft's 1.11 on Vista for the 1.11 client (section 12), after they asked (maintainers: "Is it easier to just support 1.17 from the start?"); the framework reports 1.11 (question 783).

791. **The order of the families** (section 11). (a) Windows XP first (Microsoft's 1.9 runs there natively as the reference), then 2000 and Server 2003, Vista, NT 4.0 to 3.1, the 9x systems, x64; (b) NT 4.0 first, the system the fallback route reads first. **Recommended: (a)**: a reference on the same system turns every reading into a comparison, and the adopted-driver stub needs the fewest supplied names. **Decided** (maintainers): (a), Windows XP first; the order after XP has since been refined by their later direction (a real driver on XP to Vista first, then 2000, NT and the 9x systems; section 5 and section 11, steps 5 to 7).

792. **The form feeds of the import** (section 8). The files of the release of commit `d9c6040` hold form feed bytes (page breaks between functions), which the text rule forbids. (a) A named exception in `scripts/check-text.py`'s `EXCEPTIONS` table for the imported files that hold form feeds (ten at `d9c6040`, each named in the table), the form feed allowed and nothing else relaxed, so that every imported file keeps Microsoft's bytes and SHA-256; (b) the form feeds replaced by blank lines in the import commit, each file's SHA-256 recorded before and after. **Recommended: (a)**: a byte-for-byte import keeps the provenance check a hash comparison, and the exception table exists for such cases. **Decided** (maintainers): (a), a named check-text exception for the ten form-feed files.

1690. **The own route on NT 3.1 and 3.50 with more than one processor** (section 9, amendment for NT 3.1 to 3.51, "Processors"). **Decided** (maintainers): supported, with the design of "Processors": on NT 3.1 and 3.50 with more than one active processor WDMHOST runs one thread per processor, each bound by itself to its processor, checks at its start that each thread reads a distinct processor control region whose self pointer points at itself, and flushes the DPC queues through those threads; any failed check refuses the own route with `refused processors` and a logged reason naming the check, and an active mask the host cannot read is refused as before. HOSTCTL, the wizard and WKWDFX make no processor pre-check of their own and honour only the host's published refusal. The proof is the host tests and that run-time check, not a guest reading: NT 3.1's media carry only vendors' multiprocessor HALs that QEMU does not emulate, and NT 3.50's `HALMPS.DLL` halts on QEMU with "APIC not verified" (its I/O APIC check accepts 16 redirection entries, QEMU's has 24). Historical, superseded by that decision: the options first put were (a) Refused there with a logged reason; HOSTCTL and Setup refuse it on their pre-check of the release and the processor count, and on the host's published refusal, the host alone reading the active mask: the framework needs `KeSetTargetProcessorDpc` and `KeFlushQueuedDpcs`, and no documented service of NT 3.1 or 3.50 gives a DPC target that holds for every later insertion; NT 3.51 exports the target routine and is served on any number of processors when the host can read the active mask; any NT 3.x whose mask the host cannot read is refused by the host. (b) Emulate targeting with per-processor host threads that take over every insertion of a targeted DPC, which changes the DPC's contract and needs the undocumented thread fields on NT 3.1 (record 0045, (b)). Recommended was (a).

1691. **Microsoft's route in the Program Manager wizard** (same amendment, "Setup"). (a) The wizard installs the own pair only; Microsoft's pair on NT 3.x stays the manual route of `HOSTCTL kmdf register` and `HOSTCTL kmdf route`, as the maintainers' decision names the own pair. (b) Port Explorer Setup's licence page and coinstaller extraction to the wizard. Recommended: (a).

1692. **The wizard on NT 4.0** (same amendment, "Setup"). (a) Not offered when the wizard runs directly on NT 4.0, where Explorer Setup owns the component; one installer records the framework on each system. (b) Offer it in the wizard too, with a check that refuses a framework Explorer Setup recorded. Recommended: (a).

1693. **The own KMDF on a kit volume without long names** (same amendment, "Names on the kit's volume"). **Decided** (maintainers): the KMDF kit is 8.3-safe, so that NT 3.1 on FAT works: every file and folder the kit, WKWDFX and Setup create or read on NT 3.x has an 8.3 name (staged files `<stem>.KNW`, folders made at their own names, the x86 build sequence limited to 1 to 9999, the log `WWSETUP.LOG` on NT 3.x), every reader and recovery checks the earlier long forms as well, and the refusal is withdrawn: WKWDFX and the wizard make no long-name check, and the exit code of that check is gone (14 is `retire9x`'s, record 0180). Historical, superseded by that decision: the options first put were (a) Refused there before anything is written, by WKWDFX and by the wizard, with the reason; on NT 3.1 that is FAT, and NTFS serves (NT 3.50 and later have long names on FAT): WKWDFX's staged names and its build folders are long names that the host, HOSTCTL and the recovery records already read, and the wizard's private folder takes an 8.3 name so that the Windows folder's volume needs no check. (b) Give every one of those names an 8.3 form and teach every reader and every recovery record both forms. Recommended was (a).

## 14. Amendment: amd64 WKN6 as a client of the own pair

**Status:** proposed, pending independent agreement under the maintainers'
blanket decision. Draft wording for the maintainers.

On XP x64 and Server 2003 x64 the own framework also serves the KMDF
calls of converted NDIS 6 adapters hosted by amd64 WKN6.SYS. As with
adopted clients, Setup installs the private pair and its owner (WkWdfH).
WkWdfBoot captures the selection at restart. The selected pair must
be WK_WDF_OWN for WKN6 to resolve a vendor image's WDF loader imports.

WKN6.SYS has no PE import of wdfldr.sys on amd64. When the binder first
needs a WDF export at PASSIVE_LEVEL, it uses WkWdfChoosePair, then the
owner's ResolveWdfLdrExport callback. The callback supplies
WdfVersionBind, WdfVersionUnbind, WdfVersionBindClass and
WdfVersionUnbindClass. A Microsoft or Off route, a missing owner or an
incomplete capture leaves the import unresolved. The vendor bind fails
with a trace diagnostic and has no native fallback. Microsoft's native
KMDF files, registrations and clients stay untouched, and WKN6 does not
probe a native WDF loader.

[Record 0117](0117-ndis-620-setup-choice.md#13-amendment-own-kmdf-for-the-amd64-row)
describes Setup's automatic selection and the removal dependency. The
[planned amd64 readings](../testing/kmdf-own-framework-x64.md#planned-readings)
exercise the own boot pair with an adopted KMDF client alongside NDIS
6.20 and with a separately installed native Microsoft framework present.

## 15. Amendment: WKN51R as a cold adopted-entry client

**Status:** proposed, pending independent agreement under the maintainers'
blanket decision. Draft wording for the maintainers.

On Windows 98 Second Edition and Me, every WKN51R vendor entry goes
through WKW120's cold adopted-entry callback when the service is
available, as on NDIS 6 route B. The callback scopes the loader context
to the vendor's DriverEntry only when the stub's entry matches a fresh
native NTKERN load and the adopted-entry bridge is active. If there is
no match or no active bridge, the callback forwards the vendor call
unchanged, as it does for a non-KMDF miniport. If the service is
unavailable, WKN51R calls the vendor directly.

Deferring the call until IFSMgr is ready was rejected because NTKERN's
load and bind context is available only during the load. The host tests
cover the adopted call and direct fallback, including the entry
addresses, arguments, returned status and cleanup after a failed entry.

## 16. Amendment: Unticked on a new installation

**Status:** the maintainers' decision, through their coordinator: the
component starts unticked on every new installation, on every system. It
reverses question 788 only as to that. The maintainers approved the texts
for users.

- **New installation.** "KMDF framework (optional)" is offered unticked by
  Explorer Setup on Windows 95, 98 First Edition, 98 Second Edition, Me,
  NT 4.0, 2000, XP and Server 2003, x86 and x64, and by the Program Manager
  wizard on NT 3.1 to 3.51. An unattended installation without a KMDF switch
  installs no framework. `KmdfConfigure` leaves the component unselected when
  no route is named and none is installed, `ApplyFullDefaults` no longer
  selects it, and the wizard's box is `WkKmdfReceiptKeeps(WkKmdfReceipt())`.
- **Unchanged.** `/KMDF=own`, `/KMDF=1.9` with `/ACCEPTMSLICENSE`,
  `/KMDF=1.11` with `/KMDFDIR`, `/KMDF=none` and `/REMOVE-KMDF`. A ticked box
  still takes the own route; on NT 4.0 the route page proposes it.
- **Upgrade and maintenance.** An installed framework is kept, a missing one
  is not added, with and without `/S`. An installation or change that a cut
  run recorded (`KmdfOwnSetup`, `Kmdf98Setup`, the wizard's `install`,
  `adopt`, `upgrade` and `wanted`) is finished without a switch; Explorer Setup now also
  reads `KmdfOwnSetup` where the kit's own record is incomplete
  (`$RepairInstall` 2). On Windows 95, 98 and Me an earlier kit's Microsoft
  pair that was in use still selects the own route (record 0180).
- **Limits.** Explorer Setup records the choice only when its KMDF step
  begins. A first installation cut before that keeps no trace of the ticked
  box: tick it again, or give the switch again. A framework laid by hand on
  NT 3.x has no receipt and is adopted only with the box ticked or
  `/KMDF=OWN`. Explorer Setup's repair of a cut run removes no framework: the
  page shows a recorded one ticked and unavailable, and `/REMOVE-KMDF` is
  refused before any change. The next maintenance run removes it.
- **WDM level.** The own route raises the level to 6.00 on XP, Server 2003,
  98 and Me, as before, when it is chosen. An unattended installation without
  switches on XP and Server 2003 therefore keeps the system's level now,
  where it took 6.00. So does the first page on the x64 editions. On 98, Me,
  2000 and the x86 editions the first page starts at the highest level by the
  rule of record 0031, which does not depend on KMDF.
- **The box and the level.** With the box ticked and the level left as the
  page showed it, leaving the page takes the own route and its level. Unticked
  after going Back, a level that only the box had raised goes back too. A lower
  level chosen by hand or by `/WDM=` beside the ticked box is refused on XP and
  Server 2003 with "The selected KMDF route requires WDM 6.00."
- **Tests.** `src/qa/setup_kmdf_policy_test.py` runs the switch and record
  cases of every system and the leaving of the levels page, with altered
  copies that must fail; `check_nsis.py` and `tests/test-check-nsis.py` hold
  `ApplyFullDefaults` to its text; `src/qa/setup_desktop_policy_test.py` and
  `src/qa/kmdfnt3_wizard_test.py` hold the wizard's.
