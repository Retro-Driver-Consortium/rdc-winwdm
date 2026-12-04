# The supplicant's programs: host tests, altered copies and builds

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was run for design record 0036, sections 3.6 to 3.8 and 3.13 (roadmap task 6.9; questions 387 and 392), on the build host only. Nothing here was read in a guest: no window was drawn, no service was started, no pipe was opened and no network was joined by these programs. Every string they show is a draft for the maintainers.

## 1. What the programs are

`src/wpa/prog` holds `WKWPASVC.EXE`, the supplicant as a service of the account LocalSystem for NT 3.1 to 4.0 and 2000, and `WKWPA.EXE`, the window "Wireless networks". They call the supplicant only through the functions of `src/wpa/port/wkwpa.h`.

| File | Holds |
|---|---|
| `wkwpaui.c`, `wkwpaui.h` | The part that needs no window and no system call: the checks of a key (8 to 63 characters of 20h to 7Eh, or 64 hexadecimal digits; WEP in its four forms), the PMK taken once through `WkWpaPmk`, the `SET_NETWORK` commands that make a network, the allow-list of commands the service forwards, the parsers of `SCAN_RESULTS`, `LIST_NETWORKS` and `STATUS`, the wording, and the ring of the last 32 events |
| `wkwpasd.c`, `wkwpasd.h` | The security descriptor of the service's registry key and named pipe: LocalSystem and the Administrators group, full access, no other entry, built with `InitializeSecurityDescriptor`, `InitializeAcl` and `AddAccessAllowedAce` (not SDDL, which needs Windows 2000) over a table of the system's calls |
| `wkwpahost.c`, `wkwpahost.h` | The supplicant's host in a program: the library started with a monitor that fills the ring, the commands, and the request for a new address after a join (`GetInterfaceInfo` and `IpRenewAddress` of `IPHLPAPI.DLL`, found at run time; where either is missing the window is told to renew by hand) |
| `wkwpasvc.c` | `WKWPASVC.EXE`: `reg` creates the service (own process, started with the system, LocalSystem), refusing a service of the same name already there, and `HKEY_LOCAL_MACHINE\SOFTWARE\WINWDM\Supplicant` with the descriptor above (applied to a key that exists already); `unreg` stops and deletes the service; both exit 0 on success and 2 on failure, 1 for another command line; with no argument it runs as the service, serving the named pipe `\\.\pipe\WKWPA` (message mode, one instance) with the same two-entry descriptor |
| `wkwpa.c` | `WKWPA.EXE`: the window, a client of the pipe on the NT family and, on Windows 95, 98 and ME, the one program holding the supplicant (`/background`, started by `RunServices`, keeps it running with an icon in the notification area) |

The command lines `reg`, `unreg` and `/background` are what the installer calls.

## 2. What the host test holds

`src/qa/wpaprog_test.c` (built by `src/mk/wpaprog.mk`, run by `make check`) links `wkwpaui.c` and `wkwpasd.c` with a stand-in `WkWpaPmk` that checks its input as the port's does and computes the key with wpa_supplicant's own `pbkdf2_sha1` (the objects of `src/mk/wpa.mk`'s crypto list). It holds:

- the IEEE 802.11 passphrase vectors through `WkUiPskHex`, `WkWpaPmk` called exactly once for a passphrase and never for a 64-digit key;
- the key checks at every boundary, the WEP forms, and every command `WkUiBuildNetwork` makes for an open, a WEP, a WPA and a WPA2 network, hidden or not, joined automatically or not, with its refusals;
- the allow-list: each word it holds, and words with a prefix or a suffix, `TERMINATE`, `SET`, `LOG_LEVEL`, `GET_NETWORK`, an overlong command, control and non-ASCII bytes;
- the security of a scan result's flags (WPA2, WPA, a transition-mode network, an SAE-only network, 802.1X, WEP, open), and the three parsers over realistic replies, including the escapes of an SSID, a duplicate taking the strongest signal, short and empty lines, CRLF, more lines than the caller holds and SSIDs of 32 and 33 bytes;
- the texts of each state, family and failure, the ring (40 lines pushed into 32, each form of the reply) and the wiping of a buffer;
- the descriptor over a model table of the system's calls that records every call: the two SIDs, the ACL, the two entries in the order LocalSystem then Administrators with the given access and the inheritance flag, no third entry, the descriptor's DACL present and not defaulted, and each failing call (and a SID too long, and a missing member) freeing every SID once;
- that the registry names of `wkwpa.h` compose `SOFTWARE\WINWDM\Supplicant\configs\default\networks`.

`src/qa/wpaprog_alter.py` (`make wpaprog-alter`) changes one rule of `wkwpaui.c` or `wkwpasd.c` in a copy and requires the test to fail.

## 3. Results

Under WSL 2 (`gcc` 15.2.0), in the branch's `src`:

| Run | Result |
|---|---|
| `make build/wpaprog_test`, then `./build/wpaprog_test` | `wpaprog_test: 1457 checks, 0 failures` |
| `python3 qa/wpaprog_alter.py` | `28 of 28 altered copies caught` |

The programs were built with Open Watcom 2 and the run time of `src/rt` (`src/installer/build_w32.py`, `wpa_programs`), with warnings as errors, and read by `scripts/check-imports.py` against `scripts/imports/wkwpasvc.exe.allow` and `wkwpa.exe.allow`: 2 images, 0 failed (56 and 62 imports) when they were linked against a stand-in of the port's library. They are now linked with the port's library itself, `build/wpa/libwkwpa.a` (`src/mk/wpaport.mk`, `docs/testing/wpa-port.md`), and read again: 2 images, 0 failed (77 and 85 imports); the 21 and 23 rows the library adds are each a row of `scripts/imports/wpacheck.exe.allow`. Without the library `build_w32.py` builds neither program and says so.

## 4. Not run

- No guest for these (the `RunServices` start before the logon is read in the section below): the pipe, the service's start and stop, the registry key's descriptor on a real system, the window, the notification-area icon (`Shell_NotifyIconA` is looked up at run time; NT 3.1 to 3.51 have none and the window then works as a window), the renewal of addresses after a join (the design's R5) have not been read.
- `check-imports.py` does not read whether a system exports each name. Read once on the build host from the export tables of the oldest systems' DLLs (no guest): every name of `wkwpa.exe.allow` and `wkwpasvc.exe.allow` is exported by Windows NT 3.1 Workstation 3.10.511.1 (`KERNEL32.DLL` SHA-256 `640af46e83aafb1d75f6cd5de9a603fd1a9ac878e51f65586a706f6036ba156f`, `USER32.DLL` `a2908597e1cb49c8fb5a18d24206bd5c740f0b50e83d825d56e74d8ef62c27fe`, `ADVAPI32.DLL` `143285c00de713b9b95dbd8a59db8eb5cb780088e7ed79584a0cffaafc992ebc`, `GDI32.DLL` `32d1ea06e52d661cc09dce3d43fe07b1b4abadfcf9b00ef01a10271b0f5cc16b`; `HeapAlloc` and `HeapFree` forwarded to `NTDLL.DLL` there) and by Windows 95 4.00.950 (`KERNEL32.DLL` `fb1a1fd3964711aced753c6fb921023066579c792be42ec3b30da4d20f372888`, `USER32.DLL` `3ae9886657bc4ab0f761ee5554645202fbf9806d27b22c2f4edb2c8621f235f2`, `ADVAPI32.DLL` `3f5fa2a030f5c6d4f047658efded2bb5db83d433116f642e1ab00ef85d4a7acd`, `GDI32.DLL` `94047c1c14c974ce57dd380195ea031a201aef786c903827ad9e34b9ee608d13`); no name is imported by ordinal. That reading was of the programs linked against the stand-in of the port's library; the rows the library added since are rows of `scripts/imports/wpacheck.exe.allow`, read the same way (`docs/testing/wpa-port.md`, section 5).
- The window's handling of a service that stops while it is open, and of a second launch while the first is starting, is written and not exercised.
- Windows 95 RTM's `GetStockObject(DEFAULT_GUI_FONT)` and NT 3.1's lack of it are handled by a fall back to the system font and are not read.
- The programs are linked with the port's library, but the supplicant has not been run by them: `wpaprog_test` runs their parts against its own stand-ins, and no guest has run them.

## Start-up and shutdown fixes (record 0078)

Record 0078, commits `a228537c` (product code), `c16ea9ee` (gates and tests) and the review fixes after them (the shutdown re-entry, icon cleanup, deferred window destruction and `WPACHECK.EXE` probe). Host, WSL 2 with binutils, in `src`, at the final commit:

| Run | Result |
|---|---|
| `wpaprog_test` | 1497 checks, 0 failures |
| client (tray, shutdown and shell-injected message scenarios), service and random host tests | pass |
| `python3 qa/wpaprog_alter.py` | 29 of 29 altered copies caught |
| `installer/check_i386.py` over the build folder (now also run by `build_wpalib.py` on `WPACHECK.EXE` after its link) | 72 artifacts passed; it rejects the earlier binaries' `sub $0x1000+,%esp` |
| `scripts/check-imports.py` on `WKWPA.EXE`, `WKWPASVC.EXE`, `WPACHECK.EXE` | 3 images, 0 failed (85, 80 and 47 imports); the first `WKWPA.EXE` of the lane fails it (`SetConsoleCtrlHandler`) |
| `check-text`, `check-lists`, `check_nsis` | pass (`check_nsis`: 322 files) |

Guest readings of the final kit (`SETUP.EXE` SHA-256 `c5cc86574da2bda8bc524344a3b5fe1f4b68e4fc2b5c3df9f7a1f2340e588a82`, with `WKWPA.EXE` `0a49373f890d9c5946b0b3c2c0fbbfba8a8318159521daac0d903c489ee786aa`, `WKWPASVC.EXE` `a02e3eae764419d29a768ad486eecf28212ecc7ce82d73d68eb43d6825e607df`, `WPACHECK.EXE` `79be4669a2798e16078a23cee6cb02d81930cd73482cf03711eb66375687f67c`; the WPA and NDIS installer variant, every component ticked, WPA included). Each run: install, Setup's reboot ("Reboot now"), seven restarts, a screenshot and Alt-D (Details of a fault dialog) at each of the 8 boots, then `WKWPA.EXE` started by hand. Judged from the screenshots:

| Job | System | Boots | Result |
|---|---|---|---|
| `wkwpa98-fix3-w98` (exit 0) | Windows 98 SE | 8 | no "illegal operation" dialog, no "Wkwpa" taskbar button, the notification-area icon present at each boot; started by hand, the "Wireless networks" window opens |
| `wkwpa98-fix3-me` (exit 0) | Windows Me | 8 | the same |
| `wkwpa98-fix3-w95` (exit 0) | Windows 95 OSR2 | 8 | no dialog and no taskbar button; the icon is present at boots 2 to 8 (the shot of boot 1 was taken as the desktop came up, before the icon); the window opens and says the NDIS layer is not running (no adapter, no door) |

An earlier kit (`SETUP.EXE` `8a40960a2608804c96decb2ab5f4ab6f1ea6827a5defaf1eca710d958ca7dc47`, commits `a228537c` and `c16ea9ee` only) was read the same way on 98 SE and Me (`wkwpa98-fix-w98-r`, `wkwpa98-fix-me-r`: 8 boots each, no dialog, icon present, window opens). The final kit differs by the review fixes: icon cleanup separate from the retry state, the window destroyed only after an in-flight tray add unwinds and the delete was tried, a `Closing` recheck after every synchronous shell call, `WM_CLOSE`, `WM_COMMAND`, `MSG_OPEN` and `MSG_TRAY` idle once shutdown has begun, and a `WPACHECK.EXE` probe without a page-sized stack local.

The dialog was seen once before the fix and not reproduced without it (record 0078, issue 0007), so these readings show that the fixed start path works in the window where it was seen, not that the fault is gone; the cause is not confirmed.

## Pipe authentication, service lifecycle and i386 checks

Design record 0075. On the Ubuntu WSL build host, the WPA program, client and service tests exercised the unaltered code. The client model rejected missing security APIs and non-LocalSystem owners before I/O, and checked that the query and transaction used the same handle. The service model recovered after the diagnostic interval and timed out at the final deadline. It also exercised permanent listener failure, early worker exit, pipe and trace cleanup before the single STOPPED report, and process exit with live handles intact after join timeouts.

The program test passed 1457 checks. The altered-copy run caught all 70 changes (36 service, 5 client, and 29 program and descriptor).

The i386 test accepted a baseline COFF object and rejected a CMOV object and an archive containing it. The WPA archive build passed the disassembly guard before publishing the archive. Linking the two WPA programs with Open Watcom ran the folder check over 71 artifacts. Both program import lists matched. To repeat the folder check, run `python src/installer/check_i386.py src/build`.

A single Windows build-host smoke test queried the same pipe owner from both ends and transacted PING on the client handle using the individual client access rights. The target NT 3.51 and 4.0 exports were checked against their export lists. Guest readings are owed for the service owner, first-instance flag behavior and restart.

## Service trace path

WKWPASVC writes %SystemRoot%\WPASVC.LOG using the directory returned by GetWindowsDirectoryA. The service host test exercised a nondefault Windows directory, a drive root, directory lookup failure, and paths at and beyond the buffer boundary. The service, client, random source and program tests passed under native MinGW. The program test passed 1457 checks, and the altered-copy run caught all 104 changes (39 service, 5 client, 31 random source and 29 program and descriptor).

The Open Watcom service build imported GetWindowsDirectoryA, and both WPA executable import lists matched. The NT 3.1 Workstation KERNEL32.DLL identified in section 4 exports GetWindowsDirectoryA.

## Legacy random fallback

In the existing NT 3.51 WPA2 emulator evidence (`wwlan5-nt351-wpa-wpa2-6`, `auth.log` and `floppy/WPA5.TXT`), the authenticator logged association, EAPOL message 1 and a reason 3 disconnect 22 ms after that message. The NT 3.51 export lists contain QueryPerformanceCounter in KERNEL32 and lack the three CryptoAPI entry points in ADVAPI32. The previous port returned an error when those exports were absent, which prevents the supplicant from generating its SNonce.

The initial fallback passed the random-source host test and 14 altered copies under Ubuntu WSL. The program, client, service, port and handshake host tests also passed on that build.

The targeted WPA archive build and the Open Watcom links for WKWPASVC.EXE and WKWPA.EXE passed `src/installer/check_i386.py`. Both programs matched their existing import allow-lists. The NT 3.51 export comparison found all 80 service imports and all 84 GUI imports.

The current host test uses fake Win32 APIs and the port's SHA-256 and HMAC. It checks all incomplete CryptoAPI export sets, retry after DLL and provider failures, gross clock failures, repeated seed input with post-update output checks, an injected error after an output block, state erasure on failure and restart, and the service trace and optional debug log sinks. The debug log retains text diagnostics and drops binary dumps including keys and SNonce bytes.

WSL returned `Wsl/Service/CreateInstance/E_ACCESSDENIED` for the current run. Native MinGW-w64 GCC 16.1.0 ran the same host test sources and altered-copy driver with a native assertion handler and `os_memdup` shim for the harness. The unaltered program test passed 1457 checks. The client, service and random-source tests passed, and the driver caught all 102 altered copies (29 program and descriptor, 5 client, 37 service and 31 random-source).

A separate native `-m32 -march=i386` build passed the instruction and undefined-name checks for the 68-object WPA archive. The native headers imported `InterlockedExchange` in the GUI link. A build-only inline exchange shim reproduced the header behavior of the existing i386 build. With that shim, both Open Watcom links passed the i386 guard and matched their existing import lists (80 service and 84 GUI imports).

NT 3.x and Windows 95 without CryptoAPI use this fallback. Its estimated strength is zero credited bits. Timing jitter has no demonstrated unpredictability and does not qualify as an SP 800-90B entropy source. Backtracking resistance and compromise recovery are separate properties. Recovery after state compromise is not guaranteed. A VM snapshot or clone can replay the generator when timing inputs repeat. This is a real exposure on emulators. Guest trace, WPA2 completion, latency and timing measurements remain owed. See [design record 0076](../design/0076-wpa-legacy-random.md).
