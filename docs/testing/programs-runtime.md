# The Win16 and Win32 programs without Open Watcom's runtime

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Roadmap task 0.10, design record 0023: what was run for the run time of `src/rt` and the programs rebuilt with it, and what was observed. Each build and run was made once: single readings. One passing guest reading, on QEMU (section 7), after a failed NT 4.0 attempt.

## 1. The tools

The toolchain of [build-reproduction.md](build-reproduction.md), section 1 (MinGW-w64 GCC 13.2.0 and its headers for the kernel images; Open Watcom 2 at commit `7fc05beace33da698a26e252e02c639c6e470620`, its `binl64` tools, for the programs and the run time), NASM 3.01 and JWlink of [vmm-stage-2.md](vmm-stage-2.md), section 1, all run under WSL 2 on Ubuntu 26.04, with `make` in `src` of a copy of the branch's working tree. The binutils are the distribution's 2.45.90, the recorded version since the maintainers' decision ([build-reproduction.md](build-reproduction.md), section 5); they touch only the MinGW-w64 images, not the programs of this record. The Win32 programs of sections 5 and 6 were run on the build host itself, a Windows 11 x64 machine (32-bit programs under its WOW64 layer): not a target system of this repository.

## 2. The runtime calls before the change

Every program compiled from `dev` at `b4a3a8a` (its programs' sources and their build are the same at this branch's base, `33c28af`: `git diff --stat b4a3a8a 33c28af` touches only `src/qa/host_resolve.py` and `src/qa/vxd_export_tables.py` there) with its build's flags and `-zl -s`, linked with the linker's system for it, no runtime and `option undefsok`; the names the linker reported undefined (`W1028`), per program: [programs-runtime/inventory.txt](programs-runtime/inventory.txt). The names, 55 in all with the start-up names `_wstart_`, `_cstart_`, `__argc` and `__DLLstart_`, are design record 0023's section 3.

## 3. The build and the checks

At this branch's tip, in the copy, after removing the programs and maps of the earlier builds: `make imports rt-check check`, then `check-imports.py` over `build/NT3` and `build/WIN3` (the package's images at the time; `imports-package` needs NSIS, which the build host lacks).

- **The link maps** (`check_rt.py`, 23 maps: the 16 programs of `mk/gui.mk` and the 7 of `build_gui.py`): every one `ok`, each module an object under `src/build` or of `wkrt32.lib` or `wkrt16.lib`, the other libraries giving none; the self-test, 7 cases, 0 failures: [programs-runtime/rt-check.txt](programs-runtime/rt-check.txt). `WIN3/INFO.EXE` and `NT3/NTSVC.EXE` take no module of the run time but the start-up.
- **The import lists:** `make imports`, 20 images, 0 failed; the package's folders, 19 images, 0 failed: [programs-runtime/imports.txt](programs-runtime/imports.txt).
- **`make check`:** the host tests and the self-tests of the Makefile pass, `build/rt_test` and `check_rt.py`'s among them (the build's log, not tracked, but `rt_test`'s line).

The rebuilt programs, this build (a Win32 image's bytes carry the link time stamp, so another build differs there):

| File | Size | SHA-256 | `bin/`'s size |
|---|---|---|---|
| `WIN3/SETUP.EXE` | 15974 | `3784afd4fd932265ca1b08763df47e2b50061a3338f60d75fba52668ed2f00da` | 28878 |
| `WIN3/INFO.EXE` | 5958 | `4eec48172fe32b522da7be54dd290004a9a4619b79b0e9061b56ece86b39d3f9` | 7026 |
| `WIN3/UNINST.EXE` | 15600 | `5180e07c350da42693e368297c4317b12f1948b196bd639276af3c7bb2446b5d` | 28498 |
| `NT3/SETUP.EXE` | 17920 | `441ef37467b73a048c2a7b7a1585c0ad3b83afdf0a19c2ca81365aae64d75b3c` | 44032 |
| `NT3/INFO.EXE` | 15872 | `657afd7bdd7034d9749ca7fb9343c56985dcb69cd453a2c75e76fa5584894b25` | 34304 |
| `NT3/UNINST.EXE` | 17408 | `99af90764880940e317976f4bff52b6ce8e474cf7f83b2dfc43c403492aedf6a` | 43520 |
| `NT3/NTSVC.EXE` | 4608 | `148a4b525e9ab9e639bccaf97f588a53420bd1d1788081b67b82f3de0fd5f49c` | (not in `bin/`) |
| `KITCHK.EXE` | 9216 | `9b30130d214a97bbfc5d919fba4c4ef20d274829083fcdf2fd135a4b31dbf3a4` | 33280 |
| `HOSTCTL.EXE` | 37376 | `ed3e38b994de686a1ef9bd2cdad612fa6e8f1e02d1cf6130e86ebd901ec4437f` | 70656 |
| `WAVETEST.EXE` | 13824 | `65935c66abd9923f943d272dc52e48128861553c644295bcb76a8fcadc52864a` | 45056 |
| `WDMWAVE.DLL` | 15360 | `a2ea231473908ab614425c30c44a7ef9b5eaf007c9fdaca078b87af9f148dd6d` | 36352 |

Without `option dosseg` the linker wrote a Win32 program's uninitialized data into the file (`HOSTCTL.EXE` 460800 bytes, its `DGROUP` section's raw size `69200h` against `2000h` in a build with the runtime); with it, the uninitialized data is left out, as before. `mk/gui.mk` and `build_gui.py` give it on every Win32 link.

## 4. The import lists

Each list's rows, before (drafted from the images linked with the runtime) and after (redrafted from this build's): `nt3-info.exe` 106 and 84, `nt3-setup.exe` 122 and 93, `nt3-uninst.exe` 122 and 93, `nt3-ntsvc.exe` 45 and 22, `kitchk.exe` 39 and 19, `hostctl.exe` 67 and 45, `wavetest.exe` 60 and 41, `wdmwave.dll` 68 and 38, `win3-info.exe` 52 and 50, `win3-setup.exe` 77 and 70, `win3-uninst.exe` 77 and 70. Every row after is a row before, but `kernel32.dll!ReadFile` in `kitchk.exe` and `wavetest.exe`, a row of `nt3-setup.exe`'s list before (compared with `comm` over the sorted rows). None of the lists before held `kernel!#102` (`DOS3Call`).

## 5. The run time's host test

`RTTEST.EXE` (`src/qa/rt_test.c`) run on the build host from a scratch folder: 85 checks, 0 failures, with no argument and with the arguments `"a b" plain` (each printed back as given): [programs-runtime/rttest.txt](programs-runtime/rttest.txt). Four altered copies of the run time, each built and run the same way, each failed it (exit 1 or 2, the checks that name the altered part): the remainder's high dword of `__U8D` zeroed (1 failure), a lone zero digit dropped by the formatter (1), text mode writing LF alone (1), and the search's attribute filter off, every entry taken (2: a folder found by a search for files, and a search that should find nothing): [programs-runtime/altered.txt](programs-runtime/altered.txt).

The same test built for `make check` with the host's compiler (`build/rt_test`, section 3): 67 checks, 0 failures (its line of the build's log: [programs-runtime/rt-host.txt](programs-runtime/rt-host.txt)); it leaves out the folder functions, 18 of the 85 checks.

## 6. The programs on the build host, and the Win16 headers

- `WAVETEST` (its usage, exit 2), `WAVETEST driver WDMWAVE.DLL` (the DLL loaded through its new entry, `wodMessage` and `widMessage` found and called, 0 devices: no driver host there), `HOSTCTL tree` (`open WDMHOST failed, error 2`, as [build-reproduction.md](build-reproduction.md), section 4, read of the earlier build), `LOADTEST` (its usage) and `LOADTEST nosuch.sys` (`cannot open nosuch.sys`): [programs-runtime/host-runs.txt](programs-runtime/host-runs.txt).
- The NE headers of the three rebuilt Win16 programs beside `bin/WIN3`'s: the flags (`0302h`), heap (1024), stack (16000), target system and expected Windows version (`0300h`) the same; the data segment is now the first segment and the code the second, and `SETUP.EXE` and `UNINST.EXE` import one module fewer (`KEYBOARD`, whose one row the runtime brought): [programs-runtime/ne-headers.txt](programs-runtime/ne-headers.txt). The data group starts with the start-up's 16 bytes for `InitTask` (`_NULL BEGDATA DGROUP 0001:0000 00000010` in each map).
- The windowed programs were not run on the build host: Setup and Uninstall change the system they run on.

## 7. One passing guest reading: NT 3.51, Setup and Uninstall through six targets

On QEMU, single reading, from an overlay on an installed NT 3.51 disk, with QEMU's `pci-testdev` (as `src/qa/RESULTS.md`'s six-target cycles were read, `src/qa/evidence/nt351-targets.txt`): a floppy (SHA-256 `d4eccc005cd78c5e7da45ee9e1cda211f541999b78f95a35baa135466fc9ad12`) with this branch's `NT3/SETUP.EXE`, `INFO.EXE`, `UNINST.EXE`, `NTSVC.EXE`, the six NT kernel images, `KITCHK.EXE` and `PMCHECK.EXE` of the build of section 3 (`ddb2de1`'s sources, the same for these programs at this record's commit); `PMCHECK.EXE /cycle` ran Setup for each of the six targets, compared the installed `WINWDM.SYS` with the selected image, ran `KITCHK /pci=<target>` and removed the kit through Uninstall's wizard before the next. `TARGETS.TXT`: each of the six "selected in Setup" and "Installed kernel matches the selected image. Live PCI diagnostic passed.", then "Target selection cycle PASS": [programs-runtime/nt351-smoke/TARGETS.TXT](programs-runtime/nt351-smoke/TARGETS.TXT), with `KITCHK`'s reports for the first and last targets beside it. So on NT 3.51 the Win32 windowed start-up, the streams, the folder functions, and Uninstall's temporary copy run as these programs use them.

The same cycle run first on NT 4.0, without `pci-testdev`, ended "Target selection cycle FAIL" at the first target: Setup had installed it (the installed kernel matched, the driver answered for 1.00), and `KITCHK` failed on two checks the cycle's environment did not meet, the PCI test device (error 2) and, on NT 4.0, an Add/Remove Programs entry the NT wizard in that build did not write. Not kept as evidence.

[Design record 0054](../design/0054-nt-wizard-add-remove-programs.md) records the change to register the entry on NT 4.0 and later. The NT 4.0 wizard and Info target cycles with the rebuilt kit are owed, including the KITCHK entry check.

## 8. Not read

The other guest readings. Task 0.10 (design record 0023, section 8.3) calls for Setup, Info and Uninstall of `WIN3` on Windows 3.0 and 3.1 in 386 enhanced mode and Windows for Workgroups 3.11, of `NT3` on NT 3.1 and 4.0, and its Info on NT 3.51 and Info on Windows 95, `KITCHK.EXE` and `W16CHECK.EXE`, and `HOSTCTL tree` and `WAVETEST play` with `WDMWAVE.DLL` on NT 4.0 with the driver host. The Win16 start-up, the INT 21h layer and the Win16 streams are read by no test here: the build host cannot run a Win16 program.

## 9. The windowed start-up's command tail (design record 0023, section 11)

`build/rt_test` built as `make check` builds it (the host's C compiler, 32-bit, under WSL 2) and run from a scratch folder: 75 checks, 0 failures, the 67 of section 5 and eight of `WkCmdTail`. `make check` in `src`: exit 0, its `rt_test` line "rt_test: 75 checks, 0 failures". Three altered copies of `rtargs.c`, each built into the same test and run the same way, each failed it: `WkCmdTail` with the old rule of `rtstart.c` (the name ended at the first closing quote), 2 failures of 75, exit 2 (a name with a quoted part first, and one with a quoted part in the middle); the name ended at the first blank with no quotes read, 4 failures, exit 4; the blanks after the name kept, 5 failures, exit 5. Host-only; the windowed programs are not rebuilt with Open Watcom in this change and not read in a guest.

## 10. Reported-level Setup probes

For task 0.10-R, PMCHECK exercises the NT3 radio page. The cycle checks the
four WDM labels and the WDM 1.10 default, enables the approximate opt-in for
1.20, and compares the installed image and runs the live PCI check for each
selection. The older six-target reading above records the earlier wizard.

Windows 3.x and its WIN3 installer are deferred to release 3 (maintainers; release 2 under the roadmap note to question 304). WIN3 and W16CHECK remain development builds, and their guest readings are owed in release 3.
Release 1 package removal is handled separately. The single-page WDM 1.00
wizard starts with `&Install` and shows `&Finish` after a successful install.
W16CHECK uses `/install=1.00` to press Install once and `/check=1.00` for the
post-restart probe. These updated guest probes still await guest readings.

## WAVETEST soak mode

~~~text
WAVETEST soak <seconds> [play|record|duplex] [rate] [bits] [channels] [tone Hz]
WAVETEST soak 600 play 48000 16 2 997 > PLAY.LOG
WAVETEST soak 600 record 48000 16 2 997 > RECORD.LOG
WAVETEST soak 300 duplex 48000 16 2 997 > DUPLEX.LOG
~~~

The defaults are playback, 48000 Hz, 16-bit stereo and a 997 Hz tone.
Playback puts the same phase-continuous tone on each channel. Set the
model's capture tone to the frequency given on the command line. Device
zero is used for each selected direction. An eight-buffer ring keeps
about one second of PCM queued per direction. Each direction has its own
guest-clock start time. The program resolves `timeGetTime` at run time
and uses `GetTickCount` where it is absent. It records when each buffer
is observed complete and saves the log until streaming has stopped.

~~~text
SOAK BUFFER play|record index=N guest_ms=T due_ms=D late_ms=L bytes=B
SOAK WINDOW index=N tone_millihz=F zero_frames=Z PASS|FAIL
SOAK ERROR call=NAME mmsyserr=CODE
SOAK VERDICT PASS|FAIL threshold_ms=T target_bytes=B play_buffers=N play_late=N play_max_late_ms=L play_ms=T play_bytes=B play_clock_bytes=B record_buffers=N record_late=N record_max_late_ms=L record_ms=T record_bytes=B record_clock_bytes=B mmsyserr=CODE mm_errors=N failure=REASON
~~~

Lateness is measured from the end of the buffer's scheduled interval.
The verdict counts buffers more than 20 ms late, and reports the largest
positive lateness for each direction. `target_bytes` uses the command
duration. The `*_clock_bytes` fields use the guest-clock duration.
`mmsyserr` is the first nonzero WinMM result, with zero indicating no
WinMM error. A capture window represents one second of PCM. A Goertzel
scan around the requested tone and the crossing estimate finds the
dominant tone. `zero_frames` is the longest run of digital silence in
any channel, including a run that crosses into the current window.
Capture requires every window within 0.5 Hz and at most 1 ms of silence,
with recorded bytes within 0.5% of the guest-clock expectation.

Keep the model's counters and its playback recording beside the guest
log for tasks 5.7-R and 5.8-R. The model readings supply underrun,
overrun, bad-packet and played-frame counts, playback gap and tone
frequency, and cycle continuity. Guest readings for soak mode are owed.
