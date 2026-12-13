# Wireless networks with WPA and WPA2

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Approval of the inventoried guide and program wording, including the window's title, the installer's box, its entry in Add/Remove Programs, its messages and its button labels, is recorded in roadmap question 566. What the WPA and WPA2 supplicant is, what each system needs of it, how it is installed, used and removed, and where the keys it keeps are stored. The design is design record 0036; this page says what to do.

The supplicant is the one program that joins a Wi-Fi network for the NDIS 5 Wi-Fi drivers this kit carries that implement the WPA OIDs. It joins WPA-PSK and WPA2-PSK networks with TKIP or CCMP, and it joins a WPA3 network in transition mode over WPA2-PSK; a WPA3-only network cannot be joined. Open and WEP networks are joined through the same program. It does no WPA-Enterprise.

On Windows XP and Windows Server 2003, including their x64 editions, it is offered beside Windows' own wireless settings, for an adapter those settings do not configure (below). The Windows 3.x form is planned for release 3.

Which network driver to try first for a Wi-Fi adapter, NDIS 5 or NDIS 6, is in [Which driver to try first](ndis.md#which-driver-to-try-first). (Draft wording for the maintainers.)

## The systems and what each needs

The supplicant works through the NDIS layer on Windows 95 and Windows NT 3.1 to 4.0, and through a protocol of its own, WKNWPA, on Windows 98, ME, 2000, XP and Server 2003.

| System | What it needs |
|---|---|
| Windows 95 and Windows NT 3.1 to 4.0 | the NDIS layer of this kit, with the Wi-Fi adapter added to the network settings, as [ndis.md](ndis.md) describes |
| Windows 98 and ME | the protocol `WKNWPA.VXD`, added by hand to the system's network settings from the kit's `NDIS` folder. The Intel 4965 with the Windows 7 `netw5v32.sys` driver on Windows Me also needs [route B](ndis.md#route-b-on-windows-98-se-and-me); on Windows 98 Second Edition, adapters with converted drivers do not work yet in v1.3 |
| Windows 2000 | the protocol `WKNWPAP.SYS`, added the same way |
| Windows XP and Server 2003 (x86 and x64) | the Wi-Fi card's own driver, the protocol `WKNWPAP.SYS` added the same way, and an adapter that Windows' own wireless settings do not configure (below) |

Setup's WPA component, or the separate `WPA\SETUP.EXE`, places the protocol for Windows 98, ME, 2000, XP and Server 2003 (see [ndis.md](ndis.md) and design record 0036). Once it has placed it, the protocol is added on Windows 98 and ME in Control Panel (with a USB adapter and its vendor NDIS 5 driver, keep the adapter plugged in while you add the protocol: Windows binds a new protocol only to the adapters present, and a protocol added while it is unplugged leaves WKWPA with no adapter to scan): Network, Add, Protocol, then Have Disk, giving the kit's `NDIS` folder, inside the folder the kit was installed to; on Windows 2000 in the Local Area Connection Properties: Install, Protocol, then Have Disk, giving the same folder. On Windows 98 First Edition and Second Edition Setup also places a copy of `WKNWPA.INF` in Windows' `INF` folder, which Windows needs to bind the protocol to each further adapter, the Wi-Fi adapter among them; without it Windows showed a Select Device list for each further adapter and, when that was cancelled, left the protocol unbound there. Setup never replaces a file of that name it did not place (it keeps it and says so when it is not the protocol's INF, and the list can then still appear), and the supplicant's removal deletes only the copy Setup placed.

## Windows XP and Server 2003

Windows XP's own wireless settings (Wireless Zero Configuration) do not join some networks, such as one that offers WPA2 and WPA3 together; the supplicant joins it over WPA2. Two programs must not configure one adapter, so before you use the supplicant, let Windows give the adapter up: on XP with Service Pack 3, or Service Pack 2 with the Wireless LAN API update, open the adapter's Wireless Network Connection Properties and, on the Wireless Networks tab, clear "Use Windows to configure my wireless network settings"; on 32-bit Server 2003, and on 32-bit XP Service Pack 2 without that update, stop Wireless Zero Configuration instead. While Windows still configures the adapter, or may, the supplicant's window says so and offers "Stop Wireless Zero Configuration". That button asks first, then sets the Wireless Zero Configuration service to Disabled and stops it; Windows then configures no wireless adapter until you set the service back to Automatic in Services.

On Windows XP Professional x64 Edition and Windows Server 2003 x64, the supplicant cannot read the per-adapter setting: these systems as installed have no `wlanapi.dll` it can use. Even if you have cleared "Use Windows to configure my wireless network settings", click "Stop Wireless Zero Configuration" in the supplicant window and confirm before using the adapter.

On Windows XP and Server 2003 Setup places the supplicant in a folder of its own, `WKWPASVC` in the Windows folder, which it makes itself so that only administrators can change it; on a FAT volume, which keeps no permissions, that folder can be changed by any user, as the rest of Windows there can. The supplicant checks before it takes the adapter, before every change it makes to the radio, and every ten seconds while it uses the adapter. It does not take an adapter Windows configures, or one it cannot tell about. If the setting is ticked again, or the service started, while the supplicant uses the adapter, the supplicant makes no further change to the radio from the first check that sees it, and lets the adapter go without disconnecting it, so that Windows' own connection stands; a change the check before had allowed may already have been made. An adapter unplugged and plugged back in is checked again before the supplicant changes anything on it.

Run the kit's `SETUP.EXE`; on these systems it starts DESKTOP Setup, which installs the kit. Tick "WPA and WPA2 for Wi-Fi" on **Reported levels**; after the kit, Setup runs `DESKTOP\WPA\SETUP.EXE`, which opens with the supplicant ticked because the WPA box is carried into it ([install.md](install.md#the-first-windows-defaults)). Make sure it is ticked there to install the supplicant; no NDIS layer is needed. Unattended, `SETUP.EXE /S /WPA` installs the kit and the supplicant, and `DESKTOP\WPA\SETUP.EXE /S /WPA` the supplicant alone. Removing the kit in Add or Remove Programs removes the supplicant first. <!-- TODO(win95lvl): the box name "WPA and WPA2 for Wi-Fi" waits for wt/win95lvl. -->

1. As an administrator, open Network Connections from Windows Control Panel. On x64, use Windows' own Network Connections window. Open the wireless adapter's Properties and choose **Install**, **Protocol**, then **Have Disk**.
2. Browse to `WKNWPAP.INF` in `WKWPASVC` in the Windows folder and select "WINWDM WPA supplicant protocol". Keep the INF and its driver source together in that folder. On x64 the source is `WKNWPA64.SYS`, which Windows installs as `WKNWPAP.SYS`.

To remove the supplicant, disconnect in the supplicant window. In the same Network Connections window, open the wireless adapter's Properties, select "WINWDM WPA supplicant protocol" and choose **Uninstall**. Restart if Windows asks, then remove "RDC WinWDM WPA supplicant" from Add or Remove Programs. Where a file is still in use, the removal finishes when Windows restarts, and Setup says so. Wait for that restart before installing the supplicant again.

If the adapter uses a converted Windows 7 driver on XP x64 or Server
2003 x64, select **NDIS 6.20 (Windows 7)** in DESKTOP Setup. This also
selects the own KMDF. Restart before using the adapter. The supplicant
remains a separate choice in the child. Remove NDIS 6.20 before removing
the own framework. See [NDIS adapter installation](ndis.md#ndis-620-drivers-on-windows-2000-xp-and-server-2003).

## Installing it

On **Reported levels**, choose "WPA and WPA2 for Wi-Fi" below **NDIS 5.1**
in the **NDIS level** group. Setup starts the box unticked, even when 5.1 is chosen, and choosing a
level leaves it as you set it (maintainers: the Wi-Fi client choice starts
unticked by default, even when NDIS 5.1 is chosen). It starts ticked only
with `/WPA`, over an installed supplicant, or on a first interactive DESKTOP Setup without switches, where it is ticked wherever it is enabled ([install.md](install.md#the-first-windows-defaults)). You can change
the box whenever it is enabled. WPA can use the system's NDIS on Windows
98 SE, Me and 2000 with the optional layer off; on a first installation clearing the optional layer
clears the box there, and you can tick it again. Windows 95 and NT 3.x/4.0
require the NDIS layer. Windows 98 First Edition requires its NDIS
supplement when offered.
On an installed kit, the box starts checked if WPA is installed. Clear it
and continue through Setup to remove the supplicant. On Windows 98 SE, Me and 2000, clearing the optional NDIS layer in maintenance also clears the box; tick it again if you clear and re-add the layer and want to keep WPA. DESKTOP Setup on Windows 98, Me and 2000 can also
adopt the pre-maintenance kit. To add the supplicant unattended,
use `/S /WPA` when NDIS is installed, or add both with `/S /NDIS /WPA`.
To remove only the supplicant, use `/S /REMOVE-WPA`. See
[Changing installed components](install.md#changing-installed-components).

The DESKTOP package also supplies the separate `WPA\SETUP.EXE` and a
"RDC WinWDM WPA supplicant" entry in Add/Remove Programs after installation.
On Windows 98 First Edition, install the NDIS 5.0 supplement before running
`WPA\SETUP.EXE`.
Remove the WPA protocol through the system's network settings where one
has been installed. On Windows 98 and Me, select "WINWDM WPA supplicant
protocol" in Control Panel, Network, choose **Remove** and restart Windows
before removing the supplicant or the kit; the removal refuses while the
protocol is still installed and says so ([removing the kit on Windows 98
SE and Me](install.md#removing-the-kit-on-windows-98-se-and-me)).
Removing the kit removes the supplicant first.
On Windows 95 and NT 3.x/4.0, removing the NDIS layer also removes the
supplicant.

## Using the window

"RDC Wireless Networks" is the window, opened from "Wireless networks" in the Start menu, Programs, **RDC WinWDM** (on NT 3.x, the Program Manager group). Setup makes no desktop shortcut; an earlier kit's is left as it is. Draft wording for the maintainers. Below Windows XP it is a list of the networks in range, each with its signal, its security and a padlock where it has a key, as on Windows XP; on Windows XP, XP x64 and Server 2003 it is the window described after it (design record 0126).

The WKWPA window looks for networks on open only when the list is empty and the adapter is disconnected. While connected or connecting, use "Refresh" to scan manually. Launching WKWPA again brings the existing window to the front.

The Wireless networks window in `WKWPA.EXE` can show "The network was not found." from an earlier connection attempt ([issue 0026](../issues/0026-wkwpa-stale-network-not-found-line.md)).

### Windows 95, 98, ME, NT 4.0 and 2000; NT 3.1 to 3.51

The window lists the networks in range, one a row: its name with bars for its signal (five for a strong one) and a padlock for one with a key, then its security, its signal in words (Strong, Good, Fair, Weak, Very weak) and its status: Connected, Connecting, or Saved for a network whose key is kept. The connected network comes first, then the saved ones, then the others by signal. Above the list are the adapter, the state, the last failure and the notices of the window described below; under it:

- "Refresh" looks for networks again.
- "Connect", or a double-click or Enter on a row, joins the network. For a network with a key that is not saved yet it asks for the key twice ("Network key" and "Confirm network key"): a passphrase of 8 to 63 characters or 64 hexadecimal digits, or a WEP key in its forms. A network joined this way is saved and joined first from then on; the other saved networks keep their "Connect automatically". On the connected network the button reads "Disconnect": the supplicant then joins no network by itself until you click Connect or the service (on Windows 95, 98 and ME, the program) starts again.
- "Add a hidden network..." joins a network that does not announce its name: its name, its security (Open; WEP; WPA-Personal or WPA2-Personal) and its key.
- "Advanced..." shows the saved networks in the order they are joined, each "automatic" or "manual". "Move up" and "Move down" change the order, "Remove" removes a network and its key, and "Properties..." shows a network's name and security, its "Connect automatically when this network is in range" box, and a new key to replace the saved one (leave it empty to keep it). Nothing changes until you click OK; Cancel drops every change.

On Windows 95, 98, ME, NT 4.0 and 2000 the program is `WKWPA.EXE`: it opens from its icon in the notification area and closing it puts it back there; on ME and 2000, while it is hidden, a balloon from the icon tells you when a network is joined or left, or a join failed. On 2000, while Wireless Zero Configuration holds the adapter, the window says so and offers "Stop Wireless Zero Configuration", as on XP. On NT 3.1, 3.5 and 3.51 the program is `RDCWPA3.EXE`, opened from the "Wireless networks" icon in Program Manager's group; minimized, its icon shows the state; closing it ends the program, and the service keeps the network.

On Windows 95, 98 and ME the window is what holds the supplicant, and Setup starts it with Windows, in the background with its icon in the notification area, so a saved network is joined by itself at each start. To change that, right-click the icon and choose **Start Wireless networks and join automatically when Windows starts**; a tick shows that it is on, as Setup leaves it. When it is off, no network is joined when Windows starts: open **Wireless networks** from the Start menu to connect. The setting is for the whole computer: it is the `WINWDM WPA` value under `HKEY_LOCAL_MACHINE\Software\Microsoft\Windows\CurrentVersion\RunServices`, which Setup writes; removing the supplicant removes it whether it is on or off. On NT 3.1 to 4.0, 2000, XP and Server 2003 the service joins at each start and the window does not start with Windows, so the menu has no such item.

### Windows XP, XP x64 and Server 2003

The window shows:

- the adapter: a list when more than one wireless adapter is present, else its name; an adapter with no confirmed WPA-PSK support says that WPA and WPA2 networks cannot be joined with it; with no adapter, "No wireless adapter that this program can use was found."
- the state: not connected; connecting to a network; connected to a network, with its security (WPA2-Personal, WPA-Personal, WEP, open) and its cipher; and the last failure, plainly ("The key may be wrong").
- the networks seen: each network's name, security and signal, with "Refresh"; a WPA3-only network is listed as one that cannot be joined, a transition-mode network as WPA2; a hidden network is joined by "Add a network by name".
- Connect, which asks for the key only when the network has none saved: a passphrase of 8 to 63 characters, or 64 hexadecimal digits, or a WEP key in its forms. "Connect automatically" is kept with the network.
- the saved networks, in their order (the first is joined), and "Forget", which removes a network and its key.

### On every system

On Windows 95, 98, ME, NT 4.0, 2000, XP and Server 2003 the window opens from an icon in the notification area, the icon's tip "RDC Wireless Networks" followed by the state; on NT 3.1 to 3.51 from an icon in Program Manager's group. On the NT family the supplicant is a service that starts with the system, so a network is joined before anyone logs on; on Windows 95, 98 and ME the one program starts before logon.

The icon in the notification area also shows the state: the antenna with a red cross when no network is joined, no adapter can be used or the supplicant cannot be reached; with two olive waves while it looks for networks or connects; with three green waves once it is connected. The window and its shortcut carry the program's icon, the antenna with blue waves and a padlock.

## The address after joining

On a system that does not ask for an address again when the link comes up, renew it after joining: `ipconfig /renew` on the NT family, `WINIPCFG` on Windows 95, 98 and ME.

## Where the keys are kept

For a WPA or WPA2 network, what is kept is its PMK as 64 hexadecimal digits, never the passphrase, so a passphrase used for other things is not left on the disk. It is written, one key per network with the network's SSID and security, under `HKEY_LOCAL_MACHINE\SOFTWARE\WINWDM\Supplicant`. WEP keys are kept as entered.

On the NT family only LocalSystem and the Administrators group can read the keys, and anyone who can read the system's hive from outside the running system. On Windows 95, 98 and ME there is no such protection: any program, or anyone with the disk, can read them. "Forget" deletes a network's key, and removing the supplicant deletes them all.

## The random numbers it needs

The supplicant takes the random values its handshakes need from the system's CryptoAPI (`CryptGenRandom`). Where CryptoAPI is absent (Windows NT 3.x and Windows 95 without it) it falls back to a generator seeded from timing samples (design record 0076). That source credits no entropy: the timing is not shown to be unpredictable, so it is weaker than CryptoAPI, and the maintainers accepted it so that WPA and WPA2 work on those systems at all. If neither source gives bytes, no WPA or WPA2 network can be joined; open and WEP networks still can.

## Native Wi-Fi readings

On Windows Me, the Intel 4965 with the Windows 7 `netw5v32.sys` driver joined a network, took a DHCP address and answered ping on the kit 10 build of v1.3. On Windows 98 Second Edition, adapters with converted drivers do not work yet in v1.3: the Intel 4965 is adopted but has no recorded traffic on a v1.3 build. Record 0119, section 5, records earlier emulator readings on Windows 98 SE and Me of the Intel 4965, using trace builds with the USB tap; they are history, not a claim for v1.3. The MT7612U also needs the 98-family CNG integration, which comes in the next release (maintainers). USB Wi-Fi adapters with Windows 7 drivers work on Windows Me: on kit 11 the real T2UB Nano joined a WPA2-PSK network through the supplicant, took a DHCP address and answered pings ([USB wireless adapter on Windows Me](guides/wifi-usb-me.md)); with such an adapter, start-up pauses about 1 to 2 minutes, the first scan can be empty (refresh after about 30 seconds) and shutdown can stall at the logo (power off, do not reset). On Windows 98 SE they do not work yet: a real computer stopped at start-up with a fatal exception 0E after the converted driver was installed through Device Manager and adopted ([Known limitations](known-limitations.md)).

See the [Native Wi-Fi test records](../testing/native-wifi-readings.md) and the release notes' [real TP-Link T2UB Nano matrix](release-notes.md#wi-fi-read-with-the-real-tp-link-t2ub-nano).

Start-up loss. A strict probe window of 36 rounds showed packet loss at the start of a connection on the native route. The scan-quiet change (design record 0143) is in this release. The real-T2UB readings after it on Server 2003 x64 and XP x64 (`homewifi2-2003-x64-140`, `homewifi2-xp-x64-140`) each hold 36 round-trip samples over the window, with the supplicant's state completed in the last round. Server 2003 x86 has one too (`homewifi2-2003-x86-101`, 36 samples; the run's overall verdict is fail, on its native replug probe, and its RDC supplicant, handover and removal pass). Windows 2000, XP x86 and the 98 family have no such reading, and the first seconds of a connection there stay a limit of the release.

## What it does not do

- WPA-Enterprise and WPA2-Enterprise (802.1X with EAP), which need TLS, certificates and their user interface; WPA3 (SAE and management frame protection); ad hoc networks; fast roaming (802.11r) and pre-authentication.
- Direct Native 802.11 requests. With a Native 802.11 miniport, the supplicant's NDIS 5 Wi-Fi requests go through the NDIS 6 layer's Native 802.11 face; vendor NDIS 5 Wi-Fi cards are unchanged.
- More than one supplicant per adapter.
- Any change to the translators' answers to the system, the system's NDIS or its protocols.
