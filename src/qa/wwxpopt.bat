@echo off
rem Reading 3 of design record 0186 (question Q4), beside WWXPOPT.SYS. Run
rem when the driver prints "holding C:\WWXOHELD.TXT": tries to rename the held
rem file and, only if that was made, puts another file in its place. Run again
rem as "wwxpopt.bat control" when it prints "released": after a refused rename
rem the same rename is tried again. It waits for nothing. Each outcome is a
rem file of its own: WWXOREN1 or WWXOREN0 the rename made or refused, WWXOREP1
rem or WWXOREP0 the replacement made or not, WWXOCTL1 or WWXOCTL0 the second
rem rename. A missing file is the driver's failure to report.
rem Copyright (c) 2026 Retro Driver Consortium.
rem SPDX-License-Identifier: GPL-2.0-or-later
if "%1"=="control" goto control
if not exist C:\WWXOGO.TXT goto early
if exist C:\WWXOMOVE.TXT goto flag
if not exist C:\WWXOHELD.TXT goto flag
ren C:\WWXOHELD.TXT WWXOMOVE.TXT
if exist C:\WWXOMOVE.TXT goto made
echo refused> C:\WWXOREN0.TXT
goto flag
:made
echo made> C:\WWXOREN1.TXT
if exist C:\WWXOHELD.TXT goto norep
echo replacement> C:\WWXOHELD.TXT
if not exist C:\WWXOHELD.TXT goto norep
echo made> C:\WWXOREP1.TXT
goto flag
:norep
echo not made> C:\WWXOREP0.TXT
:flag
echo done> C:\WWXOFLAG.TXT
goto end
:control
if not exist C:\WWXOREL.TXT goto early
ren C:\WWXOHELD.TXT WWXOMOVE.TXT
if not exist C:\WWXOMOVE.TXT goto noctl
if exist C:\WWXOHELD.TXT goto noctl
echo made> C:\WWXOCTL1.TXT
goto ctlflag
:noctl
echo refused> C:\WWXOCTL0.TXT
:ctlflag
echo done> C:\WWXOCTF.TXT
goto end
:early
echo wwxpopt.bat: WWXPOPT.SYS has not asked for this step
:end
