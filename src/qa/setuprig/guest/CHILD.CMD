@echo off
setlocal EnableExtensions
set "M=%~1:"
set "W=%SystemRoot%"
set "D=%W%\System32\Drivers"
set "U=%W%\System32"
set "S=@SERVICE@"
set "H=@HARDWARE@"
set "P=@PROFILE@"
set "MODE=@MODE@"
if not "%P%"=="2000" set "U=%W%"
if "%P%"=="2000" if /i not "%PROCESSOR_ARCHITECTURE%"=="x86" goto failed
if not "%P%"=="2000" if /i not "%PROCESSOR_ARCHITECTURE%"=="AMD64" goto failed
call :reg "%P%"
if errorlevel 1 goto failed
if exist C:\E0\NEXT.TXT goto cleanup
if exist C:\E0\DETACH.TXT goto orphan
echo E0 PHASE 1 baseline>COM1
call :empty
if errorlevel 1 goto failed
if exist "%D%\WDFLDR.SYS" goto failed
if exist "%D%\WDF01000.SYS" goto failed
call :reg no-kmdf
if errorlevel 1 goto failed
if exist "%TEMP%\WINWDM-NDIS620.LOG" del /q "%TEMP%\WINWDM-NDIS620.LOG"
if exist "%TEMP%\WINWDM-NDIS620.LOG" goto failed
if "%MODE%"=="refuse" goto refusal
copy /y "%M%\WDFLDR.SYS" "%D%\WDFLDR.SYS" >COM1
copy /y "%M%\WDF01000.SYS" "%D%\WDF01000.SYS" >COM1
fc /b "%M%\WDFLDR.SYS" "%D%\WDFLDR.SYS" >COM1
if errorlevel 1 goto failed
fc /b "%M%\WDF01000.SYS" "%D%\WDF01000.SYS" >COM1
if errorlevel 1 goto failed
regedit /s "%M%\KMDF.REG"
call :reg kmdf
if errorlevel 1 goto failed
echo E0 WANT quiet>COM1
regedit /s "%M%\SIGNING.REG"
start "" /wait "%M%\SETUP.EXE" /S /NDISLEVEL=6.20
set "RC=%ERRORLEVEL%"
echo E0 EXIT setup %RC%>COM1
if not "%RC%"=="0" goto failed
fc /b "%M%\CARRIER.SYS" "%D%\WKN6.SYS" >COM1
if errorlevel 1 goto failed
if not exist "%U%\WKN6UN.EXE" goto failed
if exist "%W%\SysWOW64\Drivers\WKN6.SYS" goto failed
call :reg installed
if errorlevel 1 goto failed
echo E0 CHECK install PASS>COM1
"%M%\RDCUDEV.EXE" waitpnp >COM1 2>&1
"%M%\RDCUDEV.EXE" tree >C:\E0\TREE0.TXT 2>&1
echo E0 LOG-BEGIN tree-before-bind>COM1
type C:\E0\TREE0.TXT >COM1
echo E0 LOG-END tree-before-bind>COM1
set "TRY=0"
:bind
"%M%\RDCUDEV.EXE" update "%M%\DRV\@INF@" "%H%" >COM1 2>&1
set "RC=%ERRORLEVEL%"
echo E0 EXIT bind %RC% try %TRY%>COM1
if "%RC%"=="0" goto bound_ok
set /a TRY=TRY+1
if %TRY% GEQ 4 goto bound_ok
ping -n 31 127.0.0.1 >NUL
goto bind
:bound_ok
if not "%RC%"=="0" goto failed
"%M%\RDCUDEV.EXE" waitpnp >COM1 2>&1
"%M%\RDCUDEV.EXE" tree >C:\E0\BINDPNP.TXT 2>&1
if errorlevel 1 goto failed
echo E0 LOG-BEGIN binding-pnp>COM1
findstr /i /l /c:"%H%" C:\E0\BINDPNP.TXT >COM1
echo E0 LOG-END binding-pnp>COM1
findstr /i /l /c:"%H%" C:\E0\BINDPNP.TXT | findstr /l /c:"problem=0 |" >NUL
if errorlevel 1 goto failed
"%M%\RDCUDEV.EXE" svc "%S%" >COM1 2>&1
call :reg bound
if errorlevel 1 goto failed
fc /b "%M%\DRV\%S%.sys" "%D%\%S%.sys" >COM1
if errorlevel 1 goto failed
echo E0 CHECK binding PASS>COM1
start "" /wait "%M%\SETUP.EXE" /S /WKN6UNINSTALL
set "RC=%ERRORLEVEL%"
echo E0 EXIT bound-uninstall %RC%>COM1
call :log bound
if not "%RC%"=="2" goto failed
findstr /l /c:"A device still uses WKN6.SYS" "%TEMP%\WINWDM-NDIS620.LOG" >NUL
if errorlevel 1 goto failed
echo E0 CHECK bound-refusal PASS>COM1
"%M%\RDCUDEV.EXE" uninstall "%H%" >COM1 2>&1
if errorlevel 1 goto failed
echo E0 CHECK device-removal PASS>COM1
echo detach>C:\E0\DETACH.TXT
goto reboot

:refusal
start "" /wait "%M%\SETUP.EXE" /S /NDISLEVEL=6.20
set "RC=%ERRORLEVEL%"
echo E0 EXIT refusal %RC%>COM1
call :log refusal
if not "%RC%"=="2" goto failed
findstr /l /c:"needs the compatible RDC WinWDM KMDF pair" "%TEMP%\WINWDM-NDIS620.LOG" >NUL
if errorlevel 1 goto failed
call :empty
if errorlevel 1 goto failed
if exist "%D%\WDFLDR.SYS" goto failed
if exist "%D%\WDF01000.SYS" goto failed
call :reg no-kmdf
if errorlevel 1 goto failed
echo E0 CHECK kmdf_missing PASS>COM1
goto end

:orphan
echo E0 PHASE 2 orphan-uninstall>COM1
if exist "%TEMP%\WINWDM-NDIS620.LOG" del /q "%TEMP%\WINWDM-NDIS620.LOG"
if exist "%TEMP%\WINWDM-NDIS620.LOG" goto failed
dir "%D%\*_wkc.sys" >COM1 2>&1
start "" /wait "%M%\SETUP.EXE" /S /WKN6UNINSTALL
set "RC=%ERRORLEVEL%"
echo E0 EXIT uninstall %RC%>COM1
call :log orphan
if not "%RC%"=="0" goto failed
call :restart_requested
if errorlevel 1 (
    echo complete>C:\E0\NEXT.TXT
) else (
    echo retry>C:\E0\NEXT.TXT
)
goto reboot

:cleanup
echo E0 PHASE 3 post-uninstall>COM1
findstr /l /x /c:"retry" C:\E0\NEXT.TXT >NUL
if errorlevel 1 goto verify
if exist "%TEMP%\WINWDM-NDIS620.LOG" del /q "%TEMP%\WINWDM-NDIS620.LOG"
if exist "%TEMP%\WINWDM-NDIS620.LOG" goto failed
start "" /wait "%M%\SETUP.EXE" /S /WKN6UNINSTALL
set "RC=%ERRORLEVEL%"
echo E0 EXIT uninstall-retry %RC%>COM1
call :log retry
if not "%RC%"=="0" goto failed
call :restart_requested
if not errorlevel 1 goto failed
:verify
call :empty
if errorlevel 1 goto failed
fc /b "%M%\WDFLDR.SYS" "%D%\WDFLDR.SYS" >COM1
if errorlevel 1 goto failed
fc /b "%M%\WDF01000.SYS" "%D%\WDF01000.SYS" >COM1
if errorlevel 1 goto failed
regedit /s "%M%\DELKMDF.REG"
call :reg no-kmdf
if errorlevel 1 goto failed
del /q "%D%\WDFLDR.SYS" "%D%\WDF01000.SYS"
if exist "%D%\WDFLDR.SYS" goto failed
if exist "%D%\WDF01000.SYS" goto failed
echo E0 CHECK cleanup PASS>COM1
goto end

:empty
for %%F in ("%D%\WKN6.SYS" "%D%\WKN6.NEW" "%D%\WKN6.OLD" "%U%\WKN6UN.EXE" "%U%\WKN6-*" "%W%\SysWOW64\Drivers\WKN6.SYS") do if exist %%F (
    echo E0 residue %%F>COM1
    exit /b 1
)
if not "%S%"=="-" for %%F in ("%D%\%S%.sys" "%D%\%S%_wkc.sys") do if exist %%F (
    echo E0 residue %%F>COM1
    exit /b 1
)
call :reg clean
exit /b %ERRORLEVEL%

:reg
"%W%\System32\cscript.exe" //nologo "%M%\REGSTATE.VBS" "%~1" "%S%" >COM1 2>&1
exit /b %ERRORLEVEL%

:log
if not exist "%TEMP%\WINWDM-NDIS620.LOG" goto :eof
echo E0 LOG-BEGIN %~1>COM1
type "%TEMP%\WINWDM-NDIS620.LOG" >COM1
echo E0 LOG-END %~1>COM1
goto :eof

:restart_requested
if not exist "%TEMP%\WINWDM-NDIS620.LOG" exit /b 1
findstr /l /x /c:"Restart Windows to finish removing NDIS 6.20, then run Uninstall again." "%TEMP%\WINWDM-NDIS620.LOG" >NUL
exit /b %ERRORLEVEL%

:reboot
echo E0 REBOOT next-phase>COM1
if "%P%"=="2000" (
    "%W%\System32\cscript.exe" //nologo "%M%\REBOOT.VBS" >COM1 2>&1
) else (
    shutdown -r -f -t 0
)
goto :eof

:failed
echo E0 CHECK stopped FAIL>COM1
:end
echo E0 END>COM1
echo E0 POWEROFF>COM1
if "%P%"=="2000" (
    "%W%\System32\cscript.exe" //nologo C:\E0\E0OFF.VBS >COM1 2>&1
) else (
    shutdown -s -f -t 0
)

