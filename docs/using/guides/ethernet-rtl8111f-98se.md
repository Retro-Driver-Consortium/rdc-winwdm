# The RTL8111F on Windows 98 Second Edition

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Not supported yet.** In v1.3 the RTL8111F on Windows 98 Second Edition installs, is adopted and starts, but passes no network traffic: Windows' TCP/IP does not open the adapter. On Windows 98 Second Edition no network adapter with a converted driver works yet, whether Windows 7 (NDIS 6) or NDIS 5, USB or PCI/PCIe. This page is kept for reference; support comes in a later release. See [Known limitations](../known-limitations.md).

This page shows, step by step, how to use a Realtek RTL8111F PCIe Gigabit Ethernet adapter on Windows 98 Second Edition with RDC WinWDM. The screenshots are of an emulated RTL8111F. This page uses Realtek's Windows XP NDIS 5 driver, `Rtenic.sys` with its INF `NETRTLE.INF`. `Rtenic.sys` is built for Windows NT; RDC INF Converter converts Realtek's INF so that the NDIS layer adopts the adapter through its WKN51 scheme ([NT-form NDIS 5 drivers](../ndis.md#nt-form-ndis-5-drivers-through-the-inf-converter)), and the driver file is used unchanged.

You need:

- the RDC WinWDM kit, unzipped with its folders kept together;
- Realtek's Windows XP (NDIS 5) driver package for the RTL8111F, the one holding `NETRTLE.INF` and `Rtenic.sys`, unzipped to a folder of its own (this page uses `D:\RTL8111F`); do not change its files;
- the Windows 98 Second Edition CD, in case Windows asks for its own network files.

**Warning.** `Rtenic.sys` is built for Windows NT, and the converter routes it through the WKN51 scheme. After a Device Manager install, adopt the adapter before restarting, with the guarded **Adopt network adapters** step of [Installing through Device Manager instead](#installing-through-device-manager-instead). Started on its own before adoption, such a driver can stop Windows with a protection fault. If that happens, start Windows in Safe mode, remove the adapter in Device Manager, restart and install it again (see [NT-form NDIS 5 drivers](../ndis.md#nt-form-ndis-5-drivers-through-the-inf-converter)). The Found New Hardware route in part 3 adopts the adapter for you.

## 1. Install RDC WinWDM

Install RDC WinWDM with Setup, keeping **NDIS layer (optional)** ticked, and choose the levels as [The NDIS layer](../ndis.md) says for this adapter. [Installing RDC WinWDM](./setup.md) shows each page and what differs on 98 Second Edition. Restart when Setup asks.

## 2. Convert Realtek's driver

1. Open the Start menu, **Programs**, **RDC WinWDM**, **RDC INF Converter**.

   ![RDC INF Converter 1.3 on Windows 98 Second Edition, empty](../../images/usage/rtl8111f-98se-01-converter-open.png)

2. In **Driver folder**, give Realtek's folder (`D:\RTL8111F`). Keep **Target system** at "(this system) Windows 98 Second Edition x86". In **Output folder**, type a new folder, for example `C:\RTLCONV`.

   ![Converter with the driver folder D:\RTL8111F and the output folder C:\RTLCONV filled in](../../images/usage/rtl8111f-98se-02-converter-folders.png)

3. Click **List devices**. The package lists every model its INF names.

   ![Converter after List devices: 78 devices listed, all selected](../../images/usage/rtl8111f-98se-03-converter-listed.png)

4. Click **None**, type your adapter's hardware ID in **Find** (Device Manager shows it under **Other devices**; for this card it is `SUBSYS_816810EC&REV_07`) and select its line, so that only this adapter is converted.

   ![Converter with one device selected, 1 of 78](../../images/usage/rtl8111f-98se-04-converter-chosen.png)

5. Click **Convert**. The box "What was done, and the warnings" says what was written, and that the full report is `INFCONV.TXT` in the output folder.

   ![Converter result: Written, and the full report is INFCONV.TXT in the output folder](../../images/usage/rtl8111f-98se-05-converter-result.png)

6. To read what the converter changed, open `INFCONV.TXT` in the output folder. See [RDC INF Converter](../inf-converter.md) for the codes. Nothing has to be edited by hand. Close the converter.

   ![INFCONV.TXT in Notepad, target w98se](../../images/usage/rtl8111f-98se-06-converter-report.png)

## 3. Install the converted driver through Found New Hardware

1. Windows finds the adapter and starts the **Add New Hardware Wizard** for "PCI Ethernet Controller". Click **Next**.

   ![Add New Hardware Wizard for PCI Ethernet Controller](../../images/usage/rtl8111f-98se-07-wizard-found.png)

2. Choose **Display a list of all the drivers in a specific location, so you can select the driver you want**, and click **Next**.

   ![Wizard with Display a list of all the drivers chosen](../../images/usage/rtl8111f-98se-08-wizard-choose-list.png)

3. Select **Network adapters** and click **Next**.

   ![Wizard device type list with Network adapters selected](../../images/usage/rtl8111f-98se-09-wizard-network-adapters.png)

4. Click **Have Disk...**, type the converter's output folder (`C:\RTLCONV`) and click **OK**.

   ![Install From Disk with C:\RTLCONV typed](../../images/usage/rtl8111f-98se-10-have-disk.png)

5. Select **Realtek PCIe GBE Family Controller** and click **OK**, then **Next**.

   ![Select Device list with Realtek PCIe GBE Family Controller selected](../../images/usage/rtl8111f-98se-11-model-list.png)

6. The wizard shows the location of the driver, `C:\RTLCONV\NETRTLE.INF`. Click **Next**.

   ![Wizard ready to install, location of driver C:\RTLCONV\NETRTLE.INF](../../images/usage/rtl8111f-98se-12-wizard-driver.png)

7. Windows copies the files. It also needs some of its own network files from the Windows 98 Second Edition CD; if it asks for the CD, insert it, or give the folder Windows was installed from, and click **OK**. The kit adopts the adapter while the files are copied.

   ![Copying Files asking for the Windows 98 Second Edition CD-ROM](../../images/usage/rtl8111f-98se-13-copying-files.png)

8. When the wizard says Windows has finished installing the software, click **Finish**. Windows asks to restart; click **Yes**.

   ![The wizard finished, and System Settings Change asks to restart](../../images/usage/rtl8111f-98se-14-restart.png)

## 4. Check the adapter

After the restart, open Control Panel, **System**, **Device Manager**. Under **Network adapters**, "Realtek PCIe GBE Family Controller" is listed. Select it and click **Properties**: **Device status** says "This device is working properly."

![Device Manager listing Realtek PCIe GBE Family Controller under Network adapters](../../images/usage/rtl8111f-98se-15-device-manager.png)

![Properties of Realtek PCIe GBE Family Controller: This device is working properly](../../images/usage/rtl8111f-98se-16-device-status.png)

Then run `winipcfg` and look for the Realtek adapter in its list. In v1.3 this is where it stops, and this is the expected result: TCP/IP does not open the adapter, so IP Configuration does not list it, it gets no address and no traffic passes (see the note at the top of this page). With a working adapter you would choose it in that list, read its IP address and `ping` your gateway.

<!-- shot needed: rtl8111f-98se-winipcfg (winipcfg with the Realtek adapter chosen, address lines masked) -->

## Installing through Device Manager instead

If Windows already knows the adapter (Found New Hardware does not start, or an earlier install failed), install the driver from Device Manager. This route needs one manual step.

1. Open Control Panel, **System**, **Device Manager**. Select the adapter (under **Network adapters** or **Other devices**), click **Properties**, choose the **Driver** tab and click **Update Driver...**.

   <!-- shot needed: rtl8111f-98se-dm-01-update-driver -->

2. Choose **Search for a better driver than the one your device is using now. (Recommended)**, tick **Specify a location**, type the converter's output folder (`C:\RTLCONV`) and click **Next**. Finish the wizard as in part 3, but when Windows offers to restart, **click No**: adopt first.

   <!-- shot needed: rtl8111f-98se-dm-02-update-wizard -->

3. Open the Start menu, **Programs**, **RDC WinWDM**, **Adopt network adapters**. **Adopt network adapters** adopts every converted adapter staged on this computer; as this page is reference only, use it only on a test setup where the RTL8111F is the only converted adapter staged (`HOSTCTL ndis6 list`, from `SYSTEM\WKN51`, names them). A window lists the adapter and ends with "Restart Windows now to use the adopted adapters." Press a key to close it.

   <!-- shot needed: rtl8111f-98se-dm-03-start-adopt -->
   <!-- shot needed: rtl8111f-98se-dm-04-adopt-result -->

4. Restart Windows.

If Windows restarts before step 3, `Rtenic.sys` starts on its own before adoption and can stop Windows with a protection fault. If that happens, start Windows in Safe mode, remove the adapter in Device Manager, restart and install it again. Do not run **Adopt network adapters** or **Release network adapters** while Windows is still installing or removing an adapter.

### To update the driver or remove the adapter

Release the adapter first. Removing an adapter that is still adopted is refused.

1. In Device Manager, select the adapter, click **Properties** and tick **Disable in this hardware profile**.

   <!-- shot needed: rtl8111f-98se-dm-05-disable -->

2. Restart Windows to unload the driver.
3. Open the Start menu, **Programs**, **RDC WinWDM**, **Release network adapters**.

   <!-- shot needed: rtl8111f-98se-dm-06-start-release -->

4. Now update the driver as above (and adopt again before restarting), or click **Remove** in Device Manager.

See [The NDIS layer](../ndis.md) for the details of adoption and release.
