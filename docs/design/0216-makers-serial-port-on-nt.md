# 0216 - A maker's USB serial driver gets its port and its COM name (NT 3.1 to 4.0)

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** approved (maintainers); in 1.10. Read on QEMU on NT 3.1 to 4.0: [the makers' own USB serial drivers](../testing/makers-serial-drivers.md).

## 1. The fault

FTDI's own driver for Windows 2000 and later (2.06.00) loads under `WDMHOST.SYS` on Windows NT 3.51 and 4.0, but gives no COM port with the INF files as FTDI ships them. Windows 2000 supplies three things that NT 3.1 to 4.0 and the host do not:

- **The port device.** `ftdibus.sys` makes its serial port only on Windows 2000 and later, or when `ConfigData` in the adapter's own key has bit 2 set (read from its code). Without the value it writes `0x10` there itself. FTDI's `ftdibus.inf` sets none.
- **The name.** Windows 2000's installer for the class Ports writes the value `PortName` into the port's own key, and `ftser2k.sys` takes the name from there. NT 3.1 to 4.0 have no such installer.
- **The adapter's serial number.** `ftdibus.sys` names its port `FTDIBUS\VID_0403+PID_6001+<number>` and calls the port's instance `0000` unique. It takes the number from the value `SymbolicName` in the adapter's own key: it leaves out the first 26 characters, the length of `\??\USB#Vid_0403&Pid_6001#`, and reads up to the next `#`, 32 characters at most (read from its code). Windows' USB hub driver writes that value; the host did not. So the number was missing, also for an adapter that has one, and the ports of all adapters shared one key and with it one name.

The adapter's `ConfigData` in the port's own key is another value of the same name: 64 bytes, the last 60 of them FTDI's table of baud rate divisors (`0x4138` for 9600 is 312.5, 3 MHz divided by 9600). `HOSTCTL` recorded only the first two bytes of such a value (section 2).

**Two adapters with one name have no port at all** (NT 3.51 and 4.0, both adapters with serial numbers). `ftser2k.sys` 2.06 sets its mark "this name is mine" when it makes its device, not when it makes the name (at 0xA98C from the image's base). When the second port finds the name taken, it goes through its error path, which removes the name because of that mark, and the first port has lost it. The start of either port answers success. The host's log agrees: the first port registered its device interface, which it does only after it has made its name, and the second one did not.

With both values written into the INF files by hand the driver worked on both systems ([the makers' serial drivers](../testing/makers-serial-drivers.md)).

## 2. What changes

**The INF converter, rule W30** (record 0111), for the targets NT 3.1 to 4.0 only. For each install section whose service the converter resolves to a file of the package, it looks at that file:

- The INF's class is Ports (by name or GUID) and the file holds the text `PortName` in UTF-16: the section's `.HW` section gets `HKR,,PortName,0x00000002,"COM*"`. The flag is "do not overwrite", so a name that the port has stays, whether the host or the user chose it.
- The file is `ftdibus.sys` and holds `FTDIBUS\COMPORT&VID_` in UTF-16: the `.HW` section gets `HKR,,ConfigData,0x00010001,0x14`: the driver's own default and bit 2. The value has no "do not overwrite" flag, because the driver itself may have left `0x10` in the key at an earlier start.

A `.HW` section that sets the value already keeps its own, and nothing is added; a line that takes the value back, makes the key alone or only replaces a value that is there sets none. The line stands in a list of its own, named by rule W19, so a list that several devices share does not change; the list's name goes to the end of the section's last `AddReg` line, or into a new one after it where there is none, or it names 64 lists already, as many as `HOSTCTL` reads. A string of `[Strings]` can stand for several lists there, as `HOSTCTL` reads it; it counts as that many, and a line that is written anew has the names. The report says what was added under W30.

The class Ports holds printer ports too. An install section whose own list sets `PortSubClass` to 0, and a driver that holds `LPT` or `\Device\Parallel` in UTF-16, get no name. A driver for serial and printer ports together gets none either.

`COM*` is no port's name: which names are free is known only on the computer on which the driver runs, and the conversion may be made on another one.

**The driver host.** After it has copied a driver's INF settings into a device's own key, and while that key's `PortName` begins with `COM*`, the host writes the first free name from `COM3` up to `COM255` there. A name is not free when it is

- a value of `HARDWARE\DEVICEMAP\SERIALCOMM`: the ports that run now;
- a value of the host's `RdcUsbSerialPorts` key: the names that the serial driver of rdc-usb-windows keeps for its adapters, also absent ones;
- the `PortName` of another device of the host, also an absent one;
- a name in `\DosDevices`. Only an attempt to make the link tells this on every release from NT 3.1 on; the trial link is removed at once.

`COM1` and `COM2` are left to the computer's own ports, also while these are turned off. When no name is free, or it cannot be written, the value is removed, and the host tries again when the device comes back or Windows is started again. The settings are copied under the Plug and Play lock, so two ports that arrive together are named one after the other.

**SymbolicName.** The host writes the value into the own key of each USB device with a function driver, each time it chooses the device's drivers and before they see it: `\??\USB#Vid_vvvv&Pid_pppp#INSTANCE#{a5dcbf10-6530-11d2-901f-00c04fb951ed}`. `INSTANCE` is what the device's key has after its device ID: the serial number, or, without one, the parent's hash and the port. One that holds a `#`, or is longer than the 32 characters that `ftdibus.sys` reads, is replaced by the hash of the key. So a port is `FTDIBUS#VID_0403+PID_6001+FTA00001#0000`, or `FTDIBUS#VID_0403+PID_6001+AD375BD0&4#0000` without a serial number. A hub and a function of a composite device get no value. On a Windows 11 PC, looked at for this record, the registry has the value for whole devices and hubs in this form and for no function.

**A key for each device.** A bus driver can call two instance IDs unique that are equal: two adapters with one serial number, as copied chips have, or a child named after a number that its adapter lacks. When another device that is there has the key already, the second one's key says where the device is: the parent's hash at its end, and its place on that parent, the capabilities' `Address`, where the bus driver gives one (`...#0000&1234ABCD`, `...#A50285BI&1234ABCD&00000002`). Where that is taken too, a number follows. A device whose place has such a key from an earlier time takes it again, so the keys do not change when the devices come in another order. Only the number, for devices whose bus driver tells no place, goes by the order. A device that is gone and waits for a program to close it does not count. One that `HOSTCTL eject` removes counts until it is unplugged.

This is what separates the ports of two FTDI chips with two or four ports. The host splits such a chip into its functions, and `ftdibus.sys` names each port by its number (`&1`, `&2`), so the ports of one chip differ. It looks for the chip's serial number under `Enum\USB`, by the value `ParentIdPrefix`, which the host does not have; so the first ports of two such chips have equal IDs. This was read from the code, not run.

**HOSTCTL reads an INF's settings whole.** Three things were cut, and a maker's INF, converted or not, lost settings by each:

- Only the first `AddReg` line of an install, `.HW` or interface section was read. Now each is, in its order. Of an `AddReg` line with more than 64 sections the first 64 are read, and `HOSTCTL` says so.
- Of binary data and of a list of strings, only the first two items were recorded, and of a number given in four bytes only two. Now all are, up to 4096 bytes; what is longer is cut there, and `HOSTCTL` says so. A single string still ends at 255 characters. An empty string of a list is left out, since it would end the list. The host copied values up to about a kilobyte and stopped at a longer one, leaving out what followed; now its buffer grows, as it did for interface settings. A value for which there is no memory is left out alone, and the host's log says so.
- A line that ends in a backslash outside quotes was not joined with the next one. The converter writes joined lines, so this concerns an INF that is given to `HOSTCTL` as it is.

Read over 1,285 INF files of other makers and conversions of them: in 200 the recorded settings change. In each, values became longer, or settings of a later `AddReg` line came in; no setting went.

**Which line decides** when several lines of one install or `.HW` section name one value (this amends record 0188, section 3.1, where the last one did). `HOSTCTL` takes them as Windows 2000's setup does, one after the other, by the flags of `inc/setupapi.h` of the Windows 2000 DDK:

| Flag | Rule |
|---|---|
| none | the line replaces what an earlier one gave |
| `FLG_ADDREG_NOCLOBBER` (0x2) | it yields to a value that an earlier line gave |
| `FLG_ADDREG_DELVAL` (0x4) | it takes the value back |
| `FLG_ADDREG_APPEND` (0x8), on a list | its strings are added to an earlier line's list, each once without regard to case. Without this a filter driver could be lost. The value stays "do not overwrite" if the first line is |
| `FLG_ADDREG_KEYONLY` (0x10) | it makes the key and gives no value |
| `FLG_ADDREG_OVERWRITEONLY` (0x20) | it replaces an earlier line's value and makes none |

Two INFs of one command, and two models with one ID, count as two installations: the last one decides, as before. The lines of an interface section follow the same rules. A list to append that has no earlier line is recorded as it stands and replaces the device's own at each start; the host has no form for "add to what is there".

**A value that an earlier `HOSTCTL` cut.** The device's key keeps a value marked "do not overwrite", also one that was cut. So the host replaces such a value when it is exactly what the cut leaves of the value now recorded: the first two bytes of longer binary data, or the first two strings of a longer list, with the same type. Any other value is the user's and stays, and so does a value whose mark the host cannot read. A user's own value of just these two bytes would be replaced too; that case cannot be told apart.

## 3. What stays

- The names belong to the device's key. An adapter with a serial number has the same key in every USB socket; one without has a key for each socket, so it gets another name in another socket, as on Windows 2000.
- **Existing installations.** The key of an FTDI port changes, so its settings start anew and its COM name is chosen again. A name that the INF gives is given again. The old key stays, and the name in it counts as taken until the key is deleted. The keys of the adapters themselves and of other devices do not change, except where two devices shared one.
- A name written into the INF by hand is given to every adapter. Two FTDI adapters then still have one name, and with 2.06 neither has a port.
- Of two copies with one serial number the first to come has the plain key. Alone in the other one's socket, a copy takes the key that belongs to that socket.
- A device that is plugged into another hub before the host has seen it leave the first one counts as a second device, and keeps the key it gets there. So does one whose copy comes while `HOSTCTL eject` still waits for a program. Ejecting a hub forgets the devices behind it, and their keys count for nobody until the hub is started again.
- `PortName` is the value for a change of name: `HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Services\WDMHOST\Devices\<key>\Device Parameters`, in force when the adapter is plugged in again or Windows is started again. Deleting it lets the host choose again then. `HOSTCTL restart` of a port that runs is not enough: the INF's settings are not copied again, and `ftser2k.sys` makes its name only at its first start. The device's key can be deleted while the adapter is away; that frees its name.
- Each adapter without a serial number takes a name in each socket it is used in. A program opens `COM10` and higher as `\\.\COM10`; older ones offer COM1 to COM4 or COM9 only.
- `ConfigData` `0x14` is written again at each start of the adapter, so a user's own change of that value does not last.
- The serial driver of rdc-usb-windows looks at the ports that run, its own table and the links, not at `PortName`. It can take a name kept for an adapter of another driver that is away.
- A name is chosen once. Nothing takes it back when the adapter is away or its driver is removed, so a driver installed again finds the name it had. The key goes with the host's own key.
- If a program or another driver takes the chosen name later, while the adapter is away, the adapter's port does not get it and no other name is chosen. `PortName` in the device's key can then be changed by hand.
- **A serial driver that starts late.** The host is started by the service control manager, after the system-start drivers, of which Windows' `serial.sys` is one; with early start a driver of this kind waits until the session manager has loaded the `SOFTWARE` hive (record 0190), which is later too. So the ports of `serial.sys` are known when a name is chosen. The names of a port driver that starts after the host are not known at the first start of an adapter; from `COM3` up such a driver can find its name taken.
- The driver files are not changed, and an INF converted with 1.8 or changed by hand works as before: a name that is written there is used as it stands.
- An INF of FTDI's that sets `ConfigData` in the bus driver's `.HW` section without bit 2 still gives no port. The package read has none.
- A driver file that the package holds compressed or in a cabinet is not looked into, and gets no W30 line.
- **After an update.** The new files alone repair no recorded setting. `HOSTCTL install NAME FILE /inf INF` has to run again for the driver, from the converted INF, and the device has to start again.
- A value set by hand in the device's key, which only a later `AddReg` line of the INF names, was not touched before; now it is written over at each start unless the line says "do not overwrite".
- The host reads a device's `UpperFilters` and `LowerFilters` up to 252 bytes (`readFilters`); a longer list gives no filter.
- With the 1.8 host an INF converted with this rule leaves the text `COM*` in the key; the new host replaces it at the next start.

## 4. Tests

`src/qa/infconv_test.c`: both lines for each of the four systems and for no other target; the class by name and by GUID; an INF that gives a name of its own; beside other `.HW` settings; not for a driver that never reads `PortName`, another class, a printer port or another file named `ftdibus.sys`. Each result is also given to `HOSTCTL`'s own reader, which must record the value for both devices of the INF, also where the `.HW` section has an `AddReg` line. `src/qa/hostctl_template_test.c`: long data over continued lines, lists, four-byte numbers, several `AddReg` lines, the limits and what is said of them, and each flag above on lines of one list, of two lists of one `AddReg` line and of two `AddReg` lines. `src/qa/hpnp_addreg_test.c`: each kind of taken name, two adapters, a chosen name that stays, a user's name, a value that no buffer holds, none free, a name that cannot be written, a value larger than the first buffer, one without memory, and what an earlier `HOSTCTL` cut beside values that only resemble it; `SymbolicName` for each kind of ID and key, and its longest form. `src/qa/hbus_childkey_test.c` gives FTDI ports their IDs as `ftdibus.sys` does and reads their keys: two adapters with and without serial numbers, in either order and in another socket, five copies of one number at two hubs, children with no place told, and a child whose adapter's number is missing. The `.py` files beside them alter the code in one place at a time, and each altered copy fails its check. The guest readings are in [the makers' serial drivers](../testing/makers-serial-drivers.md).
