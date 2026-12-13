# Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
# SPDX-License-Identifier: GPL-2.0-or-later

import struct

from w95_key_gate import AP, CCMP, GROUP, PAIR, STATION, decode_keys, model_associations, verify_keys


def layer_event(adapter, peer, ptk, gtk, slot=1):
    ccmp = lambda key: bytes(8) + struct.pack("<I", len(key)) + key
    mapping = peer + bytes(2) + struct.pack("<IIBBH", CCMP, 3, 0, 0, 28) + ccmp(ptk)
    # The ignored nonzero length of a delete must not consume the next entry.
    deletion = peer + bytes(2) + struct.pack("<IIBBH", CCMP, 3, 1, 0, 65535)
    array = bytes(4) + struct.pack("<II", len(deletion + mapping), len(deletion + mapping)) + deletion + mapping
    default = bytes(4) + struct.pack("<II", slot, CCMP) + peer + struct.pack("<BBH", 0, 0, 28) + ccmp(gtk)
    return (f"w95gate assoc {adapter} {peer.hex()}\n"
            f"w95gate key {adapter} {PAIR:08x} {array.hex()}\n"
            f"w95gate key {adapter} {GROUP:08x} {default.hex()}\n")


def model_event(peer, ptk, gtk, slot=1, wcid=1):
    def words(base, data):
        return "".join(f"  1.000 wr16 {base + i:04x} = {int.from_bytes(data[i:i+2], 'little'):04x}\n"
                       for i in range(0, len(data), 2))

    return (f"  1.000 AP: associated {STATION}\n"
            "  1.000 AP: 4-way handshake complete, port open\n" +
            words(0x1800 + 8 * wcid, peer) +
            words(0x8000 + 32 * wcid, ptk) + words(0xa800 + 4 * wcid, b"\x09\x00") +
            words(0xac00 + 32 * slot, gtk) + words(0xb000, (CCMP << (4 * slot)).to_bytes(2, "little")))


p1 = bytes(range(1, 17))
p2 = bytes(range(77, 93))
g1 = bytes(range(40, 56))
g2 = bytes(range(180, 196))
first = layer_event("aa00", AP, p1, g1)
second = layer_event("aa00", AP, p2, g2)
layer = first + "w95gate leave aa00\n" + second
model1 = model_event(AP, p1, g1)
model2 = model_event(AP, p2, g2)
model = model1 + "  1.000 AP: station left (subtype c0)\n" + model2
assert verify_keys(layer, model, "aa00")[0]
assert not verify_keys(layer, model1, "aa00")[0]
assert not verify_keys(layer, model2 + model1, "aa00")[0]
assert not verify_keys(layer, model.replace(" = 0201", " = 0202", 1), "aa00")[0]
assert not verify_keys(layer, model1 + model_event(AP, p2, g2, 2), "aa00")[0]
assert not verify_keys(layer, model1 + model_event(b"\x02" * 6, p2, g2), "aa00")[0]
assert not verify_keys(layer.replace("w95gate assoc aa00", "w95gate assoc aa01", 1), model, "aa00")[0]
lines = first.splitlines()
lines[1] = lines[1][:-2]
assert not verify_keys("\n".join(lines) + "\n" + second, model, "aa00")[0]
group_delete = bytes(18) + struct.pack("<BBH", 1, 0, 65535)
assert not list(decode_keys(GROUP, group_delete))
retry_layer = (first + "w95gate leave aa00\n" +
               "w95gate assoc aa00 " + AP.hex() + "\nw95gate leave aa00\n" + second)
retry_model = (model1 + "AP: station left (subtype c0)\n" +
               "AP: associated " + STATION + "\nAP: station left (subtype c0)\n" +
               model_event(AP, p2, g2, wcid=200))
assert verify_keys(retry_layer, retry_model, "aa00")[0]
assert not verify_keys(retry_layer, retry_model.replace(" = 4e4d", " = 4e4e", 1), "aa00")[0]
assert not verify_keys(retry_layer, retry_model.replace(
    "AP: associated " + STATION + "\nAP: station left (subtype c0)\n", "", 1), "aa00")[0]
print("PASS unkeyed retry alignment, WCID 200, key byte mismatch and missing association")
