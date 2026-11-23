# gdb script for QEMU guests: stops at a kernel bug check and dumps the state.
# Usage: start QEMU with "-gdb tcp:127.0.0.1:PORT" (host_vm.py run --qemu ...), then
#   BUGOUT=DIR GDBPORT=PORT BREAKS="ADDR ..." [DUMPARG=N] gdb -q -batch -x bugcheck_gdb.py
# BREAKS defaults to KeBugCheckEx and KeBugCheck of NT 3.1 build 528 (NTOSKRNL.EXE at its image
# base 80100000). Writes regs.txt (registers, the first stack words, the current thread),
# stack.txt (32 KB around ESP), pcr.txt and thread.txt; DUMPARG=N also dumps two pages at the
# N-th stack word (for example 1 = the first argument at a function's entry).
import gdb, os, struct
out = os.environ.get('BUGOUT', 'bugcheck')
os.makedirs(out, exist_ok=True)
gdb.execute('set pagination off')
gdb.execute('set architecture i386')
import time
for i in range(60):
    try:
        gdb.execute('target remote 127.0.0.1:%s' % os.environ.get('GDBPORT', '1235'))
        break
    except gdb.error:
        time.sleep(1)
for a in os.environ.get('BREAKS', '0x80147ec6 0x80147ea6').split():
    gdb.execute('hbreak *' + a)
gdb.execute('continue')
inf = gdb.selected_inferior()
def rd(addr, n):
    try:
        return bytes(inf.read_memory(addr, n))
    except Exception:
        return None
regs = {}
with open(out + '/regs.txt', 'w') as f:
    f.write(gdb.execute('info registers', to_string=True))
esp = int(gdb.parse_and_eval('$esp')) & 0xffffffff
with open(out + '/regs.txt', 'a') as f:
    f.write('esp %08x\n' % esp)
    args = rd(esp, 24)
    if args: f.write('args ' + ' '.join('%08x' % x for x in struct.unpack('<6I', args)) + '\n')
def dumppages(name, start, count):
    with open(out + '/' + name, 'w') as f:
        for p in range(count):
            a = start + p * 4096
            d = rd(a, 4096)
            if d is None:
                f.write('%08x unreadable\n' % a); continue
            for o in range(0, 4096, 16):
                w = struct.unpack('<4I', d[o:o+16])
                f.write('%08x: %08x %08x %08x %08x\n' % ((a + o,) + w))
dumppages('stack.txt', (esp & ~0xfff) - 0x3000, 8)
dumppages('pcr.txt', 0xffdff000, 1)
pcr = rd(0xffdff000, 0x200)
if pcr:
    th = struct.unpack('<I', pcr[0x124:0x128])[0]
    with open(out + '/regs.txt', 'a') as f: f.write('thread %08x\n' % th)
    dumppages('thread.txt', th & ~0xfff, 2)
if args and os.environ.get('DUMPARG'):
    v = struct.unpack('<6I', args)[int(os.environ['DUMPARG'])]
    dumppages('arg.txt', v & ~0xfff, 2)
    with open(out + '/regs.txt', 'a') as f: f.write('arg %08x\n' % v)
extra = os.environ.get('DUMPS', '')
for spec in extra.split():
    a, n = spec.split(':')
    dumppages('mem_%s.txt' % a, int(a, 16) & ~0xfff, int(n))
gdb.execute('kill')
