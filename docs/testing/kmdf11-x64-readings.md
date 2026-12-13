# KMDF 1.11 on Windows XP x64 and Server 2003 x64: emulator readings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was run for design record 0127 (`docs/design/0127-kmdf-111-x64-carriers.md`, task 6.35-R), on what, and what was seen. Every reading is a single QEMU emulator reading, TCG, on the second machine (section 4: the second or the third), through the guest queue; each booted a fresh overlay of its base, and no base was written.

## 1. What was run

- **Guests.** Windows XP Professional x64 (5.2.3790), base `winxp64-base.qcow2`, SHA-256 `68a3c6049d0407e80db9e7e8f10b7a61d0e8f5ce6206d43be79fe1290a799f13`. Windows Server 2003 x64 (5.2.3790), base `ws2003x64-base.qcow2`, SHA-256 `170b8b31cd45f89bed19d0722daaa8abb8d5758337fed63a130b2bddc0db09f3`.
- **Microsoft's pair**, the user's, unchanged (record 0099, section 2): `Wdf01000.sys` `09254970265476214f3187cc22a4f9c7c2769d419600e83fbe302c3a103e527f`, `WdfLdr.sys` `87b1101530db4709661557d449043776906e544604a724614f1628e0d1c202b5`, 1.11.9200.16384.
- **The stub**, `WKS600L.SYS` amd64, the trace build (`WKS600_TRACE=1`, its lines on port 0xE9) of `src/installer/build_x64.py` with WDK 7.1, laid three times under three names: `WKS600L.SYS` (service `WdfLdr`), `WKS600F.SYS` (`Wdf01000`) and `WKS600C.SYS` (the clients `K11CLI` and `K11STP`, one started in each boot), all with `WdmApproximate=2`.
- **The test client** `WKKMDF11.SYS` amd64 (`src/qa/wkkmdft`, the WDK 8.1 1.11 headers and x64 libraries, WDK 7.1's amd64 compiler and linker), adopted with `Parameters\UnwindRaise` 1 (`K11CLI`) or 0 (`K11STP`). Its own unwind data is version 2 too (from `WdfDriverEntry.lib`), 32 entries, translated.
- **The rig.** Lane kmdf11-2k's framework rig (record 0099) with three starts: (1) the files and the services laid; (2) `net start` of `WdfLdr`, `Wdf01000` and `K11CLI`; (3) `net start` of `WdfLdr`, `Wdf01000` and `K11STP`, `net stop K11STP`, then the carriers' keys and files listed. The debug console of each start is kept.

## 2. Readings

Source commit 1c44f16a. `WKS600L.SYS` trace build `3169a3fbc31932918369078f8e23d2563cc94a4004500a84715328593fe10625`; `WKKMDF11.SYS` `898280b823b2362b4f7689cd7fb1c0b73419d9846acf203e8b63b9fbf6119fe4`.

| Guest | Result |
|---|---|
| XP x64 | Passed as one emulator reading: every check of the rig's judge (below), exit 0. |
| Server 2003 x64 | Passed as one emulator reading: the same lines and checks as on XP x64, exit 0. |

What each line of the debug console shows, in both:

- **The carriers.** For each of `WdfLdr`, `Wdf01000` and the client: `WKS600: unwind table status=00000000 translated=00000001` (entries 0x43, 0x7a4 and 0x20; table sizes 0x7ec, 0xe170 and 0x2f0), `carrier plan status=00000000`, `carrier load status=00000000`, `carrier unwind lookup ok`, then the adopted `DriverEntry` status 0. All three services started (`net start` exit 0).
- **The stack walks.** From the client's cleanup callback inside `WdfObjectDelete`, 15 frames: the client, four frames in the library's carrier (`Wdf01000_wkc.sys` +b85e, +1192e, +11828, +13727), the client, the stub and the kernel; the same from the cleanup callback that raises; in the work item's callback one library frame (+b13e); in `K11STP`'s unload callback one (+43e5d). In the timer's callback, a DPC, the walk returned no frame at all (`RtlWalkFrameChain` gives none at that level), so it proves nothing there.
- **The exception.** `ExRaiseStatus(0xE0574B4B)` in the cleanup callback was dispatched across the library's four frames and taken by the client's own filter and handler (`KMDFT raise filter client code=e0574b4b`, `KMDFT raise caught by client handler`); no handler of the library took it, and the system did not hang.
- **The system's unwinder at frames the vendor's table hangs on.** None of the return addresses the walks met is one: the host model (`wkunwv1_test --hang` over `Wdf01000.sys`) answers "no-hang" for all six. So the client also asks the system's own `RtlLookupFunctionEntry` and `RtlVirtualUnwind` for three library return addresses that the model answers "hang" for (+17f3e in 17eec-17f64, +4a091 in 4a030-4a170, +6a8af in 6a804-6aa30; each checked to follow its call instruction in this library build). Each unwind returned (`KMDFT probe rva=... returned rsp=+30`, `+50`, `+80`): with Microsoft's own table the 5.2 loop would not have returned.
- **The stop leg.** `net stop K11STP` exit 0; `WKS600: carrier unload status=00000000`; a second `carrier unload status=00000000`, the library's: `WdfLdr` unloaded `Wdf01000` when its last client unbound, and its stub unloaded the library's carrier inside that nested unload. Afterwards the keys `K11STP_wkc` and `Wdf01000_wkc` are gone and `K11STP_wkc.sys` is not in `System32\Drivers`; `WdfLdr_wkc` stays, as `WdfLdr` stays resident by record 0099's rule.
- The client's own tests: `KMDFT SUMMARY pass=14 fail=0` (`K11CLI`) and `pass=13 fail=0` (`K11STP`, no exception asked).

Earlier readings of the same rig showed two faults, now fixed in the commits before 1c44f16a: the library and the client could not bind to `WdfLdr`'s exports (the export lookup read the carrier's headers at its base, which have no export directory), and the carrier's key stayed after the unload (`ZwDeleteKey` answered `STATUS_CANNOT_DELETE`: the system gives every driver it loads an `Enum` subkey).

## 3. Route C on the final `WKN6.SYS`

The RTL8157 route C legs of `docs/testing/ndis6-x64-readings.md`, unchanged rig and package but for `WKN6.SYS` amd64 `20f6a2ef303dea6a024d231beb3caae547f1f64eef6d34c2d519e1f107b28a9c` (source commit 1c44f16a, its carrier life cycle in `src/kernel/wkcarload.c`, test-signed). XP x64 and Server 2003 x64 each passed as one emulator reading: install exit 0, the debug console's `WKN6: carrier plan status=00000000 image=000d4000`, `carrier load status=00000000`, `carrier unwind lookup ok`, `image DriverEntry status=00000000`; DHCP after one try; pings small and at 1400 bytes; disable and enable (both exit 0), DHCP again after one try and pings; exit 0. The adopted stubs' stop leg (section 2) reads the shared unload. The final route C rows in section 5 identify each base by file name only because the route C rig did not record the base's SHA-256.

## 4. Carriers only for version 2 images, the handlers, the hold and a second start

After record 0127's sections 4.1 and 6 changed (carriers limited to images with a version 2 unwind record, hashed carrier names and the carrier key's service value), these readings were run on images built from source commit c7ca9ee0 (5ef42750 after it changes host tests only). Each is one TCG emulator reading through the guest queue, on the second machine or the third (job and machine named), on a fresh overlay of the bases of section 1. Hashes of result files are the first 16 hex digits of SHA-256.

Images: `WKS600L.SYS` amd64 trace build `1b86bf3f7874dc02bce7a47f1695287df584a6671b218137a60a2a5a270dfa9b` (laid as `WKS600L.SYS`, `WKS600F.SYS` and `WKS600C.SYS`), `WKS600U.SYS` amd64 trace build `c7e80a170ac38f61499dccc81e5851f5f89153cb029fe7f0b4949b11b35755c0` (laid as `WKS600D.SYS`), `WKKMDF11.SYS` amd64 `16987a05b16ea476b23df7665a6b6f44676a673f5d9c67345ebd3b0042d2f339`, Microsoft's pair as in section 1.

**The KMDF 1.11 legs** (the rig of section 1 with these changes: a UHCI controller in the emulator, so the system installs its USB stack and `usbd.sys`, which `WKS600U.SYS` imports; a third client `K11USB` adopted through `WKS600U.SYS`; `K11STP` with `Parameters\UnloadHold` 1):

| Guest | Job | Machine | Result file | Result |
|---|---|---|---|---|
| XP x64 | kmdf11-x64-l6-xp64-r5 | third | 75b96d97c28adc99 | Passed, all 32 checks of the rig's judge, exit 0 |
| Server 2003 x64 | kmdf11-x64-l6-2003x64-r5 | second | 71b4cd4dbd2d6ece | Passed, all 32 checks, exit 0 |

What the debug console shows, in both:

- **`WKS600U.SYS` in a carrier.** `net start K11USB` exit 0: its stub writes the translated table (`translated=00000001 entries=00000023 size=00000338`), loads `K11USB_wkc` and finds it in the system's function table; the client's own tests `KMDFT SUMMARY pass=15 fail=0`. `net stop K11USB` exit 0 unloads its carrier. Then `K11CLI` starts as in section 2 (the two clients make one named control device, so they do not run at the same time).
- **The handlers and their data.** In each client start, `RtlVirtualUnwind(UNW_FLAG_EHANDLER)` at three library return addresses inside functions with handlers answers the vendor's handler and the translated record's data, equal to the vendor's bytes: +7e40 in 7d90-8230 (`__GSHandlerCheck` at +970ec, 4 bytes, vendor record 9f0cc version 2, translated record c8db8 version 1), +7a30f in 7a300-7a320 (`__C_specific_handler` thunk +97128, a scope table of one entry, 20 bytes, a60bc to ce9f4), +ba0d2 in ba070-ba260 (`__GSHandlerCheck_SEH` +9713c, scope table and cookie offset, 24 bytes, a90b4 to d0f84): `KMDFT handler done=3`, `unwind-handler PASS`. The three probes of section 2 return as before (`rsp=+30`, `+50`, `+80`).
- **The last hold released on the system worker.** `net stop K11STP` exit 0. The client's unload queues its work item (`KMDFT hold item queued`); the stub's unload finds the hold and keeps the image; the item's routine runs for three seconds and returns (`KMDFT hold item returns`); then `WKS600: last hold released after the unload` and `WKS600: carrier unload status=00000000`, from the worker thread. The key `K11STP_wkc` is gone ten seconds later.
- **A second start in the same boot.** `net start K11STP` again exit 0: `WdfLdr` loads `Wdf01000` again and both `K11STP_wkc` and `Wdf01000_wkc` are written and loaded again (`carrier load status=00000000`), with the keys the first stop removed together with their `Enum` subkeys. The second `net stop K11STP` takes the same hold path; afterwards the keys `K11STP_wkc` and `Wdf01000_wkc` and the file `K11STP_wkc.sys` are gone.

**Record 0088's WDM 6.00 probe on the pool path.** `WKW69T.SYS` amd64 `0e3ce5631472e88b10a7511882f0912cb41385b9f63ac9ee743ea8f97b664252` (version 1 unwind records only) adopted through `WKS600L.SYS` above at `WdmApproximate` 2, and `WKW69L.SYS` `815034d26d09f4e5dd724645d7ea436895552ca4bbf7949b75ce1fd98c9b0dfd` not adopted, lane wdm6-xp2's rig and judge (`src/qa/wkw69t_judge.py --system nt`):

| Guest | Job | Machine | Result file | Adopted | Not adopted |
|---|---|---|---|---|---|
| XP x64 | kmdf11-x64-w6-xp64-r3 | second | 8421951b40d3958d | 105, 0 failures | 8, 0 failures |
| Server 2003 x64 | kmdf11-x64-w6-2003x64-r3 | third | 83dc82e77e90e406 | 105, 0 failures | 8, 0 failures |

The stub's console has no carrier line: the image is mapped in pool, as before record 0127. The adopted probe reports three checks more than record 0088's 102 (the caller-storage work items, which record 0088's later probe runs).

**Route C on the final `WKN6.SYS`.** As section 3, with `WKN6.SYS` amd64 `5c745ba8cbc4ac8f81cbf38e11ad30cfe1b766f798debb889e8026225b61832e` (source commit c7ca9ee0, test-signed): XP x64 (kmdf11-x64-n6-xp64-r4, result file 8b587ba76254830e) and Server 2003 x64 (kmdf11-x64-n6-2003x64-r5, b628e70fedfd77a1), both on the second machine, each passed: the carrier lines of section 3, DHCP after one try, pings small and at 1400 bytes, disable and enable, DHCP again after one try and pings. An earlier 2003 x64 job on the third machine (r4) ran with that machine's QEMU, which has no RTL8157 model, and read no adapter: it is not counted.

## 5. After the fold of v1.3

Source commit dc54d985. The jobs repeat the legs of section 4 through the guest
queue on fresh overlays of the bases of section 1. Each completed job below is
one TCG emulator reading. Result file hashes are the first 16 hex digits of the
SHA-256 of `result.json`.

The fold changed these images (earlier SHA-256 prefixes in parentheses).

- `WKS600L.SYS` amd64 trace build `e5f6cb2c381278ad3d3915b0ac960bdd2d35e2e846c10846dca76b124440d426`
  (`1b86bf3f`), laid as `WKS600L.SYS`, `WKS600F.SYS` and `WKS600C.SYS`.
- `WKS600U.SYS` amd64 trace build `250e5ad78b45b0d8e33f3f64916d3b6578956e3db4af319000fdb75e4fa7aec2`
  (`c7e80a17`), laid as `WKS600D.SYS`.
- `WKN6.SYS` amd64, test-signed, `3035e2756fde8ab3a353afbd2de3632e77951e41af70c8a5c8750b205d12d19b`
  (`5c745ba8`).

The packages for `WKW69T.SYS` (`0e3ce563`), `WKW69L.SYS` (`815034d2`) and
`WKKMDF11.SYS` (`16987a05`) keep the images read in section 4. The hashes in
parentheses are the SHA-256 prefixes of those images. The rebuilt images
differ only in link time stamp and checksum.

| Job | Machine | Result file | Result |
|---|---|---|---|
| kmdf11-x64-l7-xp64-r1 | third | 4e0baef35976806f | Passed, all 32 checks, exit 0 |
| kmdf11-x64-l7-2003x64-r1 | second | a29f9ad8693d4cd9 | Passed, all 32 checks, exit 0 |
| kmdf11-x64-w7-xp64-r1 | third | a210b05384664135 | Passed, 105 adopted and 8 not adopted, 0 failures, exit 0 |
| kmdf11-x64-w7-2003x64-r1 | second | b28afa1f4270b023 | Passed, 105 adopted and 8 not adopted, 0 failures, exit 0 |
| kmdf11-x64-n7-xp64-r1 | second | 943d305bcb0fc192 | Passed, all 5 checks, exit 0 |
| kmdf11-x64-n7-2003x64-r1 | second | 2df2506c747c88ac | Passed, all 5 checks, exit 0 |

Both RTL8157 route C readings have the same six `WKN6:` debug console lines as
the passing runs in section 4. DHCP succeeded after one try both before and
after the disable and enable cycle. The small, 1400-byte and post-enable pings
passed. The guest queue recorded exit 0 for each job. The medium manifest and
host log give the new `WKN6.SYS` hash above, and the guest file listing shows
`WKN6.SYS` at 164,784 bytes in both readings.

**Not read:** release builds of the stubs (the stub readings use `WKS600_TRACE=1`), Vista x64 (the pool choice is host-tested only), real hardware, more than one processor for the adopted stubs (QEMU TCG with `-smp 1`), or a third-party KMDF 1.11 x64 client (only the test client was read). The host tests alone cover a hashed carrier name, a reused or stale carrier, a failed adopted `DriverEntry` in a carrier, and the `WKN6.SYS` unload with `Enum` removal (`wkn6carrier_test`, as the work device keeps `WKN6.SYS` loaded in the route C rig). The final route C readings used two processors (QEMU TCG with `-smp 2`). NT 5.2 x86 needs no reading because the carrier path is built only for x64.
