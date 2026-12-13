@echo off
rem KCONF.CMD - the guest side of the KMDF conformance reading (design record 0101, section 12), run by E0POLL.CMD
rem from the reading's medium, %1 its drive, at every start of the guest. Start 1: the system's facts, the test
rem certificate trusted (Vista asks about an unknown publisher otherwise), driver signing ignored (XP), the client
rem installed on a new root device ROOT\RDCKCONF (the INF's coinstaller lays Microsoft's framework when the system has
rem none or an older one); when the install asks for a restart (KCONFD exits 3: Vista replaces its in-box framework
rem library) the guest is switched off and start 2 goes on from the same disk. Then: KCONFD run1 (the DDI groups
rem through IOCTLs; it exits 1 when a group answers wrongly); the device disabled and enabled (the driver unloads and
rem loads again); KCONFD run2 (requests pending in each queue kind, a timer, a work item and a DPC armed; the tool then
rem ends, and the system cancels its pending requests at the exit, before the removal, so no request is pending when the
rem device is removed); the device removed; a second client on its own device that binds a class that is not
rem registered; the framework's state.
rem The client's own lines go to port E9; every tool answer goes to COM1 in a LOG block.
setlocal EnableExtensions
set "XC=%~1"
set "XL=C:\E0"
set "DRV=%SystemRoot%\system32\drivers"
set "XT=%XC%:\PKG\tools\KCONFD.EXE"
if exist %XL%\P2.DONE goto done
if exist %XL%\P1.DONE goto p2
:p1
>%XL%\P1.DONE echo x
>COM1 echo E0 PHASE 1 kconf
set /p XV=<%XC%:\PKG\VER.TXT
>COM1 echo E0 NOTE kmdf %XV%
ver>%XL%\VER.TXT
call :send ver %XL%\VER.TXT
dir %DRV%\wdf*.sys >%XL%\BEFORE.TXT 2>&1
call :send files-before %XL%\BEFORE.TXT
regedit /s %XC%:\PKG\SIGNING.REG
if exist %SystemRoot%\system32\certutil.exe (
    certutil -f -addstore TrustedPublisher %XC%:\PKG\tools\rdcutest.cer >%XL%\CERT.TXT 2>&1
    certutil -f -addstore Root %XC%:\PKG\tools\rdcutest.cer >>%XL%\CERT.TXT 2>&1
    call :send cert %XL%\CERT.TXT
)
>COM1 echo E0 LOG-BEGIN install
%XT% install %XC%:\PKG\pkg%XV%\rdckc%XV%.inf >COM1 2>&1
set XE=%ERRORLEVEL%
>COM1 echo E0 EXIT install %XE%
>COM1 echo E0 LOG-END install
if not "%XE%"=="3" goto main
>COM1 echo E0 NOTE the install asked for a restart: switched off, start 2 goes on
goto off
:p2
>COM1 echo E0 PHASE 2 kconf
set /p XV=<%XC%:\PKG\VER.TXT
:main
>%XL%\P2.DONE echo x
call :tool run1 run1
call :tool disable disable
ping -n 16 127.0.0.1 >NUL 2>&1
call :tool enable enable
ping -n 11 127.0.0.1 >NUL 2>&1
call :tool run2 run2
ping -n 11 127.0.0.1 >NUL 2>&1
call :tool remove remove
ping -n 21 127.0.0.1 >NUL 2>&1
rem the class bind probe: a second client on its own device, binding a class that is not registered; its start fails
rem and the status the loader gave goes to the debug port (KcEntry)
call :tool clsbind-install install %XC%:\PKG\pkgb%XV%\rdckb%XV%.inf ROOT\RDCKCLSB
ping -n 31 127.0.0.1 >NUL 2>&1
call :tool svc-clsbind svc RdcKClsBind
call :tool clsbind-remove remove ROOT\RDCKCLSB
ping -n 16 127.0.0.1 >NUL 2>&1
rem the setup log: Vista writes the device installs to inf\setupapi.dev.log (its setupapi.log only points there); XP
rem has setupapi.log only
if exist "%XL%\SETUPAPI.TXT" del /f /q "%XL%\SETUPAPI.TXT"
set "XS=%SystemRoot%\setupapi.log"
if exist "%SystemRoot%\inf\setupapi.dev.log" set "XS=%SystemRoot%\inf\setupapi.dev.log"
copy /y "%XS%" "%XL%\SETUPAPI.TXT" >NUL 2>&1
if errorlevel 1 >COM1 echo E0 SETUPAPI copy-failed
call :sendc setupapi "%XL%\SETUPAPI.TXT"
call :tool svc-client svc RdcKConf
call :tool svc-library svc Wdf01000
call :tool svc-loader svc WdfLdr
reg query "HKLM\SYSTEM\CurrentControlSet\Control\Wdf" /s >%XL%\WDFKEY.TXT 2>&1
call :send wdf-key %XL%\WDFKEY.TXT
rem the event log: the last entries of the System log (whether the loader or the class bind refusal left any)
if exist %SystemRoot%\system32\eventquery.vbs (
    cscript //nologo %SystemRoot%\system32\eventquery.vbs /l system /v /fo list >%XL%\EVENTS.TXT 2>&1
) else (
    wevtutil qe System /c:60 /rd:true /f:text >%XL%\EVENTS.TXT 2>&1
)
call :send events %XL%\EVENTS.TXT
dir %DRV%\wdf*.sys >%XL%\AFTER.TXT 2>&1
call :send files-after %XL%\AFTER.TXT
:done
>COM1 echo E0 END
:off
>COM1 echo E0 POWEROFF
shutdown -s -f -t 0
goto end
:tool
rem :tool NAME [ARG1 [ARG2 [ARG3]]] - one KCONFD run with at most three arguments, its output as a LOG block, its exit
rem code on a line
set "XN=%~1"
shift
>COM1 echo E0 LOG-BEGIN %XN%
%XT% %1 %2 %3 >COM1 2>&1
>COM1 echo E0 EXIT %XN% %ERRORLEVEL%
>COM1 echo E0 LOG-END %XN%
goto :eof
:sendc
rem :sendc NAME FILE - as :send, with the file's size in bytes on a line before the block, so that the judge can
rem tell a whole transfer from a partial one (the block is the file's bytes and the echo's line end); a failed type is
rem reported
if not exist "%~2" (
    >COM1 echo E0 LOG-MISSING %1 %2
    goto :eof
)
set "XK="
for %%K in ("%~2") do set "XK=%%~zK"
if not defined XK >COM1 echo E0 SETUPAPI size-failed
>COM1 echo E0 LOG-SIZE %1 %XK%
set "XF="
>COM1 echo E0 LOG-BEGIN %1
type "%~2">COM1 || set "XF=1"
>COM1 echo.
>COM1 echo E0 LOG-END %1
if defined XF >COM1 echo E0 SETUPAPI type-failed
goto :eof
:send
if not exist "%~2" (
    >COM1 echo E0 LOG-MISSING %1 %2
    goto :eof
)
>COM1 echo E0 LOG-BEGIN %1
type "%~2">COM1
>COM1 echo.
>COM1 echo E0 LOG-END %1
goto :eof
:end
