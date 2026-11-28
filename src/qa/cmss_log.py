"""Check the CONFIGMG verdicts and WINWDM stack events in a debug log.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
from pathlib import Path
import re


FAIL = re.compile(rb'^CMSS: (?:stop|start) FAIL$|^CMSS: request rejected while busy$', re.M)
FAULT = re.compile(rb'KeBugCheckEx|fatal exception|passed over after timeout', re.I)
TARGET = re.compile(rb'^CMSS: target (USB\\VID_0627&PID_0001\\\S+)$', re.M | re.I)
AFTER = re.compile(rb'^CMSS: after 00000000 flags ([0-9a-f]{8}) problem ([0-9a-f]{8})$', re.M | re.I)
STOP, START = b'CMSS: request stop', b'CMSS: request start'


def pnp(instance, event):
    return re.compile(rb'^WINWDM PnP: ' + re.escape(instance) + rb': ' + event + rb'$', re.M | re.I)


def phase(data, start, instance):
    """Return whether the requested phase is complete, or raise on a failure."""
    data = data.replace(b'\r\n', b'\n')
    if FAULT.search(data):
        raise ValueError('guest fault in debug log')
    failure = FAIL.search(data)
    if failure:
        raise ValueError(failure[0].decode('ascii'))
    if pnp(instance, rb'(?:SURPRISE_REMOVAL|REMOVE_DEVICE) [0-9a-f]{8}').search(data):
        raise ValueError('keyboard stack was removed during the stop/start cycle')
    request = START if start else STOP
    operation = b'enable' if start else b'disable'
    verdict = b'CMSS: start PASS' if start else b'CMSS: stop PASS'
    lines = data.split(b'\n')[:-1]
    for line in (request, verdict):
        if lines.count(line) > 1:
            raise ValueError('duplicate CONFIGMG marker: ' + line.decode('ascii'))
    if request not in lines or verdict not in lines:
        return False
    begin = b'CMSS: ' + operation + b' begin'
    success = b'CMSS: ' + operation + b' 00000000'
    marker_end = lines.index(verdict)
    segment = lines[lines.index(request) + 1:marker_end]
    if begin not in segment or success not in segment or segment.index(begin) >= segment.index(success):
        raise ValueError('missing or out-of-order CONFIGMG operation')
    target = TARGET.findall(b'\n'.join(segment[:segment.index(begin)]))
    if len(target) != 1 or target[0].upper() != instance.upper():
        raise ValueError('CONFIGMG target differs from the boot keyboard')
    after = AFTER.findall(b'\n'.join(segment[segment.index(success) + 1:]))
    if len(after) != 1:
        raise ValueError('missing CONFIGMG after-status')
    flags, problem = (int(value, 16) for value in after[0])
    if bool(flags & 8) != start or (not start and problem != 0x16):
        raise ValueError('wrong CONFIGMG after-status')
    begin_index = lines.index(request) + 1 + segment.index(begin)
    end_index = len(lines) if start else lines.index(request) + 1 + segment.index(success)
    event = rb'START_DEVICE' if start else rb'STOP_DEVICE'
    events = pnp(instance, event + rb' ([0-9a-f]{8})').findall(
        b'\n'.join(lines[begin_index + 1:end_index]))
    if any(status != b'00000000' for status in events):
        raise ValueError('WINWDM stack operation failed')
    if not events and not start:
        raise ValueError('missing synchronous WINWDM STOP_DEVICE')
    return bool(events)


def check(data):
    data = data.replace(b'\r\n', b'\n')
    if FAULT.search(data):
        raise ValueError('guest fault in debug log')
    sections = re.split(rb'(?m)(?=^CMSS: request (?:stop|start)$)', data)
    if len(sections) != 3 or not sections[1].startswith(STOP) or not sections[2].startswith(START):
        raise ValueError('expected one stop request followed by one start request')
    boot, stop, start = sections
    boots = re.findall(rb'^WINWDM PnP: (USB\\VID_0627&PID_0001\\\S+): START_DEVICE 00000000$',
                       boot, re.M | re.I)
    if len(boots) != 1:
        raise ValueError('expected one boot keyboard START_DEVICE')
    return phase(stop, False, boots[0]) and phase(start, True, boots[0])


def selftest():
    instance = rb'USB\VID_0627&PID_0001\68284-0000:00:05.0-1'
    pnp_line = b'WINWDM PnP: ' + instance + b': '
    started = pnp_line + b'START_DEVICE 00000000\n'
    stopped = pnp_line + b'STOP_DEVICE 00000000\n'
    target = b'CMSS: target ' + instance.lower() + b'\n'
    stop = (STOP + b'\n' + target + b'CMSS: disable begin\n' + stopped +
            b'CMSS: disable 00000000\nCMSS: after 00000000 flags 00000000 problem 00000016\n'
            b'CMSS: stop PASS\n')
    start = (START + b'\n' + target + b'CMSS: enable begin\n'
             b'CMSS: enable 00000000\nCMSS: after 00000000 flags 00000008 problem 00000000\n'
             b'CMSS: start PASS\n')
    assert check(started + stop + start + started)
    assert check(started + stop + start.replace(b'CMSS: start PASS\n', started + b'CMSS: start PASS\n'))
    for broken in (
        started + stop.replace(stopped, b'') + start + started,
        started + stop + started + start,
        started + stop.replace(b'CMSS: stop PASS', b'CMSS: stop FAIL') + start + started,
        started + stop + start.replace(b'CMSS: start PASS\n', b'') + started,
        started + stop + start.replace(b'flags 00000008', b'flags 00000000') + started,
        started + stop + start.replace(b'68284-', b'28754-') + started,
        started + stop + start + started + pnp_line + b'REMOVE_DEVICE 00000000\n',
    ):
        try:
            passed = check(broken)
        except ValueError:
            passed = False
        assert not passed
    print('cmss_log: 9 cases passed')


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('log', help='debug log path, or selftest')
    args = parser.parse_args()
    if args.log == 'selftest':
        selftest()
        return 0
    try:
        if not check(Path(args.log).read_bytes()):
            raise ValueError('missing CONFIGMG verdict or WINWDM event')
    except (OSError, ValueError) as error:
        print(f'FAIL {error}')
        return 1
    print('PASS CONFIGMG stop/start and matching WINWDM events')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
