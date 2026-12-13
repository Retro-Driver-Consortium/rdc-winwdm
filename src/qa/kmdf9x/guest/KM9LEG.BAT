@echo off
rem KM9LEG.BAT - the guest side of the KMDF-on-9x reading (design record 0084) on Windows 98 SE and ME, after the
rem shape of the WKN51 native-table reading's N51LEG.BAT. The host copies it to the medium as E0LEG.BAT; E0POLL.BAT runs it
rem with %1 the medium's drive letter. One phase per start, chosen by marker files in C:\E0; each phase ends by switching
rem the machine off and the host starts it again cold. The guest only reports, on COM1.
rem   phase 1  the supplements' files and registry as Setup writes them, WKWDFX lays the KMDF files from the user's
rem            coinstaller, the vendor driver's 9x INF staged where Windows looks for a driver
rem   phase 2  cold start with the KMDF option on; the emulated adapter plugged; Add New Hardware answered by the host;
rem            the vendor driver installed; DHCP, pings
rem   phase 3  cold start with the adapter present: DHCP, pings, the orderly shutdown
set XC=%1
if exist C:\E0\P4.ON goto again
if exist C:\E0\P3.ON goto cold
if exist C:\E0\P2.ON goto ph2

:ph1
echo x>C:\E0\P2.ON
echo E0 PHASE 1 stage>COM1
ver>C:\E0\VER.TXT
call %XC%:\E0SEND.BAT ver C:\E0\VER.TXT
mkdir C:\WINDOWS\SYSTEM\WKN51
copy %XC%:\PKG\*.* C:\WINDOWS\SYSTEM\WKN51 >C:\E0\CP.TXT
call %XC%:\E0SEND.BAT kitcopy C:\E0\CP.TXT
mkdir C:\WINDOWS\SYSTEM\WKW120
copy %XC%:\W120\*.* C:\WINDOWS\SYSTEM\WKW120 >C:\E0\CPW.TXT
call %XC%:\E0SEND.BAT w120copy C:\E0\CPW.TXT
mkdir C:\WDMKIT
mkdir C:\WDFTEST
copy %XC%:\WDF\*.* C:\WDFTEST >C:\E0\CPF.TXT
call %XC%:\E0SEND.BAT wdfcopy C:\E0\CPF.TXT
regedit /s %XC%:\N51.REG
regedit /s %XC%:\W120.REG
C:\WDFTEST\WKWDFX.EXE install C:\WDFTEST\WdfCoInstaller01009.dll C:\WDMKIT\WKWDF >C:\E0\LAY.TXT
echo errorlevel-after-install-9>>C:\E0\LAY.TXT
if errorlevel 1 echo nonzero>>C:\E0\LAY.TXT
C:\WDFTEST\WKWDFX.EXE verify C:\WDMKIT\WKWDF >>C:\E0\LAY.TXT
dir C:\WDMKIT\WKWDF /b >>C:\E0\LAY.TXT
call %XC%:\E0SEND.BAT lay C:\E0\LAY.TXT
regedit /e C:\E0\KIT.REG "HKEY_LOCAL_MACHINE\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit"
call %XC%:\E0SEND.BAT kitreg C:\E0\KIT.REG
regedit /e C:\E0\W120REG.REG "HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services\VxD\WKW120"
call %XC%:\E0SEND.BAT w120reg C:\E0\W120REG.REG
mkdir C:\AX179
copy %XC%:\FIX\*.* C:\AX179 >C:\E0\CP2.TXT
call %XC%:\E0SEND.BAT fixcopy C:\E0\CP2.TXT
copy %XC%:\FIX\AX179K.INF C:\WINDOWS\INF\AX179K.INF >NUL
copy %XC%:\FIX\AX88179.SYS C:\WINDOWS\INF\AX88179.SYS >NUL
if exist C:\WINDOWS\INF\AX179K.INF if exist C:\WDMKIT\WKWDF\wdf01000.sys if exist C:\WINDOWS\SYSTEM\WKW120\WKW120.VXD echo E0 CHECK stage PASS>COM1
if not exist C:\WINDOWS\INF\AX179K.INF echo E0 CHECK stage FAIL no AX179K.INF in WINDOWS\INF>COM1
if not exist C:\WDMKIT\WKWDF\wdf01000.sys echo E0 CHECK stage FAIL the KMDF files were not laid>COM1
if not exist C:\WINDOWS\SYSTEM\WKW120\WKW120.VXD echo E0 CHECK stage FAIL no WKW120.VXD>COM1
goto off

:ph2
echo x>C:\E0\P3.ON
echo E0 PHASE 2 install>COM1
dir C:\WDMKIT\WKWDF /b >C:\E0\WKD2.TXT
call %XC%:\E0SEND.BAT wkwdf2 C:\E0\WKD2.TXT
echo E0 WANT plug usbnet>COM1
set XW=
:waitfix
if exist C:\WINDOWS\SYSTEM\AX88179.SYS goto fixok
if "%XW%"=="xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx" goto fixbad
choice /c:x /t:x,10 /n >NUL
set XW=%XW%x
goto waitfix
:fixbad
echo E0 CHECK fixture-install FAIL no AX88179.SYS in SYSTEM after 9 minutes>COM1
goto off
:fixok
echo E0 CHECK fixture-install PASS>COM1
call %XC%:\E0NAP.BAT xxxxxxxxx
goto traffic

:traffic
echo E0 PHASE 3 traffic>COM1
call %XC%:\E0NAP.BAT xxxxxxxxxxxx
ipconfig /all >C:\E0\IP0.TXT
call %XC%:\E0SEND.BAT ip-before C:\E0\IP0.TXT
ipconfig /renew_all >C:\E0\RENEW.TXT
call %XC%:\E0SEND.BAT renew C:\E0\RENEW.TXT
call %XC%:\E0NAP.BAT xxxxxx
ipconfig /all >C:\E0\IP.TXT
call %XC%:\E0SEND.BAT ip C:\E0\IP.TXT
ping 192.168.77.1 >C:\E0\PING.TXT
call %XC%:\E0SEND.BAT ping C:\E0\PING.TXT
ping 192.168.77.1 >C:\E0\PING2.TXT
call %XC%:\E0SEND.BAT ping2 C:\E0\PING2.TXT
goto off

:cold
echo x>C:\E0\P4.ON
echo E0 PHASE 4 cold start after the install>COM1
call %XC%:\E0NAP.BAT xxxxxxxxxxxx
regedit /e C:\E0\CENUM.REG HKEY_LOCAL_MACHINE\Enum\USB
call %XC%:\E0SEND.BAT cold-enum-usb C:\E0\CENUM.REG
ipconfig /renew_all >C:\E0\CRENEW.TXT
call %XC%:\E0NAP.BAT xxxxxx
ipconfig /all >C:\E0\CIP.TXT
call %XC%:\E0SEND.BAT cold-ip C:\E0\CIP.TXT
ping 192.168.77.1 >C:\E0\CPING.TXT
call %XC%:\E0SEND.BAT cold-ping C:\E0\CPING.TXT
echo E0 END>COM1
goto off

:again
echo E0 END already>COM1

:off
echo E0 POWEROFF>COM1
rundll32.exe shell32.dll,SHExitWindowsEx 2
:end
