#!/usr/bin/env python3
"""w9x1.py BASE OUTDIR TEST.BAT [--vxd FILE] [--files SRC=DST ...] [--qemu ARGS]
One boot of a Windows 9x copy (qcow2 overlay over the read-only base). FILE is
copied to C:\\WINDOWS\\SYSTEM\\WINWDM.386 and added to [386Enh] of SYSTEM.INI.
TEST.BAT runs from the StartUp group and must echo ##DONE## to COM1."""
import os, socket, subprocess, sys, time, argparse
OFF = '@@32256'
ap = argparse.ArgumentParser(); ap.add_argument('base'); ap.add_argument('out'); ap.add_argument('bat')
ap.add_argument('--vxd'); ap.add_argument('--files', nargs='*', default=[]); ap.add_argument('--qemu', default='')
ap.add_argument('--timeout', type=int, default=600)
a = ap.parse_args()
os.makedirs(a.out, exist_ok=True)
env = dict(os.environ, MTOOLS_SKIP_CHECK='1')
img = os.path.join(a.out, 'work.raw')
subprocess.run(['cp', '--sparse=always', a.base, img], check=True)
def mc(src, dst):
    subprocess.run(['mcopy', '-o', '-i', img + OFF, src, '::' + dst], check=True, env=env)
subprocess.run(['mmd', '-i', img + OFF, '::/WDMQA'], env=env)
for spec in a.files:
    s, d = spec.split('=', 1); mc(s, d)
if a.vxd:
    mc(a.vxd, '/WINDOWS/SYSTEM/WINWDM.386')
    ini = os.path.join(a.out, 'SYSTEM.INI')
    subprocess.run(['mcopy', '-o', '-i', img + OFF, '::/WINDOWS/SYSTEM.INI', ini], check=True, env=env)
    lines = open(ini, 'rb').read().split(b'\r\n')
    i = [l.strip().lower() for l in lines].index(b'[386enh]')
    lines.insert(i + 1, b'device=WINWDM.386')
    open(ini, 'wb').write(b'\r\n'.join(lines)); mc(ini, '/WINDOWS/SYSTEM.INI')
text = open(a.bat, 'rb').read().replace(b'\r\n', b'\n').replace(b'\n', b'\r\n')
t = os.path.join(a.out, 'TEST.BAT'); open(t, 'wb').write(text)
mc(t, '/WINDOWS/Start Menu/Programs/StartUp/TEST.BAT')
qcow = os.path.join(a.out, 'work.qcow2')
subprocess.run(['qemu-img', 'convert', '-O', 'qcow2', img, qcow], check=True)
os.remove(img)
ser = os.path.join(a.out, 'serial.log'); open(ser, 'wb').close()
mon = os.path.join(a.out, 'mon.sock')
args = ['qemu-system-i386', '-machine', 'pc,acpi=off', '-cpu', 'pentium2', '-m', '64', '-display', 'none',
        '-vga', 'cirrus', '-drive', 'file=%s,format=qcow2,if=ide' % qcow, '-debugcon', 'file:' + os.path.join(a.out, 'debugcon.log'),
        '-serial', 'file:' + ser, '-no-reboot', '-rtc', 'base=localtime', '-monitor', 'unix:%s,server,nowait' % mon] + a.qemu.split()
p = subprocess.Popen(args, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
t0 = time.time(); done = False; last = 0
while time.time() - t0 < a.timeout and p.poll() is None:
    data = open(ser, 'rb').read()
    if b'##DONE##' in data: done = True; break
    if b'##LOGON##' not in data and time.time() - t0 > 90 and time.time() - last > 15:
        try:
            m = socket.socket(socket.AF_UNIX); m.connect(mon); m.sendall(b'sendkey ret\n'); m.close()
        except OSError: pass
        last = time.time()
    time.sleep(3)
try:
    m = socket.socket(socket.AF_UNIX); m.connect(mon)
    m.sendall(b'screendump %s\n' % os.path.join(a.out, 'final.ppm').encode()); time.sleep(1); m.sendall(b'quit\n'); m.close()
except OSError: pass
try: p.wait(20)
except subprocess.TimeoutExpired: p.kill(); p.wait()
try:
    from PIL import Image
    Image.open(os.path.join(a.out, 'final.ppm')).save(os.path.join(a.out, 'final.png')); os.remove(os.path.join(a.out, 'final.ppm'))
except Exception: pass
os.remove(qcow)
print('%s, %.0f s' % ('DONE' if done else 'TIMEOUT', time.time() - t0))
