# 0198 - Windows 95, 98 and Me: a log that survives a hang

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed by independent review. The maintainers put it in 1.8, off by default. The setting's name, the file's name, the commands and the lines of section 8 are drafts for the maintainers.

## 1. What is wrong

The log of record 0093 is a ring in memory. It reaches a file only when `KITCHK /LOG` is run (or, on Windows 98 second edition with `AutoSave` 1, at shutdown). When Windows hangs or stops, the user resets the computer and the ring is gone, with the lines that show how far it got.

## 2. The choices

### 2.1 Write through to a file made beforehand (taken)

A file of fixed size is made by a user's command at a quiet time. The driver writes new ring text into it, in place, at named points (section 4), with IFSMgr's ring-0 file services and the commit flag.

- **When it can be written.** Not from every context. A ring-0 file call may block and takes the file system's locks: not with interrupts masked, not in an interrupt or a fault, not at DISPATCH_LEVEL, not on a thread that may hold VFAT's or IFSMgr's locks (a WINWDM pass run by an event; record 0021, section 3.5, read the deadlock), not inside a disk request. So a line cannot be written by `WkLogWrite` itself. It is written at the next point of section 4.
- **What the file holds.** After a hang or a reset: at least the lines up to the last point whose write finished, less the oldest a later failed write displaced (section 3), the newest of them for one start: a run holds 64 sectors, and each write starts a new sector, so a run keeps the text of about the last 64 writes (fewer when a write needs more than one sector of 450 bytes). A line logged after it, a hang before the first point of a start, and a hang inside a write of the log itself are not covered. A drive that keeps writes in its own cache can lose the last ones at a power cut.
- **A local file cannot do better.** A hang that needs the very last line with the file system or the scheduler stopped needs a sink outside the computer (section 2.3).

### 2.2 Memory that survives a warm restart (not taken)

A region of physical memory keeps the ring, and the next start reads it.

- It can be written from every context, at no cost.
- Nothing is left after power off, which is what a user with a hung computer often does. After the reset button the BIOS may clear or test memory, and HIMEM.SYS tests extended memory before Windows starts; what survives differs from computer to computer.
- Nothing documented lets a VxD keep the same physical pages out of everyone's use at the next start before anything else takes them, short of a change to the user's `SYSTEM.INI` or `CONFIG.SYS`.
- QEMU keeps memory across a reset, so a reading there would show it working where a computer would not.
- The next start has to get as far as WINWDM to save it.

### 2.3 Others (not taken)

- **A serial port.** Written from every context and nothing lost, but the user needs a second computer and a null modem cable. Not part of this record; it could be added beside the file.
- **One writer thread that the points do not wait for.** Simplest, and nothing ever waits. But a driver that goes into a loop just after a line never gives that thread the processor, so the line that names the driver is not written. The wait of section 4 is what puts it on the disk first.
- **Disk sectors written directly**, past the file system: a mistake, or a defragmenter that moved the file, overwrites a user's data.
- **Saving the whole log more often with `WKLOG`'s rotation:** creates, renames and deletes files each time, so a power cut meets changes of the folder and the FAT.
- **The file worker** (record 0021): it serves hosted drivers' files and may be what hangs.

## 3. The file

- `WINWDM.HNG` in the Windows folder, 295,424 bytes, ASCII: one sector of 512 bytes that names it (`WINWDM hang log 1`) and holds its identity, then 9 runs of 64 sectors each. It reads in an editor as it is.
- **Each sector of a run** starts with a line that gives the run's number, the file's identity, the sector's number within the run, the length of its text and a check value over the whole sector; at most 450 bytes of text follow, padded with spaces, and the sector ends CR LF. A write never adds to a sector already written: a torn write would then cost lines that were on the disk. A sector left part written does not match its check value and is told as damaged.
- **Ownership.** The file is made only by `KITCHK /HANGLOG=1`, with a create that fails if the name is taken. `KITCHK` puts an identity (16 hexadecimal digits from the time and the machine's tick count) in the first sector and in the value `HangLogId` of the `Diagnostics` key. The driver writes only to a file whose size is right, whose first sector has the name line and a good check value, and whose identity is the one in `HangLogId`, all read through the same open handle that then writes, opened so that no one else can write, delete or rename it meanwhile. `KITCHK` uses an existing file again only when all of that holds against the `HangLogId` already stored; it never takes an identity from a file. Any other file at the name is left as it is and the command says so. The driver never creates, renames, deletes or lengthens the file. Uninstall never deletes `WINWDM.HNG`: no way here removes exactly the file that was checked. The guide says to delete it by hand; a later install finds a file whose identity it does not hold, and `KITCHK /HANGLOG=1` then asks the user to delete or rename it.
- **Each write:** open, check the file and the run, write whole sectors inside the file, close. It is not held open between writes, so ScanDisk and the defragmenter meet no open handle.
- **Several starts in a row:** at its first write a start reads the file and takes a run never used, or else the run with the lowest number, and numbers itself one above the highest. Only sectors with a good check value count; a run with damaged sectors and good ones keeps the good ones' number. Nothing is blanked: a sector of an older run is told by its number until the new run overwrites it. The last 8 starts that wrote are kept: there is one run more than that, so the run a new start takes is never one of them, and a torn first write of a new start costs none of the 8. A run damaged by a power cut is not written again, so each damaged run leaves one start fewer kept: the newest start is written all the same, over the oldest run that may be.
- **Only this log's own sectors are written over.** `KITCHK` makes every sector of the runs in one blank form. Before a start takes a run, all 64 of its sectors must be either that form or whole sectors of this log (check value and identity); a run with any other content, an edited copy or a sector damaged by a power cut, is never written again. **Each later write checks again:** the file is closed between writes, so before a write the driver reads, through the handle that will write, the size, the first sector and all 64 sectors of its run, by the same rule; a run that no longer passes is left and the start writes no more. So a file that only begins like the log, one put there between two writes included, keeps every byte of what else it holds. With no run that may be taken, one line in the ring and no writes.
- **A run longer than its 64 sectors** goes round: the newest text replaces the oldest of the same run, and the sector numbers give the order.
- **The ring's cursor** moves only when a write and its close succeeded. Positions count every byte ever logged in this start and are never reset: `KITCHK /LOGCLEAR` does not turn them back. Text the ring overwrote or cleared before it could be written is told by a line with the count.
- **A full disk** changes nothing: nothing is allocated. **A missing, short or foreign file:** one line in the ring and no further writes in that start. **A refused call:** tried again at the next point; after three, no further writes in that start.
- **The failure model, for the maintainers to agree.** After a hang or a reset: no other file is touched. A power cut during a write can leave the sectors being written part old, part new or unreadable; they are the current run's. It changes no FAT entry, but the system rewrites the file's date in its folder sector, as for any write to any file, and a drive that damages that sector damages the neighbouring names in it. A design that writes a file at all has that exposure. The flush after a write (section 4) writes out everything the volume's cache holds, other programs' files and the file system's own records included: what Windows would have written a little later of itself is written at once, so a reset or a power cut during the flush can meet another file's update part written. This is part of the model put to the maintainers.
- **Recovery takes what is on the disk.** Every sector of a run with a good check value counts, whether or not the write that made it was reported as a success. A write that fails or is cut after the run has gone round has already replaced the oldest sectors it reached: the file then holds that many fewer old lines, and the new sectors that did arrive.
- **Reading it.** A run's sectors are ordered by their sector number, which only rises (sector n of a run lies at place n modulo 64); sectors with another run number at those places are what is left of an older run, and a bad check value marks a damaged sector.
- **Privacy:** the text is the ring's and nothing else, so record 0093, section 7 holds: no serial numbers, user names, paths or addresses. Hosted drivers' own debug text goes to the port only and is not in it.

## 4. When it is written

One operation, "write up to here": the file holds the ring at least to the position it had when the operation was asked for. It is asked only at named points. It does nothing unless the log is on and `Init_Complete` has come, and writes only with interrupts on, the VMM not reentered (`Get_VMM_Reenter_Count` 0) and IRQL PASSIVE_LEVEL. WKW120 keeps no IRQL of its own: there the first two are the whole test.

**Success** is every sector written with the full count returned, on a handle opened with the commit flag and without the system's cache (`R0_NO_CACHE`), the close succeeding, and then, in WINWDM.386, the volume flushed. An uncached transfer has to be whole sectors at a sector's offset, which every read and write of this file is. Only after the flush does the cursor move, and only then is a waiting call told. After a part success the next write sends the same text again under new sector numbers: the numbers go on from the highest one the run holds on the disk, so a sector that did reach it is never overwritten by the retry and stays in its order, though its text may then be there twice, and one that did not leaves no gap.

**The flush** (WINWDM.386, `WkHangVxdFlush`): IFSMgr's `_VolFlush` (0040:004Ch, the Windows 95 and 98 DDKs' `IFSMGR.INC`) for the volume of the log's path, counted from 0, with flags 0: what is cached is written out and kept. It returns 0, or an error code (`STORAGE.DOC`: "Returns 0 if success, errorcode if failure"). Any error counts as a refused write: no one is told the line is on the disk, the text is sent again at the next asking, and the third refusal stops the log. WKW120.VXD has none until its guests are read.

What the emulator guests showed, a loop just after one of five points (`Init_Complete`, `Kernel32_Initialized`, `Sys_VM_Terminate`, both at `System_Exit`) and then a reset, the point's own line looked for in the file:

| The write | Windows 95 retail | OSR2 |
|---|---|---|
| commit flag only | at none of the five | at none of the four read |
| and `R0_NO_CACHE` | at none of the five | at all five |
| and INT 21h 710Dh, or 0Dh, after the close | at all five, with either | not read |
| and `_VolFlush` after the close | at all five | at all five |

At each miss the file held an earlier point's line, although every write and close had succeeded.

The two INT 21h calls were not kept: they go through `Exec_VxD_Int`, nested execution, which the DDK's page for `System_Exit` is read to forbid (it names `Simulate_Int` and `Exec_Int`), and they have no answer that tells a failure.

**Where the flush may be called.** The DDK states no calling context for `_VolFlush`, and not what it blocks on. It says that the service is usually called before a volume is removed, and that the file system driver writes out all it holds of the volume (`FS_FlushVolume`). So it is taken to block as a file call that writes does (inferred): on the file system's locks for the volume, and on the disk. At every place it follows an open, a write and a close of the same file by the same thread, and adds no kind of wait that those do not have. It writes out other programs' data too, so it can take longer.

| Writer | What is new there |
|---|---|
| the VMM's control messages, both `System_Exit` points included | nothing in kind; no code of the virtual machine is run |
| a new devnode, the pumping caller | nothing in kind; what CONFIGMG's thread holds stays the candidate question of 4.1 |
| the log's thread | it may wait for a lock that a thread under an event's pass holds, as for its writes; the pass ends and lets it go |
| `KITCHK`'s request | nothing |

### 4.1 The points, and who writes

A file call is established as safe in two places: on an application's thread in a `KITCHK` request (record 0093) and on a WINWDM ring-0 thread made for file work (records 0008 and 0021). Every other row below is a **candidate**. No document says what a caller holds at these places; the evidence is the guest reading of section 7, per system, with other file work going on. A candidate that stops a guest, or cannot be read, is left out for that system.

| Point | Thread that writes | What it may hold, and why it is a candidate |
|---|---|---|
| `Init_Complete`, `Kernel32_Initialized` | the VMM's initialisation thread, in the control message | before any application; WINWDM already reads driver images at `Init_Complete` (record 0021, 3.3) |
| `Kernel32_Shutdown`, `Sys_VM_Terminate`, `System_Exit` before interrupts are masked, `Device_Reboot_Notify` | the thread that sends the message | the system is shutting down; record 0093 showed no safe window for a deferred save here |
| before and after WINWDM's handling of a new devnode; WKW120 around its load and unload of a KMDF driver | CONFIGMG's or the loader's thread | the system itself loads drivers from disk on these threads; what it holds is not documented |
| the pumping caller (4.2): the configuration calls that pump (`runSync`) and the shutdown's own loop, no other loop | that thread, in `WkSchedPass` before it switches into the pass, where a caller that cannot block makes registry calls (record 0021, 3.5); not while the file worker has a request (4.2) | as the row above, or the shutdown row |
| a pass run by an event, or a hosted thread with no pumping caller | the log's own thread | the thread under an event may hold VFAT's lock, so it does not write; the log's thread waits for that lock while the pass returns and lets it go. The thread can also be a configuration caller that blocks for the file worker (record 0021, 3.5): its locks stay until its call is over (4.2) |
| `KITCHK` | the application's thread | established |

A point of the first four rows adds a line naming itself, so the file shows how far Windows got even where nothing else was logged. Each control message is a point of its own: the once-only line about the automatic save, which `System_Exit` and `Device_Reboot_Notify` share, does not hold the second one's point back.

**The end of `System_Exit` is not covered.** WINWDM.386 has two points there: at the message, and after its devices are shut down, just before it masks interrupts. What it logs from there on (the interrupt gate closed, the containment) is in the ring only, so a hang in that part, or after it in another driver, shows the second point as the file's last line.

**Calls into a hosted driver** (WINWDM.386): before and after `DriverEntry`, `AddDevice`, and the start, stop, remove, power and shutdown requests. On a hosted thread that may switch (PASSIVE_LEVEL, no floating-point pair open, no DPC drain's barrier) the thread asks and waits, so that the line naming the call is on disk before the driver runs.

Where no writer can be had (a thread that may not switch; a pass run by an event before `Kernel32_Initialized`, or after `Kernel32_Shutdown`), or the write fails, **the driver is called all the same**: the log never decides whether Windows starts a device. The ring then gets a line saying that the call's line was not on disk when the driver was entered, and it reaches the file at the next write. So a hang inside such a call shows the point before it. The guest readings say which of a system's start-up paths get the write.

**What the guests showed of this (Windows 95 retail and OSR2).** A driver that starts with Windows (the USB controller driver) has its `DriverEntry`, `AddDevice` and start between `Init_Complete` and `Kernel32_Initialized`, in passes run by events: none of the three lines was on the disk before the call, and a hang there leaves a file that ends at the point before. Drivers started later had theirs written. Having the `Init_Complete` thread pump those starts itself was tried and not taken: a start that waits for a VxD whose own `Init_Complete` has not run yet would then hang Windows because the log was on.

### 4.2 The request and the wait

The state is in static memory and changed only with interrupts masked (these systems run one processor): the position asked for (the highest of all askers; a position is the count of bytes ever logged in this start, kept by the ring beside what `WK_LOG_CLEAR` resets), the position on disk, a writer flag, a count of failed writes, and whether the log has stopped.

- **Ask:** raise the position asked for to the ring's; wake the log's thread if it exists. A second asker does the same; there is no queue for the writer. Each asking has a number: a refused write is tried again only for a newer one, so one point costs at most one of the three refusals of section 3.
- **A waiting call has its own result.** A hosted thread that waits enters a small record, kept on its own stack and linked until it has read the result: the first and the end position of the line it asked for, and a result, open at first. The writer, under the mask, after each write settles every open record: lost if any of its range was cleared or overwritten before it was copied, saved if a write that succeeded copied all of it, else still open. A result once set is not turned into saved by a later write. "Saved" says the line reached the disk. A run keeps its newest text only (section 3), so a line stays in the file until a write, one that failed part way included, reaches the place of its sector again, 63 sectors later; whatever is logged after it, the newest lines before a hang are the ones kept. Nothing is held back from the file to keep an older line: a writer that waited on a driver's call would lose the lines logged inside it, the ones a hang needs most.
- **Claim:** a writer takes the flag if it is clear and the disk position is behind, writes, moves the disk position on success, clears the flag and wakes the waiters. Only one writer at a time.
- **Clear:** a writer moves the disk position only as far as the text it copied. Text cleared or overwritten before it was copied is lost, not written: an asker whose line was in it is told so (the ring line of 4.1), never that it is on disk.
- **Wait:** a hosted thread waits until its record is settled, or a write fails, or the log stops. Only a settled "saved" counts as on disk; every other end gives the ring line of 4.1. The 2 seconds run from the asking, however often the call is woken. Past them it waits only for a write at work, at most two: the one under way at the asking and the next, which takes in its line; it waits for those to the end, since the writer may hold the file system's locks. It does so only where that writer can go on: in a pass run by an event, with no caller pumping since it last looked. So a write that never returns stops that start. No driver's timer routine runs in the wait.
- **No wait for another's write while a caller pumps.** In a pass that a caller pumps, the writers' loops of 4.1 included, a call never waits for a write that someone else has under way, the log's thread or another caller: at the asking, and each time it is woken, it goes on with the ring line of 4.1. The caller spins in ring 0, where the VMM switches to no other thread, or it blocks for the file worker or another thread's pass (record 0021, 3.5), but never for the log's writer. So that writer may not run again before the loop ends, and a loop whose request is committed ends only when this very call is over, or when the caller is left after 10 or 30 seconds. A write can be under way there although the caller writes before each pass: the log's thread may have begun it before the loop, or while a pass was blocked in the VMM. A blocked pass may also let that writer finish, but nothing makes sure of it. An event's pass can come between the loop's own, so the passes that callers pump are counted: a call woken in an event's pass goes on too if a caller has pumped since it last looked. The caller's own write before a pass is still waited for. A call that was already waiting when the loop began goes on at its next time-out, 2 seconds at most.
- **A configuration caller that blocks for the file worker** (record 0021, 3.5) does not write while the worker has a request. The log's thread, which the asking has woken, writes while the caller blocks, and a call that waits is told as in an event's pass. A write of the caller's own could wait for a lock of the file system's that the worker holds, while the worker waits for one of the caller's; the caller would then sit in its write and never look whether it is to go on, which record 0021 bounds. After a write of its own the caller runs no pass: the write may have blocked, so the caller's loop first looks again at its deadline, at whether it is to leave and at the worker, and passes the next time round. After `Kernel32_Shutdown` the log's thread is closed, so with the worker still at a request nobody writes for such a caller, and each call goes on after its 2 seconds with the ring line of 4.1.
- **A caller that goes on while a call waits** (its request withdrawn, or left behind the worker or at the shutdown) is no writer any more. The call was asked for with the log's thread woken, so that thread writes, and the call goes on in the next event's pass; with the thread closed it goes on after its 2 seconds. If the log's thread waits for a lock of the caller's, the call can wait for it in the events' passes past the 2 seconds, until the caller's next pass or until the caller has gone on; record 0021 bounds both.
- **No wait on another VMM thread.** One that runs while the hosted thread is blocked in a VMM service is not that thread, on Windows 98 and Me as on 95: a call there is not waited for.
- **No wait under any other pumping caller.** The gateway's removal loop and a wait made outside a hosted thread (`waitOutsideThread`) run passes too, and are not writers (4.1). Such a caller spins in ring 0, where the VMM switches no thread, so the log's thread could not run and every wait would end at its 2 seconds. A call into a hosted driver there does not wait: it gets the ring line of 4.1, and the text reaches the file at the next write.
- **Shutdown:** from the start of `Kernel32_Shutdown` the log's thread takes no write and is not woken or waited for, and a call that waited for it goes on; a write it has already begun keeps the flag; at `System_Exit`, after the last write, the log stops and waiters go on. A writer already inside a call keeps the flag, and no one else writes.
- The two VxDs are never both loaded (record 0093), so the file has one driver writing it.

**The log's thread** is WINWDM.386's only, made at `Kernel32_Initialized` only when the log is on, and does nothing else. WKW120.VXD makes none: it runs no passes, and each of its points writes on the thread that is there. It is not the file worker of record 0021, which serves hosted drivers and may itself be what hangs.

**Cost.** Off: one test of a flag at each point, one more registry value (`HangLog`) read at start; no other value read, no thread, no wait, no line, no file call. On: at each point with new text an open, a few sectors written and committed, a close. It changes timing. A guest reading gives the added start and shutdown time.

**The risk that stays.** With the log on, a start or a shutdown may hang because of it. The candidate rule of 4.1 is the guard, and it rests on emulator readings. The log is off by default; the guide says to turn it on to catch a hang and off afterwards. Safe Mode does not load the VxD: there a user whose Windows no longer starts can copy the file away and run `KITCHK /HANGLOG=0`.

**What must hold before the merge.** Each system (95 retail, OSR2, 98 first and second edition, Me) has at least one shutdown point that passes: a normal shutdown and restart complete, and a hang forced just after the point leaves its line in the file. A system with none is taken to the maintainers, not left quietly uncovered.

## 5. The setting

The DWORD value `HangLog` of the `Diagnostics` key (record 0093, section 3), read at `Device_Init`: 1 on; absent, 0 or anything else off. `KITCHK /HANGLOG=1` makes the file and sets the value; `KITCHK /HANGLOG=0` sets 0 and keeps the file; `KITCHK /HANGLOG` reports both. `HangLogId` is read only when `HangLog` is 1. A change holds at the next start. Setup neither sets the value nor makes the file; an upgrade keeps both.

## 6. What changes, what stays

New: `src/kernel/wkhang.c` and `wkhang.h` (the file's layout and writes, over IFSMgr operations of their own for open, read, write, size and close, in both VxDs); `src/kernel/vxd_hang.c` (WINWDM.386: the log's thread and the points round the calls into hosted drivers); the points; the log's thread; the `KITCHK` command; the name in the log collector. Imports: `Get_VMM_Reenter_Count` in both VxDs; `FlushFileBuffers`, `GetSystemTime`, `GetTickCount` and `GetWindowsDirectoryA` in `KITCHK`. The ring, its exports and `KITCHK /LOG` stay as they are. Windows 3.x and NT are not touched.

## 7. Tests

- Host: the layout and writer against a fake file layer: off makes no call; a missing, short, long, foreign or wrong-identity file is not written; run choice over empty, full and damaged files; wrap within a run; ring text overwritten or cleared between two points; each call made to fail; a cut after each write followed by a new start; no write outside the file's size; the request's states under every order of ask, claim, failure, time-out and stop; every write boundary during slot reuse and wrap, with the last whole line recovered as the check; an occupied name, a copied first sector over other content (the file unchanged byte for byte), and a file swapped after the first successful write of a start for one of the right size with a copied first sector and foreign bytes in the run in use (the replacement unchanged byte for byte); a torn first write with all nine runs used; a clear while a write is under way and an asker waits, and a clear before the writer copies, the asker resumed only after a later write has succeeded; a run that goes round keeps the newest lines; a wrapped run, two sectors written and the write then failing: which old sectors are gone and which new ones a reading after a reset recovers. Altered copies that must fail: the size, name or identity check removed, the run choice taking the newest, a point run with interrupts masked, a write beyond the run, the cursor moved on a failed write.
- Build: both VxDs, with `check-imports`.
- Guests, QEMU: Windows 95 retail and OSR2, 98 second edition and Me, and 98 first edition for WKW120. With the log on, repeated starts, restarts and shutdowns through every point. With test images that hang at a known place (each row of 4.1's table that the system passes, inside a test driver's `DriverEntry` on a pumped path and on an event path, and just after each shutdown point), a hard reset at once, then the last line before the hang is in the file. Start and shutdown also with another program writing files. The same runs with the log off: the file unchanged and Windows behaving as before. The guest killed during writes, then ScanDisk and the other runs read. A hard reset or a killed emulator is not a power cut on a drive.

## 8. Draft strings

`KITCHK` answers, ring lines and the text for `docs/using/windows-9x-log.md` are drafts until the maintainers approve them.
