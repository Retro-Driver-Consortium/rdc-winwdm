# Installing RDC WinWDM

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

This page shows how to install RDC WinWDM with Setup on Windows 95 (retail and OSR2). [On other systems](#on-other-systems) names what differs. For the full list of choices, see [Install](../install.md). The screenshot shows the finish page from v1.7.

You need the RDC WinWDM kit, unzipped with its folders kept together.

1. Run `SETUP.EXE` at the top of the kit. It starts the [installer for your Windows](../package.md#choose-the-folder-for-your-windows). On the Welcome page, click **Next**.

2. On **Reported levels**, choose the **WDM level**. On a first interactive installation, Setup selects **Report WDM 1.00**, the level RDC WinWDM reports on Windows 95 by default. Choose **Report WDM 6.00 (approximate)** only if your drivers need Windows 7 kernel functions: some of them behave approximately, and on Windows 95 time and processor functions are more limited. Click **Next**. On **WDM audio**, choose how programs play sound through WDM audio drivers, and click **Install**.

3. Setup copies its files and creates the Start menu group. **Show details** lists each step. Wait for it to finish.

4. On **Completing RDC WinWDM Setup**, keep **Reboot now** and click **Finish**. Restart before you open **RDC WinWDM Info**: until then the kernel driver is not loaded and Info reports it unavailable. After the restart, the installation is complete.

   ![Completing RDC WinWDM Setup page](../../images/usage/install-95-05-finish.png)

## After the restart

Setup puts a group in the Start menu and nothing on the desktop. Open the Start menu, **Programs**, **RDC WinWDM**:

- **RDC INF Converter** rewrites a newer driver's INF for an older Windows. See [RDC INF Converter](../inf-converter.md).
- **RDC WinWDM Info** shows whether the kernel driver is running.

To change what is installed, run Setup again; to remove the kit, use **Add/Remove Programs** in Control Panel. See [Install](../install.md).

## On other systems

- **Windows 95, 98 First Edition, Second Edition and Me.** On Windows 95 and on versions 4.10.1998, 4.10.2222 and 4.90.3000 of the others, **Reported levels** offers **KMDF framework (optional)**, unticked on a new installation. Tick it if your drivers are built on KMDF. See [The first window's defaults](../install.md#the-first-windows-defaults).
- **Windows NT 4.0 with Explorer.** Use an administrator account. With KMDF ticked on **Reported levels**, the **KMDF framework** page follows. Keep **RDC framework (KMDF 1.9 and 1.11), recommended** to install the kit's own framework. If the kit's drive is FAT, Setup warns that the drive keeps no file permissions and carries on.
- **Windows NT with Program Manager.** Run `nt3-4\SETUP.EXE`. The **Reported levels** page has the **Allow approximate WDM 1.20 and 6.00** box. Choose the level, click **Next**, and click **Install** on **WDM audio**.
- **Windows 2000, XP and Server 2003 (x86 and x64).** Use an administrator account. Tick **KMDF framework (optional)** where offered if your drivers are built on KMDF. Remove the kit with **Add or Remove Programs**.
