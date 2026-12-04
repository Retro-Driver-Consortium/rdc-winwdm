# Wireless networks with WPA and WPA2

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Approval of the inventoried guide and program wording, including the window's title, the installer's box, its entry in Add/Remove Programs, its messages and its button labels, is recorded in roadmap question 566. What the WPA and WPA2 supplicant is, what each system needs of it, how it is installed, used and removed, and where the keys it keeps are stored. The design is design record 0036; this page says what to do.

The supplicant is the one program that joins a Wi-Fi network for the NDIS 5 Wi-Fi drivers this kit carries that implement the WPA OIDs. It joins WPA-PSK and WPA2-PSK networks with TKIP or CCMP, and it joins a WPA3 network in transition mode over WPA2-PSK; a WPA3-only network cannot be joined. Open and WEP networks are joined through the same program. It does no WPA-Enterprise.

It is not offered on Windows XP, which has its own wireless settings to use, and the Windows 3.x form is planned for release 3. The WINWDM supplicant is later-release work.

## The systems and what each needs

The supplicant works through the NDIS layer on Windows 95 and Windows NT 3.1 to 4.0, and through a protocol of its own, WKNWPA, on Windows 98, ME and 2000.

| System | What it needs |
|---|---|
| Windows 95 and Windows NT 3.1 to 4.0 | the NDIS layer of this kit, with the Wi-Fi adapter added to the network settings, as [ndis.md](ndis.md) describes |
| Windows 98 and ME | the protocol `WKNWPA.VXD`, added by hand to the system's network settings from the kit's `NDIS` folder |
| Windows 2000 | the protocol `WKNWPAP.SYS`, added the same way |

Setup's WPA component, or the separate `WPA\SETUP.EXE`, places the protocol for Windows 98, ME and 2000 (see [ndis.md](ndis.md) and design record 0036). Once it has placed it, the protocol is added on Windows 98 and ME in Control Panel: Network, Add, Protocol, then Have Disk, giving the kit's `NDIS` folder, inside the folder the kit was installed to; on Windows 2000 in the Local Area Connection Properties: Install, Protocol, then Have Disk, giving the same folder.

## Installing it

Draft maintenance wording for the maintainers.

On **Reported levels**, choose "WPA and WPA2 for Wi-Fi" below **NDIS 5.1**
in the **NDIS level** group. With the optional NDIS layer selected,
choosing 5.1 checks the box and choosing 5.0 clears it. You can change
the box whenever it is enabled. WPA can use the system's NDIS on Windows
98 SE, Me and 2000 with the optional layer off. Windows 95 and NT 3.x/4.0
require the NDIS layer. Windows 98 First Edition requires its NDIS
supplement when offered.
On an installed kit, the box starts checked if WPA is installed. Clear it
and continue through Setup to remove the supplicant. DESKTOP Setup on Windows 98, Me and 2000 can also
adopt the pre-maintenance kit. To add the supplicant unattended,
use `/S /WPA` when NDIS is installed, or add both with `/S /NDIS /WPA`.
To remove only the supplicant, use `/S /REMOVE-WPA`. See
[Changing installed components](install.md#changing-installed-components).

The DESKTOP package also supplies the separate `WPA\SETUP.EXE` and a
"WINWDM WPA supplicant" entry in Add/Remove Programs after installation.
On Windows 98 First Edition, install the NDIS 5.0 supplement before running
`WPA\SETUP.EXE`.
Remove the protocol door through the system's network settings where one
has been installed. Removing the kit removes the supplicant first.
On Windows 95 and NT 3.x/4.0, removing the NDIS layer also removes the
supplicant.

## Using the window

"Wireless networks" is the window. It shows:

- the adapter: a list when more than one wireless adapter is present, else its name; an adapter with no confirmed WPA-PSK support says that WPA and WPA2 networks cannot be joined with it; with no adapter, "No wireless adapter that this program can use was found."
- the state: not connected; connecting to a network; connected to a network, with its security (WPA2-Personal, WPA-Personal, WEP, open) and its cipher; and the last failure, plainly ("The key may be wrong").
- the networks seen: each network's name, security and signal, with "Refresh"; a WPA3-only network is listed as one that cannot be joined, a transition-mode network as WPA2; a hidden network is joined by "Add a network by name".
- Connect, which asks for the key only when the network has none saved: a passphrase of 8 to 63 characters, or 64 hexadecimal digits, or a WEP key in its forms. "Connect automatically" is kept with the network.
- the saved networks, in their order (the first is joined), and "Forget", which removes a network and its key.

On Windows 95, 98, ME, NT 4.0 and 2000 the window opens from an icon in the notification area, the state as the icon's tip; on NT 3.1 to 3.51 from an icon in Program Manager's group. On the NT family the supplicant is a service that starts with the system, so a network is joined before anyone logs on; on Windows 95, 98 and ME the one program starts before logon.

## The address after joining

On a system that does not ask for an address again when the link comes up, renew it after joining: `ipconfig /renew` on the NT family, `WINIPCFG` on Windows 95, 98 and ME.

## Where the keys are kept

For a WPA or WPA2 network, what is kept is its PMK as 64 hexadecimal digits, never the passphrase, so a passphrase used for other things is not left on the disk. It is written, one key per network with the network's SSID and security, under `HKEY_LOCAL_MACHINE\SOFTWARE\WINWDM\Supplicant`. WEP keys are kept as entered.

On the NT family only LocalSystem and the Administrators group can read the keys, and anyone who can read the system's hive from outside the running system. On Windows 95, 98 and ME there is no such protection: any program, or anyone with the disk, can read them. "Forget" deletes a network's key, and removing the supplicant deletes them all.

## The random numbers it needs

The supplicant takes the random values its handshakes need from the system's CryptoAPI (`CryptGenRandom`). Where CryptoAPI is absent (Windows NT 3.x and Windows 95 without it) it falls back to a generator seeded from timing samples (design record 0076). That source credits no entropy: the timing is not shown to be unpredictable, so it is weaker than CryptoAPI, and the maintainers accepted it so that WPA and WPA2 work on those systems at all. If neither source gives bytes, no WPA or WPA2 network can be joined; open and WEP networks still can.

## What it does not do

- WPA-Enterprise and WPA2-Enterprise (802.1X with EAP), which need TLS, certificates and their user interface; WPA3 (SAE and management frame protection); ad hoc networks; fast roaming (802.11r) and pre-authentication.
- NDIS 6 and Native 802.11 miniports, which the NDIS 5 host does not load.
- More than one supplicant per adapter.
- Any change to the translators' answers to the system, the system's NDIS or its protocols.
