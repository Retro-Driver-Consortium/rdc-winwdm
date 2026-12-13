# The supplicant's test miniport: WKWLTEST.SYS and its authenticator

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was written and run for design record 0036, section 5, "Emulator readings", and section 7, step 11 (roadmap task 6.9), on the build host. `WKWLTEST.SYS` is a test build only, never part of a release. Its guest readings are R4 of that record, task 6.9-R: so far one on Windows 2000 (section 4); the readings on Windows XP and Server 2003 are R11 of that record, in `wpa-xp-family.md`, section 4, and use the miniport as the adapter.

## 1. What it is

QEMU models no Wi-Fi adapter (record 0036, section 5). `WKWLTEST.SYS` plays one over QEMU's `usb-net` (0525:A4A2), and the build host's authenticator plays the access points on QEMU's network.

- **The miniport** (`src/qa/wkwltest/wkwltest.c`): an NDIS 5.0 miniport, serialized, its time-outs ignored, `NDIS_WDM`. It drives `usb-net` in its CDC Ethernet configuration: the configuration whose control interface is class 02h, subclass 06h, and the alternate setting of its data interface (class 0Ah) that has a bulk IN and a bulk OUT endpoint, chosen by reading the configuration descriptors (QEMU's `hw/usb/dev-network.c`, read for facts: its first configuration is RNDIS, its second CDC Ethernet). Its address is the device's MAC address string (the Ethernet networking functional descriptor's `iMACAddress`), else `02:57:4B:57:4C:00`. Four bulk reads of 2048 bytes are kept with the device; a send is copied into one of eight transmit buffers and answered at once, or answered `NDIS_STATUS_RESOURCES` until a buffer is free. A frame whose length is a multiple of 64 is sent one byte longer, since `usb-net` takes such a transfer as unfinished. The USB completions set the miniport's timer at 0 ms; the timer indicates the frames read, the media's connection and disconnection and the media-specific statuses, and sends the radio's frames. Its IRPs are its own memory, made ready with `IoInitializeIrp` before each use. Its halt stops the timer first, sends the station's leaving, cancels every IRP with the bus and waits for each before freeing anything; a timer whose cancel the host refuses for two seconds while its function never runs is given up, and the adapter's record and lock are then left allocated, since it may still fire. Its imports are 24 names of `NDIS.SYS`, each among `WKNDIS.SYS`'s exports (`src/ndis/wkndis.def`), and `IoCancelIrp`, `IoInitializeIrp` and `IofCallDriver` of `NTOSKRNL.EXE` (`scripts/imports/wkwltest.sys.allow`), so that the one image is meant to load under `WKNDIS.SYS` on Windows 95 and NT 3.1 to 4.0 and under the system's own NDIS 5 on Windows 98 Second Edition, ME and 2000; the list's systems line holds each of them to the export catalogs of Windows 2000 (RTM, SP1, SP3 and SP4), 98 Second Edition and ME (`scripts/imports/systems`), and `make check` reads the image once `build_msvc.py` has made it. It says what it does on QEMU's debug console (port E9h), a line at a time, written directly with no import: its registration, the media it is offered, the device below it, each configuration it reads and the CDC Ethernet one it chooses, the selection of the configuration and of the data interface's alternate setting with its pipes, each URB that fails with its function, IRP status and URB status, and its initialization's result. The data interface's `URB_FUNCTION_SELECT_INTERFACE` carries the interface's length, which `UsbBuildSelectInterfaceRequest` (the 2000 DDK's `usbdlib.h`) leaves at zero and Windows 2000's USBD refuses with `STATUS_BUFFER_TOO_SMALL` (section 4).
- **The radio** (`src/qa/wkwltest/wkwlpure.c`, with `wkwlpure.h`), apart from NDIS and USB so that the build host's compiler tests it. It answers the OIDs of record 0036, section 3.5, and the general and 802.3 OIDs a miniport answers, writing and reading the NDIS structures byte by byte at the offsets of `ntddndis.h` on x86 as wpa_supplicant 2.11's `driver_ndis.c` declares them again (record 0036, section 2): `NDIS_WLAN_BSSID_EX`, `NDIS_802_11_KEY` with `KeyRSC` at 24 and `KeyMaterial` at 32, `NDIS_802_11_WEP`, `NDIS_802_11_REMOVE_KEY`, `NDIS_802_11_ASSOCIATION_INFORMATION` (40 bytes), `NDIS_802_11_CAPABILITY`, and the media-specific status of an authentication request (a status type and 16 bytes). It offers six networks, each with a locally administered BSSID `02:57:4B:57:4C:0n`:

  | Index | What | Joined with |
  |---|---|---|
  | 0 | WPA2-PSK, CCMP | `Ndis802_11AuthModeWPA2PSK`, `Ndis802_11Encryption3Enabled` |
  | 1 | WPA-PSK, TKIP | `Ndis802_11AuthModeWPAPSK`, `Ndis802_11Encryption2Enabled` |
  | 2 | WPA3 transition mode: PSK and SAE, CCMP, management frame protection capable | as the WPA2-PSK network |
  | 3 | SAE only, protection required | nothing: no NDIS 5 mode joins it |
  | 4 | open | `Ndis802_11AuthModeOpen`, `Ndis802_11EncryptionDisabled` |
  | 5 | WEP | open or shared, `Ndis802_11Encryption1Enabled` |

  A set of `OID_802_11_SSID` joins the network of that SSID (and of the BSSID set, where one is) when the modes set fit it, as the table says; it then builds the station's own element (an RSN element, pairwise CCMP and PSK, or the WPA vendor element, TKIP and PSK), which `OID_802_11_ASSOCIATION_INFORMATION` gives back, and the miniport indicates the connection. The encryption status reads "key absent" for the mode set until its key is given, as `driver_ndis.c`'s probe of the modes expects. Until the pairwise key is given, a WPA or WPA2 network passes only EAPOL frames (888Eh) either way; a new association clears its keys but not the WEP keys, which `driver_ndis.c` gives before the SSID.
- **The frames to the authenticator** (`src/qa/wkwltest/wkwlwire.h`): what an access point would learn from the air and what the test compares go to the wire as frames of Ethernet type 88B5h, IEEE 802's local experimental type: the station's start (`HELLO`), its association (the network, the modes, its element), its leaving and why, a refused association, and each key it is given and each it removes, with its index, receive sequence counter and bytes. From the access point come a deauthentication, which ends the association, and a MIC failure, which the miniport indicates as `Ndis802_11StatusType_Authentication` with `NDIS_802_11_AUTH_REQUEST_PAIRWISE_ERROR` or `_GROUP_ERROR`. The station never sends a frame of that type for the system.
- **The test knob `AutoJoin`** (the INF's, 0 by default): network `AutoJoin - 1` of the table joined at the start, for a reading with no supplicant.
- **Its INF** (`src/qa/wkwltest/wkwltest.inf`): a Net class INF for Windows 98 Second Edition and ME (`NDIS.VXD` loading the image through `NTMPDriver`) and for Windows 2000 (the service `WKWLTEST`). On Windows 95 and NT 3.1 to 4.0 the miniport is hosted by `WKNDIS.SYS` as record 0030 has it, and installed there in the host's own ways: on Windows 95 a second INF, `wkwltest95.inf`, installs the same image on the same hardware id with `DevLoader` `*WDMKIT` and `NTMPDriver` `WKWLTEST.SYS` (WINWDM.386 loads the image from the system folder, record 0004, section 3.11); on NT `HOSTCTL install WKWLTEST WKWLTEST.SYS /inf wkwltest.inf` registers it with the host, which loads `WKNDIS.SYS` when the image imports `ndis.sys` (`docs/using/wdm-driver-host.md`). The adapter the miniport presents is then added from the NDIS layer's folder as record 0031, section 3.5, has it; none of this is read.
- **The authenticator** (`src/qa/wkwltest/auth/wkwlauth.c`, a program of the build host): hostapd's own authenticator from the wpa_supplicant 2.11 release archive (record 0036, section 2; its `src/ap/wpa_auth.c`, `wpa_auth_ie.c`, `pmksa_cache_auth.c`, `src/common`, `src/crypto` and `src/utils` files, compiled unchanged; `build_auth.py` checks the archive's SHA-256, extracts it outside the tree and prints each file's SHA-256), with this repository's glue. It listens on a TCP port of the loopback for QEMU's `-netdev socket,connect=` (each frame after its length, 4 bytes, big-endian), plays one authenticator for each of the three PSK-capable networks, its own address the BSSID, the passphrases supplied at run time, starts the 4-way handshake on a station's association, answers its EAPOL frames, and compares each key the station reports with its own: the pairwise key with the PTK's temporal key, the group key with the GTK of that index, byte for byte, for TKIP too, since the supplicant swaps the two MIC keys (`src/rsn_supp/wpa.c`, `wpas_swap_tkip_mic_keys` and the group key's install) and `driver_ndis.c` swaps them back into `NDIS_802_11_KEY` (`wpa_driver_ndis_set_key`). A handshake that fails (a wrong passphrase) ends in a deauthentication frame. It can rekey the group key after a time (`--rekey-after`, `wpa_auth_rekey_gtk`), send two MIC failures five seconds apart (`--micfail-after`), and answers two MIC failure reports within 60 seconds with countermeasures and a deauthentication. It ends with a summary and exits 0 only when every expectation given (`--expect`) was met; the connection's end, a close or a reset (QEMU switched off with the guest may reset it), ends the reading and is not itself a failure. It builds for Windows with MinGW-w64 (`-static`) and for the build host's Linux with GCC.

Not done: a host test of the miniport's own file over the host's test kernel (`src/qa/wkndis_kern.c`). That kernel has no USB device below an adapter, and the miniport's NDIS calls are `NDIS_WDM` macros through the miniport block, so the test would need a model of the bus as well; the radio, where the logic lies, is tested whole instead.

The rig supplies six distinct SSIDs through `WKWL_SSID_0` to
`WKWL_SSID_5` (1 to 32 ASCII letters, digits, hyphens or underscores).
Generate the guest installation INF and keep the rig logs in scratch space outside the repository.
In the adapter AddReg section, write each environment value as a string
under `HKR` with the same name. For example, use
`HKR,,WKWL_SSID_0,0,"<value from WKWL_SSID_0>"` with the placeholder
substituted by the rig. The miniport reads all six values when it initializes.
Use the same values in the authenticator environment and in the guest join
commands. Set `WKWL_PSK_0` to `WKWL_PSK_2` for the three PSK-capable
networks (8 to 63 characters). An explicit `--psk SSID=passphrase` can
override a passphrase. The WPA3-only network is refused and needs no
passphrase.

Without those values the miniport fails its initialize (the adapter does
not start), and the authenticator exits with its usage text. The
miniport does not check that the six SSIDs differ; the rig guarantees
distinct values. The guest readings of task 6.9-R recorded before this
change used the earlier fixed values and are rerun with a provisioned INF.

## 2. Results

| Run | Where | Result |
|---|---|---|---|
| `qa/wkwltest/wkwlpure_test.c` with `wkwlpure.c` (`make build/wkwlpure_test`), `-Wall -Wextra -Werror` | WSL 2, `gcc` 15.2.0 | `wkwlpure: 1039 checks, 0 failures` |
| `qa/wkwltest/wkwl_alter.py` (`make wkwl-alter`) | WSL 2 | `wkwl_alter: 17 altered copies, 17 caught, 0 survived` |
| `installer/build_msvc.py wkwltest` (MSVC 6.0, the Windows 2000 DDK, `-W3 -WX`) | the build host | `build_msvc: wkwltest done`, exit 0 |
| `scripts/check-imports.py` over `WKWLTEST.SYS` | the build host | `WKWLTEST.SYS: 27 imports, list wkwltest.sys.allow`, `check-imports: 1 images, 0 failed` |
| `qa/wkwltest/auth/build_auth.py`, MinGW-w64 `gcc` (Windows) and `gcc` 15.2.0 (WSL 2) | the build host | both built |
| `qa/wkwltest/auth/selftest.py`, each build | the build host | `wkwlauth selftest: 13 checks, 0 failures`, each |

The test covers: the start and its `HELLO` frame; every OID of the supported list answered, the set-only ones refused as queries; a short buffer answered with the size needed; the scan list parsed as `driver_ndis.c` parses it (six entries, each a multiple of 4 bytes, the SSID, privacy, the security elements, the transition network's two key managements and the WPA3 network's one); `driver_ndis.c`'s probe of the modes and `OID_802_11_CAPABILITY`; the MAC options; each network joined with the modes that fit it and not with others, the WPA3-only one never, the association frame, the connection told once, the association information and its fixed fields; a BSSID set narrowing the join; a new association and an empty SSID; keys built as `driver_ndis.c` builds them, the pairwise key's checks, the receive sequence counter, the key frames, the encryption status as keys come and go; WEP keys, and a WEP key kept over the association it joins; the infrastructure mode and the disassociation; the frames let through or held back, by association, by key, by packet filter and multicast list; the frames from the access point and their checks; the MIC failure's status buffer; the queue of eight frames; `AutoJoin` for each network; the halt's leaving.

The self-test plays a station over the socket: an association to the WPA2-PSK network answered with message 1 of the 4-way handshake from its BSSID, an association to the WPA3-only network refused, a message 2 with a wrong MIC ending in a deauthentication; and the connection reset rather than closed, which ends the reading: passing when the expectations were met, failing when one was not or when a frame was cut short.

## 3. The altered copies

`src/qa/wkwltest/wkwl_alter.py` copies the radio, its headers and its test to a temporary folder, changes one rule each by one text replacement that must occur once, and builds and runs the test against it, the unaltered copy first, which passes. Each of the 17 is caught by the test: WEP keys cleared by a new association; the MAC options naming end-of-transmit indications; the association information without the access point's address; CCMP read as enabled with no key; a pairwise key of another access point taken; unkeyed data received; unkeyed data sent; a frame of type 88B5h sent for the system; a deauthentication taken from another access point; the WPA3-only network joined; the transition network refused; the station's RSN element replaced by the WPA element; `KeyRSC` read at offset 20; the scan list's entries not rounded to 4 bytes; any multicast address taken where a list is set; the disconnection before a new connection lost; a full queue dropping its oldest frame instead of the new one.

## 4. The reading on Windows 2000

An emulator reading, single: Windows 2000 on QEMU 11.1.0 (`-machine pc,acpi=off`, `pentium3`, 512 MB), `usb-net` on a PIIX3 UHCI controller with the MAC address `52:54:00:57:4c:01`, its network a hub of QEMU's user network and a socket to the authenticator on the build host's loopback, started with `--expect hello --expect open`. The miniport installed from `wkwltest.inf` by Have Disk with `AutoJoin` 5 (the open network), no supplicant; the rig and its scripts are outside the tree. Three readings came before it, each with the same rig:

- The image was not copied by the install (the rig's install program read the media notice of 2000's Net class installer, which is in wide characters, as ANSI, and skipped the file), so the adapter stayed with problem 31; nothing of the miniport ran. The rig then placed the image in `system32\drivers` before the install.
- The image loaded and the adapter stayed with problem 10, the start failed. The debug console's lines were added to read why: the configuration chosen (index 1, 50h bytes, control interface 0 and data interface 1), its selection answered `STATUS_SUCCESS`, and the data interface's `URB_FUNCTION_SELECT_INTERFACE` (function 1) answered with the IRP's status `C0000023`, `STATUS_BUFFER_TOO_SMALL`, and the URB's status 0: the interface's length was zero. The miniport now sets it.
- Every check passed but the authenticator's exit: QEMU, switched off with the guest, ended the socket with a reset, which the authenticator took as a failure. It now ends on a reset as on a close.

The reading itself, with this branch's `WKWLTEST.SYS` and authenticator:

```
WKWLTEST: registered 00000000
WKWLTEST: initialize, media offered 0000000E
WKWLTEST: configurations 00000002
WKWLTEST: configuration index and length 00000043
WKWLTEST: configuration index and length 00010050
WKWLTEST:   CDC Ethernet, control and data interfaces 00000001
WKWLTEST: select configuration 00000000
WKWLTEST: select interface, data interface and setting 00000101
WKWLTEST:   status 00000000
WKWLTEST:   pipes 00000002
WKWLTEST: usb started 00000000
WKWLTEST: initialized, AutoJoin 00000005
```

The adapter started (problem 0); the guest got an address of QEMU's user network through it by DHCP and pinged `10.0.2.2`, 4 sent, 4 received; the authenticator logged `HELLO 52:54:00:57:4c:01`, `ASSOC 52:54:00:57:4c:01 <configured SSID> auth 0 encr 1`, `OPEN <configured SSID>`, `END reset` and `SUMMARY seen=0xc0 expected=0xc0 result=PASS`, exit 0. The authenticator's self-test passed on both builds after the change (`wkwlauth selftest: 13 checks, 0 failures`); the build before it fails its three reset checks.

On Windows XP and Server 2003 the miniport was installed from an NT-form copy of that INF (tracked as `wkwltestnt.inf`), with the Windows NT signature and without the Windows 9x sections: Windows XP's Net class installer refuses `wkwltest.inf` with 0xE0000100 (`wpa-xp-family.md`, section 4.1).

## 5. Not run

Every other guest reading (R4): the miniport and the supplicant joining through it on the systems other than 2000, XP SP3 and Server 2003 (the XP family's readings, with the authenticator comparing the keys of a real handshake for WPA2-PSK, are in `wpa-xp-family.md`, section 4), and, on every system, the other cases: WPA-PSK with TKIP, the transition-mode network, the WPA3-only refusal, a wrong passphrase, a group rekey, a MIC failure and the adapter plugged out and in. The rig is outside the tree.
