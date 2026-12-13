# Intel Wireless WiFi Link 4965AGN on Windows Millennium Edition

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

<!-- Draft wording for the maintainers. The screenshots come from kit 10 runs; the 4965 on Me is read on an emulated adapter, not a real card. -->

This page shows, step by step, how to join a Wi-Fi network on Windows Millennium Edition with an Intel Wireless WiFi Link 4965AGN (a PCI or Mini PCI Express card) and RDC WinWDM. Intel's Windows 7 driver for it, `netw5v32.sys`, is an NDIS 6 driver. RDC WinWDM runs it unchanged through its NDIS layer ([route B](../ndis.md#route-b-on-windows-98-se-and-me)) and joins WPA2 networks with its own supplicant ([Wireless networks](../wireless.md)). This guide is for the PCI card; for a USB wireless adapter with its Windows 7 driver on Me, see [USB wireless adapter on Windows Me](./wifi-usb-me.md). On Windows 98 Second Edition, adapters with converted drivers do not work yet ([Known limitations](../known-limitations.md)).

You need:

- the RDC WinWDM kit, unzipped with its folders kept together;
- Intel's Windows 7 (x86) driver package for the 4965AGN, unzipped to a folder of its own (this page uses `D:\INTEL4965`); do not change its files;
- the folder Windows Me was installed from, or its CD, in case Windows asks for its own files;
- the name of your Wi-Fi network and its key.

## 1. Install RDC WinWDM

1. Run `SETUP.EXE` at the top of the kit. On the Welcome page, click **Next**.
2. On **Choose Components**, keep **NDIS layer (optional)** ticked. The 4965's driver is not a KMDF driver: **KMDF framework (optional)** is not needed for it, and you may leave it ticked (Setup ticks it on a first installation) or clear it. Click **Next**.

   ![Choose Components page of RDC WinWDM Setup 1.3 on Windows Millennium Edition, with NDIS layer (optional) and KMDF framework (optional) ticked](../../images/usage/4965-me-01-setup-components.png)

3. On **Reported levels**, keep the levels Setup chose and make sure **WPA and WPA2 for Wi-Fi** is ticked. Click **Next**.

   ![Reported levels page on Windows Millennium Edition: WDM level Add WDM 6.00 services (approximate), NDIS level NDIS 5.1 (Windows XP) and WPA and WPA2 for Wi-Fi ticked](../../images/usage/4965-me-02-setup-levels.png)

4. Wait while Setup copies its files. On **Completing RDC WinWDM Setup**, keep **Reboot now** chosen and click **Finish**. Windows restarts.

   ![Completing RDC WinWDM Setup page with Reboot now chosen](../../images/usage/4965-me-03-setup-finish.png)

## 2. Convert Intel's driver

1. Open the Start menu, **Programs**, **RDC WinWDM**, **RDC INF Converter**.
2. In **Driver folder**, give Intel's folder (`D:\INTEL4965`). Keep **Target system** at "(this system) Windows Me x86" and **Bitness** at x86. In **Output folder**, type a new folder, for example `C:\IWLCONV`.
3. Click **List devices**. Intel's package lists many devices. Click **None**, type `4229` in **Find** (the 4965's hardware IDs read `PCI\VEN_8086&DEV_4229` or `DEV_4230`, followed by your card's subsystem; Device Manager shows yours) and select the line for your card. The converter says "Devices selected: 1 of ...".
4. Click **Convert**. The box "What was done, and the warnings" says the INF was written and that the full report is `INFCONV.TXT` in the output folder. The report names the install section shortened for the Windows 9x setup engine, the empty lists left out and the route B hook; nothing has to be edited by hand.

   ![RDC INF Converter 1.3 after Convert: driver folder D:\INTEL4965, output folder C:\IWLCONV, the Intel(R) Wireless WiFi Link 4965AGN line selected, 1 of 174 devices, and the result text Written, with warnings](../../images/usage/4965-me-04-infconv-result.png)

Close the converter.

## 3. Install the converted driver

Keep the card in its slot. Windows Me finds it at start.

1. Windows starts **Add New Hardware Wizard** and says it has found "PCI Network Controller" (or shows it at the next start after the restart in part 1). Choose **Specify the location of the driver (Advanced)** and click **Next**.

   ![Add New Hardware Wizard on Windows Me: PCI Network Controller found, Specify the location of the driver (Advanced) chosen](../../images/usage/4965-me-05-wizard-location-choice.png)

2. Choose **Display a list of all the drivers in a specific location, so you can select the driver you want.** and click **Next**.

   ![Add New Hardware Wizard: Display a list of all the drivers in a specific location chosen](../../images/usage/4965-me-06-wizard-location.png)

3. In the device type list, select **Network adapters** and click **Next**. In **Select Device**, click **Have Disk...**, type the converter's output folder (`C:\IWLCONV`) in **Copy manufacturer's files from** and click **OK**.

   ![Add New Hardware Wizard: the device type list with Network adapters selected](../../images/usage/4965-me-06b-wizard-network-adapters.png)

   ![Install From Disk box with C:\IWLCONV typed in Copy manufacturer's files from, over the Select Device window](../../images/usage/4965-me-06c-wizard-have-disk.png)

4. Windows lists "Intel(R) Wireless WiFi Link 4965AGN" from the converted INF. Select it and click **OK**. The wizard says Windows is ready to install the driver and gives the location, the converted `NETW5V32.INF`; click **Next**.

   ![Select Device window listing Intel(R) Wireless WiFi Link 4965AGN from the converted INF](../../images/usage/4965-me-07-wizard-driver-found.png)

   ![Add New Hardware Wizard: Windows is ready to install the driver, location of driver C:\IWLCONV\NETW5V32.INF](../../images/usage/4965-me-07b-wizard-ready.png)

5. Windows copies the files; if it asks for the Windows Me CD or files, insert it or give the folder Windows was installed from and click **OK**. The kit adopts the adapter for its NDIS layer while the files are copied; nothing more is asked.
6. When the wizard has finished, click **Finish** if it is offered. Windows asks "Do you want to restart your computer now?"; click **Yes**.

   ![System Settings Change message asking to restart the computer, over the Add New Hardware Wizard finish page for the Intel adapter](../../images/usage/4965-me-08-wizard-finish.png)

If the wizard does not appear, open Control Panel, **Add New Hardware**, choose **No** to automatic detection, **Network adapters**, **Have Disk...**, give the converted folder and select the Intel adapter.

   <!-- shot needed: 4965-me-09-wizard-select-device -->

After the restart, Control Panel, **Network**, lists the Intel adapter and "TCP/IP -> Intel(R) Wireless WiFi Link 4965AGN".

![Network panel on Windows Me listing the Intel(R) Wireless WiFi Link 4965AGN adapter and TCP/IP -> Intel(R) Wireless WiFi Link 4965AGN](../../images/usage/4965-me-10-network-panel.png)

## 4. Add the WPA protocol

The supplicant talks to the adapter through a protocol of its own. Add it once, with the adapter present.

1. Open Control Panel, **Network**, and click **Add...**.
2. Choose **Protocol** and click **Add...**. In **Select Network Protocol**, click **Have Disk...**.
3. In **Copy manufacturer's files from**, type the `NDIS` folder in the folder the kit was installed to (`C:\WINDOWS\WINWDM\NDIS`) and click **OK**.

   ![Install From Disk box with C:\WINDOWS\WINWDM\NDIS typed in Copy manufacturer's files from](../../images/usage/4965-me-11-network-have-disk.png)

4. Select "WINWDM WPA supplicant protocol" and click **OK**.

   ![Select Network Protocol window with WINWDM WPA supplicant protocol selected](../../images/usage/4965-me-12-network-protocol.png)

5. Back in **Network**, click **OK**. When Windows asks to restart, click **Yes**. After the restart, check that the protocol is listed in **Network**.

   ![System Settings Change message asking to restart the computer after the network settings change](../../images/usage/4965-me-13-network-restart.png)

## 5. Join a network

1. Open the Start menu, **Programs**, **RDC WinWDM**, **Wireless networks**. The window "RDC Wireless Networks" shows the adapter and the networks in range. If yours is not listed, click **Refresh**.

   ![RDC Wireless Networks 1.3 window, adapter Intel(R) Wireless WiFi Link 4965AGN, Not connected, one WPA2-Personal network listed with the name hidden](../../images/usage/4965-me-14-wifi-list.png)

2. Select your network and click **Connect**. Type the key in **Network key** and **Confirm network key**, and click **OK**.
3. When the adapter has joined, the window reads "Connected to" your network and the button reads **Disconnect**. Closing the window puts it in the notification area, from where a balloon tells you when a network is joined or left; the supplicant joins by itself at the next start.

   ![RDC Wireless Networks 1.3 window reading Connected to the network (WPA2-Personal, CCMP) with the name hidden, the Status column Connected and the Disconnect button](../../images/usage/4965-me-15-wifi-connected.png)

4. Open the Start menu, **Run**, type `winipcfg`, click **OK** and choose the Intel adapter. If it shows no address, click **Release**, then **Renew**.

   ![IP Configuration (winipcfg) window with the Intel(R) Wireless WiFi Link 4965AGN adapter chosen and its addresses hidden](../../images/usage/4965-me-16-winipcfg.png)

5. To check that data flows, open the Start menu, **Programs**, **MS-DOS Prompt**, and type `ping` followed by the **Default Gateway** address that winipcfg showed, then press Enter. Replies read "Reply from" the gateway with the bytes and time. For larger packets, type `ping -l 1400` followed by the same address. The replies arriving show that the adapter carries traffic.

   ![MS-DOS Prompt window showing ping replies from the gateway, the address hidden, Sent = 4, Received = 4, Lost = 0](../../images/usage/4965-me-18-ping.png)

## Device Manager, updating and removing the adapter

Device Manager (Control Panel, **System**, **Device Manager**, **Network adapters**) shows the adapter; its **Properties** say "This device is working properly." The **Driver** tab's file details show Intel's `netw5v32.sys`, copied unchanged into Windows `SYSTEM`, and the kit's private copy that loads it.

![Properties of Intel(R) Wireless WiFi Link 4965AGN in Device Manager, General tab: This device is working properly](../../images/usage/4965-me-17-device-manager.png)

- **Update the driver.** Convert the new package as in part 2. In Device Manager, open the adapter's Properties, **Driver**, **Update Driver...**, and give the converted folder. Then open the Start menu, **Programs**, **RDC WinWDM**, **Adopt network adapters**, enable the adapter again (clear **Disable in this hardware profile** in its Properties), and restart Windows.

  <!-- shot needed: 4965-me-19-start-adopt -->

- **Update after the adapter is already adopted.** Disable the adapter in Device Manager (**Disable in this hardware profile**) and restart Windows. Open the Start menu, **Programs**, **RDC WinWDM**, **Release network adapters**. Then **Update Driver...** as above, **Adopt network adapters** again, enable the adapter again (clear **Disable in this hardware profile**), and restart.

  <!-- shot needed: 4965-me-20-start-release -->

- **Remove the adapter.** Release it first (disable, restart, **Release network adapters**), then remove it in Device Manager (Remove on an adapter that is still adopted is refused and leaves it adopted) and remove the WINWDM supplicant protocol in **Network** if you no longer want it. See [Route B on Windows 98 SE and Me](../ndis.md#route-b-on-windows-98-se-and-me).

## If something goes wrong

- **Windows installed the adapter but the kit did not adopt it.** Run **Adopt network adapters** from the Start menu and restart; or from `SYSTEM\WKN51` run `HOSTCTL ndis6 status NNNN`, where `NNNN` is the adapter's four-digit key under `HKLM\System\CurrentControlSet\Services\Class\Net`, and see the route B section for `HOSTCTL ndis6 adopt`.
- **Windows asks for files.** Give the folder Windows Me was installed from.
- **Your network is not listed.** A network that does not announce its name is never listed: click **Add a hidden network...** and give its name, security and key. A WPA3-only network cannot be joined; one that offers WPA2 and WPA3 is joined over WPA2.
- **The join fails with a key that may be wrong.** Click **Advanced...**, remove the network and connect again with the right key.
- **Other joins on Me.** The WPA2 join is read on an emulated adapter; the open-network and second-profile joins on Me are a known issue ([Known limitations](../known-limitations.md)).
- **Reporting a problem.** Run `HOSTCTL log collect REPORT.TXT` as [Collect a diagnostic report](../log-collect.md) says.
