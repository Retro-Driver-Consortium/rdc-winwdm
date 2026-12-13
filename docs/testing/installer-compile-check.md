# The Explorer installer's compile check, plain and with the NDIS component

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Roadmap task 7.4. Three readings of `src/installer/desktop.nsi` by NSIS 3.11 on a Windows build host: two early compile checks whose input files were dummies (section 1), and the installer built from the images the whole build made (section 3), with the script that repeats the last one (section 4). The last is the task's build: every file it packs is a built file, and each one is read back from the installer and held to the build's file by SHA-256. None of the three is a run of the installer: nothing was installed or uninstalled in a guest, and neither the components page nor the NDIS section's steps were seen (section 5).

## 1. The early checks over dummy inputs

The first check compiled the script after the Windows 95 `PORTCLS.SYS` was placed in the kit; the second, after design record 0031's section 3.5, when the NDIS section placed each file where its loader looks. In both, every file the script packs was a small dummy file at the path the script reads, so the output installers held no driver. The build host ran NSIS 3.11, the stock stubs and plugins, not the patched i386 build `README.md` describes, and its logs and a `RESULT.txt` were kept in the lane's scratch folders, not tracked.

| Check | Inputs | Build | `makensis` exit | `SETUP.EXE` | Pages | Sections |
|---|---|---|---|---|---|---|
| First | 22 dummy files | Plain | 0 | 57,909 bytes | 4 | 1 (1 required) |
| First | 22 dummy files | `/DWITH_NDIS` | 0 | 60,560 bytes | 5 | 2 (1 required) |
| Second | 24 dummy files at the `build/` paths, the two INFs of `src/ndis` | Plain | 0 | 57,914 bytes | 4 | 1 (1 required) |
| Second | as above | `/DWITH_NDIS` | 0 | 66,034 bytes | 5 | 2 (1 required) |

The extra page and section of each NDIS build are the components page and the NDIS section, which is marked off by default (`/o`, script line 193); the installer was not shown, so the page itself was not seen. Both builds gave one warning, number 9000, that the name `SETUP.EXE` is an insecure file name because Windows loads compatibility shims into such a process; it is NSIS's general advice and the name is unchanged.

## 2. The forward-slash paths and the Windows check

The script's quoted relative paths use forward slashes, which the Linux `makensis` of `README.md`'s build reads. The Windows `makensis` does not: given the script as it stands with `-DWITH_NDIS`, it stopped with exit 1 at the welcome page's bitmap (`File: "../resources/wizard.bmp" -> no files found`, from the macro `MUI_WELCOMEPAGE_GUIINIT`, script line 25). The script keeps its paths (question 239's decision (a): the Linux build was not read, and a change that breaks it would be made blind), so a Windows check compiles a scratch copy whose quoted `../` paths are rewritten to backslashes. The repository's script was not changed for any check here, and the check of section 4 retains the forward-slash script's text.

## 3. The installer built from the build's images

### 3.1 What was run

The images were those the whole build (`src/installer/build_msvc.py`, `README.md`, "Build on Linux") made: the six NT images (`WINWDM.SYS` and the five `W1xx.SYS`), the six VMM images (`WINWDM.386` and the five `W1xx.386`), `WDMHOST.SYS`, `HOSTCTL.EXE`, `WDMWAVE.DLL`, `WAVETEST.EXE`, `WIN95/PORTCLS.SYS`, `NT3/INFO.EXE`, `NT3/NTSVC.EXE`, `WKNDIS.SYS`, `WKNDIS3.SYS`, `WKNDIS31.SYS` and `WKNDIS95.SYS`, and the two INFs `src/ndis/oemsetup.inf` and `src/ndis/wkndis95.inf`. They were staged in `src/build`, and the scratch tree the compiler ran in held a copy of the script with backslash paths (section 2), `src/resources` and `src/ndis`, and a link to `src/build`, so every file it packed was the build's own file.

| Build | Command | Exit |
|---|---|---|
| Plain | `makensis -V4 installer\desktop.nsi` | 0 |
| `/DWITH_NDIS` | `makensis -V4 -DWITH_NDIS installer\desktop.nsi` | 0 |

| Build | `SETUP.EXE` | Pages | Sections |
|---|---|---|---|
| Plain | 772,904 bytes | 4 | 1 (1 required) |
| `/DWITH_NDIS` | 816,864 bytes | 5 | 2 (1 required) |

Both gave warning 9000 of section 1. The component's page and section appear in the second build as in section 1; the components page's NDIS box and the section's steps were not seen. The sizes are of these two outputs.

### 3.2 What was packed

The plain build packs 19 files; the NDIS build packs those 19 and six more, naming `WKNDIS.SYS` twice (26 `File` lines). Each row's SHA-256 is of the payload read back from that installer, and equals the SHA-256 of the build's file of that name. The NDIS build writes `File` for `WKNDIS.SYS` in both its NT and its Windows 95 branch; the second is the same data, which the compiler reports as `0/49152 bytes` and packs once.

| File | Installed as | Bytes | SHA-256 |
|---|---|---|---|
| `build/NT3/INFO.EXE` | `INFO.EXE` | 15,872 | `6b470e98805bd56ca9af89e1c2022f36617db77f3d7dd12d815dd2d83a45cca6` |
| `build/NT3/W100.SYS` | `WINWDM.SYS` | 28,672 | `7d0307fed280f8518baf99dcb7b1430569118f2d66b3942e0e411f633cb2c2cb` |
| `build/NT3/W105.SYS` | `WINWDM.SYS` | 28,672 | `f604290fb7e7b2f60e131db1a64c928ea3814f4da4e508619c670003214ea2a8` |
| `build/NT3/W110.SYS` | `WINWDM.SYS` | 28,672 | `0ccaf531280b5935c5bfe4ba65916c874426e87bef85160f3000182348cf38c4` |
| `build/NT3/W120.SYS` | `WINWDM.SYS` | 28,672 | `a3674e345402bea4c2c9cd9281e830632da8933ec86769b68854f1df56250de3` |
| `build/NT3/W130.SYS` | `WINWDM.SYS` | 28,672 | `6770a531fae3155a84087b1b1a4849e95e209571c08e973d7da771879dfc70e1` |
| `build/NT3/WINWDM.SYS` | `WINWDM.SYS` | 28,672 | `fbbfed431abdab72c8f5fb9b5a45e514b1e3db79e91ae9d714d43941bce9ac9c` |
| `build/NT3/NTSVC.EXE` | `NTSVC.EXE` | 4,608 | `8250c822e4b187771e453cf79e9cd74c698016c5164d4108bd333fb6176d9d34` |
| `build/WDMHOST.SYS` | `WDMHOST.SYS` | 172,032 | `d4f27b18c60965eaa679ff9c081d3bec5141e298da8fa9cc7b20603595fd235f` |
| `build/HOSTCTL.EXE` | `HOSTCTL.EXE` | 37,376 | `c415b8081f2d0fe67f554bf4b7e3e7acf82a98cb628b814dea28c1af226b6a40` |
| `build/WDMWAVE.DLL` | `WDMWAVE.DLL` | 15,360 | `bd7256dfbb34c04ce410ae5d683cea2ee80d72d54d25f2739c6e4604ea428f04` |
| `build/WAVETEST.EXE` | `WAVETEST.EXE` | 13,824 | `431f775769a502122800b088910604781099f10d39d3810cec99dfad44a53f67` |
| `build/WIN3/W100.386` | `WINWDM.386` | 157,373 | `3c0806bec9726ff44babd1a1f6d484f31dad5a5a5a83028b8be46739c9109362` |
| `build/WIN3/W105.386` | `WINWDM.386` | 157,373 | `4a5c637a6e67254640362bc30b209635df4fe1e4d51147bc9a1df7d99536464b` |
| `build/WIN3/W110.386` | `WINWDM.386` | 157,373 | `db18a570ce3d121718bcd4a94555aaa1b88eff807cc5c9ff9f298a7cfa83d3b0` |
| `build/WIN3/W120.386` | `WINWDM.386` | 157,373 | `4fcd27e0e445440dbea9eac24e19607f0b3953e168f8c9cd708613441d5155fb` |
| `build/WIN3/W130.386` | `WINWDM.386` | 157,373 | `1bd4c8a26d69f18c1f4446dd80768215279884defc621927efebfd9eedb11109` |
| `build/WIN3/WINWDM.386` | `WINWDM.386` | 157,373 | `9ad6337eb6bf2146a18bf3a82d5860b9456e49b42810f5238326b0d43bd95506` |
| `build/WIN95/PORTCLS.SYS` | `PORTCLS.SYS` | 57,344 | `88b8adea37b784d8bf48fa5657591461bf04aac2b0721920abc3db40be24e36f` |

The NDIS build packs these as well:

| File | Installed as | Bytes | SHA-256 |
|---|---|---|---|
| `src/ndis/oemsetup.inf` | `NDIS\OEMSETUP.INF` | 15,837 | `b48940cf2762492166b5d609225e0ce141843e2f722c8f71fca2d6ba6872b7f0` |
| `build/WKNDIS3.SYS` | `NDIS\WKNDIS3.SYS` | 28,672 | `16f56bf825410328f7a6c79aa2cf699c5eae29750f8b74603b21860bf1752b41` |
| `build/WKNDIS31.SYS` | `NDIS\WKNDIS31.SYS` | 32,768 | `5ebf1b88ecf7ab0368a9204d009b89fb6100d594bccb8f5fb2d8ca3e42e10149` |
| `build/WKNDIS.SYS` | `WKNDIS.TMP` | 49,152 | `484166b9067bf586de80e10d5c2ae79548dcf5735d84149585a89716870f7bc2` |
| `src/ndis/wkndis95.inf` | `NDIS\WKNDIS95.INF` | 1,906 | `97f010567d775a47d838fba7356ca30ddbbc843116827cbc4b310553685985d4` |
| `build/WKNDIS95.SYS` | `NDIS\WKNDIS95.SYS` | 28,672 | `cc3d028aa06cd401ddc7c7cf9ca1b7c15692de622a33fc3bd6318a40c7997112` |

The six `W1xx` images and the six `W1xx.386` images are packed each under the target driver's name; the installer copies the one the user chooses (script lines 90 to 104). The NDIS section's `File` lines are script lines 214 to 232; its deletes are `NdisCleanup`'s (lines 249 to 268) and the uninstaller's (lines 325 to 344).

## 4. The check

`src/installer/check_nsis.py` builds and reads the two installers:

```
python src/installer/check_nsis.py --makensis <makensis.exe> [--build DIR] [--scratch DIR] [--keep]
```

It refuses a tracked script whose quoted `../` paths hold a backslash, since the Linux build needs them; on Windows it then writes the scratch copy with backslashes, and on Linux it compiles the script as it stands. The scratch folder is always one the check makes for itself: a uniquely named child of `--scratch` when that is given (or of the system's temporary folder otherwise), so files the caller keeps in `--scratch` are never removed; `--keep` leaves the child for reading, and without it the child is removed on the way out, whether the check passed or failed. It links `src/build`, `src/resources` and `src/ndis` into the scratch folder, runs `makensis -V4` on the script plain and with `/DWITH_NDIS`, writes each log to `plain.log` or `ndis.log` in the scratch folder, inflates the output's data blocks, and holds every `File` the log lists to an input of the build tree or `src/ndis` by name, size and SHA-256. A compile that fails, a packed file that does not match, or a data block it cannot read is a failure; the last line is `check_nsis: passed` and the exit 0 only then. `make nsis-check` runs it from `src`.

The run recorded here printed `plain: ... exit 0` and `ndis: ... exit 0`, `19 files, 19 matched the build` and `26 files, 26 matched the build` (the second `WKNDIS.SYS` line counted with the first copy's data), and `check_nsis: passed`, exit 0. Its logs are kept in the lane's scratch folder, not tracked.

`tests/test-check-nsis.py` is the script's host test, with the compiler stubbed: the check given a `--scratch` folder makes a uniquely named child of it, a file already in that folder survives a passing check, a failing check and `--keep`, and `cleanup` refuses a folder the check did not make:

```
python tests/test-check-nsis.py
```

`make check` runs the same suite from `src` as
`python3 ../tests/test-check-nsis.py selftest`. It also runs
`python3 qa/nsis_option_test.py selftest` against the tracked installer source.

## 5. Open

- The Linux build was not read: neither the script as it stands under the Linux `makensis`, nor the check's branch for Linux, was run. Question 239's decision (a) leaves the paths as they are until that reading is made; the Windows check rewrites only a scratch copy.
- The patched i386 NSIS build `README.md` describes was not used (stock stubs and plugins, as in section 1).
- Not read: any run of the installer or the uninstaller in a guest; the components page as shown and the NDIS box's off-by-default state; `/NDIS`; the NDIS section's branches for NT and Windows 95 and its messages; `.onInstFailed` and the rollback; the uninstaller; what the systems' network setup does with the INFs.
- The WPA supplicant component (task 6.9) has since been added. Section 6 describes its current host check; it was not part of the two earlier builds above.

## 6. Earlier WPA component host check

The check now builds `wpasetup.nsi` first and reads it back, then builds
the desktop installer plain, with `/DWITH_NDIS`, and with both
`/DWITH_NDIS /DWITH_WPA`. `--dummy` makes stand-in input images, including
`WKWPA.EXE`, `WKWPASVC.EXE` and `WPADET.EXE`, in its scratch child. The WPA
setup it compiles is then the input of the combined desktop build. It
checks all four outputs' payloads by the same reader as the earlier
checks. Earlier sections describe the earlier scripts, not a compile of
these additions.

The current commands and their outputs are recorded in `wpa-installer.md`.
The installer self-tests use a stub compiler. NSIS compiles were not run:
`check_nsis.py --dummy` reported `makensis is not installed or not on PATH`
for all four variants. No installer or uninstaller was read in a guest;
record 0036 R10 still owes that reading.

## 7. Reported-level installer payloads

On the Windows build host, make nsis-check ran with Windows makensis from
the package's built inputs. Each File entry below was read back from the
installer and matched its build input by size and SHA-256. Repeat entries
that share a packed block are counted at each File entry.

| Build | Matched File entries |
|---|---:|
| Standalone WPA | 6 of 6 |
| DESKTOP plain | 250 of 250 |
| DESKTOP with NDIS | 281 of 281 (before the 9x per-driver loader and HOSTCTL were packed) |
| DESKTOP with NDIS and WPA | 283 of 283 (before those additions; see section 9) |

The legacy target payloads here are W100, W105, W110 and W120. The installed
name is WINWDM.SYS or WINWDM.386 according to the backend. The earlier
counts and source images in section 3 belong to that earlier installer.
The combined build's hash check includes WPADET.EXE. The stock Windows
compiler was used for this compile and payload reading. Guest install
and removal remain to be read.

## 8. Reported-level page and storage host checks

On a Windows host, the DESKTOP policy harness ran 44 switch and component
cases, six add-on rollback cases and seven page cases with simulated
Windows identities. At the native defaults on Windows 98 First Edition,
98 Second Edition, Me and 2000, no optional section was selected and the
base section returned before installation. The harness used a scratch
marker at the entrance to the install body. `/WDM120` was refused on
First Edition and with `/WDM=1.20` on Windows 2000. The explicit 1.20
selection on Windows 2000 succeeded without `/WDM120`.

On simulated NT 4.0, the host settings cases verified that Setup continued
with an existing WDMHOST service at the WDM default, with a lower WDM
level, and with the approximate opt-in (with and without selecting 1.20).
The cases checked that Setup skipped both WDM registry writes, logged
that it kept the WDM settings when requested settings differed from the
default, and wrote the selected values for a newly created service.
With NDIS selected, the harness also checked that Setup skipped the
NDIS ceiling write for an existing service and wrote it for a new one.

The page probe read the radio states and captions from the controls
created by Setup, and on native hosts also read the native caption, the
disabled-option reasons and the note about native defaults. On the
Windows 95 OSR2 path, clearing the approximate opt-in cleared the 1.20
choice and page leave resolved WDM 1.00.

The NT3 C policy test used simulated NT 3.1, 3.51 and NT 4.0 version
results, including SP2, SP3 and SP6a. It verified the native caption,
defaults, availability and switch resolution.

The C storage test compiled the NT3 Setup and HOSTCTL writers and ran them
against a simulated registry under WSL. It checked the pending and service
key paths, DWORD sizes and values, preservation and clearing, invalid
pending values, and rollback on a refused write. These tests run from
`make check`. Guest wizard and live registry readings remain open.

## 9. Routed NDIS reporting gate

The Windows host policy harness ran from `make check` under WSL. It
covered 44 policy, six add-on rollback and seven page cases, including
WPA alone on Windows 98 First Edition, Second Edition, Me and 2000.
In that closed-gate run, First Edition refused the disabled NDIS
component and its 5.0 switch. The current gate offers the supplement.

With WKN51 selected, Setup offers NDIS 5.1 on Windows 98 SE, Me and 2000.
Selecting 5.1 ticks the WPA box, which can be cleared. The desktop policy
harness exercises Windows 2000 adoption on fresh install and maintenance,
including a service that has already been adopted. It models HOSTCTL's
requirement for adoption before a version write. The page cases check the
Net class instance guidance on 98 SE and Me and the return to 5.0 when
WKN51 is cleared after selecting 5.1.

With the routed WKN51 payload built, Windows makensis compiled all four
installer variants. `make nsis-check` matched 6, 250, 286 and 288 File
entries respectively for standalone WPA, plain DESKTOP, DESKTOP with
NDIS, and DESKTOP with NDIS and WPA. The NDIS builds include the 9x
per-driver loader and its HOSTCTL.
Guest installation and the resulting per-driver settings remain to be read.

## Same-version component maintenance

The DESKTOP compile check reads the plain, NDIS and NDIS/WPA editions and
the standalone WPA installer with their real build payloads. It checks the
maintenance level writes as well as the fresh-install writes.
`setup_desktop_policy_test.py` runs the DESKTOP component selection code
on the build host with seeded installed states. Its ten maintenance cases
cover retaining the installed choices, add and remove switches, implied WPA
removal, conflicts and the current level defaults. The registry and file
changes in that policy executable are stubbed.

The NT3 host test `install_maintenance_test` runs the real installer copy,
rollback and removal paths over the installer's fake disk and registry. It
reads a base install, a failed addition with the base kit kept, a successful
addition, a refusal with a translator key present, a partial removal and
retry, and version mismatch. It checks the level writes and base driver
registration through those operations. The actual NT3 release installer
was built with both optional components. Guest readings remain task 7.7-R.

## KMDF component: compile configurations

`installer/check_nsis.py` compiles `desktop.nsi` with `setup_kmdf.nsh`, plain, with NDIS, and with both NDIS and WPA. Each build uses two KMDF configurations. The combined production configuration defines `KMDF_OWN_PAIR` and packs the x86 pair and metadata. It also packs an amd64 pair when its manifest is present and packs each architecture's owner when its manifest includes one. The package target requires the x86 owner unless the lane-only override is set. The second configuration checks the build without the own payload. `check_nsis.py` also refuses a quoted `../` path in any include file, because a Windows `makensis` is given the main script with those paths converted. `--dummy` creates stand-ins for the paths named by the script, including the own pair, manifest and optional owner. These runs compile and inspect Setup. Setup's route, install and removal behaviour requires the separate runtime checks.
