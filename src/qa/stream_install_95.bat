@echo off
rem Copyright (c) 2026 Retro Driver Consortium.
rem SPDX-License-Identifier: GPL-2.0-or-later
set STRMTEST=%windir%\STRM53R
if exist %STRMTEST%\PLACED.OK goto stream
echo ##INSTALLBEGIN##>COM1
if exist %windir%\WINWDM\STREAM.SYS goto failed
if exist %windir%\WINWDM\WINWDM.386 goto failed
start /w %STRMTEST%\SETUP.EXE /S
if errorlevel 1 goto failed
if not exist %windir%\WINWDM\UNINST.EXE goto failed
if not exist %windir%\WINWDM\WINWDM.386 goto failed
%STRMTEST%\STRMTEST.EXE /installed %windir%\WINWDM\STREAM.SYS %STRMTEST%\STREAM.REF > %STRMTEST%\PLACE.TXT
type %STRMTEST%\PLACE.TXT > COM1
find "STRMTEST: PASS " %STRMTEST%\PLACE.TXT > nul
if errorlevel 1 goto failed
echo PASS Explorer installer placed STREAM.SYS beside WINWDM.386>COM1
echo placed>%STRMTEST%\PLACED.OK
echo ##INSTALLDONE##>COM1
start /w %STRMTEST%\REBOOT95.EXE
if errorlevel 1 goto failed
goto end
:failed
echo ##INSTALLFAIL##>COM1
goto end
:stream
call %STRMTEST%\GATE.BAT
:end
