# 0170 - RDC WinWDM Info on every system the kit installs on

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed as revised (independent review of the four-tab revision, with its findings addressed). Implemented on `wt/infoall`. Guest readings are partly recorded in [Info readings on every system](../testing/info-every-system-readings.md).
The Adopt and Release amendment in section 12 is implemented. Its
display wording awaits the maintainers' approval and its guest readings
are owed. The Audio page amendment in section 14 is proposed, from record
0181.

Roadmap: v1.4, ship-if-ready (not a gate). It extends record [0031](0031-desktop-installer-components.md) (the desktop installer's components, among them Info) and amends record [0145](0145-shipped-log-collector.md) with validated read-only fields for driver and KMDF details.

## 1. What changes

The maintainers' decision (maintainers: "show details on like what drivers are using it"): RDC WinWDM Info (`INFO.EXE`, Start menu, RDC WinWDM, RDC WinWDM Info) appears on every system the kit installs on: Windows 95, 98 First Edition, 98 Second Edition, Me, NT 3.x and 4.0, 2000, XP and Server 2003, including the x64 editions.

Today:

- Setup installs `INFO.EXE` and its Start menu shortcut only where `$NativeWdm` is empty (Windows 95 and NT 3.x and 4.0), at the places named in section 7.
- Info (`src/gui/gui.c` built with `WK_INFO`, `src/gui/probe.c`, `src/gui/vendor.c`) shows one page: "Driver information", the active WDM target of the kernel driver (`WINWDM.386`, `WINWDM.SYS`), or "Kernel driver unavailable". Its Drivers menu loads and unloads a vendor SYS and, on NT 3.1 to 4.0, shows the WDM driver host's devices and log tail. It reads no registry.

On a system with its own WDM (98 First Edition and later, 2000, XP, 2003) there is no kernel driver of ours to ask, so the page would only say "Kernel driver unavailable". There Info describes the WDM drivers RDC WinWDM serves, its KMDF framework and the available logs. This record gives Info a second view for those systems and keeps the old page on 95 and NT 3.x and 4.0. The native view displays read-only diagnostics, with the Drivers actions in section 12 on Windows 2000, XP and Server 2003.

What stays: the kernel-target page on 95 and NT 3.x and 4.0, the Drivers menu there, the window class `WINWDM Info` (Uninstall closes it by that name), Refresh and Close, the 16-colour palette, the icons.

### 1.1 Release scope

The maintainers decided that v1.4 keeps WDM and KMDF and removes NDIS
and the WPA supplicant. Info still accepts older Format 1 reports and
ignores their NDIS, WPA and network adoption rows, including conversion
and route fields and the network Setup log tail.

## 2. What Info reads

Info runs the kit's collector (record 0145) and displays selected fields.
The collector already validates WDM supplement adoption markers
(`WkW120Image`) and distinguishes current bindings from stale or pending
ones. It also reads native KMDF decisions and ownership under
`Control\WkWdf` and `Software\WINWDM\KmdfRegistration`, the kit's ARP
keys, SYSTEM.INI on 9x, the event rings, saved `WINWDM.LOG` and
`WINWDM.OLD`, and the Setup log. Reusing these readers retains the
collector's WOW64 handling (section 5) and adds no static imports
to Info (section 6).

Info finds the installed `HOSTCTL.EXE` beside itself in `$INSTDIR`. Setup
installs that root copy with no component ticked, including on 98 and Me
(`docs/using/log-collect.md`). For each collection, Info creates a private
per-run folder in the caller's %TEMP% with `CreateDirectoryA`, retrying a
name collision with a fresh name. It passes a nonexistent
`FOLDER\REPORT.TXT` as the destination. The command line quotes both the
full path to HOSTCTL.EXE and the full report path, including in profile
paths with spaces. On NT the folder inherits the caller's profile Temp
permissions. The collector creates an exclusive sibling in the folder,
closes the complete report and publishes it with `MoveFileA`. It refuses
an existing destination, including one that appears during publication.

Start the collector with `DETACHED_PROCESS` and
`STARTF_USESHOWWINDOW`/`SW_HIDE`. Poll the process with a `WM_TIMER` and
a zero-timeout wait so the window keeps painting and answering messages.
While collecting, show "Collecting..." and a wait cursor, disable Refresh
and offer Cancel. On timeout or Cancel, terminate the child with
`TerminateProcess` and use the timer to observe its exit before
cleaning up. During collection, handle `WM_CLOSE` by calling
`TerminateProcess` and waiting up to about 500 ms with the resolved
`WaitForSingleObject`. If the child exits, clean up and destroy the
window. If the wait ends without observing the child's exit, close the
handles, destroy the window and leave the folder for the startup sweep.
Start with a provisional two-minute limit and set the shipping limit
from the Windows 98 SE TCG reading in section 9.

After exit 0, open the report with `GENERIC_READ`, `OPEN_EXISTING` and
`FILE_SHARE_READ` only. Check its header before displaying any data.
Other exits, missing HOSTCTL, a timeout or an unreadable report get a
notice (section 4). Cancel returns to the previous view. After every
completed run, close the handles and delete the report, any leftover
collector sibling (`W???????.TMP`, with seven hex digits), Info's per-run
marker file and the folder. At native view startup also remove stale
folders of Info's dedicated name pattern from the caller's Temp.
Skip active runs and folders containing unexpected files or directory
links. Keep an exclusive per-run marker open for the life of
a collection so another Info instance can distinguish an active run
from a stale one. Sweep only folders old enough to exclude a run that
is still creating its marker. Delete only the known files and remove the
folder when empty. Each Refresh collects again.

Accept the exact header `RDC WinWDM diagnostic report` and `Format=1`.
A different version gets the unsupported-format notice in section 4.
Read at most 1 MiB of printable ASCII CRLF report text. Use fields
from the header, `[Event log rings]` and `[Install/config snapshot]`.
For each `SOURCE.FIELD=VALUE`, match the whole key against a table,
allowing a decimal ordinal only at a declared position. Dots occur in
both labels and field names (`KMDF.Boot.Framework`,
`KMDF.Boot.Decision` and `WDM.Adoption.0.Stub.File`). Group records by
the full source label, including its ordinal. Accept sparse ordinals
and skip unknown Format 1 keys and sections. Treat
`not available: REASON` as an omission, keeping the reason for notices.

### 2.1 Which lines feed which view

| View | Lines used |
| --- | --- |
| Summary | Header `CollectorVersion` and `SystemVersion`; WDM level values from `WdmKit.Control` and `SYSTEM.INI`; WDM components from `WdmKit`; current WDM drivers, KMDF state and available logs |
| Drivers | `WDM.Adoption.N`, grouped by validated vendor `File`, with `Binding` and version where available |
| KMDF | `KMDF.KitVersion`, `KMDF.Ownership`, `KMDF.Route`, `KMDF.PendingRoute`, `KMDF.Boot.Decision`, configured and boot framework image lines, and `Binding`, `File`, `Kmdf` and `Framework` from `WDM.Adoption.N` |
| Logs | `[Event log rings]` (the running provider's ring, `WINWDM.LOG`, `WINWDM.OLD`) and the `WINWDM-SETUP.LOG` tail |

Use `Binding` to determine whether a WDM adoption is current.

### 2.2 What is shown and what is not

Info displays the collector's validated output. Record 0145's privacy
rules apply. Driver file leaves come from validated WDM adoption
markers. Info omits full paths and raw registry values.

## 3. The user interface

The old page and its Drivers menu stay on Windows 95 and NT 3.x and 4.0.
The native view (section 3.3) uses a window of the same size and style:

- The heading "RDC WinWDM on this system" and a line reflecting the installed components (section 3.2).
- A row of four tab buttons: **Summary**, **Drivers**, **KMDF**, **Logs**. Use BUTTON windows with `BS_AUTORADIOBUTTON | BS_PUSHLIKE` and `WS_GROUP` on the first button. Use a read-only multi-line EDIT control with a scroll bar and fixed-pitch font below the row. These controls need no COMCTL32 import.
- **Refresh** and **Close** at the bottom, with **Cancel** available during collection. The native view has no Drivers menu. Load SYS and Unload SYS, including the existing command-line entry points, remain on the old-page systems.
- Keep the existing resize policy and size the edit control with `WM_SIZE`. On 9x, cap each rendered view at about 60 KB including the truncation notice. Retain the newest complete lines when the view exceeds the cap and show "For the full report, run HOSTCTL log collect REPORT.TXT."

### 3.1 What each tab shows

The maintainers' coordinator selected the views and wording approach in
section 11. The display strings below give the wording for implementation.

**Summary.** Show the kit version from `CollectorVersion`, the system
from `SystemVersion`, and the configured WDM level and approximation
setting from `WdmKit.Control` and `SYSTEM.INI` where present. Show
`WdmKit.Wdm120Supplement` and `WdmKit.Wdm600Files` where recorded.
Show the current driver count, KMDF state and available log sources.
Below "The drivers listed here use RDC WinWDM", show up to eight current
entries with the vendor file leaf and framework where available.

**Drivers.** Show WDM 1.20 adoptions with the validated vendor file
leaf, available version and binding state. For stale or pending
bindings show "installed, not adopted yet".

**KMDF.** Show the kit's framework version and ownership ("installed
by Setup" when recorded, or the collector's omission), configured
route, boot decision and available framework images and hashes.
"Used by:" lists the validated vendor file leaves of current
WDM 1.20 adoptions with `Kmdf=1` and `Framework=own`. This describes current adoption and
framework routing. Where the report establishes Microsoft's route, say
"Microsoft's framework is used" separately from the own client list.
On XP x64 and Server 2003 x64, show the pending own-framework
selection for the next boot when the report gives it.

**Logs.** Show the event rings and Setup log tails in report order,
most recent last within each log, with omission lines kept. Explain that
Setup logs come from the caller's own %TEMP%, so logs from Setup run as
another user may be unavailable. Show "To attach this to a field report,
run HOSTCTL log collect REPORT.TXT."

### 3.2 The line on each system

| System | Summary line and optional component details |
| --- | --- |
| 98 First Edition | "Windows 98 First Edition runs WDM drivers itself." |
| 98 Second Edition, Me, 2000, XP, Server 2003 (x86, x64) | "This system runs WDM drivers itself." Describe the installed KMDF framework where recorded. |

Show the WDM 1.20 supplement and WDM 6.00 files where installed. If no
optional component is installed, append "No optional component is
installed." On 98 First Edition, KMDF says "KMDF framework (optional)
is not offered on Windows 98 First Edition." Describe the WKW120 ring
there only with the WDM 1.20 option and show any unavailable source as
such.

### 3.3 Which view a system gets

Use the same version split as Setup's `$NativeWdm` table in
`src/installer/setup_level_data.nsh`. Windows 95 (9x 4.0) and NT before
5.0 always get the old page, with the existing live line or "Kernel
driver unavailable." Windows 98 First Edition, 98 Second Edition, Me
and NT 5.x always get the native view. The kernel device open is only a
live-status probe on the old page. A leftover WDMKIT on an upgraded
Windows 98 has no effect on view selection.

## 4. When nothing is installed

- Drivers says "None." when there are no driver entries. Where the
  KMDF component is offered but absent, say "KMDF framework (optional)
  was not installed by Setup."
- On a base-only install Summary shows the version and level where available, with "No optional component is installed."
- Keep the collector's omission lines for unavailable logs or individual fields. If any recognized field says "not available: access denied", including `KMDF.Ownership`, show "Run RDC WinWDM Info as an administrator to see the unavailable details."
- Missing HOSTCTL, incomplete API resolution, a timeout, an unreadable report or another collection failure shows "RDC WinWDM could not collect its state (reason)." Include the exit code when available. Refresh retries.
- An unsupported report format shows "This Info does not know report format N. Save the report with HOSTCTL log collect." A missing or malformed header uses the collection failure notice.

## 5. x64: is a 32-bit Info under WOW64 enough?

The 32-bit NT3 build of `INFO.EXE` starts the 32-bit
`$INSTDIR\HOSTCTL.EXE` under WOW64. The installed root
(`%WINDIR%\WINWDM` by default) and the caller's profile Temp are outside
redirected system folders. The collector uses `GetNativeSystemInfo` in
`machineInit` and uses `KEY_WOW64_64KEY` (`HC_NATIVE_VIEW`) through
`keyOpen` for native registry reads. The desktop uninstall
record is read in the 32-bit view first, with native fallback. The
KMDF Setup record uses `HC_KMDF_VIEW_32`. SYSTEM is shared across views.
For native `System32\Drivers` files, `openRegular` disables and reverts
WOW64 file redirection, failing closed if it cannot do both.

The x64 host fixture and guest leg compare the report's KMDF block with
`HOSTCTL kmdf status`. A future 64-bit-only source belongs in HOSTCTL's
read-only collector. The single x86 Info build serves x64 as well.

## 6. NT 3.1: no new imports

Keep `scripts/imports/nt3-info.exe.allow` unchanged. Select the view
with the version APIs in the old import set or with the existing
run-time `GetVersionExA` pattern in `gui.c` and its `GetVersion`
fallback. NT 3.x and 4.0 always take the old page and never initialize
the native runner.

Resolve the complete native-view API set once at startup with
`GetModuleHandleA` and `GetProcAddress` where the name is absent from
the allow list:

- KERNEL32: `GetModuleFileNameA`, `GetTempPathA`, `CreateDirectoryA`,
  `RemoveDirectoryA`, `FindFirstFileA`, `FindNextFileA`, `FindClose`,
  `GetSystemTimeAsFileTime`, `CreateProcessA`,
  `WaitForSingleObject`, `GetExitCodeProcess`, `TerminateProcess`,
  `ReadFile` and `DeleteFileA`. Reuse the existing imports for file
  opens, attributes, handle closing and tick counts.
- USER32: `SetTimer`, `KillTimer`, `SendMessageA` and `SetCursor`.
  Reuse the existing `EnableWindow`, `LoadCursorA` and `SetWindowTextA`
  imports.

If any required name is absent, show the collection failure notice and
start no collection. Keep the check on the linked image in section 9.

The native view is `_WIN32` code in the single `NT3/INFO.EXE` build.
Record 0153 embeds that same image in each NSIS level's Setup. The loose
Win32 `INFO.EXE` is shipped only in `nt3-4\` for the NT 3.x wizard.
The Windows 3.x Win16 Info stays as it is.

## 7. Setup and Uninstall

The DESKTOP Setup sites are in `src/installer/desktop.nsi`. The NT 3.x
Program Manager wizard already installs the loose Win32 Info.

1. **Stage the file.** Stage `File "../build/NT3/INFO.EXE"` in the shared
   base extraction to `$INSTDIR` with the existing failure handling.
   Keep the root HOSTCTL alongside it for collection, including native
   base installs with all optional components off.
2. **Flush on 9x.** Move the fresh-install `FlushSetupPath` for
   `$INSTDIR\INFO.EXE` (around line 1707) outside its `$NativeWdm` test.
   The other 95 file flushes stay in their existing branches.
3. **Shortcuts.** Drop the `$NativeWdm` tests at both
   `CreateShortcut ... "RDC WinWDM Info.lnk"` sites (around lines 1583
   and 1921). Use the converter's group and shell context, all-users
   on NT and current-user on 9x. Drop the `$NativeWdm` test in
   `RetireLegacyStartMenu` (around line 1346). Keep the owned-target
   check on the all-users shortcut and preserve the current-user
   shortcut on 98/Me when an all-users copy exists.
4. **Desktop-shortcut checks.** Keep the two Setup aborts for existing
   "WINWDM Info" and "RDC WinWDM Info" desktop shortcuts and the
   maintainers' "No desktop shortcuts" decision.
5. **Maintenance, upgrade, repair.** In the tool staging block (around
   lines 1555-1583), extract `INFO.EXE` to `$INSTDIR` beside HOSTCTL and
   both converter files. Handle extraction errors with
   `MaintenanceFailed` and flush the staged Info file on 9x before
   creating the shortcut, using the maintenance failure path on error.
   A native v1.3 install upgraded via matching receipt maintenance, or
   via repair, must end with both the file and the shortcut.
   Before changing the kit, Setup closes Info and tries to open the
   installed executable for append. The process can still hold the
   image after the window closes, so Setup makes up to 20 attempts
   with 250 ms between them before logging and refusing the update.
6. **Uninstall and rollback.** Keep the existing `failed:` cleanup.
   Add `Delete /REBOOTOK "$INSTDIR\INFO.EXE"` to `FinishNativeAddon`
   (around lines 6147-6185) before removing the install folder when no
   native add-on was installed. Uninstall already removes Info and
   its shortcuts, attempts `WM_CLOSE` on class `WINWDM Info` through
   `close_info` with a one-second send timeout, and retries an in-use
   `INFO.EXE` with `/REBOOTOK`. The close path in section 2 bounds
   the child wait to leave time for cleanup and window destruction
   within that send timeout. The uninstaller's
   driver operations use `HOST\HOSTCTL.EXE`; Info uses the root
   `HOSTCTL.EXE`, whose existing `/REBOOTOK` delete covers a lingering
   process.
7. **Checks.** Update `src/installer/check_nsis.py` and
   `src/qa/setup_desktop_policy_test.py` for staging and the shortcut on
   every level, including maintenance, the 9x flush, shortcut retirement
   and rollback. Update the per-system tables in `docs/using/install.md`.

When rebasing the implementation onto wwlayout (record 0153), update
the `../build/NT3/INFO.EXE` row in `src/installer/levels-payload.json`
from `95`, `NT4` to `95`, `98ME`, `NT4`, `NT5X86`, `NT5X64`.
Keep the corresponding NSIS payload blocks consistent with that row.
Place the maintenance block's `File "../build/NT3/INFO.EXE"` outside
the `!ifdef L95` and `!ifdef LNT4` guards so all five levels stage it.
Each level's Setup embeds the one NT3 build. Loose Win32 `INFO.EXE`
is only in `nt3-4\`.

## 8. Documents and screenshots

`docs/using/install.md`:

- Replace first-install step 5 with numbered instructions for every
  family (maintainers: "Numbered steps with screenshots"). Use Program
  Manager on NT 3.x and Start, Programs, RDC WinWDM, RDC WinWDM Info on
  Explorer systems. On 98 FE, 98 SE, Me, 2000, XP and 2003, show how to
  choose Summary, Drivers, KMDF and Logs and explain
  what each shows. Give each step a screenshot.
- Update the installer and component tables to show Info on every
  system supported by the Win32 kit. Describe the old diagnostic image
  page and the native view's summary, driver, KMDF and log information.

Point `docs/using/inf-converter.md` to Info for WDM drivers that use
RDC WinWDM. In `docs/using/log-collect.md`, describe the WDM and KMDF
details and log excerpts Info displays from the report.

Capture `docs/images/usage/info-<system>-<view>.png` for the four native
tabs, including a base-only Summary and Drivers with a WDM adoption.
Keep the existing 95 OSR2, NT 3.51 and NT 4.0 captures if the old page
is unchanged.

Mask user names by blanking the relevant PNG region. Cover titles and
paths, the "Log Off <user>" item on 98/Me with profiles, 2000 and XP,
and the XP Start menu user header. Check every capture for user names,
host names and network names. Ensure Logs captures have no dates or
times, including in Setup log lines. Use final-kit guest captures for
shipped images.

## 9. How it is tested

Host tests (`src/qa`, `make check`), written with the code:

- Parser fixtures cover each section 2.1 line shape, the exact header,
  missing or malformed header, unsupported format, unknown Format 1
  lines, dotted source and field names, sparse WDM adoption ordinals
  and grouping by full label. Include current and stale WDM adoptions,
  omissions including access denied, overlong lines, a truncated report
  at the cap, bare CR or LF endings and a missing section. Check that
  stale entries with `File` stay stale and that "Used by:" includes
  only current WDM adoptions with `Kmdf=1` and `Framework=own`.
  Check that old Format 1 reports still parse and their removed rows
  do not affect the four views. Assert view output and bounded reads.
- Check the version split with and without the kernel device. Windows
  95 and NT 4.0 without the device show the old page with "Kernel driver
  unavailable." With the device they show the old live page. NT 3.1,
  3.50 and 3.51 also take the old page. 98 FE, 98 SE and Me take the
  native view even with a leftover device. 2000, XP and 2003 take the
  native view, including the supported x64 editions.
- Use a fake process and file layer to check collision handling, quoted
  paths with spaces, the nonexistent destination, detached launch,
  exit 0 on publication, exit 2 on an existing destination, including
  the publish race, exit 1 on another save failure, wrong arguments,
  missing HOSTCTL or API,
  unreadable report and read-only sharing. Test responsive polling,
  timeout, Cancel and `WM_CLOSE` during collection. Verify termination
  before cleanup, removal of the report, leftover sibling and marker,
  window destruction after the bounded close wait, and deferral to
  the startup sweep when the child is still running. Check that the
  sweep preserves active runs.
- Render oversized views on 9x in a host fixture. Check that each
  remains within about 60 KB including the notice, retains newest
  complete lines and points to `HOSTCTL log collect` for the full report.
- `src/qa/native_adopt_test.c` covers the system split, service-name
  validation, in-use parsing, case-insensitive membership, disabled
  states, exit-code meanings and restart detection.
  `src/qa/native_collect_test.c` checks the three WDM command lines,
  quoting, output capture, exit codes, launch failure and cleanup,
  including that a write command survives Cancel, timeout or closing
  Info.
- Run `check-imports.py` with the unchanged Info allow list on the
  linked image built by `src/installer/build_w32.py`. Check the Setup
  rules in section 7 with `check_nsis.py` and
  `setup_desktop_policy_test.py`. Run the Setup tests that open
  windows at the lane's build and guest verification stage.

Guest readings (emulator, single, with the corresponding
`HOSTCTL log collect` text beside the Info screenshot):

- 98 First Edition with a base installation and with the WDM 1.20
  option. Check the native view, the KMDF availability notice, Drivers
  and the WKW120 log availability.
- On 98 Second Edition under TCG, record collection time with the
  installed WDM and KMDF components and set the shipping limit with
  margin. Check Refresh, Cancel and that collection opens no visible
  console.
- On x64 compare the report's KMDF block with `HOSTCTL kmdf status`.
  Where a WDM adoption uses KMDF, compare its framework field with
  the selected KMDF route and check the "Used by:" list.
- A native base install with no optional components and a 2000 or XP
  non-administrator session. Check the general administrator hint
  on a denied source, including KMDF ownership where denied, and the
  caller's Temp explanation when Setup ran as another user.
- On Windows XP and 2000, run the Adopt and Release guest legs in
  section 12. Retake the Info captures from a kit with the buttons.
- Regressions on 95, NT 4.0 and NT 3.51. On 95 or NT 4.0 also open
  Info before restart or with the host unloaded. Expect the old page
  with "Kernel driver unavailable."
- Upgrade a native v1.3 install through maintenance with a matching
  receipt. Check that `INFO.EXE` and the Start menu shortcut both
  exist afterwards and the shortcut opens Info.
- On 98 SE, check that maintenance with Info open stops before writing.
- Uninstall on 98 SE with Info collecting. Check prompt handling of
  `WM_CLOSE` within Uninstall's one-second timeout, child exit and
  folder cleanup or deferral to the startup sweep, removal of the
  shortcut and files, and the `/REBOOTOK` fallback if a file is still
  in use.

Record the system, kit hash and observed outcome for each run.

## 10. Risks and open points

- **Collection time.** The collector can hash several images of up to
  64 MiB each. Until the slow 98 SE TCG reading sets the shipping
  limit, use the provisional two-minute bound with responsive polling
  and Cancel.
- **Concurrent changes.** A collection that overlaps running Setup
  or a HOSTCTL transaction can show "stale or pending". Refresh after
  the transaction finishes to collect the next snapshot.

## 11. Decided

- Info is installed and shortcut-ed on every system the kit installs on (maintainers: "RDC WinWDM Info appears on every system the kit installs on"; ship-if-ready for v1.4, not a gate).
- The native view shows the WDM drivers RDC WinWDM serves, the own KMDF and its users, and the logs (maintainers: "show details on like what drivers are using it").
- No date, host name or network name in any shipped text or screenshot; the user's name masked in screenshots.
- The maintainers' coordinator chose a tab row. Under section 1.1 the
  tabs are Summary, Drivers, KMDF and Logs. Drivers covers WDM 1.20
  adoptions.
- The coordinator chose component-based wording for 98 First Edition.
  KMDF is unavailable there and WKW120 ring output depends on the
  WDM 1.20 option.
- The coordinator chose one private per-run folder under the caller's
  Temp, created with `CreateDirectoryA`, with a nonexistent
  `REPORT.TXT` destination. Quote both paths, open the completed
  report with `FILE_SHARE_READ`, validate the header and remove the
  report, leftover sibling, marker and folder after a completed run.
  Sweep stale folders of Info's naming pattern at startup.
- The coordinator chose the same version split as Setup's
  `$NativeWdm` table. Windows 95 and NT before 5.0 always get the old
  page and its live or unavailable line. The 98 family, Me and NT
  5.x get the native view, independently of the kernel device.
- The coordinator approved the amendment to record 0145. The collector
  reports a stale WDM adoption's validated marker leaf and emits `Kmdf=1`
  only for a current adoption whose vendor image imports
  `WDFLDR.SYS`. It projects `Framework` from record 0101's route rules
  or emits the fixed omission in record 0145. "Used by:" lists current
  WDM adoptions with `Kmdf=1` and `Framework=own`. Use `CollectorVersion`
  for the kit version.
- The coordinator approved the Setup plan in section 7, including
  maintenance staging and the 9x flush, both shortcut sites,
  `RetireLegacyStartMenu`, native add-on rollback, and the wwlayout
  payload row for `95`, `98ME`, `NT4`, `NT5X86` and `NT5X64`.
  The level Setups embed the single NT3 Info build.
- The coordinator chose responsive timer polling with termination and
  cleanup on timeout and Cancel, a bounded close wait with cleanup
  or deferral to the startup sweep, detached launch with a hidden
  startup window, and a 9x display cap. The complete native API
  resolver is all-or-nothing and the static allow list stays unchanged.
- The coordinator chose whole-key parsing of Format 1 with full labels,
  sparse ordinals and explicit omissions. Any access-denied omission
  in a recognized field gets the administrator hint. Logs explains
  the caller's Temp, and the native view offers no Drivers menu.

## 12. Amendment - Adopt and Release inside Info

Use the Drivers tab to put an installed driver service under the WDM
supplement or return it to its original configuration. The controls
are available only on Windows 2000, XP and Server 2003, on x86 and
x64 where those editions exist. Open Info from its existing Start
menu entry. There is no separate Start menu shortcut for either action.

The editable **Service name** drop-down lists services reported by
`HOSTCTL wdm120 inuse`. Select a service already adopted to release
it, or type an installed service name to adopt it. Info reads the
list at startup, on Refresh and after either action, preserving the
current field text. Membership is case-insensitive.

| Conditions on the Drivers tab | Adopt | Release |
| --- | --- | --- |
| Administrator, idle, readable list and valid name absent from the list | Enabled | Disabled |
| Administrator, idle, readable list and valid name on the list | Disabled | Enabled |
| Non-administrator, busy, list unreadable, or empty or invalid name | Disabled | Disabled |

Administrator rights are required. Info checks membership in the
local Administrators group in its effective token. For other callers
the field and both buttons are disabled and the administrator note
is shown. The field is also disabled while Info is busy. An idle
administrator gets the list notice when the list cannot be read.

Info launches the installed `HOSTCTL.EXE` beside `INFO.EXE` as a
detached, hidden child process under the caller's token, quoting the
executable path and service name. The buttons run the same actions as
`HOSTCTL wdm120 adopt SERVICE` and `HOSTCTL wdm120 release SERVICE`.
Info links no HOSTCTL code. It reuses the per-run folder and timer
polling from section 2 and captures standard output and error in
one file. During an Adopt or Release write, Info disables all tabs,
Refresh and Cancel. Cancel stays hidden and the write has no timeout.
Closing Info leaves the child to finish or roll back. If the write is
still running after 60 seconds, Info adds a hint to the progress text.

The Drivers text area shows progress, then the child's numeric exit
code and its meaning or the no-result notice. Up to eight lines of
captured output follow within the display buffer. Info rereads the
drop-down list before unlocking the controls. If keyboard focus needs
to be restored after the write, Info moves it to the service combo
when enabled, or to Refresh otherwise. Refresh collects a new Drivers
report and clears the action result. Changing tabs also clears the result.

HOSTCTL never prints a restart line for `wdm120 adopt` or `wdm120 release`.
Info no longer checks for one. The approved string
"Restart Windows for the change to take effect." is unused and has been
deleted. Adoption requires a stopped service. The change applies at the
driver's next start.

On exit 1, `HOSTCTL wdm120 inuse` prints the header
`wdm120 inuse: adopted driver(s):` followed by one `wdm120 inuse:   NAME`
line per service. Spaces within a name are preserved. If the names
do not fit the 4 KiB list buffer, HOSTCTL reports that the list is too
long and exits with code 2. Info treats exit 2 or an unexpected line
as an unreadable list.

Info skips individual list entries that are empty, exceed 400 characters,
contain characters outside printable ASCII, or contain a double quote,
a backslash or a forward slash. It keeps the other entries. A name used
for Adopt or Release must still pass the stricter input check, whether
typed or selected. That check accepts up to 400 printable ASCII characters,
subject to the path and command-character exclusions. HOSTCTL decides
whether an action can run, including refusals for protected host services.
Info shows these refusals in the result without pre-checking them.

### 12.1 Display strings

The exit-code format and no-result notice end with CRLF in the source.
The 60-second hint starts with CRLF. The status inserted at `%s` comes
from the four exit-code meanings below.

| Where shown | Display string | Approval |
| --- | --- | --- |
| Field label | "Service name" | Approved by the maintainers |
| Button | "Adopt" | Approved by the maintainers |
| Button | "Release" | Approved by the maintainers |
| Non-administrator note | "Administrator rights are required to adopt or release a driver." | Approved by the maintainers |
| List unavailable | "Could not read the adopted driver list. Choose Refresh to try again." | Approved by the maintainers |
| Action in progress | "Running HOSTCTL.EXE..." | Approved by the maintainers |
| Write still running after 60 seconds | "HOSTCTL.EXE is still running. You can close Info; the change finishes on its own." | Approved by the maintainers |
| Exit-code format | "HOSTCTL.EXE exit code %lu (%s)." | Approved by the maintainers |
| Exit code 0 | "done" | Approved by the maintainers |
| Other exit codes | "refused or failed" | Approved by the maintainers |
| Exit code 2 | "not applicable" | Approved by the maintainers |
| Exit code 3 | "USBD.SYS is missing" | Approved by the maintainers |
| No exit code | "Could not obtain a result from HOSTCTL.EXE." | Approved by the maintainers |
| Setup maintenance or repair refusal | "Close RDC WinWDM Info and run Setup again." | Approved by the maintainers |
| Setup log for the maintenance or repair refusal | "Setup aborted: Close RDC WinWDM Info and run Setup again." | Approved by the maintainers |
| HOSTCTL when the adopted driver list exceeds its buffer | "wdm120 inuse: the list of adopted drivers is too long to show" | Approved by the maintainers |

### 12.2 Guest readings still owed

On Windows XP and 2000, use Info as an administrator to adopt a test
service, see it in the drop-down, then release it and check that it
disappears. While the write runs, check that the tabs and Refresh are
disabled and Cancel is unavailable. Check that the result appears on
Drivers. Check both buttons disabled with an empty or invalid name,
while busy, and if the list cannot be read. With a valid name, check
that only Adopt is enabled before adoption and only Release while the
service is listed. Open Info as a non-administrator and check the
administrator note and disabled field and buttons. Retake the Info
captures from the kit with the buttons, including Drivers with an
adopted service selected. Record the readings in
[Info readings on every system](../testing/info-every-system-readings.md).

### 12.3 Accepted risk: window messages before Windows Vista

Before Windows Vista there is no isolation of window messages between
programs on one desktop, so any program on the same desktop can send
messages to an administrator's Info window and drive its service box and
buttons. This is a limit of the platform, and no redesign is planned.
Info keeps three cheap mitigations. The click handler re-checks that the
button is enabled, that the typed or selected name allows the action and
that no run is busy. A drop-down item longer than a service name is
ignored. The command line is built only from a name that passed the
strict input check. The same limit applies to every administrator tool
on those systems.

## 13. Amendment - the driver list on NT 3.1 to 4.0 and Windows 95

Roadmap task 7.13, for 1.6 (maintainers). Windows 98 and later have the
list on the Drivers tab. The older systems keep Info's one-page window; a
read-only, scrolling text box below the kernel driver's state lists the
drivers that use the kit. Info only reads: it does not adopt or release
there, and Load SYS, Unload SYS, `/load` and `/unload` stay as they are.

**What is listed.** On NT, one entry for each key under
`Services\WDMHOST\Drivers`, the host's own record: service, image, whether
the file is there, the last status, the number of devices and the WDM
level. A key with a level alone belongs to a library and is not a driver.
When the host does not run, the first line says so and each status is
marked as the last one. The level is then the one the host would choose
(`WhLevelChooseCapped`), and a host test compares the two rules over every
combination of settings. When the host runs, the level is what the host
tells HOSTCTL already; there is no new request.

On Windows 95 the walk is over `HKLM\Enum`. `WINWDM.386` serves a device
when its loader is `*WDMKIT` and its software key names an `NTMPDriver`. A
`DevLoader` in the hardware key hides the one in the software key
(`readDevloaderKey`, `src/kernel/vxd_pnp.c`). Those two values prove the
binding, and nothing else is listed: a device of Microsoft's WDM layer names
`*NTKERN`. Whether the device is started, has a problem or is not connected
comes from `HKEY_DYN_DATA\Config Manager\Enum`.

**The window opens at once.** The list is read in slices of 40 ms from a
timer, at most one key for each step. It shows 200 drivers and counts the
rest. The text is limited to 60 KB, since the control holds less than 64 KB
on Windows 95 and NT 3.1; a list that is cut says so after a whole entry.

**No new imports.** The calls that Info's fixed import list does not hold
are resolved at run time (section 6). Without them the box says that the
list is not available.

**An earlier driver that still runs.** After an upgrade the previous kit's
host may run until the restart. A level it does not report is shown as
"restart Windows to see this" (record 0177, section 6.7).

**Tests.** `src/qa/hosted_test.c` runs the reader and the text over a made
registry: no host, no driver, records of every form, foreign loaders, denied
and unreadable keys, 260 devices, a text cut at every length, and an end at
any point of the walk. The text of the list and its field names are approved by the maintainers.
Owed: a reading and a new picture on NT 3.51, NT 4.0
and Windows 95 OSR2, for `info-nt351.png`, `info-nt40.png` and
`info-95osr2.png` in `docs/images/usage`.

## 14. Amendment - the Audio page on Windows 95 and NT 3.1 to 4.0

Proposed, from record [0181](0181-software-mixer-and-volume-control.md), section 10.1, which quotes the maintainers' decision (maintainers, through their coordinator: "the audio settings get a home in RDC WinWDM Info"). Its settings, their meaning and when they apply are that record's (sections 4.1 and 4.7); this section is how Info shows and changes them.

**Which systems.** The hosted audio of record 0181 exists only on Windows 95 and NT 3.1 to 4.0, the systems of the one-page window (sections 3.3 and 13). The native view of the 98 family, Me and NT 5.x gets no Audio tab: there KMixer serves WDM audio and the settings do not exist.

**The window.** Below the heading of the one-page window, a row of two tab buttons in the form of section 3 (`BS_AUTORADIOBUTTON | BS_PUSHLIKE`, `WS_GROUP` on the first): "Summary", the page as it is today with its kernel line and its driver list (section 13), and "Audio". The Drivers menu, Refresh and Close stay on both. The Audio page, in the area of the driver list: a heading; two check boxes, "Volume Control support" and "Software mixer", with Setup's wording; a group of three radio buttons under "Sample rate conversion quality", Good, Better and Best; beside each setting, when the running driver uses another value, a line giving the value in use until Windows restarts; a line saying that changes take effect when Windows restarts; **Apply**; and a result line. No COMCTL32 control is used. Changing tab clears the result, as on the Drivers tab (section 12).

**What it reads.** The three values from the registry (`HKLM\Software\WdmKit\Winmm95` on 95, `HKLM\System\CurrentControlSet\Services\WDMHOST` on NT) with the imports Info has; an absent or invalid value is shown as its default, as the drivers take it. The values in use from the running driver: on 95 `WK_IOCTL_AUDIO_POLICY` on `\\.\WDMKIT`, the device the page already opens; on NT `WH_IOCTL_AUDIO_POLICY` on `\\.\WDMHOST` (record 0181, sections 5.1 and 6.4). With no answer the page says that the driver is not running and shows the registry values alone. Hosted audio is installed when, on 95, the `Winmm95` key exists, and on NT, when the `WDMHOST` service key exists and a `[Drivers32]` wave value names `wdmwave.dll` (the lookup `HOSTCTL`'s `waveDriver` makes); otherwise the page says that hosted audio is not installed and its controls are disabled. Info reads at start, on Refresh and after Apply.

**Best.** Available on every processor (record 0181, section 4.7), and disabled only in a build that does not offer it.

**Rights.** Info opens the settings key with `KEY_SET_VALUE` alone. If that fails (on NT, a user without administrator rights) the controls and Apply are disabled and a note says that administrator rights are required. The test is the right the write needs, so it needs no token API and holds on NT 3.1. On 95 it succeeds for every user.

**The write.** Apply builds `HOSTCTL audio set volumecontrol=N softwaremixer=N quality=N` (record 0181, section 10.1) from the controls only, a ticked "Software mixer" keeping a 2 read from the registry, and runs the root `HOSTCTL.EXE` as section 12 runs `HOSTCTL wdm120`: detached and hidden, under the caller's token, from the per-run folder, polled by the timer, with no Cancel and no timeout, the tabs, Refresh and Apply disabled until it ends, and the 60-second hint and the exit-code format of section 12.1. On Windows 95 and NT 3.1 to 4.0 the runner's calls are resolved at run time with section 6's resolver, all or nothing, so the Info allow list stays unchanged; without them Apply is disabled and a line names `HOSTCTL audio set`. After the run Info reads the values again.

**Tests.** Record 0181, section 12, M4: the page's state as a pure function, the reader over a made registry and the command line, with their planted faults; the version split of section 9 with the Audio tab; `check-imports.py` with the unchanged allow list. Guest readings: record 0181, section 12, "Info's Audio page", with the screenshots `info-95osr2-audio.png` and `info-nt40-audio.png` taken under section 8's masking rules; the Summary tab's existing captures are retaken only if its page changed.

**Display strings** (drafts, for the maintainers' approval):

| Where shown | Display string |
| --- | --- |
| Tab buttons | "Summary", "Audio" |
| Page heading | "Hosted audio settings" |
| Check box | "Volume Control support (volume and mute for hosted audio)" (Setup's draft) |
| Check box | "Software mixer (several programs can play at once)" (Setup's draft) |
| After the mixer box when the value is 2 | " (every sound device)" |
| Group | "Sample rate conversion quality" |
| Choices | "Good: lowest processor load", "Better: cleaner sound, more load", "Best: cleanest sound, highest load (Pentium or later recommended)" |
| Value in use differs | "In use until Windows restarts: %s" |
| Values inserted at `%s` | "On", "On, every sound device", "Off", "Good", "Better", "Best" (the second for a `SoftwareMixer` of 2) |
| Restart line | "Changes take effect when Windows restarts." |
| No driver answering | "The audio driver is not running. The values in use are known after Windows restarts." |
| Not installed | "Hosted audio is not installed on this computer." |
| No write access | "Administrator rights are required to change the audio settings." |
| Runner unavailable | "Info cannot run HOSTCTL.EXE here. Use HOSTCTL audio set to change the settings." |
| Button | "Apply" |
| After exit 0 | "Saved. Restart Windows to use the new settings." |
