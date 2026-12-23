"""Separate Python arithmetic oracles for DFO Multi2 and XOR32 candidate slots."""
import json
from pathlib import Path
import struct
import subprocess
import unittest
ROOT=Path(__file__).resolve().parents[1]
MASK=0xffffffff

def rol(v,n):
    v&=MASK;n&=31
    return ((v<<n)|(v>>(32-n)))&MASK

def p2(x,k):
    y=(x+k)&MASK;z=(rol(y,1)+y-1)&MASK
    return rol(z,4)^z

def p3(x,k1,k2):
    y=(x+k1)&MASK;z=(rol(y,2)+y+1)&MASK
    a=((rol(z,8)^z)+k2)&MASK;b=(rol(a,1)-a)&MASK
    return rol(b,16)^(b|x)

def p4(x,k):
    y=(x+k)&MASK
    return (rol(y,2)+y+1)&MASK

def m2key(raw):
    system=struct.unpack('>8I',raw[:32]);l,r=struct.unpack('>2I',raw[32:])
    key=[]
    for i in [0,4]:
        r^=l;l^=p2(r,system[i]);key.append(l)
        r^=p3(l,system[i+1],system[i+2]);key.append(r)
        l^=p4(r,system[i+3]);key.extend([l,l^r])
    return key

def multi2_encrypt(key,plain):
    sub=m2key(key);out=[]
    for off in range(0,len(plain),8):
        l,r=struct.unpack_from('>2I',plain,off)
        for n in range(32):
            i=(n%2)*4
            r^=l;l^=p2(r,sub[i]);r^=p3(l,sub[i+1],sub[i+2]);l^=p4(r,sub[i+3])
        out.append(struct.pack('>2I',l,r))
    return b''.join(out)

def xor32_encrypt(key,plain):
    return bytes(v^key[4+i%4] for i,v in enumerate(plain))

class TownCiphers(unittest.TestCase):
    def _cpp(self,algorithm,count):
        r=subprocess.run([ROOT/f'build/Release/dfo115_{algorithm}_selftest.exe','--self-test'],capture_output=True,timeout=20,check=True)
        result=json.loads(r.stdout);self.assertEqual(result['native_vectors'],count)
        for flag in ('self_test','in_place','exact_spans_enforced'):self.assertTrue(result[flag])
    def _oracle(self,algorithm,encrypt):
        r=subprocess.run([ROOT/f'build/Release/dfo115_{algorithm}_selftest.exe','--vectors'],capture_output=True,timeout=20,check=True)
        matrix=json.loads(r.stdout);self.assertEqual(len(matrix),256)
        fixture=json.loads((ROOT/f'tests/fixtures/{algorithm}_native_vectors.json').read_text())
        for v in matrix+fixture:
            self.assertEqual(encrypt(bytes.fromhex(v['key']),bytes.fromhex(v['plain'])).hex(),v['cipher'])
    def test_multi2_cpp(self):self._cpp('multi2',4)
    def test_xor32_cpp(self):self._cpp('xor32',16)
    def test_multi2_oracle(self):
        self._oracle('multi2',multi2_encrypt)
        # Retained upstream actual command433 fixture verifies direction.
        key=bytes((i%127)+1 for i in range(294,334))
        self.assertEqual(multi2_encrypt(key,bytes.fromhex('0601020304050600')).hex(),'d80f6d97c25b9550')
    def test_xor32_oracle(self):self._oracle('xor32',xor32_encrypt)
if __name__=='__main__':unittest.main(verbosity=2)
