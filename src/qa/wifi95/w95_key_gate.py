# Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
# SPDX-License-Identifier: GPL-2.0-or-later

"""Check route A DOT11 requests against the MT7612U model's MMIO trace."""
from collections import Counter
import re

PAIR = 0x0e01018c
GROUP = 0x0e01018b
CCMP = 4
AP = bytes.fromhex("027612000001")
STATION = "02:76:12:aa:bb:01"


def uint(data, offset, size=4):
    return int.from_bytes(data[offset:offset + size], "little")


def decode_keys(oid, data):
    if oid == PAIR:
        if len(data) < 12 or uint(data, 4) > len(data) - 12:
            raise ValueError("bad DOT11_BYTE_ARRAY bounds")
        data = data[12:12 + uint(data, 4)]
        while data:
            if len(data) < 20:
                raise ValueError("short mapping entry")
            if data[16]:
                data = data[20:]
                continue
            n = uint(data, 18, 2)
            if n < 28 or 20 + n > len(data):
                raise ValueError("short mapping key")
            if uint(data, 8) != CCMP or uint(data, 28) != 16:
                raise ValueError("expected a 16-byte CCMP mapping key")
            yield ("pair", data[:6], uint(data, 12), data[32:48])
            data = data[20 + n:]
    elif oid == GROUP:
        if len(data) < 22:
            raise ValueError("short default key")
        if data[18]:
            return
        n = uint(data, 20, 2)
        if n < 28 or 22 + n > len(data):
            raise ValueError("short default-key payload")
        if uint(data, 8) != CCMP or uint(data, 30) != 16:
            raise ValueError("expected a 16-byte CCMP default key")
        yield ("group", uint(data, 4), data[34:50])
    else:
        raise ValueError("unexpected key OID")


def layer_associations(trace, adapter):
    out = []
    current = None
    for line in trace.splitlines():
        marker = re.fullmatch(r"w95gate (assoc|leave|key) (\w+)(?: (.+))?", line)
        if not marker or marker[2] != adapter:
            continue
        event, payload = marker[1], marker[3]
        if event == "assoc":
            if bytes.fromhex(payload) != AP:
                raise ValueError("layer associated with a different BSSID")
            if current is not None:
                raise ValueError("layer association started before the previous association closed")
            current = []
            out.append(current)
        elif event == "leave":
            current = None
        else:
            oid, data = payload.split()
            keys = list(decode_keys(int(oid, 16), bytes.fromhex(data)))
            if keys and current is None:
                raise ValueError("layer installed a key outside an association")
            if keys:
                current.extend(keys)
    return out


def model_associations(log):
    # d5bac0e hw/usb/dev-mt7612u.c logs each 16-bit register write.
    # WCID address and AES enable identify the peer on both RX and TX.
    # MT_PAIRWISE_KEY, MT_SKEY_0 and MT_SKEY_MODE in mt76x02_regs.h
    # give the 32-byte stride and per-slot CCMP enable. Compare only writes
    # made during the active association. The cipher-enable writes commit
    # the keys, which separates new installs from the clearing of old keys.
    registers = {}
    instances = []
    fresh = None
    installed = None
    for line in log.splitlines():
        if "AP: associated " + STATION in line:
            fresh = set()
            installed = []
            instances.append(installed)
            continue
        if "AP: station left" in line or re.search(r" usb reset$", line):
            fresh = None
            continue
        write = re.search(r" wr16 ([0-9a-f]{4}) = ([0-9a-f]{4})$", line)
        if not write:
            continue
        address, value = (int(field, 16) for field in write.groups())
        registers[address] = value
        if fresh is None:
            continue
        fresh.add(address)

        def key_at(base):
            words = range(base, base + 16, 2)
            if all(word in fresh for word in words):
                return b"".join(registers[word].to_bytes(2, "little") for word in words)

        if 0xa800 <= address < 0xac00 and (address - 0xa800) % 4 == 0:
            index = (address - 0xa800) // 4
            attr = registers.get(0xa800 + 4 * index, 0)
            peer = b"".join(registers.get(0x1800 + 8 * index + i, 0).to_bytes(2, "little")
                            for i in (0, 2, 4))
            key = key_at(0x8000 + 32 * index)
            if attr & 0xf == 2 * CCMP + 1 and peer == AP and key and any(key):
                installed.append(("pair", peer, 3, key))
                fresh.difference_update(range(0x8000 + 32 * index, 0x8010 + 32 * index, 2))
        if address == 0xb000:
            mode = registers.get(0xb000, 0)
            for slot in range(4):
                key = key_at(0xac00 + 32 * slot)
                if (mode >> (4 * slot)) & 0xf == CCMP and key and any(key):
                    installed.append(("group", slot, key))
                    fresh.difference_update(range(0xac00 + 32 * slot, 0xac10 + 32 * slot, 2))
    return instances


def verify_keys(layer_log, model_log, adapter):
    try:
        layer = layer_associations(layer_log, adapter)
        model = model_associations(model_log)
    except ValueError as error:
        return False, str(error)
    if len(layer) != len(model):
        return False, f"association counts differ: layer {len(layer)}, model {len(model)}"
    complete = 0
    for index, (wanted, installed) in enumerate(zip(layer, model), 1):
        if Counter(wanted) != Counter(installed):
            return False, (f"association {index}: key identity or bytes differ "
                           f"(layer {len(wanted)} installs, model {len(installed)})")
        if {entry[0] for entry in wanted} == {"pair", "group"}:
            complete += 1
    if complete < 2:
        return False, f"{complete} of {len(layer)} associations had matched pairwise and group keys"
    return True, f"all CCMP installs matched in order, with {complete} fully keyed associations"
