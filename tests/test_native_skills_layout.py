"""Independent protobuf cursor for NOTI19; no game, network, or state mutation."""
import json
import os
from pathlib import Path
import struct
import subprocess
import unittest

ROOT=Path(__file__).resolve().parents[1]
BIN=Path(os.environ.get('DFO115_NATIVE_SKILLS_SELFTEST',ROOT/'build/Release/dfo115_native_skills_layout_selftest.exe'))

def fields(data):
    pos=0;out=[]
    def varint():
        nonlocal pos
        value=0
        for shift in range(0,70,7):
            if pos>=len(data):raise ValueError('truncated varint')
            b=data[pos];pos+=1;value|=(b&127)<<shift
            if not b&128:return value
        raise ValueError('oversized varint')
    while pos<len(data):
        tag=varint();number,wire=tag>>3,tag&7
        if not number:raise ValueError('zero tag')
        if wire==0:value=varint()
        elif wire==2:
            n=varint()
            if n>len(data)-pos:raise ValueError('truncated nested')
            value=data[pos:pos+n];pos+=n
        else:raise ValueError('unexpected wire type')
        out.append((number,wire,value))
    return out

class SkillsLayoutTests(unittest.TestCase):
    def test_initial_source_and_two_banks(self):
        p=subprocess.run([str(BIN)],capture_output=True,text=True,check=True)
        result=json.loads(p.stdout);self.assertTrue(result['success'])
        data=bytes.fromhex(result['body_hex'])
        self.assertEqual(len(data),194)
        self.assertEqual(struct.unpack_from('<I',data)[0],len(data)-4)
        top=fields(data[4:]);self.assertEqual([(n,w) for n,w,v in top],[(1,0),(2,2),(2,2)])
        self.assertEqual(top[0][2],1)
        expected=[(179,7),(174,1),(169,1),(46,1),(190,1),(5,1),(511,1),(452,1)]
        for _,_,tree in top[1:]:
            rows=fields(tree)
            self.assertEqual([(n,v) for n,w,v in rows if w==0],[(1,0),(2,0),(4,0)])
            skills=[dict((n,v) for n,w,v in fields(v)) for n,w,v in rows if n==3]
            self.assertEqual([(s[2],s[3]) for s in skills],expected)
            self.assertTrue(all(s[1]==65535 and set(s)=={1,2,3} for s in skills))
        self.assertEqual(top[1][2],top[2][2])
        for cut in [1,3,10,len(data)-1]:
            clipped=data[:cut]
            self.assertTrue(len(clipped)<4 or struct.unpack_from('<I',clipped)[0]!=len(clipped)-4)

    def test_decoder_rejects_truncation(self):
        for bad in [b'\x12\x08\x00',b'\x08\x80',b'\x00',b'\x0d\0\0\0\0']:
            with self.assertRaises(ValueError):fields(bad)

if __name__=='__main__':unittest.main()
