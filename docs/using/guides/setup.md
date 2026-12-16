# Installing RDC WinWDM

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

This page shows how to install RDC WinWDM with Setup on Windows 95 (retail and OSR2). [On other systems](#on-other-systems) names what differs. For the full list of choices, see [Install](../install.md). The screenshot shows the finish page from v1.3.

You need the RDC WinWDM kit, unzipped with its folders kept together.

1. Run `SETUP.EXE` at the top of the kit. It starts the [installer for your Windows](../package.md#choose-the-folder-for-your-windows). On the Welcome page, click **Next**.

2. On **Reported levels**, choose the **WDM level**. On a first interactive installation, Setup selects **Report WDM 6.00 (approximate)**. This level supplies Windows 7 kernel functions that newer drivers need. Some functions behave approximately, and on Windows 95 time and processor functions are more limited. Choose a lower level if your drivers need less. Click **Next**.

3. Setup copies its files and creates the Start menu group. **Show details** lists each step. Wait for it to finish.

4. On **Completing RDC WinWDM Setup**, click **Finish**, and restart Windows when it asks. Restart before you open **RDC WinWDM Info**: until then the kernel driver is not loaded and Info reports it unavailable. After the restart, the installation is complete.

   ![Completing RDC WinWDM Setup page](../../images/usage/install-95-05-finish.png)

## After the restart

Setup puts a group in the Start menu and nothing on the desktop. Open the Start menu, **Programs**, **RDC WinWDM**:

- **RDC INF Converter** rewrites a newer driver's INF for an older Windows. See [RDC INF Converter](../inf-converter.md).
- **RDC WinWDM Info** shows whether the kernel driver is running.

To change what is installed, run Setup again; to remove the kit, use **Add/Remove Programs** in Control Panel. See [Install](../install.md).

## On other systems

- **Windows 98 Second Edition and Me.** On a first interactive installation, **KMDF framework (optional)** starts ticked on **Reported levels**. See [The first window's defaults](../install.md#the-first-windows-defaults).
- **Windows NT 4.0 with Explorer.** Use an administrator account. With KMDF ticked on **Reported levels**, the **KMDF framework** page follows. Keep **RDC framework (KMDF 1.9 and 1.11), recommended** to install the kit's own framework. If the kit's drive is FAT, Setup warns that the drive keeps no file permissions and carries on.
- **Windows NT with Program Manager.** Run `nt3-4\SETUP.EXE`. The **Reported levels** page has the **Allow approximate WDM 1.20 and 6.00** box. Choose the level and click **Install**.
- **Windows 2000, XP and Server 2003 (x86 and x64).** Use an administrator account. Keep **KMDF framework (optional)** ticked where offered if your drivers need it. Remove the kit with **Add or Remove Programs**.
