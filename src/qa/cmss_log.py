"""Check the CONFIGMG verdicts and WINWDM stack events in a debug log.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
from pathlib import Path
import re


FAIL = re.compile(rb'^CMSS: (?:stop|start|status) FAIL$|^CMSS: request rejected while busy$', re.M)
FAULT = re.compile(rb'KeBugCheckEx|fatal exception|passed over after timeout', re.I)
# The keyboard below the hosted root hub, or QEMU's HD Audio function (record 0178).
DEVICE = rb'(?:USB\\VID_0627&PID_0001\\\S+|PCI\\VEN_8086&DEV_2668\\BUS_00&DEV_05&FUNC_00)'
TARGET = re.compile(rb'^CMSS: target (' + DEVICE + rb')$', re.M | re.I)
STATUS_FIELDS = rb'00000000 flags ([0-9a-f]{8}) problem ([0-9a-f]{8})$'
AFTER = re.compile(rb'^CMSS: after ' + STATUS_FIELDS, re.M | re.I)
STATUS = re.compile(rb'^CMSS: status ' + STATUS_FIELDS, re.M | re.I)
STOP_REQUEST = b'CMSS: request stop'
START_REQUEST = b'CMSS: request start'
STATUS_REQUEST = b'CMSS: request status'
STOP_PASS = b'CMSS: stop PASS'
START_PASS = b'CMSS: start PASS'
STATUS_PASS = b'CMSS: status PASS'


def pnp(instance, event):
    return re.compile(rb'^WINWDM PnP: ' + re.escape(instance) + rb': ' + event + rb'$', re.M | re.I)


def phase(data, start, instance):
    """Return whether the requested phase is complete, or raise on a failure."""
    request = START_REQUEST if start else STOP_REQUEST
    operation = b'enable' if start else b'disable'
    verdict = START_PASS if start else STOP_PASS
    lines = data.split(b'\n')[:-1]
    if verdict not in lines:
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
    if problem != (0 if start else 0x16) or (not start and flags & 8):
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


def status_phase(data, instance):
    lines = data.split(b'\n')[:-1]
    if STATUS_PASS not in lines:
        return False
    segment = b'\n'.join(lines[1:lines.index(STATUS_PASS)])
    readings = list(STATUS.finditer(segment))
    if len(readings) != 1:
        raise ValueError('expected one successful CONFIGMG status read')
    reading = readings[0]
    target = TARGET.findall(segment)
    if len(target) != 1 or not TARGET.search(segment, 0, reading.start()):
        raise ValueError('expected one CONFIGMG target before the status read')
    if target[0].upper() != instance.upper():
        raise ValueError('CONFIGMG status target differs from the boot keyboard')
    flags, problem = (int(value, 16) for value in reading.groups())
    if not flags & 8 or problem:
        raise ValueError('wrong CONFIGMG status')
    return True


def check(data):
    data = data.replace(b'\r\n', b'\n')
    if FAULT.search(data):
        raise ValueError('guest fault in debug log')
    failure = FAIL.search(data)
    if failure:
        raise ValueError(failure[0].decode('ascii'))
    lines = data.split(b'\n')
    for verdict in (STOP_PASS, START_PASS, STATUS_PASS):
        if lines.count(verdict) > 1:
            raise ValueError('duplicate CONFIGMG marker: ' + verdict.decode('ascii'))
    sections = re.split(rb'(?m)(?=^CMSS: request (?:stop|start|status)$)', data)
    requests = (STOP_REQUEST, START_REQUEST, STATUS_REQUEST)
    if len(sections) != 4 or tuple(section.split(b'\n', 1)[0] for section in sections[1:]) != requests:
        raise ValueError('expected one stop, start and status request in order')
    boot, stop, start, status = sections
    boots = re.findall(rb'^WINWDM PnP: (' + DEVICE + rb'): START_DEVICE 00000000$', boot, re.M | re.I)
    if len(boots) != 1:
        raise ValueError('expected one boot START_DEVICE of the target')
    instance = boots[0]
    if pnp(instance, rb'(?:SURPRISE_REMOVAL|REMOVE_DEVICE) [0-9a-f]{8}').search(stop + start + status):
        raise ValueError('target stack was removed during the stop/start cycle')
    return phase(stop, False, instance) and phase(start, True, instance) and status_phase(status, instance)


def selftest():
    for instance in (rb'USB\VID_0627&PID_0001\68284-0000:00:05.0-1',
                     rb'PCI\VEN_8086&DEV_2668\BUS_00&DEV_05&FUNC_00'):
        cases(instance)


def cases(instance):
    pnp_line = b'WINWDM PnP: ' + instance + b': '
    started = pnp_line + b'START_DEVICE 00000000\n'
    stopped = pnp_line + b'STOP_DEVICE 00000000\n'
    target = b'CMSS: target ' + instance.lower() + b'\n'
    stop = (STOP_REQUEST + b'\n' + target + b'CMSS: disable begin\n' + stopped +
            b'CMSS: disable 00000000\nCMSS: after 00000000 flags 00000000 problem 00000016\n'
            b'CMSS: stop PASS\n')
    start = (START_REQUEST + b'\n' + target + b'CMSS: enable begin\n'
             b'CMSS: enable 00000000\nCMSS: after 00000000 flags 00006a66 problem 00000000\n'
             b'CMSS: start PASS\n')
    status = (STATUS_REQUEST + b'\n' + target +
              b'CMSS: status 00000000 flags 00006a4e problem 00000000\nCMSS: status PASS\n')
    prefix = started + stop
    suffix = started + status
    good = prefix + start + suffix
    assert check(good)
    assert check(prefix + start.replace(START_PASS, started + START_PASS) + status)
    assert check(prefix + start.replace(b'00006a66', b'00006a4e') + suffix)
    broken_logs = (
        started + stop.replace(stopped, b'') + start + suffix,
        prefix + started + start + status,
        started + stop.replace(STOP_PASS, b'CMSS: stop FAIL') + start + suffix,
        prefix + start.replace(START_PASS + b'\n', b'') + suffix,
        prefix + start.replace(b'problem 00000000', b'problem 00000016') + suffix,
        prefix + start.replace(instance.lower(), instance.lower() + b'x') + suffix,
        prefix + start + status + started,
        prefix + start + started,
        prefix + start + started + status.replace(b'00006a4e', b'00006a66'),
        prefix + start + started + status.replace(b'problem 00000000', b'problem 00000016'),
        prefix + start + started + status.replace(instance.lower(), instance.lower() + b'x'),
        prefix + start + started + status.replace(b'status 00000000', b'status 00000001'),
        good.replace(STATUS_PASS, b'CMSS: status FAIL'),
        good + status,
        good + STATUS_PASS + b'\n',
        good + pnp_line + b'REMOVE_DEVICE 00000000\n',
        good + b'fatal exception\n',
    )
    for broken in broken_logs:
        try:
            passed = check(broken)
        except ValueError:
            passed = False
        assert not passed
    print(f'cmss_log: {3 + len(broken_logs)} cases passed')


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
    print('PASS CONFIGMG stop/start/status and matching WINWDM events')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
