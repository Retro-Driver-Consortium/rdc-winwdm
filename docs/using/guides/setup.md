# Installing RDC WinWDM

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

This page shows, step by step, how to install RDC WinWDM with Setup. The screenshots are of Windows 95 (retail and OSR2) with Setup's default choices; the other systems show the same pages, and [On other systems](#on-other-systems) names what differs. For the full list of choices, see [Install](../install.md).

You need the RDC WinWDM kit, unzipped with its folders kept together.

1. Run `SETUP.EXE` at the top of the kit. It starts the installer in the `DESKTOP` folder. On the Welcome page, click **Next**.

   ![Welcome page of RDC WinWDM Setup 1.3 on Windows 95](../../images/usage/install-95-01-welcome.png)

2. On **Choose Components**, **NDIS layer (optional)** starts ticked. The layer runs newer NDIS 5 and Windows 7 (NDIS 6.20) network adapter drivers on older Windows; keep it if you will use a network adapter that Windows' own drivers do not cover. Click **Next**.

   ![Choose Components page on Windows 95 with NDIS layer (optional) ticked](../../images/usage/install-95-02-components.png)

3. On **Reported levels**, choose the **WDM level** and the **NDIS level**. The page names the system as "WDM none, NDIS 4.0". On a first installation the defaults are **Report WDM 6.00 (approximate)**, which supplies Windows Vista and 7 kernel functions that newer drivers need (some of them behave only approximately, and on Windows 95 time and processor functions are more limited), and **NDIS 6.20 (Windows 7)**. **Report WDM 1.00 (default)** and the other levels are the choices for drivers that need less. **WPA and WPA2 for Wi-Fi** starts ticked; it installs the supplicant for Wi-Fi adapters, and clearing it also clears NDIS 6.20. Click **Next**.

   ![Reported levels page on Windows 95: Report WDM 6.00 (approximate), NDIS 6.20 (Windows 7) and WPA and WPA2 for Wi-Fi chosen](../../images/usage/install-95-03-levels.png)

4. Setup copies its files and creates the Start menu group. **Show details** lists each step. Wait for it to finish.

   ![Installing page of Setup, copying files into C:\WINDOWS\WINWDM](../../images/usage/install-95-04-installing.png)

5. On **Completing RDC WinWDM Setup**, click **Finish**, and restart Windows when it asks. Restart before you open **RDC WinWDM Info**: until then the kernel driver is not loaded and Info reports it unavailable. After the restart, the installation is complete.

   ![Completing RDC WinWDM Setup page](../../images/usage/install-95-05-finish.png)

## After the restart

Setup puts a group in the Start menu and nothing on the desktop. Open the Start menu, **Programs**, **RDC WinWDM**:

- **RDC INF Converter** writes a copy of a vendor's network driver package that Windows 95 can install. See [RDC INF Converter](../inf-converter.md).
- **RDC WinWDM Info** shows whether the kernel driver is running.
- **Wireless networks** lists and joins Wi-Fi networks, with the supplicant installed. See [Wireless networks](../wireless.md).

![The Start menu, Programs, RDC WinWDM group on Windows 95, with RDC INF Converter, RDC WinWDM Info and Wireless networks](../../images/usage/install-95-06-start-menu.png)

To change what is installed, run Setup again; to remove the kit, use **Add/Remove Programs** in Control Panel. See [Install](../install.md).

## On other systems

- **Windows 98 Second Edition and Me:** the same pages. On a first interactive installation **NDIS layer (optional)** and **KMDF framework (optional)** start ticked ([The first window's defaults](../install.md#the-first-windows-defaults)). Setup reports that it placed the NDIS templates in `C:\WINDOWS\SYSTEM\WKN51`; click **OK**. The Start menu group also has **Adopt network adapters** and **Release network adapters** (see [route B](../ndis.md#route-b-on-windows-98-se-and-me) and the [Intel 4965 on Windows Me](./wifi-intel4965-me.md) guide). On Windows 98 Second Edition, network adapters with converted drivers do not work yet in v1.3 ([Known limitations](../known-limitations.md)).
- **Windows NT 4.0 with Explorer:** use an administrator account. After **Choose Components** comes a **KMDF framework** page; keep **RDC framework (KMDF 1.9 and 1.11), recommended**. If the kit's drive is FAT, Setup warns that the drive keeps no file permissions and carries on. With Program Manager, or on NT 3.1 to 3.51, run `NT3\SETUP.EXE`; its pages differ.
- **Windows 2000, XP and Server 2003 (x86 and x64):** use an administrator account. On XP and Server 2003, keep **KMDF framework (optional)** ticked if you will run Windows 7 network drivers. On Windows 2000, clear it if you plan to add NDIS 6.20: the NDIS 6.20 Setup there refuses while the kit's own KMDF is installed ([Install](../install.md)). On XP and Server 2003 an **NDIS 6.20** page follows **Reported levels**; keep **NDIS 6.20 (Windows 7)** ticked for Windows 7 network drivers. If **WPA and WPA2 for Wi-Fi** is ticked, the supplicant's own Setup opens afterwards: click **Install**, then **Close**. Remove the kit with **Add or Remove Programs**. For Wi-Fi on XP, see [The T2UB Nano on Windows XP and Server 2003](./wifi-usb-xp.md).
