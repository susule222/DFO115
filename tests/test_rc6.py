"""DFO RC6 candidate: upstream native fixtures and separate Python arithmetic oracle."""
import json
from pathlib import Path
import struct
import subprocess
import unittest
ROOT=Path(__file__).resolve().parents[1]
MASK=(1<<32)-1
def rol(v,n):
    v&=MASK;n&=31
    return ((v<<n)|(v>>(32-n)))&MASK

def schedule(key):
    if len(key)!=60:raise ValueError('60 bytes required')
    words=list(struct.unpack('<8I',key[:32]))
    sub=[(0x63+0xb9*n)&255 for n in range(44)]
    a=b=0
    for step in range(132):
        i,j=step%44,step%8
        a=rol(sub[i]+a+b,3)&255;sub[i]=a
        b=rol(words[j]+a+b,a+b);words[j]=b
    return sub

def encrypt(key,plain):
    s=schedule(key)
    a,b,c,d=struct.unpack('<4I',plain)
    b=(b+s[0])&MASK;d=(d+s[1])&MASK
    for n in range(1,21):
        t,u=rol(b*(2*b+1),5),rol(d*(2*d+1),5)
        a=(rol(a^t,u)+s[n*2])&MASK
        c=(rol(c^u,t)+s[n*2+1])&MASK
        a,b,c,d=b,c,d,a
    return struct.pack('<4I',(a+s[42])&MASK,b,(c+s[43])&MASK,d)

class RC6(unittest.TestCase):
    def test_cpp_native_vectors_and_bounds(self):
        r=subprocess.run([ROOT/'build/Release/dfo115_rc6_selftest.exe','--self-test'],capture_output=True,timeout=20,check=True)
        result=json.loads(r.stdout)
        self.assertEqual(result['native_vectors'],3)
        for field in ('self_test','exact_spans_enforced','in_place','key_tail_ignored'):self.assertTrue(result[field])
    def test_native_fixtures_and_separate_python_oracle(self):
        fixtures=json.loads((ROOT/'tests/fixtures/dfo_rc6_native_vectors.json').read_text())
        r=subprocess.run([ROOT/'build/Release/dfo115_rc6_selftest.exe','--vectors'],capture_output=True,timeout=20,check=True)
        vectors=json.loads(r.stdout);self.assertEqual(len(vectors),256)
        for v in fixtures+vectors:
            self.assertEqual(encrypt(bytes.fromhex(v['key']),bytes.fromhex(v['plain'])).hex(),v['cipher'])
if __name__=='__main__':unittest.main(verbosity=2)
