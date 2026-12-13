@echo off
rem Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
rem SPDX-License-Identifier: GPL-2.0-or-later
rem K11LEG.CMD - the guest side of the kmdf11-2k framework reading (design record 0099), run by E0POLL.CMD from the
rem reading's medium, %1 its drive. Starts, a marker file each in C:\E0:
rem   1  the system's facts; the stub copies, the KMDF 1.11 pair and (2000) the supplement into System32\Drivers;
rem      K11.REG (WdmApproximate=2, services WdfLdr and Wdf01000 adopted through two copies of the stub, the library
rem      version key, the plain service K11NAT for the unadopted library); on Vista x64 the test certificate and
rem      test signing; then a switch-off (the service control manager knows new services at the next start)
rem   2  net start WdfLdr, net start Wdf01000 (adopted), their states and the registry of the library
rem   3  net start K11NAT (the 1.11 library through the system loader, not adopted), then the end
setlocal EnableExtensions
set "XC=%~1"
set "XL=C:\E0"
set "DRV=%SystemRoot%\system32\drivers"
if exist %XL%\P3.DONE goto done
if exist %XL%\P2.DONE goto p3
if exist %XL%\P1.DONE goto p2
:p1
echo x>%XL%\P1.DONE
echo E0 PHASE 1 k11>COM1
if not exist C:\E0\MD md C:\E0\MD
ver>%XL%\VER.TXT
call :send ver %XL%\VER.TXT
set "XARCH=x86"
if /i "%PROCESSOR_ARCHITECTURE%"=="AMD64" set "XARCH=x64"
echo E0 NOTE arch %XARCH%>COM1
set "XNT6="
ver | find " 6." >NUL
if not errorlevel 1 set "XNT6=1"
if defined XNT6 (
    rem Vista has its own boot-start WdfLdr and Wdf01000 in the box: they are left alone; only the stub copies and
    rem the plain copy of the 1.11 library (service K11NAT) are laid, to read what the system's loader does with it
    for %%f in (WKS600L WKS600F WDF01000N) do copy /y %XC%:\PKG\%XARCH%\%%f.SYS %DRV% >>%XL%\COPY.TXT 2>&1
) else (
    copy /y %XC%:\PKG\%XARCH%\*.SYS %DRV% >%XL%\COPY.TXT 2>&1
)
ver | find "5.00" >NUL
if not errorlevel 1 copy /y %XC%:\PKG\2K\*.SYS %DRV% >>%XL%\COPY.TXT 2>&1
call :send copy %XL%\COPY.TXT
dir %DRV%\wdf*.sys %DRV%\wks600*.sys %DRV%\wkw120*.sys >%XL%\FILES.TXT 2>&1
call :send files %XL%\FILES.TXT
ver | find "5.00" >NUL
if not errorlevel 1 (regedit /s %XC%:\PKG\K11-2K.REG) else if defined XNT6 (regedit /s %XC%:\PKG\K11V.REG) else (regedit /s %XC%:\PKG\K11.REG)
>COM1 echo E0 EXIT regedit %ERRORLEVEL%
if not "%XARCH%%XNT6%"=="x641" goto p1done
for %%c in (%XC%:\PKG\*.cer) do (
    certutil -addstore TrustedPublisher "%%c" >>%XL%\CERT.TXT 2>&1
    certutil -addstore Root "%%c" >>%XL%\CERT.TXT 2>&1
)
bcdedit /set testsigning on >%XL%\BCD.TXT 2>&1
call :send cert %XL%\CERT.TXT
call :send bcdedit %XL%\BCD.TXT
:p1done
echo E0 POWEROFF>COM1
call :off
goto end
:p2
echo x>%XL%\P2.DONE
echo E0 PHASE 2 adopted>COM1
if not exist C:\E0\MD\*.dmp goto p2go
for %%d in (C:\E0\MD\*.dmp) do copy /y "%%d" C:\E0\M.DMP >NUL
echo d 100 L80>C:\E0\DBG.TXT
echo q>>C:\E0\DBG.TXT
debug C:\E0\M.DMP <C:\E0\DBG.TXT >C:\E0\MINI.TXT 2>&1
call :send minidump C:\E0\MINI.TXT
del /q C:\E0\MD\*.dmp
:p2go
net start WdfLdr >%XL%\START-LDR.TXT 2>&1
>COM1 echo E0 EXIT start-ldr %ERRORLEVEL%
call :send start-ldr %XL%\START-LDR.TXT
net start Wdf01000 >%XL%\START-LIB.TXT 2>&1
>COM1 echo E0 EXIT start-lib %ERRORLEVEL%
call :send start-lib %XL%\START-LIB.TXT
ping -n 6 127.0.0.1 >NUL 2>&1
net start >%XL%\RUNNING.TXT 2>&1
call :send running %XL%\RUNNING.TXT
regedit /e %XL%\WDFKEY.TXT "HKEY_LOCAL_MACHINE\System\CurrentControlSet\Control\Wdf"
call :send wdfkey %XL%\WDFKEY.TXT
echo E0 POWEROFF>COM1
call :off
goto end
:p3
echo x>%XL%\P3.DONE
echo E0 PHASE 3 native>COM1
net start K11NAT >%XL%\START-NAT.TXT 2>&1
>COM1 echo E0 EXIT start-native %ERRORLEVEL%
call :send start-native %XL%\START-NAT.TXT
ping -n 6 127.0.0.1 >NUL 2>&1
:done
echo E0 END>COM1
echo E0 POWEROFF>COM1
call :off
goto end
:off
ver | find "5.00" >NUL
if not errorlevel 1 (cscript //nologo C:\E0\E0OFF.VBS) else (shutdown -s -f -t 0)
goto :eof
:send
if not exist "%~2" (
    echo E0 LOG-MISSING %1 %2>COM1
    goto :eof
)
echo E0 LOG-BEGIN %1>COM1
type "%~2">COM1
echo.>COM1
echo E0 LOG-END %1>COM1
goto :eof
:end
