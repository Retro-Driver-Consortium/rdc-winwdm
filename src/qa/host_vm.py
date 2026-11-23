#!/usr/bin/env python3
"""QEMU harness for the WINWDM driver host on native NT 3.1 - 4.0 guests.

  host_vm.py prep BASE.raw WORK.raw WINDIR
        sparse copy of a raw NT disk (one FAT partition at sector 63) with
        automatic logon and QAAGENT.EXE in C:\\WDMQA started by Winlogon.
  host_vm.py logon WORK.raw WINDIR
        enables the automatic logon again on a used copy (NT 4.0 clears it).
  host_vm.py run WORK.raw OUTDIR --bat AUTORUN.BAT [--files SRC=DST ...]
        [--audio ac97|hda|none] [--usb DEVICE ...] [--timeout S]
        copies the files, boots QEMU, waits for the agent and collects
        debugcon.log (port 0xE9), serial.log (agent output), out.wav and
        the files named with --get.

The base image is never modified. QEMU defaults to qemu-system-i386 on PATH
(set QEMU to override)."""
import argparse
import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import time

OFF = '@@32256'


def mtools(*args, check=True):
    env = dict(os.environ, MTOOLS_SKIP_CHECK='1')
    return subprocess.run(args, check=check, env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE)


def mcopy(img, src, dst):
    parts = [p for p in dst.split('/')[:-1] if p]
    for i in range(1, len(parts) + 1):
        mtools('mmd', '-i', img + OFF, '::/' + '/'.join(parts[:i]), check=False)
    mtools('mcopy', '-o', '-i', img + OFF, src, '::' + dst)


def hivexsh(hive, script):
    with tempfile.NamedTemporaryFile('w', suffix='.hsh', delete=False) as f:
        f.write(script)
    try:
        r = subprocess.run(['hivexsh', '-w', '-f', f.name, hive], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    finally:
        os.unlink(f.name)
    if r.returncode:
        raise RuntimeError(r.stderr.decode())
    return r.stdout.decode()


def values(hive, key):
    with tempfile.NamedTemporaryFile('w', suffix='.hsh', delete=False) as f:
        f.write('cd %s\nlsval\n' % key)
    try:
        r = subprocess.run(['hivexsh', '-f', f.name, hive], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    finally:
        os.unlink(f.name)
    if r.returncode:
        raise RuntimeError(r.stderr.decode())
    out = r.stdout.decode()
    result = []
    for line in out.splitlines():
        m = re.match(r'"([^"]*)"=(.*)$', line)
        if not m:
            continue
        name, v = m.groups()
        if v.startswith('dword:'):
            v = 'dword:0x' + v[6:]
        elif v.startswith('"'):
            v = 'string:' + re.sub(r'\\(.)', r'\1', v[1:-1])
        elif v.startswith('hex(') or v.startswith('hex:'):
            kind = int(v[4:v.index(')')], 16) if v.startswith('hex(') else 3
            data = v[v.index(':') + 1:]
            v = 'hex:%d:%s' % (kind, data)
        result.append((name, v))
    return result


def set_values(hive, key, changes):
    current = values(hive, key)
    if not current:
        raise RuntimeError('no values read from %s' % key)
    old = [(n, v) for n, v in current if n not in changes]
    items = old + list(changes.items())
    script = 'cd %s\nsetval %d\n' % (key, len(items)) + ''.join('%s\n%s\n' % kv for kv in items) + 'commit\n'
    hivexsh(hive, script)


def prep(a):
    subprocess.check_call(['cp', '--sparse=always', a.base, a.work])
    here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    mcopy(a.work, os.path.join(here, 'build', 'QAAGENT.EXE'), '/WDMQA/QAAGENT.EXE')
    logon(a)


def logon(a):
    """(Re)enables the automatic logon; NT 4.0 clears it after a logon."""
    with tempfile.TemporaryDirectory() as tmp:
        hive = os.path.join(tmp, 'software')
        mtools('mcopy', '-o', '-i', a.work + OFF, '::/%s/SYSTEM32/CONFIG/SOFTWARE' % a.windir, hive)
        set_values(hive, '\\Microsoft\\Windows NT\\CurrentVersion\\Winlogon', {
            'AutoAdminLogon': 'string:1', 'DefaultUserName': 'string:Administrator', 'DefaultPassword': 'string:',
            'Userinit': 'string:userinit,C:\\WDMQA\\QAAGENT.EXE', 'DontDisplayLastUserName': 'string:0'})
        mtools('mcopy', '-o', '-i', a.work + OFF, hive, '::/%s/SYSTEM32/CONFIG/SOFTWARE' % a.windir)
        if a.disable:
            hive = os.path.join(tmp, 'system')
            mtools('mcopy', '-o', '-i', a.work + OFF, '::/%s/SYSTEM32/CONFIG/SYSTEM' % a.windir, hive)
            for service in a.disable:
                set_values(hive, '\\ControlSet001\\Services\\' + service, {'Start': 'dword:0x00000004'})
            mtools('mcopy', '-o', '-i', a.work + OFF, hive, '::/%s/SYSTEM32/CONFIG/SYSTEM' % a.windir)
    print('logon prepared', a.work)


AUDIO = {
    'ac97': ['-device', 'AC97,audiodev=snd0'],
    'hda': ['-device', 'intel-hda', '-device', 'hda-output,audiodev=snd0'],
    'es1370': ['-device', 'ES1370,audiodev=snd0'],
    'none': [],
}


def fix_wav(path):
    """Completes the RIFF sizes when QEMU stopped before closing the file."""
    import struct
    if not os.path.exists(path) or os.path.getsize(path) < 44:
        return
    with open(path, 'r+b') as f:
        head = f.read(44)
        size = os.path.getsize(path)
        if head[:4] == b'RIFF' and head[36:40] == b'data' and struct.unpack('<I', head[40:44])[0] == 0:
            f.seek(4); f.write(struct.pack('<I', size - 8))
            f.seek(40); f.write(struct.pack('<I', size - 44))


def run(a):
    os.makedirs(a.out, exist_ok=True)
    for name in ('debugcon.log', 'serial.log', 'out.wav', 'OUT.TXT'):
        p = os.path.join(a.out, name)
        if os.path.exists(p):
            os.remove(p)
    if a.bat:
        mcopy(a.work, a.bat, a.qadir + '/AUTORUN.BAT')
    for spec in a.files or []:
        src, dst = spec.split('=', 1)
        mcopy(a.work, src, dst)
    mon = os.path.join(a.out, 'mon.sock')
    if os.path.exists(mon):
        os.remove(mon)
    qemu = os.environ.get('QEMU', 'qemu-system-i386')
    args = [qemu, '-M', 'pc', '-cpu', a.cpu, '-m', str(a.memory), '-drive', 'file=%s,format=raw,if=ide' % a.work,
            '-audiodev', ('wav,id=snd0,path=%s,out.frequency=48000' % os.path.join(a.out, 'out.wav'))
            if a.audiodev == 'wav' else 'none,id=snd0',
            '-display', 'none', '-vga', 'std', '-no-reboot', '-rtc', 'base=localtime',
            '-monitor', 'unix:%s,server,nowait' % mon,
            '-debugcon', 'file:%s' % os.path.join(a.out, 'debugcon.log'),
            '-serial', 'file:%s' % os.path.join(a.out, 'serial.log')] + AUDIO[a.audio]
    if a.usb:
        args += ['-device', 'piix3-usb-uhci,id=uhci'] + sum((['-device', d] for d in a.usb), [])
    args += a.qemu.split() if a.qemu else []
    log = open(os.path.join(a.out, 'qemu.log'), 'w')
    p = subprocess.Popen(args, stdout=log, stderr=subprocess.STDOUT)
    t0 = time.time()
    serial = os.path.join(a.out, 'serial.log')
    done = False
    while time.time() - t0 < a.timeout and p.poll() is None:
        try:
            text = open(serial, 'rb').read().decode('latin1')
        except OSError:
            text = ''
        if '##AGENT-SHUTDOWN##' in text or '##AGENT-NOSHUT##' in text:
            done = True
            break
        time.sleep(2)
    if done:
        time.sleep(a.settle)
    try:
        s = socket.socket(socket.AF_UNIX)
        s.connect(mon)
        s.sendall(b'screendump %s\n' % os.path.join(a.out, 'final.ppm').encode())
        time.sleep(1)
        s.sendall(b'quit\n')
        s.close()
    except OSError:
        pass
    try:
        p.wait(20)
    except subprocess.TimeoutExpired:
        p.kill()
    ppm = os.path.join(a.out, 'final.ppm')
    if os.path.exists(ppm):
        try:
            from PIL import Image
            Image.open(ppm).save(os.path.join(a.out, 'final.png'))
            os.remove(ppm)
        except Exception:
            pass
    fix_wav(os.path.join(a.out, 'out.wav'))
    mtools('mcopy', '-o', '-i', a.work + OFF, '::' + a.qadir + '/OUT.TXT', os.path.join(a.out, 'OUT.TXT'), check=False)
    for spec in a.get or []:
        src, dst = spec.split('=', 1)
        mtools('mcopy', '-o', '-i', a.work + OFF, '::' + src, os.path.join(a.out, dst), check=False)
    print('elapsed %.0fs %s' % (time.time() - t0, 'DONE' if done else 'TIMEOUT'))
    for name in ('debugcon.log', 'serial.log'):
        try:
            data = open(os.path.join(a.out, name), 'rb').read().decode('latin1')
        except OSError:
            data = ''
        print('--- %s ---' % name)
        sys.stdout.write(data[-a.tail:])
    return 0 if done else 1


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest='mode', required=True)
    p = sub.add_parser('prep')
    p.add_argument('base'); p.add_argument('work'); p.add_argument('windir')
    p.add_argument('--disable', nargs='*', help='services to disable (Start=4)')
    p = sub.add_parser('logon')
    p.add_argument('work'); p.add_argument('windir')
    p.add_argument('--disable', nargs='*', help='services to disable (Start=4)')
    r = sub.add_parser('run')
    r.add_argument('work'); r.add_argument('out')
    r.add_argument('--bat'); r.add_argument('--files', nargs='*'); r.add_argument('--get', nargs='*')
    r.add_argument('--audio', default='ac97', choices=sorted(AUDIO))
    r.add_argument('--audiodev', default='wav', choices=['wav', 'none'],
                   help='wav records the output; none also provides silent capture input')
    r.add_argument('--usb', nargs='*'); r.add_argument('--qemu')
    r.add_argument('--cpu', default='pentium'); r.add_argument('--memory', type=int, default=64)
    r.add_argument('--timeout', type=int, default=420); r.add_argument('--settle', type=int, default=6)
    r.add_argument('--tail', type=int, default=8000)
    r.add_argument('--qadir', default='/WDMQA', help='agent directory on the guest disk')
    a = ap.parse_args()
    sys.exit(prep(a) if a.mode == 'prep' else logon(a) if a.mode == 'logon' else run(a))


if __name__ == '__main__':
    main()
