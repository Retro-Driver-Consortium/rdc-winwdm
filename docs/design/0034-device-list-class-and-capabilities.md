# 0034 - The device lists' class and capabilities: the driver host's tree and the gateway's nodes

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed. Its questions are roadmap questions 372 to 375, each decided under the maintainers' standing instruction by its recommended option where an independent review agrees with it; a question on which the review disagrees goes to the maintainers.

**Roadmap:** task 4.6 (the driver host, `WDMHOST.SYS`, on NT 3.1 to 4.0) and task 3.4 (the gateway of `WINWDM.386` on Windows 95), for rdc-usb-windows' USB Tree on those systems.

## 1. What this record is

rdc-usb-windows' USB Tree runs on NT 3.1 to 4.0 and on Windows 95 over rdc-winwdm (its design record 0065, proposed, on its branch `wt/treent` at `1eceb09a`). There no configuration manager knows the devices rdc-winwdm hosts, so the Tree reads them from rdc-winwdm's two lists: the driver host's tree (`\\.\WDMHOST`, control `WH_IOCTL_TREE`, `0x904`) on NT and the gateway's nodes (`\\.\WDMKIT`, `WK_GATE_NODES`) on Windows 95. The Tree offers the safe removal of a USB device when a node below it is a disk or a volume, by the setup class `DiskDrive` or `Volume`, and on Windows 2000 and later it reads each device's capability word (`CM_DRP_CAPABILITIES`) as well. The tree's lines carry no class and no capabilities, and the gateway's record says only whether a device is removable; so on NT the Tree offers no removal at all (its record 0065, section 5, and its question 1660, which asks rdc-winwdm for each hosted node's class and capabilities in its list).

This record adds them: on NT, the class name, the class GUID and the capability word at the end of each line of the tree; on Windows 95, the capability word in the gateway record's flags, the record's layout unchanged, the class staying where Windows 95 keeps it.

## 2. What it rests on

- **This repository** at `91bea3b` (`dev`): `src/host/hbus.c` (`WhTreeText`; the node's `IRP_MN_QUERY_CAPABILITIES` when it is reported, and again in `WhNodeStart` before each start), `src/host/hpnp.c` (`classProperty`, the class name and GUID from the INF that installed the device's driver, record 0003, section 3.4; `childProperty`), `src/host/host.h` (`WH_NODE`: `Caps`, `HaveCaps`, `Name`), `src/host/hdriver.c` (`WhIoCreateDevice`: the names recorded for a node are the names `IoCreateDevice` was given, and the ones the host makes are `\Device\` and eight hexadecimal digits), `src/host/hmain.c` (`controlDispatch`), `src/qa/hostctl.c` (`hostText`, which prints the tree; `nodeArg`, which finds a node by a whole word of its line), `src/kernel/vxd_pnp.c` (`queryCapabilities`; the answer of the host's own PCI PDO; `WkPnpGateNodes`; `ioGetDeviceProperty`'s `DevicePropertyClassName`, the devnode's `Class` value), `src/kernel/vxd_gate.c` (`listNodes`), `src/include/wk_gate.h`, `src/qa/gate_client.c`; design records 0003 (sections 3.1 and 3.4) and 0029 (sections 3.6 and 3.8).
- **rdc-usb-windows** on `wt/treent` at `1eceb09a`, read only: its record 0065, sections 4 and 5 and question 1660; `src/tree/rdcu_tr_wcm.c` (`wcm_line` reads a line up to its bracketed instance id and nothing after it; `tr_wcm_parse_nodes` reads `WK_GATE_NODE` records at a fixed stride and bit 0 of `Flags`); `src/tree/rdcutree.c` (`dn_read`: the class by `CM_DRP_CLASS`, else the class key named by `CM_DRP_CLASSGUID`; the capabilities by `CM_DRP_CAPABILITIES`).
- **The Windows 2000 DDK**, 5.00.2195, facts only, nothing copied or tracked (`docs/references/README.md`): `inc/cfgmgr32.h` (SHA-256 `330d29a76fb3891923120020ed57e464179e9ce0d86568b3d0ed9d2546e690c6`), `CM_DRP_CAPABILITIES` and the ten `CM_DEVCAP_` values that its comment says `CM_Get_DevInst_Registry_Property` returns for it; `inc/wdm.h` (SHA-256 `abd023148d741609f266f7f15f8fdb855ac54c9a17b62e9cda8a893d9f739e85`), `DEVICE_CAPABILITIES`.

Not read: what a running Windows 2000 gives for `CM_DRP_CAPABILITIES` of a device (the word's meaning is taken from the header's comment), and whether a USB disk on NT 3.1 to 4.0 or on Windows 95 is a node rdc-winwdm hosts (that depends on the storage driver installed and its INF; rdc-usb-windows' record 0065, section 5, leaves it unread too).

## 3. The design

### 3.1 The capability word (question 373)

Both lists carry the capabilities as one word, the configuration manager's: the bits `CM_DEVCAP_LOCKSUPPORTED` (`1`), `EJECTSUPPORTED` (`2`), `REMOVABLE` (`4`), `DOCKDEVICE` (`8`), `UNIQUEID` (`10h`), `SILENTINSTALL` (`20h`), `RAWDEVICEOK` (`40h`), `SURPRISEREMOVALOK` (`80h`), `HARDWAREDISABLED` (`100h`) and `NONDYNAMIC` (`200h`) of `cfgmgr32.h`, each set from the field of `DEVICE_CAPABILITIES` of the same name (`LockSupported`, `EjectSupported`, `Removable`, `DockDevice`, `UniqueID`, `SilentInstall`, `RawDeviceOK`, `SurpriseRemovalOK`, `HardwareDisabled`, `NonDynamic`). The fields with no bit there (`DeviceD1`, `DeviceD2`, the four `WakeFrom` fields, `WarmEjectSupported`) are not carried. The values and the rule are in a new header of plain C, `src/include/wkdevcap.h`, which the driver host, `WINWDM.386` and the host tests share: the ten values, and `WK_DEVCAP_WORD(c)`, which takes a pointer to any structure with those ten fields.

The word is what the device's stack last answered to `IRP_MN_QUERY_CAPABILITIES`: on NT when the node was reported and again before each start (`hbus.c`); on Windows 95 when a child is made and again after each start (`vxd_pnp.c`). A stack that did not answer gives no word.

### 3.2 NT: the tree's lines (questions 372 and 375)

A line of `WH_IOCTL_TREE` stays as it is up to its end (`<two blanks per depth><number> <state> <service or -> [lower:<svc>]... [upper:<svc>]... [(removal held)] <device id> [[<instance id>]] [<PDO name>]`), and then gains up to three fields, in this order, each only where the node has a value:

- ` class:<name>`: the class name, the answer `IoGetDeviceProperty` gives a driver for `DevicePropertyClassName` (the INF's `Class`; `MEDIA` for a multimedia PCI function of the host's whose INF settings name none; record 0003, section 3.4);
- ` guid:<GUID>`: the class GUID, the answer for `DevicePropertyClassGuid`, as the INF wrote it;
- ` caps:<word>`: the capability word of section 3.1 in eight upper-case hexadecimal digits, where the node's stack answered `IRP_MN_QUERY_CAPABILITIES` (`HaveCaps`).

Each field is one word: a character of the class name or GUID outside `21h` to `7Eh` is written as `?`, as the line already writes a character outside the printable range. The class name and GUID are read by one routine, `WhNodeClass` (`hpnp.c`), which `classProperty` now calls as well, so that the line and a driver's `IoGetDeviceProperty` cannot disagree; it opens the key of the ID whose INF settings the device got once and reads both values. `WhTreeText` runs in the control's dispatch at `PASSIVE_LEVEL` under the host's PnP lock, so the registry is read there for each node; nothing in that read calls back into the host's PnP manager. The fields are written by a routine with no system call in it, `WhTreeFields` (`hpure.h`), which writes no more than the room left in the caller's buffer, as the rest of the line is written: an answer that fills the buffer is cut as before.

How a reader takes them: after the device id, the bracketed instance id and the PDO name (an object name, which begins with `\`), each word of the form `<key>:<value>` is a field; a reader takes the keys it knows and passes over any other, so that a field added later does not stop it. A field that is absent means the host has no such value for the node (no INF named a class; the stack did not answer the capabilities query). `HOSTCTL tree` prints the lines as they come.

What stays readable: the Tree at `1eceb09a` reads nothing after the instance id (`wcm_line`), so it reads the new lines as it read the old; `HOSTCTL`'s node named by its device id (`nodeArg`) matches a whole word of the line, and no field can be a device id, since each begins with its key and a colon. The line grows by at most `7 + 63 + 6 + 63 + 14` characters (the class name and GUID as long as `WhNodeClass` keeps, 63 each); the Tree asks with 64 KB and `HOSTCTL` with 65535 bytes.

### 3.3 Windows 95: the gateway's record (question 374)

`WK_GATE_NODE` keeps its fields and its size (8 bytes and two ids of 200), so a reader that steps through the records at a fixed stride reads them as before. Its `Flags` gains:

- `WK_GATE_NODE_CAPS` (`2`): bits 8 to 17 hold the capability word of section 3.1; set only where the node's last `IRP_MN_QUERY_CAPABILITIES` succeeded (a new `HaveCaps` of `WK_NODE`, set by `queryCapabilities`).
- Bits 8 to 17: the word, read as `WK_GATE_NODE_DEVCAP(flags)`, `(flags >> 8) & 3FFh` (`WK_GATE_NODE_DEVCAP_SHIFT`, `WK_GATE_NODE_DEVCAP_MASK`).
- `WK_GATE_NODE_REMOVABLE` (`1`) as before: `Capabilities.Removable`, whether or not the query succeeded, as `WkPnpGateNodes` gives it today.

A `WINWDM.386` from before this record never sets bit 1, so a reader that finds it clear has no word, whichever gateway it reads; `WK_GATE_LEVEL` stays 1.

The class is not added to the record. On Windows 95 a hosted node is a devnode of the system's, its class is the devnode's `Class` value under `HKEY_LOCAL_MACHINE\Enum\<device id>`, which is what `WINWDM.386` itself answers `DevicePropertyClassName` with (`ioGetDeviceProperty`) and what the Tree's Windows 9x reading takes (`prop9x`); the gateway's document already says to read the rest of a node from that key. `WkPnpGateNodes` reads the list in the caller's thread without blocking and reads no registry, and a class in the record would make it longer, which every reader of today reads at a fixed stride.

### 3.4 What stays

Every other field of the line and of the record, every control code, the gateway's level and limits; the removal requests (`WH_IOCTL_REMOVE`, `WK_GATE_REMOVE`); what `IoGetDeviceProperty` answers (`DevicePropertyClassName` and `DevicePropertyClassGuid` read through `WhNodeClass` give what they gave). `docs/using/vmm-gateway.md` says what the new bits are, and `docs/using/wdm-driver-host.md` gains a paragraph on `HOSTCTL tree` and its control, the line and its fields.

## 4. How it is tested

- **Host tests.** `hpure_test`: `WhTreeFields` (each field alone, the three together, none; the characters written as `?`: a blank, a control character, one above `7Eh`; the word's eight digits in upper case, a word of 0; a buffer that ends inside each field, nothing written past it) and `WK_DEVCAP_WORD` (each of the ten fields alone gives its bit; the fields with no bit give none; all together `3FFh`). `vmm_pnplife_test`, the gateway's calls: the model bus driver's child, its PDO answering `Removable` and `SurpriseRemovalOK`, listed with `WK_GATE_NODE_REMOVABLE`, `WK_GATE_NODE_CAPS` and the word `84h`; the controller, whose PDO is the host's own and answers `SilentInstall`, with `WK_GATE_NODE_CAPS` and `20h`; a child whose stack refuses the query, with no `WK_GATE_NODE_CAPS` and no word. `vmm_gate_test`'s gateway copies the records as they come, unchanged. `make check`.
- **Altered copies** of `WhTreeFields`, `WK_DEVCAP_WORD`, `WkPnpGateNodes` and `queryCapabilities`, each failing a suite.
- **Builds.** `src/installer/build_msvc.py`'s groups that hold `WDMHOST.SYS`, `WINWDM.386` and its targets, and the gateway's test client; `scripts/check-imports.py` over those images, no import list changed. `WhTreeText` and `WhNodeClass` are kernel code with no host test; the build compiles them.
- **Guest readings.** Not read in a guest. Planned for the release's final round (the lane's job list), each an emulator reading: `HOSTCTL tree` on NT 4.0 with the test bus driver `WKBUS.SYS` installed by an INF that names a class, its lines with `class:`, `guid:` and `caps:`; `GATETEST.EXE`'s node list (`src/qa/gate_client.c`, which prints the word) on Windows 95 OSR2 with the word of each node.

## 5. Questions

Roadmap questions 372 to 375.

- **372, the form on NT** (task 4.6). (a) Fields at the end of each line of `WH_IOCTL_TREE`, `<key>:<value>` words a reader passes over when it does not know them (section 3.2). (b) A new control with a list of fixed records. (c) A second text control. Recommended: (a): the readers of today read the new lines unchanged, the Tree's parser needs only a few words more, and nothing new is added to the host's controls.
- **373, the capabilities as one word** (tasks 4.6 and 3.4). (a) The configuration manager's `CM_DEVCAP_` word, the ten bits of Windows 2000's `cfgmgr32.h`, on both systems. (b) A word of rdc-winwdm's own bits. (c) Named words (`removable`, `surprise-ok`) on NT. Recommended: (a): it is the word the Tree reads as `CM_DRP_CAPABILITIES` on Windows 2000 and later, so it answers that property unchanged, and one rule serves both lists.
- **374, the gateway's record** (task 3.4). (a) The word in bits 8 to 17 of `Flags`, with a bit that says it is there, the record's size unchanged, the class left in `HKEY_LOCAL_MACHINE\Enum` (section 3.3). (b) A longer record with the class, asked for by an input to `WK_GATE_NODES`. (c) A new control. Recommended: (a): readers step through the records at a fixed stride, the class is already where Windows 95 keeps it and where the gateway's document sends a program for the rest, and the list stays one that is read without blocking.
- **375, the class on NT** (task 4.6). (a) The class name and the class GUID, each as `IoGetDeviceProperty` answers it. (b) The class name alone. Recommended: (a): the Tree reads the name and falls back to the GUID's class key when there is none, as Windows 2000 gives some devices only the GUID; both come from one read.
