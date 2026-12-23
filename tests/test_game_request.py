"""Offline independent slot0 oracle; never launches a game or sends an ACK."""
import json
from pathlib import Path
import struct
import subprocess
import unittest
from test_game_preface import checksum

ROOT=Path(__file__).resolve().parents[1]

def encrypt_block(key, block):
    words=struct.unpack('>4I',key)
    a,b=struct.unpack('>2I',block)
    total=0
    mask=0xffffffff
    for _ in range(32):
        a=(a+((((b<<4)^(b>>5))+b)^(total+words[total&3])))&mask
        total=(total+0x9e3779b9)&mask
        b=(b+((((a<<4)^(a>>5))+a)^(total+words[(total>>11)&3])))&mask
    return struct.pack('>2I',a,b)

class GameRequest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        run=subprocess.run([ROOT/'build/Release/dfo115_game_request_selftest.exe','--self-test'],capture_output=True,timeout=10)
        if run.returncode:raise AssertionError(run.stderr.decode())
        cls.result=json.loads(run.stdout)

    def test_independent_python_xtea_and_checksum(self):
        key=bytes(range(1,17))
        for prefix in ('synthetic','historical_fixture'):
            frame=bytes.fromhex(self.result[prefix+'_frame_hex'])
            plain=bytes.fromhex(self.result[prefix+'_plain_hex'])
            encrypted=b''.join(encrypt_block(key,plain[n:n+8]) for n in range(0,len(plain),8))
            self.assertEqual(encrypted,frame[13:])
            self.assertEqual(checksum(frame[11:13]+plain),frame[7])
            self.assertEqual(struct.unpack_from('<I',frame,3)[0],len(frame))

    def test_cpp_incremental_and_rejection_suite(self):
        self.assertEqual(self.result['parser_split_positions'],30)
        for field in ('self_test','unsupported_rejected','malformed_rejected','corruption_flagged'):
            self.assertTrue(self.result[field],field)
        for field in ('native_115_compatibility_verified','account_authentication','network_operations','target_execution','ack_generated'):
            self.assertFalse(self.result[field],field)

if __name__=='__main__':unittest.main(verbosity=2)
