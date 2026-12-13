# TP-Link Archer T2UB Nano on Windows XP and Server 2003

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

This page shows, step by step, how to join a Wi-Fi network on Windows XP Service Pack 3 (32-bit) with the TP-Link Archer T2UB Nano and RDC WinWDM. Notes at the end of each part say what differs on Windows XP Professional x64 Edition and on Windows Server 2003 (x86 and x64). The T2UB Nano is a USB adapter with Wi-Fi and Bluetooth on one stick; its Wi-Fi chip is a Realtek RTL8821CU, and TP-Link's Windows 7 driver for it, `rtwlanu.sys`, is an NDIS 6 driver built on KMDF. RDC WinWDM runs that driver unchanged through its NDIS 6.20 layer ([NDIS 6.20 drivers on Windows 2000, XP and Server 2003](../ndis.md#ndis-620-drivers-on-windows-2000-xp-and-server-2003)). The Bluetooth half gets no driver.

This page differs from the route B of Windows 98 Second Edition and Me (on Me the same adapter works, see [USB wireless adapter on Windows Me](./wifi-usb-me.md); on 98 Second Edition USB adapters with Windows 7 drivers do not work yet, see [Known limitations](../known-limitations.md)) in four ways: Setup offers **NDIS 6.20 (Windows 7)** in place of the 98 NDIS layer; the converted driver is installed from Device Manager (**Update Driver**), which works on XP; the supplicant is added in Network Connections; and Windows' own wireless settings must let go of the adapter before the supplicant joins a network.

The steps follow the real T2UB on Windows XP Service Pack 3 x86; this page has no screenshots yet. The adapter was not yet read with a join through Windows' own wireless settings (see [Known limitations](../known-limitations.md)); this page uses the RDC supplicant.

You need:

- the RDC WinWDM kit, unzipped with its folders kept together (this page uses `C:\rdc-winwdm-1.3`);
- TP-Link's Windows driver package for the Archer T2UB Nano, unzipped to a folder of its own; take the `Windows_7_32bit` folder on XP x86 and Server 2003 x86 and the 64-bit folder on the x64 editions (this page uses `C:\T2UB`); do not change its files;
- the name of your Wi-Fi network and its key;
- an administrator account.

Keep the adapter unplugged until step 1 of part 3.

## 1. Install RDC WinWDM with NDIS 6.20 and the supplicant

1. Run `SETUP.EXE` at the top of the kit. On these systems it starts DESKTOP Setup. On the first page, click **Next**.
2. On **Choose Components**, keep the choices Setup offers. On **Reported levels**, tick **WPA and WPA2 for Wi-Fi**. On the NDIS 6.20 page, keep **NDIS 6.20 (Windows 7)** ticked, or tick it. It starts ticked where Setup can supply the framework the driver needs. The driver is a KMDF driver, which this choice also covers: on XP x86 and Server 2003 x86 NDIS 6.20 brings its own KMDF pair; on the x64 editions Setup selects the kit's own KMDF by itself.
3. After the kit, Setup starts the supplicant's own Setup (`DESKTOP\WPA\SETUP.EXE`). The WPA box you ticked in step 2 is carried into it, so it opens with **RDC WinWDM WPA supplicant** ticked. Make sure it is ticked, and click **Install**.

4. When the supplicant's Setup has installed, click **Close**, as [Installing RDC WinWDM](./setup.md) shows. Restart Windows if Setup asks; on the x64 editions always restart before you start the adapter, so that the framework is selected.

Windows XP x64 and Server 2003 x64: if the kit's Microsoft KMDF route is already installed, Setup stops with exit code 2 before it changes anything; remove it with `SETUP.EXE /REMOVE-KMDF`, restart, and run Setup again ([Install](../install.md)). The x64 editions load Windows 7 drivers through the kit's own KMDF only; there is no fallback to Microsoft's.

## 2. Convert TP-Link's driver

1. Open the Start menu, **All Programs**, **RDC WinWDM**, **RDC INF Converter**.
2. In **Driver folder**, give TP-Link's folder (`C:\T2UB\Windows_7_32bit`). Set **Target system** to "Windows XP (xp)" and **Bitness** to x86; on Server 2003 choose "Windows Server 2003", and on the x64 editions **x64** with the 64-bit folder. Tick **Bind through the WKN6 loader**. Keep the proposed output folder.
3. Click **List devices**, type `C820` in **Find** and click **This computer's**; as the adapter is not plugged in yet, nothing is matched: select the T2UB's row ("TP-Link Wireless USB Adapter") yourself. The converter says "Devices selected: 1 of 2."
4. Click **Convert**. The box "What was done, and the warnings" says the INF was written and names the report `INFCONV.TXT` in the output folder. The driver's file is installed unchanged under a generated name, `rdcwkn6_<prefix>.sys`.

Close the converter.

## 3. Plug in the adapter and install the converted driver

Windows XP installs a driver from Device Manager. Do not let Found New Hardware search for it; it does not know the converted driver.

1. Plug the T2UB into a USB port. When **Found New Hardware** starts for the Wi-Fi function, click **Cancel**. Do the same for the Bluetooth function. There is no driver for that half here.
2. Open **Control Panel**, **System**, **Hardware**, **Device Manager**. The Wi-Fi function is listed without a driver, under Other devices or Network adapters, with a yellow mark.
3. Right-click it, choose **Properties**, the **Driver** tab and **Update Driver...**. In the Hardware Update Wizard choose **No, not this time** and click **Next**.
4. Choose **Install from a list or specific location (Advanced)** and click **Next**.
5. Choose **Don't search. I will choose the driver to install.** and click **Next**.
6. If the wizard asks for the type of hardware, choose **Network adapters** and click **Next**. Click **Have Disk...**, give the converter's output folder and click **OK**, select "TP-Link Wireless USB Adapter" and click **Next**.

7. Windows warns that the software has not passed Windows Logo testing, or that the driver is not signed: the converted INF no longer matches TP-Link's catalog. Click **Continue Anyway**.
8. When the wizard says it has finished installing the software, click **Finish**.
9. In Device Manager, **Network adapters** now lists "TP-Link Wireless USB Adapter"; its Properties say "This device is working properly." On the **Driver** tab, **Driver Details...** lists Realtek's driver under its generated name.

Windows XP x64 and Server 2003: the wizard is the same. On Server 2003 the warning is the Software Installation one; click **Continue Anyway**. On x64, Windows may refuse an unsigned driver outright if your policy is set to block; set it to warn (**System**, **Hardware**, **Driver Signing**).

## 4. Let Windows give the adapter up

Two programs must not configure one adapter ([Wireless networks](../wireless.md#windows-xp-and-server-2003)).

1. Open **Control Panel**, **Network Connections**, and the adapter's **Wireless Network Connection** Properties, **Wireless Networks** tab. Clear **Use Windows to configure my wireless network settings**, and click **OK**.

Server 2003 x86, and XP x86 Service Pack 2 without the Wireless LAN API update, have no such setting: stop Wireless Zero Configuration instead (Services, **Wireless Zero Configuration**, **Stop**), or click "Stop Wireless Zero Configuration" in the supplicant window in part 6. On XP x64 and Server 2003 x64 always use that button: these systems cannot report the per-adapter setting.

## 5. Add the supplicant's protocol

1. In **Network Connections**, open the wireless adapter's Properties, and click **Install...**.
2. Choose **Protocol** and click **Add...**, then **Have Disk...**.
3. Type the `WKWPASVC` folder inside the Windows folder (`C:\WINDOWS\WKWPASVC`) and click **OK**.
4. Select "WINWDM WPA supplicant protocol" and click **OK**. Click **Continue Anyway** if Windows warns that the software is not signed.

On the x64 editions Windows installs the 64-bit file (`WKNWPA64.SYS`) under the protocol's usual name. No restart is needed on XP.

## 6. Join a network

1. Open **Wireless networks** from the Start menu, **All Programs**, **RDC WinWDM** (Setup creates no desktop icon). The window "RDC Wireless Networks" shows the adapter and the networks in range. If yours is not listed, click **Refresh**. If the window says Windows still configures the adapter and offers "Stop Wireless Zero Configuration", click it and confirm.
2. Select your network and click **Connect**. Type the key in **Network key** and **Confirm network key**, and click **OK**.
3. When the adapter has joined, the window reads "Connected to" your network and the button reads **Disconnect**.
4. Open **Start**, **Run**, type `cmd` and click **OK**. Type `ipconfig`; if no address was given, type `ipconfig /renew`. Then `ping` the gateway's address.

## If something goes wrong

- **The adapter has a yellow mark after the wizard.** Restart Windows; the x64 editions need it before an NDIS 6.20 adapter starts. If the mark stays, the framework pair is missing: run the kit's Setup again and check that NDIS 6.20 is ticked.
- **The window says Windows still configures the adapter.** Clear the setting in part 4 or click "Stop Wireless Zero Configuration".
- **A join through Windows' own wireless settings does not complete.** This is a known issue with the T2UB on XP x86 ([Release notes](../release-notes.md)); use the supplicant.
- **Your network is not listed.** A network that does not announce its name is never listed: click **Add a hidden network...** and give its name, security and key. A WPA3-only network cannot be joined; a network offering WPA2 and WPA3 is joined over WPA2.
- **The join fails with a key that may be wrong.** Click **Advanced...**, remove the network, and connect again with the right key.
- **Reporting a problem.** Run `HOSTCTL log collect REPORT.TXT` as [Collect a diagnostic report](../log-collect.md) says.
