r"""The vendor KMDF AX88179 NDIS driver on Windows 98 SE or Me against the AX88179 emulator (design record 0084).

  python kmdf9x_net_rig.py --guest 98se|me --base IMG --stage DIR --work DIR --port N [--qemu EXE]

Derived from lane ndis98fe's wkn51n_rig.py (the WKN51 native-table reading) and the shared rig bundle's run_e0.Reading: the
same machine (four cold starts, the host answering Add New Hardware, the guest reporting on COM1 and the debug console),
with these differences. The device is usb-wdm-free's AX88179 model (axemu.py, with tcphost.py's simulated host
192.168.77.1) over usb-redir on the PIIX3 UHCI, started by this rig beside QEMU; the driver is the user's own vendor
ax88179_178a.sys under a 9x INF written here (AX179K.INF); phase 1 also stages WKW120.VXD and lets WKWDFX lay the KMDF
files from the user's coinstaller; the judge reads the KMDF lines of WKW120.VXD, the client's start and the traffic.
STAGE holds: pay/ (loose files: the vendor driver, the coinstaller, WKWDFX.EXE), kit/ (the NDIS layer), w120/ (the
supplement), e0cm/E0CM.EXE, emu/ and emurig/ (the emulator), tests/guests (the shared bundle), wkn51n_rig.py.
Exit 0: every check passed, 1: a check failed or the run did not finish.
"""
import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, 'tests', 'guests'))
import wkn51n_rig as W  # noqa: E402

BS = chr(92)
W120_KEY = BS.join(['HKEY_LOCAL_MACHINE', 'System', 'CurrentControlSet', 'Services', 'VxD', 'WKW120'])
KIT_KEY = BS.join(['HKEY_LOCAL_MACHINE', 'Software', 'Microsoft', 'Windows', 'CurrentVersion', 'Uninstall', 'WdmKit'])
W120_REG = (chr(13) + chr(10)).join([
    'REGEDIT4', '', '[' + W120_KEY + ']', '"StaticVxD"="' + (BS * 2).join(['C:', 'WINDOWS', 'SYSTEM', 'WKW120', 'WKW120.VXD']) + '"',
    '', '[' + KIT_KEY + ']', '"InstallLocation"="C:' + BS * 2 + 'WDMKIT"', ''])
INF = (chr(13) + chr(10)).join([
    '; AX179K.INF - the test INF of the KMDF-on-9x reading (design record 0084): binds the user\'s vendor ax88179_178a.sys (as AX88179.SYS) to',
    '; the emulated AX88179 (USB\\VID_0B95&PID_1790) as a Windows 98 SE / ME Net-class miniport (NDIS.VXD loads the NT-form',
    '; image). Written for the reading, never shipped; the vendor INF is NT-only.',
    '[Version]', 'Signature="$Chicago$"', 'Class=Net', 'ClassGUID={4d36e972-e325-11ce-bfc1-08002be10318}', 'Provider=%RDC%', '',
    '[Manufacturer]', '%RDC%=RDC', '', '[RDC]', '%AX179.Desc%=AX179.ndi, USB\\VID_0B95&PID_1790', '',
    '[AX179.ndi]', 'AddReg=AX179.reg9x', 'CopyFiles=AX179.files9x', '',
    '[AX179.reg9x]', 'HKR,,DevLoader,,*ndis', 'HKR,,DeviceVxDs,,AX88179.SYS', 'HKR,,NTMPDriver,,AX88179.SYS',
    'HKR,,EnumPropPages,,"netdi.dll,EnumPropPages"', 'HKR,NDIS,LogDriverName,,AX88179',
    'HKR,NDIS,MajorNdisVersion,1,03', 'HKR,NDIS,MinorNdisVersion,1,0A', 'HKR,Ndi\\Install,ndis3,,AX179.install9x',
    'HKR,Ndi,DeviceID,,"USB\\VID_0B95&PID_1790"', 'HKR,Ndi\\Interfaces,DefUpper,,"ndis3"', 'HKR,Ndi\\Interfaces,DefLower,,"ethernet"',
    'HKR,Ndi\\Interfaces,UpperRange,,"ndis3"', 'HKR,Ndi\\Interfaces,LowerRange,,"ethernet"', '',
    '[AX179.install9x]', 'CopyFiles=AX179.files9x', '', '[AX179.files9x]', 'AX88179.SYS', '',
    '[DestinationDirs]', 'DefaultDestDir=11', 'AX179.files9x=11', '',
    '[SourceDisksNames]', '1=%DISK%,,0', '', '[SourceDisksFiles]', 'AX88179.SYS=1', '',
    '[Strings]', 'RDC="Retro Driver Consortium QA"', 'AX179.Desc="ASIX AX88179 USB 3.0 Gigabit Ethernet (KMDF reading)"',
    'DISK="Vendor driver"', ''])
LIBRARY = W.LIBRARY


def judge(guest, debug, serial_logs):
    """Checks as (name, ok, text); ok None is informational. debug: start tag -> debug console text."""
    allt = '\n'.join(debug[t] for t in sorted(debug))
    lines = allt.splitlines()
    out = []

    def has(s):
        return any(s in l for l in lines)

    out.append(('layer_registered', has('WKN51: registered ndis.sys'), 'the NDIS layer registered its table'))
    lay = serial_logs.get('lay', '')
    out.append(('files_laid', 'Verified KMDF 1.9.7600.16385' in lay and 'wdf01000.sys' in lay.lower() and 'wdfldr.sys' in lay.lower(),
                'WKWDFX laid the 1.9 pair and verified it'))
    out.append(('extractor_exit_0', 'errorlevel-after-install-9' in lay and 'nonzero' not in lay.split(), 'WKWDFX install exited 0'))
    out.append(('kmdf_option_on', has('WKW120: KMDF files and kit registered'), 'WKW120.VXD took the KMDF option from the registry'))
    images = [match.group(1).lower() for line in lines
              for match in [re.fullmatch(r'WKW120: KMDF image (.+) base 0x[0-9A-F]{8} size 0x[0-9A-F]{8}', line)]
              if match]
    out.append(('mapped_images', all(any(path.endswith(name) for path in images)
                                     for name in ('\\wdfldr.sys', '\\wdf01000.sys')),
                'the mapped loader and framework ranges were validated'))
    out.append(('loader_driverentry', has('WKW120: KMDF wdfldr.sys DriverEntry returned 0'), 'wdfldr.sys DriverEntry under the VxD driver object returned 0 (step-0 fact 2)'))
    fail = [l for l in lines if 'WKW120: KMDF' in l and re.search(r'fail|refus|not found|cannot|unresolved|bad|unsupported|unavailable|\s-?[1-9]\d*\s*$', l, re.I)]
    out.append(('no_kmdf_failure_line', not fail, 'no WKW120 KMDF failure line' + ('' if not fail else ': ' + '; '.join(fail[:4]))))
    out.append(('library_started', has('WKW120: KMDF wdf01000 service start returned 0'), 'ZwLoadDriver started wdf01000.sys for the client bind'))
    ip = serial_logs.get('ip', '')
    out.append(('dhcp', '192.168.77.' in ip, 'the guest holds a 192.168.77.x lease from the emulator host'))
    replies = max([sum(1 for l in serial_logs.get(n, '').splitlines() if 'Reply from 192.168.77.1' in l) for n in ('ping', 'ping2')] or [0])
    out.append(('ping', replies >= 4, '%d replies from 192.168.77.1 in the better of two 4-ping runs' % replies))
    cold = serial_logs.get('cold-ip', '')
    out.append(('cold_dhcp', '192.168.77.' in cold, 'cold start: the guest holds a 192.168.77.x lease'))
    cr = sum(1 for l in serial_logs.get('cold-ping', '').splitlines() if 'Reply from 192.168.77.1' in l)
    out.append(('cold_ping', cr >= 4, 'cold start: %d replies' % cr))
    return out


def selftest():
    good = {'b2': 'WKN51: registered ndis.sys\nWKW120: KMDF files and kit registered\n'
                  'WKW120: KMDF image C:\\WDMKIT\\WKWDF\\wdfldr.sys base 0xC29C7AC0 size 0x00012000\n'
                  'WKW120: KMDF image C:\\WDMKIT\\WKWDF\\wdf01000.sys base 0xC2A00030 size 0x00040000\n'
                  'WKW120: KMDF wdfldr.sys DriverEntry returned 0\nWKW120: KMDF wdf01000 service start returned 0\n'}
    ser = {'lay': 'Verified KMDF 1.9.7600.16385\nwdfldr.sys\nwdf01000.sys\nerrorlevel-after-install-9\n',
           'ip': 'IP Address. . . : 192.168.77.20',
           'ping': 'Reply from 192.168.77.1\n' * 4, 'ping2': '', 'cold-ip': 'IP Address 192.168.77.20', 'cold-ping': 'Reply from 192.168.77.1\n' * 4}
    assert all(ok for _, ok, _ in judge('98se', good, ser) if ok is not None)

    def bad(name, debug=None, serial=None):
        res = judge('98se', debug or good, serial or ser)
        assert name in [n for n, ok, _ in res if ok is False], (name, res)
    bad('layer_registered', {'b2': good['b2'].replace('WKN51: registered ndis.sys', 'x')})
    bad('kmdf_option_on', {'b2': good['b2'].replace('files and kit registered', 'x')})
    bad('mapped_images', {'b2': good['b2'].replace('0x00040000', 'invalid')})
    bad('loader_driverentry', {'b2': good['b2'].replace('DriverEntry returned 0', 'DriverEntry returned 5')})
    bad('library_started', {'b2': good['b2'].replace('service start returned 0', 'service start returned 5')})
    bad('no_kmdf_failure_line', {'b2': good['b2'] + 'WKW120: KMDF PELDR load returned C:\\x\\wdfldr.sys -3\n'})
    bad('extractor_exit_0', serial=dict(ser, lay=ser['lay'] + 'nonzero\n'))
    bad('files_laid', serial=dict(ser, lay='x'))
    bad('dhcp', serial=dict(ser, ip='0.0.0.0'))
    bad('ping', serial=dict(ser, ping='Reply from 192.168.77.1\n' * 3))
    bad('cold_ping', serial=dict(ser, **{'cold-ping': 'timeout'}))
    leg = open(os.path.join(HERE, 'guest', 'KM9LEG.BAT'), 'rb').read().decode('ascii')
    assert 'E0 POWEROFF' in leg and 'WANT plug usbnet' in leg and 'E0 END>COM1' in leg and 'WKWDFX.EXE install' in leg
    print('selftest ok')
    return 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--guest', required=True, choices=('98se', 'me'))
    ap.add_argument('--base', required=True)
    ap.add_argument('--stage', required=True)
    ap.add_argument('--work', required=True)
    ap.add_argument('--port', type=int, required=True)
    ap.add_argument('--qemu', default=shutil.which('qemu-system-i386') or 'qemu-system-i386')
    ap.add_argument('--python', default=sys.executable)
    ap.add_argument('--prepare-only', action='store_true')
    a = ap.parse_args()
    st = a.stage
    kit, w120 = os.path.join(st, 'kit'), os.path.join(st, 'w120')
    pay = os.path.join(st, 'pay')
    e0cm = os.path.join(st, 'e0cm', 'E0CM.EXE')
    import run_e0
    import qemuguest as q
    tcp = a.port + 30

    class Reading(run_e0.Reading):
        def __init__(self, args):
            args.package = args.kit
            args.e0help = None
            args.uac1 = None
            super().__init__(args)
            self.max_boots = 6
            self.off_results = []
            self.emu = None

        def wait_off(self, proc, seconds=420):
            ok = super().wait_off(proc, seconds)
            self.off_results.append(bool(ok))
            return ok

        def prepare(self):
            super().prepare()
            m = self.medium
            with open(os.path.join(HERE, 'guest', 'KM9LEG.BAT'), 'rb') as f:
                text = f.read().decode('ascii')
            with open(os.path.join(m, 'E0LEG.BAT'), 'wb') as f:
                f.write(W.crlf(text).encode('ascii'))
            with open(os.path.join(m, 'N51.REG'), 'wb') as f:
                f.write(W.registry().encode('ascii'))
            with open(os.path.join(m, 'W120.REG'), 'wb') as f:
                f.write(W120_REG.encode('ascii'))
            shutil.copytree(w120, os.path.join(m, 'W120'))
            os.makedirs(os.path.join(m, 'WDF'))
            for n in ('WKWDFX.EXE', 'WdfCoInstaller01009.dll'):
                shutil.copy(os.path.join(pay, n), os.path.join(m, 'WDF', n))
            os.makedirs(os.path.join(m, 'FIX'))
            # the 16-bit copy engine of the 9x device installer takes 8.3 names only: the long vendor name was never
            # found (reading kmdf-9x-net-98se-3, copy-files prompts until skipped)
            shutil.copy(os.path.join(pay, 'ax88179_178a.sys'), os.path.join(m, 'FIX', 'AX88179.SYS'))
            with open(os.path.join(m, 'FIX', 'AX179K.INF'), 'wb') as f:
                f.write(INF.encode('ascii'))
            hashes = {}
            for top, _, files in os.walk(m):
                for n in files:
                    p = os.path.join(top, n)
                    hashes[os.path.relpath(p, m).replace(os.sep, '/')] = q.sha256_file(p)
            with open(os.path.join(self.dir, 'hashes.txt'), 'w') as f:
                for k in sorted(hashes):
                    f.write('%s  %s\n' % (hashes[k], k))
            self.note('medium files hashed in hashes.txt (%d)' % len(hashes))

        def start(self, tag):
            if self.emu is None or self.emu.poll() is not None:
                od = os.path.join(self.dir, 'emu-' + tag)
                os.makedirs(od)
                cmd = [a.python, '-u', '-B', os.path.join(st, 'emurig', 'emuwrap.py'), os.path.join(st, 'emurig', 'k2kemu.py'),
                       od, '--port', str(tcp), '--speed', 'full']
                self.emu = subprocess.Popen(cmd, stdout=open(os.path.join(self.dir, 'emu-%s.out' % tag), 'ab'),
                                            stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL)
                time.sleep(3)
            return super().start(tag)

        def qemu_args(self, tag):
            x = super().qemu_args(tag)
            i = x.index('qemu-xhci,id=xh,p2=4,p3=0')
            del x[i - 1:i + 1]
            x += ['-device', 'piix3-usb-uhci,id=uhci,addr=0x5',
                  '-chardev', 'socket,id=ur,host=127.0.0.1,port=%d' % tcp]
            if any(l.startswith('E0 CHECK fixture-install PASS') for l in self.all_lines()):
                x += ['-device', 'usb-redir,id=e0net,chardev=ur,bus=uhci.0,port=1']
            return x

        def plug(self, what):
            if what != 'usbnet':
                return super().plug(what)
            if what in self.plugged:
                return
            q.qmp(self.qmp, 'device_add', {'driver': 'usb-redir', 'id': 'e0net', 'chardev': 'ur', 'bus': 'uhci.0', 'port': '1'})
            self.plugged.add(what)
            time.sleep(2)
            self.note('plugged emulated AX88179: %s' % q.hmp(self.qmp, 'info usb').strip().replace('\r\n', ' / '))
            for k in range(36):
                try:
                    self.watcher.look()
                    if k % 6 == 0:
                        self.shot('plug-%02d' % k)
                except Exception as e:
                    self.note('plug watch: %s' % e)
                time.sleep(10)

        def install_seen(self):
            return True

        def unplug(self, what):
            if what != 'usbnet':
                return super().unplug(what)
            q.qmp(self.qmp, 'device_del', {'id': 'e0net'}, allow_error=True)
            self.plugged.discard(what)

        def copy_dirs_9x(self):
            return [r'C:\WINDOWS\INF', r'C:\AX179', r'C:\WINDOWS\OPTIONS\CABS', self.source_path(), r'C:\WINDOWS\SYSTEM']

        def debug_texts(self):
            out = {}
            for t in self.boots:
                p = os.path.join(self.dir, 'debugcon-%s.log' % t)
                if os.path.exists(p):
                    with open(p, 'rb') as f:
                        out[t] = f.read().decode('latin-1')
            return out

        def finish(self):
            super().finish()
            if self.emu and self.emu.poll() is None:
                self.emu.terminate()
                try:
                    self.emu.wait(10)
                except subprocess.TimeoutExpired:
                    self.emu.kill()
            res = judge(self.a.guest, self.debug_texts(), self.logs())
            lines = ['%s %s %s' % ('PASS' if ok else ('INFO' if ok is None else 'FAIL'), n, t) for n, ok, t in res]
            kept = []
            for t, text in self.debug_texts().items():
                for l in text.splitlines():
                    if 'WKW120: KMDF' in l or 'WKN51:' in l or 'AX88179' in l or 'ax88179' in l:
                        kept.append('%s: %s' % (t, l))
            with open(os.path.join(self.dir, 'kmdf-evidence.txt'), 'w') as f:
                f.write('\n'.join(kept) + '\n')
            clean = bool(self.off_results) and self.off_results[-1]
            lines.append('%s clean_power_off the final start powered off by itself (%s)' % ('PASS' if clean else 'FAIL', self.off_results))
            ok = clean and all(r[1] for r in res if r[1] is not None)
            lines.append('PASS overall' if ok else 'FAIL overall')
            with open(os.path.join(self.dir, 'checks.txt'), 'w') as f:
                f.write('\n'.join(lines) + '\n')
            for l in lines:
                self.note(l)
            self.verdict = 'PASS' if ok else 'FAIL'

    a.kit = kit
    a.layout = None
    a.package = kit
    a.e0cm = e0cm
    a.fixture = None
    r = Reading(a)
    r.prepare()
    if a.prepare_only:
        for tag in ('setup', 'b2', 'b3'):
            print(tag, ' '.join(r.qemu_args(tag)))
        return 0
    ok = False
    try:
        r.setup_boot()
        ok = r.leg()
    except Exception as e:
        r.note('stopped: %s' % e)
    finally:
        r.finish()
    return 0 if ok and getattr(r, 'verdict', '') == 'PASS' else 1


if __name__ == '__main__':
    if len(sys.argv) > 1 and sys.argv[1] == 'selftest':
        sys.exit(selftest())
    sys.exit(main())
