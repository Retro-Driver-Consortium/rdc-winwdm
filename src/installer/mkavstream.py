"""Generate the 2000 native KS table and the 98-family address detectors.

    python3 mkavstream.py OUT.c
    python3 mkavstream.py probe9x OUT.h DETECTOR-DIR
    python3 mkavstream.py selftest

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import csv
import struct
import sys
from pathlib import Path


sys.path.insert(0, str(Path(__file__).resolve().parent))
ROOT = Path(__file__).resolve().parents[2]
SURFACE = ROOT / 'docs/testing/avstream-surface'
BRIDGE = ("wkavs9x.sys", "WkAvs9xApi")
FIRST_DETECTOR = 10001
USB_ALIASES = {
    'USBD_CreateConfigurationRequestEx': '_USBD_CreateConfigurationRequestEx@8',
    'USBD_ParseConfigurationDescriptorEx': '_USBD_ParseConfigurationDescriptorEx@28',
    'USBD_ParseDescriptors': '_USBD_ParseDescriptors@16',
}
WIN2000 = ('2000 RTM', '2000 SP1', '2000 SP3', '2000 SP4')


def read(file):
    with (SURFACE / file).open(encoding='ascii', newline='') as stream:
        return list(csv.DictReader(stream))


def common():
    return tuple(sorted(row['Name'] for row in read('ks-coverage.csv')
                        if all(row[system] == 'present' for system in WIN2000)))


def write_table(path, names):
    with open(path, 'w', encoding='ascii', newline='\r\n') as out:
        print('#include "pebind.h"\n', file=out)
        for name in names:
            print('__declspec(dllimport) void __cdecl %s(void);' % name, file=out)
        print('\nconst WKPB_ENTRY Wk120SystemKs[] = {', file=out)
        for name in names:
            print('    { "%s", (void *)&%s },' % (name, name), file=out)
        print('};\nconst unsigned long Wk120SystemKsCount = '
              'sizeof(Wk120SystemKs) / sizeof(Wk120SystemKs[0]);', file=out)


def probe_names():
    return sorted({(row['Module'], row['Name']) for row in read('demand.csv')
                   if row['Image'] == 'usbvideo.sys'})


def detector_numbers():
    return range(FIRST_DETECTOR, FIRST_DETECTOR + 1 + len(probe_names()) + len(USB_ALIASES))


def address_detector(module, name):
    from mkdetect import image, IAT
    data = bytearray(image(module, name))
    opt = 0x40 + 24
    code = 0x100
    struct.pack_into('<III', data, opt + 0x10, 0x1000 + code, 0x1000, 0x1000)
    struct.pack_into('<I', data, opt + 0xE0 + 36, 0xE0000060)
    # Position independent x86: call next; pop eax; mov eax,[eax+disp32]; ret.
    # The only memory reference is to the IAT slot that VXDLDR just bound.
    proc = b'\xe8\0\0\0\0\x58\x8b\x80' + struct.pack('<i', IAT - (code + 5)) + b'\xc3'
    at = 0x200 + code
    assert not any(data[at:at + len(proc)])
    data[at:at + len(proc)] = proc
    return bytes(data)


def write_probes(header, folder):
    from mkdetect import image, name_of
    folder = Path(folder)
    folder.mkdir(parents=True, exist_ok=True)
    probes = probe_names()
    aliases = {name: FIRST_DETECTOR + 1 + len(probes) + i
               for i, name in enumerate(USB_ALIASES)}
    (folder / name_of(FIRST_DETECTOR, BRIDGE[1])).write_bytes(image(*BRIDGE))
    with open(header, 'w', encoding='ascii', newline='\r\n') as out:
        print('#define WK_AVS_9X_GATE_DETECT %d' % FIRST_DETECTOR, file=out)
        print('static const struct { const char *Module, *Name; unsigned short Detect, Alias; }'
              ' wkAvsNames[] = {', file=out)
        for number, (module, name) in enumerate(probes, FIRST_DETECTOR + 1):
            alias = aliases.get(name, 0) if module == 'usbd.sys' else 0
            print('    { "%s", "%s", %d, %d },' % (module, name, number, alias), file=out)
            (folder / name_of(number, name)).write_bytes(address_detector(module, name))
        print('};', file=out)
    for name, number in aliases.items():
        (folder / name_of(number, name)).write_bytes(address_detector('usbd.sys', USB_ALIASES[name]))


def selftest():
    camera = {row['Name'] for row in read('demand.csv')
              if row['Image'] == 'usbvideo.sys' and row['Module'] == 'ks.sys'}
    assert len(camera) == 35
    missing = []
    for system in ('98 FE', '98 SE', 'ME', *WIN2000):
        native = {row['Name'] for row in read('ks-coverage.csv') if row[system] == 'present'}
        missing.append(len(camera - native))
    assert missing == [33, 17, 0, 5, 5, 5, 5], missing
    assert len(camera - set(common())) == 5
    assert len(probe_names()) == 90 and len(detector_numbers()) == 94
    from mkdetect import IAT
    for module, name in probe_names() + [('usbd.sys', alias) for alias in USB_ALIASES.values()]:
        data = address_detector(module, name)
        rva = struct.unpack_from('<I', data, 0x40 + 24 + 0x10)[0]
        code = 0x200 + rva - 0x1000
        assert data[code:code + 8] == b'\xe8\0\0\0\0\x58\x8b\x80'
        assert rva + 5 + struct.unpack_from('<i', data, code + 8)[0] == 0x1000 + IAT
        assert data[code + 12] == 0xC3
    print('native AVStream camera inventory and address detectors passed')


if __name__ == '__main__':
    if sys.argv[1:] == ['selftest']:
        selftest()
    elif sys.argv[1] == 'probe9x':
        write_probes(sys.argv[2], sys.argv[3])
    else:
        write_table(sys.argv[1], common())
