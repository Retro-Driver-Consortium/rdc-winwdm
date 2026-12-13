@echo off
setlocal
set "M="
for %%L in (D E F G H I J K L M N O P Q R S T U V W X Y Z) do if exist %%L:\NT4MEDIA.OK set "M=%%L:"
if "%M%"=="" goto fail
if exist "%SystemRoot%\System32\drivers\cng.sys" goto fail
if exist "%SystemRoot%\System32\drivers\RDCCNG.SYS" goto fail
if exist "%SystemRoot%\System32\drivers\WKNDIS6.SYS" goto fail
if exist "%SystemRoot%\WINWDM\UNINST.EXE" goto fail
start "" /wait "%M%\SETUP.EXE" /S /NDIS /NDISLEVEL=6.20
if errorlevel 1 goto fail
fc /b "%M%\RDCCNG.SYS" "%SystemRoot%\System32\drivers\RDCCNG.SYS" >A:\CNG.TXT
if errorlevel 1 goto fail
fc /b "%M%\WKNDIS6.SYS" "%SystemRoot%\System32\drivers\WKNDIS6.SYS" >A:\LAYER.TXT
if errorlevel 1 goto fail
if not exist "%SystemRoot%\WINWDM\UNINST.EXE" goto fail
echo INSTALL PASS>A:\STEPS.TXT
start "" /wait "%SystemRoot%\WINWDM\UNINST.EXE" /S
if errorlevel 1 echo uninstall exit nonzero>A:\UNINST.TXT
echo uninstall returned>>A:\UNINST.TXT
for %%N in (1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24) do if exist "%SystemRoot%\System32\drivers\RDCCNG.SYS" ping -n 6 127.0.0.1 >NUL
for %%N in (1 2 3 4 5 6 7 8 9 10 11 12) do if exist "%SystemRoot%\System32\drivers\WKNDIS6.SYS" ping -n 6 127.0.0.1 >NUL
dir "%SystemRoot%\System32\drivers\RDCCNG.*" "%SystemRoot%\System32\drivers\WKNDIS6.*" "%SystemRoot%\WINWDM" >>A:\UNINST.TXT 2>&1
dir /a "%TEMP%" >>A:\UNINST.TXT 2>&1
dir /s /b "%SystemRoot%\WINWDM" >>A:\UNINST.TXT 2>&1
copy "%TEMP%\*.LOG" A:\ >NUL 2>&1
copy "%SystemRoot%\WINWDM\*.LOG" A:\ >NUL 2>&1
regedit /e A:\ARP.TXT "HKEY_LOCAL_MACHINE\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit"
regedit /e A:\SVC.TXT "HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Services\WKNDIS6"
if exist "%SystemRoot%\System32\drivers\RDCCNG.SYS" goto fail
if exist "%SystemRoot%\System32\drivers\WKNDIS6.SYS" goto fail
if exist "%SystemRoot%\System32\drivers\RDCCNG.NEW" goto fail
if exist "%SystemRoot%\System32\drivers\RDCCNG.OLD" goto fail
echo REMOVAL PASS>>A:\STEPS.TXT
echo PASS>A:\DONE.TXT
goto end
:fail
echo NT4 VERIFY FAILED>>A:\STEPS.TXT
echo FAIL>A:\DONE.TXT
:end

