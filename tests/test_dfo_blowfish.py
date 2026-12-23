"""Legacy DFO Blowfish candidate: independent Python oracle, no target/network.

Retained vectors and Pi constants come from pinned read-only source. The Python
Feistel transform is pair-unrolled and its full-expansion mode is checked against
the published zero-key standard Blowfish vector before testing the DFO variant.
"""
import json
import os
from pathlib import Path
import struct
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[1]
BIN = Path(os.environ.get('DFO115_BLOWFISH_SELFTEST', ROOT / 'build/Release/dfo115_dfo_blowfish_selftest.exe'))
TABLES = json.loads((ROOT / 'tests/fixtures/dfo_blowfish_pi_tables.json').read_text(encoding='utf-8'))
MASK = 0xffffffff


class Oracle:
    def __init__(self, key, full_expansion=False):
        if len(key) != 56:
            raise ValueError('key must be exactly 56 bytes')
        self.p = TABLES['P'].copy()
        self.s = [TABLES[f'S{i}'].copy() for i in range(4)]
        for i in range(18):
            word = bytes(key[(i * 4 + j) % len(key)] for j in range(4))
            self.p[i] ^= int.from_bytes(word, 'big')
        l = r = 0
        for i in range(0, 18 if full_expansion else 10, 2):
            l, r = self.transform(l, r, self.p)
            self.p[i:i+2] = l, r
        for box in self.s:
            for i in range(0, 256 if full_expansion else 128, 2):
                l, r = self.transform(l, r, self.p)
                box[i:i+2] = l, r

    def f(self, x):
        a, b, c, d = x.to_bytes(4, 'big')
        return ((((self.s[0][a] + self.s[1][b]) & MASK) ^ self.s[2][c]) + self.s[3][d]) & MASK

    def transform(self, l, r, p):
        l ^= p[0]
        for i in range(1, 17, 2):
            r ^= self.f(l) ^ p[i]
            l ^= self.f(r) ^ p[i+1]
        return r ^ p[17], l

    def encrypt(self, data):
        if len(data) % 8:
            raise ValueError('incomplete block')
        return b''.join(struct.pack('>II', *self.transform(*struct.unpack('>II', data[i:i+8]), self.p))
                        for i in range(0, len(data), 8))

    def decrypt(self, data):
        if len(data) % 8:
            raise ValueError('incomplete block')
        reverse_p = self.p[::-1]
        return b''.join(struct.pack('>II', *self.transform(*struct.unpack('>II', data[i:i+8]), reverse_p))
                        for i in range(0, len(data), 8))


class DfoBlowfish(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        run = subprocess.run([BIN, '--self-test'], capture_output=True, timeout=15)
        if run.returncode:
            raise AssertionError(run.stderr.decode('utf-8', errors='replace'))
        cls.result = json.loads(run.stdout)
        run = subprocess.run([BIN, '--vectors'], capture_output=True, timeout=15)
        if run.returncode:
            raise AssertionError(run.stderr.decode('utf-8', errors='replace'))
        cls.vectors = json.loads(run.stdout)

    def test_oracle_full_expansion_standard_control(self):
        standard = Oracle(bytes(56), full_expansion=True)
        self.assertEqual(standard.encrypt(bytes(8)).hex(), '4ef997456198dd78')
        variant = Oracle(bytes(56))
        self.assertNotEqual(variant.encrypt(bytes(8)), standard.encrypt(bytes(8)))
        for i in range(4):
            self.assertEqual(variant.s[i][128:], TABLES[f'S{i}'][128:])
        self.assertEqual(variant.p[10:], TABLES['P'][10:])  # Zero-key XOR leaves these unchanged.

    def test_retained_legacy_native_vectors(self):
        vectors = json.loads((ROOT / 'tests/fixtures/dfo_blowfish_native_vectors.json').read_text())
        self.assertEqual(len(vectors), 3)
        for v in vectors:
            key, plain, cipher = (bytes.fromhex(v[n]) for n in ('key', 'plain', 'cipher'))
            with self.subTest(key=v['key']):
                oracle = Oracle(key)
                self.assertEqual(oracle.encrypt(plain), cipher)
                self.assertEqual(oracle.decrypt(cipher), plain)

    def test_cpp_against_independent_python_64_vectors(self):
        self.assertEqual(len(self.vectors), 64)
        for i, v in enumerate(self.vectors):
            key, plain, cipher = (bytes.fromhex(v[n]) for n in ('key', 'plain', 'cipher'))
            with self.subTest(vector=i):
                self.assertEqual(len(key), 56)
                self.assertEqual(len(plain), 8)
                oracle = Oracle(key)
                self.assertEqual(oracle.encrypt(plain), cipher)
                self.assertEqual(oracle.decrypt(cipher), plain)

    def test_span_guards_and_scope(self):
        for k in ('self_test', 'exact_spans_enforced', 'in_place', 'overlap', 'partial_expansion', 'not_standard_blowfish'):
            self.assertTrue(self.result[k], k)
        for k in ('native_115_compatibility_verified', 'network_operations', 'target_execution'):
            self.assertFalse(self.result[k], k)
        self.assertEqual((self.result['slot'], self.result['key_offset'], self.result['key_bytes'], self.result['block_bytes']),
                         (7, 166, 56, 8))
        self.assertEqual(self.result['legacy_native_blocks'], 9)


if __name__ == '__main__':
    unittest.main(verbosity=2)

