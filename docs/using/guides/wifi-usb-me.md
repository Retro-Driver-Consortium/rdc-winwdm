# USB wireless adapter on Windows Millennium Edition

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

This page shows, step by step, how to join a Wi-Fi network on Windows Millennium Edition with a USB wireless adapter and its Windows 7 driver, through RDC WinWDM's NDIS layer ([route B](../ndis.md#route-b-on-windows-98-se-and-me)) and the RDC WPA supplicant ([Wireless networks](../wireless.md)). The steps were read by the maintainers on a real computer with the TP-Link Archer T2UB Nano, whose Windows 7 driver `rtwlanu.sys` is an NDIS 6 driver built on KMDF; the driver file is used unchanged. On Windows 98 Second Edition, adapters with converted drivers do not work yet ([Known limitations](../known-limitations.md)).

You need:

- the RDC WinWDM kit, unzipped with its folders kept together;
- the adapter's Windows 7 (32-bit) driver package, unzipped to a folder of its own (for the T2UB Nano, TP-Link's `Windows_7_32bit` folder; this page uses `C:\T2UB`); do not change its files;
- the folder Windows Me was installed from, or its CD, in case Windows asks for its own files;
- the name of your Wi-Fi network and its key.

## 1. Install RDC WinWDM

1. Install RDC WinWDM with Setup, as [Installing RDC WinWDM](./setup.md) shows. Keep **NDIS layer (optional)** ticked. For a KMDF driver such as `rtwlanu.sys`, keep **KMDF framework (optional)** ticked too, and keep **WPA and WPA2 for Wi-Fi** ticked on **Reported levels**.
2. Restart Windows when Setup asks.

## 2. Convert the driver

1. Open the Start menu, **Programs**, **RDC WinWDM**, **RDC INF Converter**.
2. In **Driver folder**, give the driver's folder (`C:\T2UB`). Set **Target system** to Windows Me and **Bitness** to x86. In **Output folder**, type a new folder, for example `C:\T2UBCONV`.
3. Click **List devices**, click **None**, type your adapter's ID in **Find** (for the T2UB Nano, `C820`) and select its line ("TP-Link Wireless USB Adapter"), so that only this adapter is converted.
4. Click **Convert**. The full report is `INFCONV.TXT` in the output folder. If it lists `wdfldr.sys!KMDF`, the driver needs the KMDF framework of part 1 ([KMDF on the Windows 98 family](../kmdf-98-own-route.md)). Close the converter.

## 3. Plug in the adapter and install the converted driver

1. Plug the adapter into a USB port. If **Add New Hardware Wizard** starts, click **Next** until it finishes without installing a driver. With an adapter that also has Bluetooth, do the same for that function; it gets no driver here.
2. Open Control Panel, **System**, **Device Manager**. Select the adapter (under **Other devices** or **Network adapters**), click **Properties**, the **Driver** tab and **Update Driver...**.
3. Choose **Specify the location of the driver (Advanced)** and click **Next**. Choose **Display a list of all the drivers in a specific location, so you can select the driver you want.** and click **Next**.
4. Select **Network adapters** and click **Next**. Click **Have Disk...**, type the converter's output folder (`C:\T2UBCONV`) and click **OK**. Select the adapter ("TP-Link Wireless USB Adapter") and click **OK**, then **Next**.
5. If Windows asks for its own files, insert the Windows Me CD or give the folder Windows was installed from. When the wizard has finished, click **Finish**. If Windows asks to restart, click **No**: adopt the adapter first.
6. Open the Start menu, **Programs**, **RDC WinWDM**, **Adopt network adapters**. Its window lists the adapter and ends with "Restart Windows now to use the adopted adapters." Press a key to close it.
7. Restart Windows. Start-up pauses for about 1 to 2 minutes while the adapter's driver initialises; wait for the desktop.

If Windows restarts before step 6, the adapter shows a yellow mark in Device Manager: run **Adopt network adapters** and restart.

## 4. Add the WPA protocol

Keep the adapter plugged in: Windows binds a new protocol only to the adapters present.

1. Open Control Panel, **Network**, and click **Add...**.
2. Choose **Protocol** and click **Add...**, then **Have Disk...**.
3. Type the `NDIS` folder in the folder the kit was installed to (`C:\WINDOWS\WINWDM\NDIS`) and click **OK**.
4. Select "WINWDM WPA supplicant protocol" and click **OK**.
5. Back in **Network**, click **OK**. When Windows asks to restart, click **Yes**. After the restart, check that the protocol is listed in **Network**.

## 5. Join a network

1. Open the Start menu, **Programs**, **RDC WinWDM**, **Wireless networks**. The window "RDC Wireless Networks" shows the adapter. The first scan after start can return an empty list: click **Refresh** again after about 30 seconds.
2. Select your network and click **Connect**. Type the key in **Network key** and **Confirm network key**, and click **OK**.
3. When the adapter has joined, the window reads "Connected to" your network and the button reads **Disconnect**.
4. Open the Start menu, **Run**, type `winipcfg`, click **OK** and choose the adapter. If it shows no address, click **Release**, then **Renew**.

   ![RDC Wireless Networks 1.3 connected over WPA2-Personal with CCMP through a USB wireless adapter, and IP Configuration with the adapter chosen; network names and addresses hidden](../../images/usage/wifi-usb-me-connected.png)

5. Open the Start menu, **Programs**, **MS-DOS Prompt**, and `ping` your gateway or an internet address. Replies read "Reply from" with the bytes and time.

   ![MS-DOS Prompt with four replies to ping, Sent = 4, Received = 4, Lost = 0](../../images/usage/wifi-usb-me-ping.png)

## Shutting down and restarting

Shutdown or restart can stall at the logo while the adapter is adopted ([issue 0014](../../issues/0014-win98se-cold-kmdf-power-off-with-open-mt7612u.md)). Then power the computer off; do not use reset: in the reading, after a reset the adapter did not recover until a full power-off. After the next start, check that your last change, such as the protocol of part 4, is still listed in **Network**.

## Updating and removing the adapter

Release the adapter first: in Device Manager tick **Disable in this hardware profile** in its Properties, restart, and run **Release network adapters** from the Start menu group **RDC WinWDM**. Then update the driver as in part 3 (and adopt it again before restarting), or click **Remove** in Device Manager. See [The NDIS layer](../ndis.md#route-b-on-windows-98-se-and-me) and [Known limitations](../known-limitations.md).
