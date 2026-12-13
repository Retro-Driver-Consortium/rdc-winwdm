r"""One reading of the KMDF conformance client on a Windows XP or Vista guest (QEMU).

  python kconf_leg.py one --guest xp|vista --kmdf 9|11 --base <image> --pkg <folder>
                          --work <folder> --port N --qemu <qemu-system-x86_64.exe>

Design record 0101, section 12, items 1 and 2. The package folder holds pkg9\,
pkg11\ (the client, Microsoft's coinstaller of that version and the signed
catalog), tools\ (KCONFD.EXE, the test certificate) and SIGNING.REG; the
build is src/qa/kmdfconf/build_kconf.py and pkg_kconf.py. The reading
class is the one of rdc-usb-windows's guest readings (tests/guests/run_e0.py
with qemuguest.py, screens.py and the folders guest/, rig98/ and
screen-templates/ beside them; it follows xHCI98's release-matrix method):
the overlay, the poller set up once from Start, Run, then one start that
runs KCONF.CMD. It is not part of this repository: --rig-dir (or the
environment variable KCONF_RIGDIR; default the folder rig\ next to this
file) names a copy of that folder, and the SHA-256 of its three Python
files goes into result.json. The client's lines go to port 0xE9
(debugcon-<boot>.log); the guest tool's go to COM1. The base image is only
read.

kc.log is every line of the debug console of every boot, in order, nothing
filtered out: a line that is not a well-formed client line, or a sequence
number out of order, is a fault for kconf_cmp.py and fails the judge.

Copyright (c) 2026 Retro Driver Consortium.
Contributors: ages2001 and yeokm1.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import hashlib
import json
import os
import re
import shutil
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))


def _rig_dir(argv):
    for i, x in enumerate(argv):
        if x == '--rig-dir' and i + 1 < len(argv):
            return argv[i + 1]
        if x.startswith('--rig-dir='):
            return x.split('=', 1)[1]
    return os.environ.get('KCONF_RIGDIR') or os.path.join(HERE, 'rig')


RIG = os.path.abspath(_rig_dir(sys.argv))
RIG_FILES = ('run_e0.py', 'qemuguest.py', 'screens.py')
sys.path.insert(0, RIG)
# the comparer's checker: beside this file in a staged leg, one folder up in the tree
sys.path.insert(0, HERE if os.path.exists(os.path.join(HERE, 'kconf_cmp.py')) else os.path.dirname(HERE))
import qemuguest as q      # noqa: E402
import run_e0              # noqa: E402
import kconf_cmp           # noqa: E402

# The bases carry no captured desktop template in the rig: the reading's own checks (the setup's OK on
# COM1, the legs' BOOT, PHASE and END lines) prove that the typed command ran.
SOFT_DESKTOPS = ('desktop-xp', 'desktop-2003', 'desktop-xp64', 'desktop-2003x64', 'desktop-2000', 'desktop-vista')
_orig_match = run_e0.screens.run_desktop_match


def _soft_match(screen, kind, *, console=False):
    if _orig_match(screen, kind, console=console):
        return True
    return screen is not None and kind in SOFT_DESKTOPS


run_e0.screens.run_desktop_match = _soft_match



def sha(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for b in iter(lambda: f.read(1 << 20), b''):
            h.update(b)
    return h.hexdigest()


class KLeg(run_e0.Reading):
    max_boots = 3

    def qemu_args(self, tag):
        a = super().qemu_args(tag)
        # one processor, as the other single-processor readings; no USB controller is wanted
        for i, x in enumerate(a):
            if x == '-smp' and i + 1 < len(a) and not getattr(self.a, 'smp2', False):
                a[i + 1] = '1'
        out, skip = [], False
        for i, x in enumerate(a):
            if skip:
                skip = False
                continue
            if x == '-device' and i + 1 < len(a) and a[i + 1].startswith('qemu-xhci'):
                skip = True
                continue
            out.append(x)
        return out

    def clear_error_box(self, fam):
        super().clear_error_box(fam)
        try:
            if self.a.guest == 'vista':
                self.send_input('ret')
                time.sleep(2)
        except Exception as e:
            self.note('setup: modal clear not sent (%s)' % e)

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
        with open(os.path.join(HERE, 'KCONF.CMD'), 'rb') as f:
            body = f.read().replace(bytes([13, 10]), bytes([10])).replace(bytes([10]), bytes([13, 10]))
        with open(os.path.join(m, 'E0LEG.CMD'), 'wb') as f:
            f.write(body)
        if os.path.exists(os.path.join(m, 'E0LEG.BAT')):
            os.remove(os.path.join(m, 'E0LEG.BAT'))
        pkg = os.path.join(m, 'PKG')
        os.makedirs(pkg)
        for sub in ('pkg%s' % self.a.kmdf, 'pkgb%s' % self.a.kmdf, 'tools'):
            shutil.copytree(os.path.join(self.a.pkg, sub), os.path.join(pkg, sub))
        shutil.copy(os.path.join(self.a.pkg, 'SIGNING.REG'), pkg)
        with open(os.path.join(pkg, 'VER.TXT'), 'w') as f:
            f.write('%s\r\n' % self.a.kmdf)
        self.files = {}
        for d, _, fs in os.walk(pkg):
            for n in fs:
                p = os.path.join(d, n)
                self.files[os.path.relpath(p, pkg).replace('\\', '/')] = sha(p)
        self.note('medium %s; package files %s' % (m, json.dumps(self.files)))
        self.medium = m

    def kc_capture(self):
        """Every line of the debug console of every boot, in order, none left out, split at line feeds only (each
        boot's file is also kept whole beside). Returns (lines, faults): a boot without its capture file, and a
        capture whose last line has no line feed, are faults."""
        out, faults = [], []
        for tag in self.boots:
            path = os.path.join(self.dir, 'debugcon-%s.log' % tag)
            try:
                with open(path, 'rb') as f:
                    lines, tail = kconf_cmp.split_lines(f.read().decode('latin-1'))
            except OSError as e:
                faults.append('boot %s: no debug console capture (%s)' % (tag, e))
                continue
            out += lines
            if tail is not None:
                out.append(tail)
                faults.append('boot %s: last line not ended by a line feed: %r' % (tag, tail[:120]))
        return out, faults

    def serial_bytes(self):
        """Each boot's COM1 capture as it is, bytes; a boot without one gives none."""
        out = []
        for tag in self.boots:
            try:
                with open(os.path.join(self.dir, 'serial-%s.log' % tag), 'rb') as f:
                    out.append(f.read())
            except OSError:
                pass
        return out

    def serial_raw(self):
        """Each boot's COM1 capture as its lines (carriage returns and NULs dropped); a boot without one gives none."""
        out = []
        for tag in self.boots:
            try:
                with open(os.path.join(self.dir, 'serial-%s.log' % tag), 'rb') as f:
                    text = f.read().decode('latin-1')
                out.append([l.rstrip('\r').replace('\x00', '') for l in text.split('\n')])
            except OSError:
                pass
        return out

    # the guest script's steps that must report exit 0, and the guest tool's success line inside each step's block
    # (the svc steps exit 1 when the service manager cannot be opened; each must answer with exactly one whole line:
    # the service's state, or for the loader's service, which neither reference system has, its absence; a failed
    # query is no reading of it)
    STEPS = ('run1', 'disable', 'enable', 'run2', 'remove', 'clsbind-install', 'svc-clsbind', 'clsbind-remove',
             'svc-client', 'svc-library', 'svc-loader')
    TOOL_OK = {'run1': 'KU run1 done', 'run2': 'KU arm done', 'remove': 'KU remove ok'}
    TOOL_LINE = {'svc-clsbind': r'KU svc RdcKClsBind state=\d+ type=[0-9a-f]+',
                 'svc-client': r'KU svc RdcKConf state=\d+ type=[0-9a-f]+',
                 'svc-library': r'KU svc Wdf01000 state=\d+ type=[0-9a-f]+',
                 'svc-loader': r'KU svc WdfLdr (state=\d+ type=[0-9a-f]+|absent error=1060)'}
    # the class bind answer of Microsoft's loader (the reference value), and what the unload after run2 must show
    # in the last client load, in this order: run2's state query and arming, the queued requests and the held one
    # cancelled, the removal, the driver's unload and destroy
    CLASS_BIND = 'FxDriverEntry unregistered-class st=c000009a i=0'
    TEARDOWN = ('State.sequential', 'Arm.WdfDpcEnqueue', 'CB.IoCanceledOnQueue', 'CB.RequestCancel', 'CB.QueryRemove',
                'CB.EvtDriverUnload', 'CB.DriverDestroy')
    # every probe group's own end line with no probe skipped: each client load's DriverEntry and EvtDeviceAdd, run1's
    # groups in the load before the last (the device is disabled and enabled between run1 and run2), run2's in the
    # last; and no "Skip" line anywhere (the client writes one for each probe it could not run). Each client load's
    # registry assignment also succeeded (the client counts its failure as a skip too)
    LOAD_OK = ('DriverEntry returning skips=0', 'EvtDeviceAdd returning skips=0', 'WdfRegistryAssignULong st=00000000')
    RUN1_GROUPS = ('fileobj', 'request', 'timer', 'queue', 'target', 'idle', 'unknown', 'pend', 'take', 'ctlping',
                   'ctlunknown', 'check')
    RUN2_GROUPS = ('pend', 'pend', 'state', 'arm', 'check')
    # run2 parks two IOCTLs in the manual queue: both are cancelled with the callback before the removal
    CANCELED_ON_QUEUE = 2
    # the target group's sends in run1's load: the root bus PDO answers each with STATUS_INVALID_DEVICE_REQUEST; any
    # other status (the framework could not allocate or send the request, a timeout) means the probe did not reach the
    # lower stack (the client also counts it as a skip); the IOCTL and the read return no bytes. The asynchronous
    # request's completion: last formatted as an internal IOCTL (WdfRequestTypeDeviceControlInternal, 15), its
    # callback at PASSIVE_LEVEL, as on both reference systems
    TARGET_SENDS = ('WdfIoTargetSendIoctlSynchronously st=c0000010 out=0 ', 'WdfIoTargetSendReadSynchronously st=c0000010 out=0 ',
                    'WdfIoTargetSendWriteSynchronously st=c0000010 ', 'WdfIoTargetSendInternalIoctlSynchronously st=c0000010 ',
                    'CB.RequestCompletion status=c0000010 type=15 cb-irql=0 ')

    def judge(self):
        """The reading holds only if the install reported exit 0 (or 3 when it asked for a restart) and every other step
        of the guest script reported exit 0 and nothing else, the guest tool
        printed its success line in its step, the client's log has no fault and no skipped probe, every probe group
        logged its end with no skip, the class bind load gave the reference status and the last client load shows run2
        and its teardown in order."""
        seen = [l.strip() for l in self.all_lines()]
        missing = []
        for step in self.STEPS:
            exits = [l for l in seen if l == 'E0 EXIT %s' % step or l.startswith('E0 EXIT %s ' % step)]
            if exits != ['E0 EXIT %s 0' % step]:
                missing.append('step %s exits %s' % (step, exits))
        installs = [l for l in seen if l.startswith('E0 EXIT install ')]
        if len(installs) != 1 or installs[0] not in ('E0 EXIT install 0', 'E0 EXIT install 3'):
            missing.append('step install exits %s' % installs)
        if 'E0 END' not in seen:
            missing.append('E0 END')
        logs = self.logs()
        for step, ok in self.TOOL_OK.items():
            block = [l.strip() for k, v in logs.items() if k.split('#')[0] == step for l in v.splitlines()]
            if block.count(ok) != 1:
                missing.append('%s: %s' % (step, ok))
        for step, want in self.TOOL_LINE.items():
            block = [l.strip() for k, v in logs.items() if k.split('#')[0] == step for l in v.splitlines()]
            hits = [l for l in block if l.startswith('KU ')]
            if len(hits) != 1 or not re.fullmatch(want, hits[0]):
                missing.append('%s: %s, found %s' % (step, want, hits))
        kc, faults = self.kc_capture()
        recs, f2 = kconf_cmp.parse(kc)
        faults = faults + f2
        texts = [t for _, t in recs]
        # the loads: each starts at its DriverEntry (the client) or KcEntry (the class bind client) line
        starts = [i for i, t in enumerate(texts) if kconf_cmp.LOAD.match(t)] + [len(texts)]
        segs = [texts[starts[j]:starts[j + 1]] for j in range(len(starts) - 1)]
        client = [s for s in segs if s[0].startswith('DriverEntry built=')]
        binds = [s for s in segs if s[0].startswith('KcEntry built=')]
        if len(binds) != 1 or self.CLASS_BIND not in binds[0]:
            missing.append('class bind load with %r' % self.CLASS_BIND)
        for t in texts:
            if t.split(' ', 1)[0] == 'Skip':
                missing.append('a probe skipped: %s' % t)

        def bare(seg):
            return [t.rsplit(' i=', 1)[0] for t in seg]

        for n, seg in enumerate(client):
            for want in self.LOAD_OK:
                if bare(seg).count(want) != 1:
                    missing.append('client load %d: %s' % (n + 1, want))
        for seg, groups, what in ((client[-2] if len(client) >= 2 else [], self.RUN1_GROUPS, 'run1'),
                                  (client[-1] if len(client) >= 2 else [], self.RUN2_GROUPS, 'run2')):
            b = bare(seg)
            for g in sorted(set(groups)):
                want, n = 'Group.end name=%s skips=0' % g, groups.count(g)
                if b.count(want) != n:
                    missing.append('%s: %s expected %d times, found %d' % (what, want, n, b.count(want)))
            if 'Check skips=0' not in b:
                missing.append('%s: Check skips=0' % what)
        run1 = bare(client[-2]) if len(client) >= 2 else []
        for want in self.TARGET_SENDS:
            name = want.split(' ', 1)[0]
            hits = [t for t in run1 if t.split(' ', 1)[0] == name]
            # the asynchronous completion's line whole; the sends' lines up to the end of their status
            if len(hits) != 1 or not ((hits[0] + ' ').startswith(want) if name != 'CB.RequestCompletion'
                                      else hits[0] == want.strip()):
                missing.append('run1 target: %s, found %s' % (want.strip(), hits))
        last = client[-1] if len(client) >= 2 else []
        rem = next((i for i, t in enumerate(last) if t.split(' ', 1)[0] == 'CB.QueryRemove'), len(last))
        n = sum(1 for t in last[:rem] if t.split(' ', 1)[0] == 'CB.IoCanceledOnQueue')
        total = sum(1 for t in last if t.split(' ', 1)[0] == 'CB.IoCanceledOnQueue')
        if n != self.CANCELED_ON_QUEUE:
            missing.append('run2: %d CB.IoCanceledOnQueue before the removal, not %d' % (n, self.CANCELED_ON_QUEUE))
        if total != n:
            missing.append('run2: %d CB.IoCanceledOnQueue in the last load, %d of them before the removal' % (total, n))
        # the setup log the guest script sends (XP setupapi.log, Vista setupapi.dev.log), proven whole: in one boot's
        # COM1 capture its size line (the size in bytes taken in the guest) on the line just before its own LOG-BEGIN
        # line, and its own LOG-END line, each exactly once and each line exactly as the guest script writes it, and
        # between the begin line and the end line exactly that many bytes and the guest script's echoed line end; no
        # failure line of the copy, the size or the type anywhere
        whole = 0
        for raw in self.serial_bytes():
            lines = raw.split(b'\n')
            s0 = [m.strip() for m in lines if m.strip().startswith(b'E0 LOG-SIZE setupapi')]
            b0 = [m.strip() for m in lines if m.strip().startswith(b'E0 LOG-BEGIN setupapi')]
            e0 = [m.strip() for m in lines if m.strip().startswith(b'E0 LOG-END setupapi')]
            bm, em = b'\nE0 LOG-BEGIN setupapi\r\n', b'\nE0 LOG-END setupapi\r\n'
            nb, ne = raw.count(bm), raw.count(em)
            if not (s0 or b0 or e0):
                continue
            if (len(s0) != 1 or len(b0) != 1 or len(e0) != 1 or nb != 1 or ne != 1
                    or raw.index(bm) > raw.index(em)):
                missing.append('setupapi: size %s, begin %s, end %s in one boot (exact begin %d, end %d)'
                               % (s0, b0, e0, nb, ne))
                continue
            want = s0[0].split(b' ')[-1]
            body = raw[raw.index(bm) + len(bm):raw.index(em) + 1]
            if not want.isdigit() or want.startswith(b'0'):
                missing.append('setupapi: size %r' % s0[0])
            elif not raw[:raw.index(bm)].endswith(b'\nE0 LOG-SIZE setupapi ' + want + b'\r'):
                missing.append('setupapi: the size line is not the line just before the begin line')
            elif b'\nE0 LOG-' in body:
                missing.append('setupapi: a marker inside the block')
            elif len(body) > 2 and str(len(body) - 2).encode('ascii') == want and body.endswith(b'\r\n'):
                whole += 1
            else:
                missing.append('setupapi: %d bytes sent, the guest gave its size as %s' % (len(body) - 2, want.decode()))
        if whole != 1:
            missing.append('setupapi: the setup log was not sent whole once (%d)' % whole)
        fails = [l.strip() for raw in self.serial_raw() for l in raw if l.strip().startswith('E0 SETUPAPI ')] + [
            l.strip() for l in seen if l.strip().startswith('E0 SETUPAPI ')]
        if fails or any(l.strip().startswith('E0 LOG-MISSING setupapi') for l in seen):
            missing.append('setupapi: the setup log copy failed %s' % fails)
        pos = 0
        for want in self.TEARDOWN:
            hit = next((i for i in range(pos, len(last)) if last[i].split(' ', 1)[0] == want), None)
            if hit is None:
                missing.append('run2 and teardown: %s' % want)
                break
            pos = hit + 1
        return {'missing': missing, 'faults': faults, 'kc_lines': len(kc), 'driver_loads': len(client),
                'ok': not missing and not faults and len(client) >= 2}

    def finish(self):
        logs = self.logs()
        d = os.path.join(self.dir, 'logs')
        os.makedirs(d, exist_ok=True)
        for k, v in logs.items():
            with open(os.path.join(d, k.replace('#', '_') + '.txt'), 'w', encoding='latin-1') as f:
                f.write(v)
        kc, _ = self.kc_capture()
        with open(os.path.join(self.dir, 'kc.log'), 'w', newline='\n') as f:
            f.write('\n'.join(kc) + ('\n' if kc else ''))
        rec = {'guest': self.a.guest, 'system': self.p['name'], 'kmdf': self.a.kmdf, 'base': os.path.basename(self.a.base),
               'base_sha256': getattr(self.a, 'base_sha256', None),
               'rig_files': {n: sha(os.path.join(RIG, n)) for n in RIG_FILES if os.path.exists(os.path.join(RIG, n))},
               'qemu': q.qemu_version(self.qemu), 'package_files': getattr(self, 'files', {}),
               'boots': self.boots, 'seconds': round(time.time() - self.t0),
               'kc_lines': len(kc), 'kc_log_sha256': sha(os.path.join(self.dir, 'kc.log')), 'judge': self.judge(),
               'lines': self.all_lines()}
        with open(os.path.join(self.dir, 'result.json'), 'w') as f:
            json.dump(rec, f, indent=1)
        self.note('record written')


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest='cmd', required=True)
    o = sub.add_parser('one')
    o.add_argument('--guest', required=True, choices=('xp', 'vista'))
    o.add_argument('--kmdf', required=True, choices=('9', '11'))
    for n in ('--base', '--pkg', '--work', '--qemu'):
        o.add_argument(n, required=True)
    o.add_argument('--port', type=int, required=True)
    o.add_argument('--layout', choices=('qwerty', 'dvorak'))
    o.add_argument('--base-sha256')
    o.add_argument('--rig-dir', help='the reading class folder (default KCONF_RIGDIR, else rig next to this file)')
    o.add_argument('--e0cm', default=None)
    o.add_argument('--smp2', action='store_true')
    o.add_argument('--no-setup', action='store_true')
    a = ap.parse_args()
    r = KLeg(a)
    r.setup_watch_class = run_e0.screens.ModalWatcher
    r.prepare()
    ok = False
    try:
        if not a.no_setup:
            r.setup_boot()
        ok = r.leg()
    except Exception as e:
        r.note('stopped: %s' % e)
        import traceback
        traceback.print_exc()
    finally:
        r.finish()
    j = r.judge()
    r.note('reading %s; %d client lines; judge %s' % ('ended (E0 END seen)' if ok else 'did not reach its end', j['kc_lines'], j))
    return 0 if ok and j['ok'] else 1


if __name__ == '__main__':
    sys.exit(main())
