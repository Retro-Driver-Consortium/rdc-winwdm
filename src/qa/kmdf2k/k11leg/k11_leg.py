# Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
# SPDX-License-Identifier: GPL-2.0-or-later
r"""kmdf11-2k: one KMDF 1.11 framework reading on a Windows 2000 to Vista guest (QEMU), x86 or x64 (record 0099).

  python k11_leg.py one --guest 2000|xp|xp64|2003|2003x64|vista|vista64 --base <image> --pkg <folder>
                        --work <folder> --port N --qemu <qemu-system-x86_64.exe>

Built on lane wdm6-xp2's w6_leg.py (the E0 rig: overlay, poller, one start per phase of K11LEG.CMD, the guest
reporting on COM1). The package folder holds x86\ and x64\ (the stub copies WKS600L.SYS and WKS600F.SYS, WDFLDR.SYS,
WDF01000.SYS, the plain copy WDF01000N.SYS), 2K\ (WKW120L.SYS, WKW120F.SYS, WKW120.SYS) and the test certificate.
The base is only read."""
import argparse
import json
import os
import re
import shutil
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, 'rig'))
import qemuguest as q      # noqa: E402
import run_e0              # noqa: E402
sys.path.insert(0, HERE)
import w6_leg              # noqa: E402

BS = chr(92)


def svc_block(name, image, adopted=None):
    drv = BS + 'SystemRoot' + BS + 'System32' + BS + 'drivers' + BS
    out = [r'[HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Services' + BS + name + ']',
           '"Type"=dword:00000001', '"Start"=dword:00000003', '"ErrorControl"=dword:00000001',
           '"ImagePath"="' + (drv + image).replace(BS, BS + BS) + '"', '']
    if adopted:
        out += [r'[HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Services' + BS + name + BS + 'Parameters]',
                '"WkW120Image"="' + adopted + '"', '']
    return out


def reg_text(ldr, lib, native_only=False):
    r = ['Windows Registry Editor Version 5.00', '',
         r'[HKEY_LOCAL_MACHINE\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit]',
         '"WdmApproximate"=dword:00000002', '',
         r'[HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Control\WdmKit]', '"WdmApproximate"=dword:00000002', '']
    r += svc_block('K11NAT', 'WDF01000N.SYS')
    if ldr.startswith('WKW120'):
        # Windows 2000: a stop writes a small memory dump and starts again; the next start of phase 2 sends the
        # dump's first bytes (stop code and parameters, through DEBUG.EXE) before it starts anything (guest
        # readings kmdf11-2k-w2ksp4-r5, -r6: the stop screen is not readable in the screen shots).
        r += [r'[HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Control\CrashControl]', '"AutoReboot"=dword:00000001',
              '"CrashDumpEnabled"=dword:00000003', r'"MinidumpDir"="C:\\E0\\MD"', '']
    if native_only:
        return (chr(13) + chr(10)).join(r).encode('ascii') + bytes([13, 10])
    r += svc_block('WdfLdr', ldr, 'WDFLDR.SYS')
    r += svc_block('Wdf01000', lib, 'WDF01000.SYS')
    ver = r'[HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Control\Wdf\Kmdf\KmdfLibrary\Versions\1]'
    r += [ver, '"Service"="Wdf01000"', '']
    return (chr(13) + chr(10)).join(r).encode('ascii') + bytes([13, 10])


class K11Leg(w6_leg.W6Leg):
    def prepare(self):
        if os.path.exists(self.dir):
            raise SystemExit('%s exists already' % self.dir)
        os.makedirs(self.shots)
        fmt = q.image_format(self.qimg, self.a.base)
        self.disk = os.path.join(self.dir, 'disk.qcow2')
        q.new_overlay(self.qimg, self.a.base, fmt, self.disk)
        self.note('overlay %s over %s (%s)' % (self.disk, os.path.basename(self.a.base), fmt))
        m = os.path.join(self.dir, 'medium')
        os.makedirs(m)
        self.stage_guest(m, None)
        with open(os.path.join(HERE, 'K11LEG.CMD'), 'rb') as f:
            body = f.read().replace(bytes([13, 10]), bytes([10])).replace(bytes([10]), bytes([13, 10]))
        with open(os.path.join(m, 'E0LEG.CMD'), 'wb') as f:
            f.write(body)
        if os.path.exists(os.path.join(m, 'E0LEG.BAT')):
            os.remove(os.path.join(m, 'E0LEG.BAT'))
        pkg = os.path.join(m, 'PKG')
        shutil.copytree(self.a.pkg, pkg)
        with open(os.path.join(pkg, 'K11.REG'), 'wb') as f:
            f.write(reg_text('WKS600L.SYS', 'WKS600F.SYS'))
        with open(os.path.join(pkg, 'K11V.REG'), 'wb') as f:
            f.write(reg_text('WKS600L.SYS', 'WKS600F.SYS', native_only=True))
        with open(os.path.join(pkg, 'K11-2K.REG'), 'wb') as f:
            f.write(reg_text('WKW120L.SYS', 'WKW120F.SYS'))
        self.files = {}
        for d, _, fs in os.walk(pkg):
            for n in fs:
                p = os.path.join(d, n)
                self.files[os.path.relpath(p, pkg).replace(BS, '/')] = w6_leg.sha(p)
        self.note('medium %s; package files %s' % (m, json.dumps(self.files)))
        self.medium = m

    def judge(self):
        L = self.logs()
        t = {k: v for k, v in L.items()}
        res = {'ok': False, 'checks': {}}
        c = res['checks']
        lines = self.all_lines()
        c['ldr_started'] = any(re.search(r'E0 EXIT start-ldr 0\b', l) for l in lines)
        c['lib_started'] = any(re.search(r'E0 EXIT start-lib 0\b', l) for l in lines)
        c['ldr_success_text'] = 'started successfully' in t.get('start-ldr', '')
        c['lib_success_text'] = 'started successfully' in t.get('start-lib', '')
        # The negative control: the system's own loader refuses the plain 1.11 library.
        c['native_refused'] = (any(re.search(r'E0 EXIT start-native 2\b', l) for l in lines) and
                               'error 127' in t.get('start-native', ''))
        res['native'] = {'start_exit': [l for l in lines if l.startswith('E0 EXIT start-native')],
                         'text': t.get('start-native', '').strip()[:300]}
        res['start_ldr'] = t.get('start-ldr', '').strip()[:300]
        res['start_lib'] = t.get('start-lib', '').strip()[:300]
        if self.a.guest in ('vista', 'vista64'):
            c.clear()
            c['ended'] = any(l.startswith('E0 END') for l in lines)
            # Vista loads the plain 1.11 library itself: its start must succeed.
            c['native_started'] = any(re.search(r'E0 EXIT start-native 0\b', l) for l in lines)
        res['ok'] = all(c.values())
        return res

    def finish(self):
        logs = self.logs()
        d = os.path.join(self.dir, 'logs')
        os.makedirs(d, exist_ok=True)
        for k, v in logs.items():
            with open(os.path.join(d, k.replace('#', '_') + '.txt'), 'w', encoding='latin-1') as f:
                f.write(v)
        rec = {'guest': self.a.guest, 'system': self.p['name'], 'base': os.path.basename(self.a.base),
               'base_sha256': getattr(self.a, 'base_sha256', None),
               'qemu': q.qemu_version(self.qemu), 'package_files': getattr(self, 'files', {}),
               'boots': self.boots, 'seconds': round(time.time() - self.t0),
               'lines': self.all_lines(), 'judge': self.judge()}
        with open(os.path.join(self.dir, 'result.json'), 'w') as f:
            json.dump(rec, f, indent=1)
        self.note('record written')


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest='cmd', required=True)
    o = sub.add_parser('one')
    o.add_argument('--guest', required=True, choices=sorted(run_e0.PROFILES))
    for n in ('--base', '--pkg', '--work', '--qemu'):
        o.add_argument(n, required=True)
    o.add_argument('--port', type=int, required=True)
    o.add_argument('--layout', choices=('qwerty', 'dvorak'))
    o.add_argument('--base-sha256')
    o.add_argument('--e0cm', default=None)
    o.add_argument('--smp2', action='store_true')
    o.add_argument('--no-setup', action='store_true')
    a = ap.parse_args()
    r = K11Leg(a)
    r.setup_watch_class = run_e0.screens.ModalWatcher
    r.prepare()
    ok = False
    try:
        if not a.no_setup:
            r.setup_boot()
        make = None
        if a.guest == '2000':
            def make(mode):
                # As w6_leg.py: 2000's msgina failure box (Restart) and its Log On box are answered by the early
                # look of each start (guest readings wdm6-xp2-w2k-r11, kmdf11-2k-w2k-r2).
                class W2kWatcher(run_e0.screens.Watcher):
                    def cancel_fnh(self, tries=8):
                        try:
                            s = self.capture()
                            if s is not None and (self.w2k_msgina(s) or self.w2k_logon(s)):
                                self.lookxp(s)
                                return 'start-up box answered'
                        except Exception:
                            pass
                        return super().cancel_fnh(tries)
                return W2kWatcher(r.qmp, r.layout, mode, r.shots, r.note)
        ok = r.leg(make)
    except Exception as e:
        r.note('stopped: %s' % e)
        import traceback
        traceback.print_exc()
    finally:
        r.finish()
    j = r.judge()
    r.note('reading %s; framework ok=%s checks=%s' % ('ended' if ok else 'did not reach its end', j['ok'], j['checks']))
    return 0 if ok and j['ok'] else 1


if __name__ == '__main__':
    sys.exit(main())
