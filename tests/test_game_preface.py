"""Independent legacy-derived game-preface oracle; no network or target launch.

This validates a laboratory encoder, not compatibility with the 115US client.
Only the newly built offline C++ selftest executable is launched.
"""
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[1]
BIN = ROOT / 'build' / 'Release' / 'dfo115_game_preface_selftest.exe'
VECTOR_SHA = 'f892f698b3639f1895fc9f210511728684573bed1f5702040f2bf5838e730639'


def checksum(data):
    # Table-based implementation independent of the C++ bitwise implementation.
    table = []
    for n in range(256):
        for _ in range(8):
            n = (n >> 1) ^ (0x4db89129 if n & 1 else 0)
        table.append(n)
    crc = 0xffffffff
    for b in data:
        crc = (crc >> 8) ^ table[(crc ^ b) & 255]
    crc ^= 0xffffffff
    return (crc ^ (crc >> 8) ^ (crc >> 16) ^ (crc >> 24) ^ 0x18) & 255


def decode_banner(frame):
    if len(frame) < 20 or frame[0] != 0 or struct.unpack_from('<H', frame, 1)[0] != 1:
        raise ValueError('invalid candidate banner header')
    if struct.unpack_from('<I', frame, 3)[0] != len(frame):
        raise ValueError('invalid frame size')
    if frame[7:11] != bytes(4) or frame[12:16] != bytes(4):
        raise ValueError('candidate reserved bytes changed')
    body = frame[16:]
    if checksum(body) != frame[11]:
        raise ValueError('body checksum mismatch')
    plain = bytes((((c >> 2) | (c << 6)) & 255) ^ 0xb5 for c in body)
    if struct.unpack_from('<I', plain)[0] != len(plain) - 4:
        raise ValueError('protobuf size mismatch')
    return plain[4:]


def pb_fields(data):
    pos = 0
    def varint():
        nonlocal pos
        value = 0
        for shift in range(0, 70, 7):
            if pos == len(data):
                raise ValueError('truncated varint')
            b = data[pos]
            pos += 1
            value |= (b & 127) << shift
            if not b & 128:
                return value
        raise ValueError('overlong varint')
    fields = {}
    while pos < len(data):
        tag = varint()
        number, kind = tag >> 3, tag & 7
        if number in fields or number == 0:
            raise ValueError('duplicate or invalid field')
        if kind == 0:
            value = varint()
        elif kind == 2:
            n = varint()
            if n > len(data) - pos:
                raise ValueError('truncated field')
            value = data[pos:pos+n]
            pos += n
        else:
            raise ValueError('unexpected fixture wire type')
        fields[number] = (kind, value)
    return fields


class GamePreface(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        run = subprocess.run([BIN, '--self-test'], capture_output=True, timeout=10)
        if run.returncode:
            raise AssertionError(run.stderr.decode('utf-8', errors='replace'))
        cls.result = json.loads(run.stdout)
        cls.frame = bytes.fromhex(cls.result['fixed_frame_hex'])

    def test_fixed_native_source_derived_vector(self):
        self.assertTrue(self.result['self_test'])
        self.assertEqual(len(self.frame), 1067)
        self.assertEqual(self.frame[:16].hex(), '0001002b04000000000000e100000000')
        self.assertEqual(hashlib.sha256(self.frame).hexdigest(), VECTOR_SHA)
        self.assertEqual(self.result['fixed_frame_sha256'], VECTOR_SHA)
        pb = decode_banner(self.frame)
        self.assertEqual(len(pb), 1047)
        self.assertEqual(pb_fields(pb), {
            2: (0, 1), 3: (2, bytes(i % 127 + 1 for i in range(1024))),
            4: (2, b'Local115 Lab'), 7: (0, 1), 8: (0, 1),
        })

    def test_large_id_varints(self):
        frame = bytes.fromhex(self.result['multibyte_ids_frame_hex'])
        fields = pb_fields(decode_banner(frame))
        self.assertEqual(fields[7], (0, 0xffffffff))
        self.assertEqual(fields[8], (0, 128))
        self.assertEqual(len(frame), 1072)

    def test_original_legacy_checksum_fixture(self):
        pb = (b'\x10\x01\x1a\x80\x08' + bytes(i % 127 + 1 for i in range(1024))
              + b'\x22\x09LAN Local')
        plain = struct.pack('<I', len(pb)) + pb
        body = bytes((((x ^ 0xb5) << 2) | ((x ^ 0xb5) >> 6)) & 255 for x in plain)
        self.assertEqual(checksum(body), 0x50)

    def test_corruption_and_truncation_rejected(self):
        for offset in (0, 1, 3, 7, 11, 12, 16, len(self.frame) - 1):
            corrupt = bytearray(self.frame)
            corrupt[offset] ^= 1
            with self.subTest(offset=offset), self.assertRaises(ValueError):
                decode_banner(corrupt)
        for size in (0, 15, 19, len(self.frame) - 1):
            with self.subTest(size=size), self.assertRaises(ValueError):
                decode_banner(self.frame[:size])

    def test_scope_random_material_and_input_guards(self):
        self.assertTrue(self.result['legacy_derived_candidate'])
        self.assertTrue(self.result['random_seed_range_valid'])
        self.assertTrue(self.result['random_seeds_different'])
        self.assertTrue(self.result['invalid_inputs_rejected'])
        for name in ('native_115_compatibility_verified', 'account_authentication',
                     'target_execution', 'network_operations'):
            self.assertFalse(self.result[name], name)
        self.assertNotIn('random_seed_hex', self.result)


if __name__ == '__main__':
    unittest.main(verbosity=2)
