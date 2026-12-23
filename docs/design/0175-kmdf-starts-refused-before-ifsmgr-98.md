# 0175 - Windows 98 Second Edition and Me: a KMDF driver refused before IFSMgr is ready is started at Init_Complete

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed as revised under the maintainers' blanket decision: independent reviews of the design and its implementation agreeing, their findings written in. Implemented on `wt/kmdffix`. Amends record [0172](0172-wdm-and-kmdf-only.md), section 3.2: the cold request it answers with `WK_COLD_UNABLE` is still refused, and the device it belongs to is now started once when Windows can serve it. The user wording of section 7 is approved as drafted (maintainers).

## 1. The defect

On Windows 98 Second Edition and Me with the own KMDF route, a KMDF driver whose device is present when Windows starts does not run. `WdfVersionBind` is refused with `WK_COLD_UNABLE` (`0xC000026C`) because IFSMgr has not handled its `Device_Init`, `DriverEntry` fails, and Configuration Manager leaves the node at problem 2 (`CM_PROB_DEVLOADER_FAILED`, Windows 98 DDK `CONFIGMG.H`). Nothing asks again in that start of Windows. The same driver runs when its device arrives after the desktop.

What was read before this record (emulator, the 1.5 build; one run for each system and case unless a count is given):

| Case, driver already installed | 98 SE | Me |
|---|---|---|
| PCI device present at power-on | refused, problem 2, every start | refused, problem 2, every start |
| USB device left plugged in | refused, problem 2 | refused, problem 2 |
| Refresh, or Disable and Enable through `CFGMGR32` | does not start | does not start |
| `CM_Setup_DevNode(CM_SETUP_DEVNODE_READY)` from a Win32 program after the desktop | starts, problem 0, no wizard | starts, problem 0, no wizard |

## 2. What it rests on

- Windows 98 DDK `CONFIGMG.H` and its help: `CONFIGMG_Setup_DevNode` with `CM_SETUP_DEVNODE_READY` is for "reenabling a devnode that had a problem"; `CR_NOT_SYSTEM_VM` is among its answers, so it is called in the system VM. `CONFIGMG_Get_DevNode_Status` gives the status flags and the problem. `CONFIGMG_Read_Registry_Value` with `CM_REGISTRY_HARDWARE` reads a value of the node's hardware key.
- The same help, "Dynamic Driver Loading During System Boot" and "Run-Time Dynamic Device Loading": the devloader (here `*NTKERN`) loads the driver synchronously while Configuration Manager walks the tree.
- Record [0113](0113-nt-only-ndis-miniports-on-98.md), section 3.2 step 4 and reading R1, on Windows 98 Second Edition and Me: a driver loaded by NTKERN, failed on purpose at its first entry, was at problem 2. A static VxD initialized just after `WKW120.VXD` (order `16210010h`) called `CM_Setup_DevNode` with `CM_SETUP_DEVNODE_READY` at its `Init_Complete`. `DriverEntry` ran again inside the call and the node went to problem 0. IFSMgr's ring-0 file read worked at that point on both systems. That record is replaced, its reading stands.
- The same reading gives the `RegistryPath` NTKERN passes to `DriverEntry`: the node's own driver key, `System\CurrentControlSet\Services\Class\<class>\<NNNN>`, with no `\Registry\Machine\` prefix.
- Record [0158](0158-route-b-98se-files-before-init-complete.md), Amendment 2, used the same call from `WKN51.VXD` at `Init_Complete`.
- Records [0080](0080-wkn51-cold-start-load-order.md) and [0101](0101-own-kmdf-framework.md) read the opposite for nodes whose devloader is `NDIS.VXD`: the call answered success, `DriverEntry` did not run and problem 2 stayed. Network drivers left the kit with record 0172. The result of every call is therefore read back and logged, never assumed.
- Record 0042, section 4.5: `WKW120.VXD` writes `LevelsPending` at `Device_Init` and deletes it at `Kernel32_Initialized`. A start that does not get that far makes the next start leave the WDM option and KMDF off.

## 3. Alternatives

| Way | Why not |
|---|---|
| The bind waits until IFSMgr is ready | It cannot. The refused bind runs inside Configuration Manager's enumeration, before IFSMgr's `Device_Init`. VMM sends `Device_Init` to one VxD after another, so IFSMgr's turn comes only after this call has returned. |
| Serve the bind early, without IFSMgr | v1.3 had such a path for its network stubs (record 0101, "verified cold mapping"): the pair read through DOS, a provider detector, a private map and its rundown. Record 0172 removed it. Two of its gates were never closed, it needs a proven DOS context that a USB worker does not have, and it would map files that the ordinary path verifies through IFSMgr. It is the larger and the riskier change. |
| Skip the check of the pair early and let PELDR load it | Breaks the rule of record 0101 that no image is mapped before its size and SHA-256 are checked. |
| Make Windows retry by itself (`CR_DEVLOADER_NOT_READY`) | The answer is NTKERN's, not the driver's. NTKERN turns every failed `DriverEntry` into problem 2. Changing it needs a hook in NTKERN's control procedure, which `WKW120.VXD` has only on 98, not on Me, and `CONFIGMG_Register_DevLoader` would then be called for a VxD that is not this project's. |
| Re-enumerate the parent | Read: does not start the node. |
| Remove the node and enumerate again | Works only as a new installation, with the wizard. |
| A global event (`Schedule_Global_Event`) | It runs at event time in whatever VM is current, where a service that blocks must not be called. `CONFIGMG_Setup_DevNode` loads files. |
| A Win32 program at logon | Starts the device only after a logon, adds a program and a Run entry that a user or a cleaner can remove, and runs in the user's context. |
| `_CONFIGMG_Call_At_Appy_Time` | The context in which Configuration Manager starts hot-plugged devices, so it is safe, and it was the fallback of this record. It comes after the desktop has started and after `Kernel32_Initialized`, so `LevelsPending` is already deleted: a driver that stops the system there stops every start, with no recovery start. Suspend and shutdown can also come between. |
| **`Init_Complete` of `WKW120.VXD`** | **Chosen.** Initial thread, system VM, IFSMgr ready, interrupts enabled; read on both systems in record 0113. It comes before the desktop, at the time Windows starts its other drivers. `LevelsPending` is still set, so a start that stops here is followed by a start without KMDF. Suspend and shutdown cannot begin before it returns. |

## 4. The change

### 4.1 Recording a refusal

When the IFSMgr readiness gate refuses `wkWdfBind` with `WK_COLD_UNABLE`, `WKW120.VXD` takes the registry path that the driver passed and keeps `<class>\<NNNN>` of it, the value Configuration Manager holds as the node's `Driver`. The path must be exactly the driver key under `System\CurrentControlSet\Services\Class\`, with or without `\Registry\Machine\`, in printable ASCII, a class of 1 to 32 characters and four digits. Any other path (a service started in another way, a malformed string) is not recorded. The table holds 16 keys; a key already there is not added again; when it is full the refusal is logged and not recorded. The table is changed with interrupts masked and is closed at `Init_Complete`.

The gate applies only to the kit's own pair on 98 Second Edition (4.10.2222) and Me (4.90.3000), as `WkColdEdition` finds them. The bind records only a refusal from that gate. A delegated `WdfVersionBind`, a loader start or its cached result can return the same status without recording a key.

Windows' device installer writes the node's `Driver` value in ring 3 and cannot run between the refused `DriverEntry` and `Init_Complete`, so the key still identifies the device at the first walk. The saved device ID covers changes that a start within the pass can make.

### 4.2 The pass at Init_Complete

`WkW120VxdInitComplete` closes the table. With no key in it, it does nothing more: no Configuration Manager service is called on a start without a refusal. Otherwise, after the power handler's retry:

1. With `StartRefused` 0 (section 4.3) or IFSMgr still not ready, it logs that and stops.
2. Before the first Setup call, it walks the tree once per key and saves the device ID of the one node that matches. No match, multiple matches, an incomplete walk or an unreadable device ID drops the key and logs the reason once. `_CONFIGMG_Get_Device_ID` supplies the ID, up to `MAX_DEVICE_ID_LEN` (200) characters plus the terminating NUL, so each buffer is 201 bytes (Windows 98 DDK `CONFIGMG.H` and help for `CONFIGMG_Get_Device_ID` and `Get_Device_ID_Size`).
3. Each walk starts at the root and compares each node's `Driver` value without regard to case. A match needs the exact number of bytes, including the terminating NUL. Success with different text or length, `CR_NO_SUCH_VALUE`, `CR_BUFFER_SMALL` and `CR_WRONG_TYPE` are no match. Any other answer is unknown. An unknown `Driver` value makes the walk incomplete if status cannot be read or status reports problem 2. A readable status without problem 2 lets the walk pass over the node. A walk allows 4,096 nodes. A 4,097th node, an unexpected error, an invalid link or a child or sibling reporting the wrong parent ends the walk for that key and is logged.
4. In refusal order, it walks again for each remaining key. It goes on only if exactly one node has the key and its device ID matches the saved ID without regard to case. A previous start can change the tree. The pass retains IDs between walks and obtains each devnode from a fresh walk.
5. The node must have `DN_HAS_PROBLEM` with problem 2, be unstarted and have no removal pending. After checking status, the pass reads `Driver` again just before Setup. If the value still matches, it calls `CONFIGMG_Setup_DevNode(node, CM_SETUP_DEVNODE_READY)` once, then calls `CONFIGMG_Locate_DevNode` with the saved device ID and flags 0 (`CM_LOCATE_DEVNODE_NORMAL`, Windows 98 DDK help and headers). It requires the returned node's `Driver` value to match the recorded key before reading status and problem. A return of `CR_NO_SUCH_DEVNODE` means the saved device ID can no longer be located. Any other lookup error is logged with its result. A successful lookup with a changed or unreadable `Driver` value is logged separately. All three cases log the Setup result and identify the node only by its slot number. There is no second Setup call for a key in that start of Windows, whatever the answer. The refusal table stays closed during the pass. The pass removes no node and changes no registry value.

The pass looks up the key that the refused driver passed. Record 0113 observed NTKERN passing a node's own driver key to that node's driver on 98 SE and Me. What NTKERN passes to a filter driver was not read. A path that is not a driver key is not recorded. Class drivers: a client calls `WdfVersionBind` before `WdfVersionBindClass` (WDK 7.1 `wdfdriverentry.lib`), so the first refusal already records it.

### 4.3 The switch

At `Device_Init`, `WKW120.VXD` reads the `StartRefused` DWORD under `HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\Diagnostics` alongside `Trace` and `AutoSave`. A DWORD of 0 turns the pass off. A missing or unreadable setting, a value of another type, or any nonzero DWORD leaves it on. Run `KITCHK /STARTREFUSED` to report the setting, `KITCHK /STARTREFUSED=0` to turn it off or `KITCHK /STARTREFUSED=1` to turn it back on. KITCHK creates the Diagnostics subkey if needed and flushes a successful write. The change takes effect at the next start. KITCHK reads or writes the setting once, then writes the result to `KITCHK.TXT` beside the program. If opening, writing or closing that report fails, KITCHK tries the Windows temporary folder. The report names its path on the first line. Whenever the report beside the program fails, KITCHK shows the result in a message box with the temporary report path or "no report file" if the temporary report also fails. Its exit status reflects the registry operation.

KITCHK writes `Trace` and `StartRefused`, and `AutoSave` is set by hand as `docs/using/windows-9x-log.md` describes. These three values are exceptions to the rule in AGENTS.md (maintainers). After placing the Windows 98 or Me supplement, Setup enumerates the first value in `Diagnostics` and supplies the missing `LogLevel` and `LogMirror` defaults only if enumeration succeeds and returns a nonempty name. For each default, Setup writes DWORD 0 if `ReadRegStr` fails and returns an empty string.

The Windows 9x desktop uninstaller (`src/installer/desktop.nsi`) deletes the Diagnostics key before deleting the kit's uninstall key. The GUI uninstaller (`src/gui/install.c`) also deletes Diagnostics when it unregisters the kit's Add/Remove Programs entry. Removing the key removes the switch with it.

### 4.4 Log lines

The debug port and the VxD text log ring (`WkLogWrite`, record [0093](0093-windows-9x-log-file-and-trace-switch.md)) record whether a refusal was saved and whether the pass was switched off. For each key they record the node's initial state or why it was left alone, and after a Setup call they record its result and the node's status and problem if it can still be identified. If the lookup reports the node gone, fails with another result, or finds the node with a changed or unreadable `Driver` value, both logs give the corresponding reason and use only the slot number. Each line starts with `WKW120: KMDF`. When a line identifies a recorded key, the debug port shows the full key and the saved log uses `slot N`, where N is the table index from 0 to 15. A refusal without a recorded key carries no key in the saved log. Neither log includes device IDs. Record [0140](0140-common-event-log.md) describes the separate structured event log.

### 4.5 When a device's driver stops Windows in the pass

The pass starts drivers that did not run at start-up before. A driver that loops or waits for ever in `DriverEntry` or in its device start holds the pass, and Windows does not reach the desktop. An ordinary WDM driver that does the same at start-up has the same effect. What the user sees is the Windows start-up screen that stays; a driver that faults shows Windows' own error screen. The user turns the computer off or resets it. The ways out:

- **The next normal start.** `LevelsPending` is still set from the start that stopped. `WKW120.VXD` finds it, leaves the WDM option and KMDF off for this start and deletes it at `Kernel32_Initialized` (record 0042, section 4.5). With KMDF off, `wdfldr.sys` is not supplied, so the driver does not load, its device stays at problem 2 and Windows reaches the desktop. Windows may first show its own Startup Menu or check the disk, as after any start that did not finish.
- **`KITCHK /STARTREFUSED=0`**, run during the recovery start. The following starts keep KMDF on and leave the devices of refused drivers at problem 2. Without it, or without removing the driver, the start after the recovery start runs the pass again and stops again.
- **Removing the driver or the device** in that start, through Device Manager.
- **Safe mode.** It starts neither the static VxDs named in the registry nor the device's driver. Run `KITCHK /STARTREFUSED=0` there too. `LevelsPending` stays until a normal start reaches `Kernel32_Initialized`.

## 5. What stays

- The refusal before IFSMgr is ready, the verification of the pair, and the one load of the pair for each start of Windows. Loader start and delegated bind failures keep their own status.
- Identity at the first walk is the driver key. A ring-0 enumerator that removes the refused device before `Init_Complete` and gives its driver key to another device also at problem 2 would cause the pass to start that device. No such case is known on 98 SE or Me. This is an accepted limit.
- The devices start later than an ordinary WDM driver of the same bus. A driver that Windows needs in order to reach `Init_Complete` (a boot disk) is not served by this.
- 98 First Edition: Setup does not offer the own route there. Nothing changes. (Amended by record [0179](0179-own-kmdf-98-first-edition.md): the gate and the pass apply to FE version 4.10.1998 as well.)
- **A USB device left plugged in may still need to be unplugged and plugged in again.** In emulator readings on Windows Me and 98 Second Edition the USB fixture stayed at problem 2 after the call returned `CR_SUCCESS`. On Me, with a PCI and a USB KMDF client both refused at power-on in the same start, NTKERN did not enter the USB driver again and the PCI node started. The pass makes the one call and logs the problem that remains. The USB device can be unplugged and plugged in again after the desktop appears.
- This fix changes `WKW120.VXD`. When the installed VxD differs from the kit's, the KMDF section refuses the kit until the supplement section refreshes the VxD (record [0146](0146-setup-own-kmdf-98-cold-payload.md), "A later kit with a new pair"). The first kit released after v1.5 owes that refresh, which is outside this record.

## 6. Tests

Host tests: the path forms and bounds; no record for another status; the table's duplicates, limit and closing; no Configuration Manager call without a refusal; the switch read from Diagnostics, including an absent value, 0, 1, another type and an unreadable key, and no switch read from the KMDF selection key; KITCHK queries, writes and flush failures, including open, write and close failures when reporting beside the program, a report in the temporary folder and a message box with the result and report location when the report beside the program fails; IFSMgr not ready; exact match among several nodes at problem 2; no node, two nodes, another problem, started, being removed; one call for each key whatever it answers; a node marked for removal during Setup whose status is still read, a node that goes away during Setup, a handle reused by a different node, the same node found again under a different handle, a lookup error and a changed or unreadable `Driver` value after Setup; a malformed tree, both sides of the walk limit and one `Driver` read after Setup in a 4,096-node tree; an unreadable Driver value with unreadable status; an unreadable, unterminated or changed device ID and a valid 200-character ID; two keys started in order and a second key that moves during the first start; a refusal during the pass; the log lines.

Guest readings (emulator), on a test kit, 98 Second Edition and Me: the PCI client and the USB client present at power-on, in two starts in a row; two refused devices with different drivers in one start; another device at problem 2 whose driver always fails, entered once only; an ordinary WDM driver entered once and running; a clean shutdown of every start, counted against the same number of runs of the 1.5 kit, because 98 Second Edition also stops at "Windows is shutting down" without this change. 98 First Edition: the kit installs and an ordinary WDM driver runs as before. A KMDF driver that loops in `DriverEntry` on purpose: the stopped start, the recovery start, a start with `StartRefused` 0, and Safe mode (section 4.5). A 1.4 installation with KMDF on 98 Second Edition: the refusal by this Setup, the removal, the installation and a start with the device present.

## 7. User documents

`docs/using/kmdf-98-own-route.md` says what a refused start does, and names `StartRefused`.
