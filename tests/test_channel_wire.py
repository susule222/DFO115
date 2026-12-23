"""Independent Python crypto/zlib oracle for C++ channel candidate, no client launch."""
import json
from pathlib import Path
import struct
import subprocess
import unittest
import zlib

from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

ROOT=Path(__file__).resolve().parents[1]


class ChannelWire(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        r=subprocess.run([ROOT/'build/Release/dfo115_channel_selftest.exe'],capture_output=True,timeout=10)
        if r.returncode:
            raise AssertionError(r.stderr.decode())
        cls.out=json.loads(r.stdout)

    def test_cpp_framing_bounds_and_nist_vector(self):
        self.assertTrue(self.out['self_test'])
        self.assertEqual(self.out['split_positions'],66)
        self.assertEqual(self.out['nist_cipher_hex'],'69c4e0d86a7b0430d8cdb78070b4c55a')

    def test_independent_zlib_then_aes_decode(self):
        wire=bytes.fromhex(self.out['lab_id10_response_hex'])
        self.assertEqual(wire[:2],b'\x01\x0a')
        self.assertEqual(wire[10],1)
        self.assertEqual(struct.unpack_from('<I',wire,2)[0],len(wire))
        encrypted=zlib.decompress(wire[11:])
        key=self.out['lab_key_ascii32'].encode('ascii')[:16]
        aes=Cipher(algorithms.AES(key),modes.ECB()).decryptor()
        decoded=aes.update(encrypted)+aes.finalize()
        expected=bytes.fromhex(self.out['lab_plain_hex'])
        self.assertEqual(decoded,expected+b'\0'*((-len(expected))%16))

    def test_zlib_empty_and_multiple_stored_blocks(self):
        self.assertEqual(zlib.decompress(bytes.fromhex(self.out['empty_zlib_hex'])),b'')
        self.assertEqual(zlib.decompress(bytes.fromhex(self.out['large_zlib_hex'])),b'Z'*70000)


if __name__=='__main__':
    unittest.main(verbosity=2)
