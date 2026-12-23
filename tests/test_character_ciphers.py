"""Separate Python arithmetic implementations for retained DFO cipher candidates."""
import json
from pathlib import Path
import re
import struct
import subprocess
import unittest
ROOT=Path(__file__).resolve().parents[1]
MASK=0xffffffff

def rol(v,n):
    v&=MASK;n&=31
    return ((v<<n)|(v>>(32-n)))&MASK

def noekeon_encrypt(key,plain):
    rc=[0x80,0x1b,0x36,0x6c,0xd8,0xab,0x4d,0x9a,0x2f,0x5e,0xbc,0x63,0xc6,0x97,0x35,0x6a,0xd4]
    k=struct.unpack('>4I',key);a=list(struct.unpack('>4I',plain))
    for i in range(17):
        a[0]^=rc[i]
        t=a[0]^a[2];t^=rol(t,8)^rol(t,-8)
        a[1]^=t^k[1];a[3]^=t^k[3]
        t=a[1]^a[3];t^=rol(t,8)^rol(t,-8)
        a[0]^=t^k[0];a[2]^=t^k[2]
        if i==16:break
        a[0]=rol(a[0],1);a[2]=rol(a[2],5);a[3]=rol(a[3],2)
        a[1]^=(~(a[3]|a[2]))&MASK;a[0]^=a[2]&a[1]
        a[0],a[3]=a[3],a[0]
        a[2]^=a[0]^a[1]^a[3]
        a[1]^=(~(a[3]|a[2]))&MASK;a[0]^=a[2]&a[1]
        a[0]=rol(a[0],-1);a[2]=rol(a[2],-5);a[3]=rol(a[3],-2)
    return struct.pack('>4I',*a)

# Public Skipjack substitution table; identical algorithm constant, not key data.
_sbox_text=(ROOT/'src/skipjack.hpp').read_text().split('sbox[256] =',1)[1].split('};',1)[0]
SBOX=bytes(int(x,16) for x in re.findall('0x[0-9a-f]{2}',_sbox_text))
assert len(SBOX)==256

def skipjack_encrypt(key,plain):
    w=list(struct.unpack('>4H',plain))
    for r in range(1,33):
        g1,g2=w[0]>>8,w[0]&255
        off=4*(r-1)
        g3=SBOX[g2^key[off%10]]^g1
        g4=SBOX[g3^key[(off+1)%10]]^g2
        g5=SBOX[g4^key[(off+2)%10]]^g3
        g6=SBOX[g5^key[(off+3)%10]]^g4
        g=(g5<<8)|g6
        if ((r-1)//8)%2==0:w=[g^w[3]^r,g,w[1],w[2]]
        else:w=[w[3],g,w[0]^w[1]^r,w[2]]
    return struct.pack('>4H',*w)

class CharacterCiphers(unittest.TestCase):
    def _cpp(self,algorithm):
        r=subprocess.run([ROOT/f'build/Release/dfo115_{algorithm}_selftest.exe','--self-test'],capture_output=True,timeout=20,check=True)
        result=json.loads(r.stdout);self.assertEqual(result['native_vectors'],3)
        for flag in ('self_test','in_place','exact_spans_enforced'):self.assertTrue(result[flag])
    def _oracle(self,algorithm,encrypt):
        r=subprocess.run([ROOT/f'build/Release/dfo115_{algorithm}_selftest.exe','--vectors'],capture_output=True,timeout=20,check=True)
        matrix=json.loads(r.stdout);self.assertEqual(len(matrix),256)
        fixture=json.loads((ROOT/f'tests/fixtures/{algorithm}_native_vectors.json').read_text())
        for v in matrix+fixture:
            self.assertEqual(encrypt(bytes.fromhex(v['key']),bytes.fromhex(v['plain'])).hex(),v['cipher'])
    def test_skipjack_cpp(self):self._cpp('skipjack')
    def test_noekeon_cpp(self):self._cpp('noekeon')
    def test_skipjack_oracle(self):
        self._oracle('skipjack',skipjack_encrypt)
        # Published standard Skipjack known answer.
        self.assertEqual(skipjack_encrypt(bytes.fromhex('00998877665544332211'),bytes.fromhex('33221100ddccbbaa')).hex(),'2587cae27a12d300')
    def test_noekeon_oracle(self):self._oracle('noekeon',noekeon_encrypt)
if __name__=='__main__':unittest.main(verbosity=2)
