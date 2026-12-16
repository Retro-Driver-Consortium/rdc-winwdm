@echo off
rem KM9LEG.BAT - stage and read the KMDF framework on Windows 98 SE and Me.
rem E0POLL.BAT passes the media drive. The guest reports on COM1.
set XC=%1
if exist C:\E0\P2.ON goto ph2

:ph1
echo x>C:\E0\P2.ON
echo E0 PHASE 1 stage>COM1
ver>C:\E0\VER.TXT
call %XC%:\E0SEND.BAT ver C:\E0\VER.TXT
mkdir C:\WINDOWS\SYSTEM\WKW120
copy %XC%:\W120\*.* C:\WINDOWS\SYSTEM\WKW120 >C:\E0\CPW.TXT
call %XC%:\E0SEND.BAT w120copy C:\E0\CPW.TXT
mkdir C:\WDMKIT
mkdir C:\WDFTEST
copy %XC%:\WDF\*.* C:\WDFTEST >C:\E0\CPF.TXT
call %XC%:\E0SEND.BAT wdfcopy C:\E0\CPF.TXT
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
if exist C:\WINDOWS\SYSTEM\WKW120\WKW120.VXD if exist C:\WDMKIT\WKWDF\wdf01000.sys echo E0 CHECK stage PASS>COM1
if not exist C:\WDMKIT\WKWDF\wdf01000.sys echo E0 CHECK stage FAIL the KMDF files were not laid>COM1
if not exist C:\WINDOWS\SYSTEM\WKW120\WKW120.VXD echo E0 CHECK stage FAIL no WKW120.VXD>COM1
goto off

:ph2
echo E0 PHASE 2 cold start>COM1
dir C:\WDMKIT\WKWDF /b >C:\E0\WKD2.TXT
call %XC%:\E0SEND.BAT wkwdf2 C:\E0\WKD2.TXT
echo E0 END>COM1

:off
echo E0 POWEROFF>COM1
rundll32.exe shell32.dll,SHExitWindowsEx 2
:end
