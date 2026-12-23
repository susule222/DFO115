"""Independent byte-state oracle for legacy Combat; no live target/network.

C++ uses uint64 lookup/XOR; Python uses eight byte columns and XOR reduction.
Both use pinned native constants, independently checked against retained native
vectors and a captured frame checksum. Not proof of 115US guide semantics.
"""
import functools
import json
import operator
import os
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[1]
FIX = ROOT / 'tests/fixtures'
BIN = Path(os.environ.get('DFO115_COMBAT_SELFTEST',ROOT/'build/Release/dfo115_combat_selftest.exe'))
TABLES = [[v.to_bytes(8,'big') for v in row] for row in json.loads((FIX/'combat_tables.json').read_text())]
SBOX = bytes(v[-1] for v in TABLES[7])

def xor(*rows):
    return bytes(functools.reduce(operator.xor,col) for col in zip(*rows))

def mix(state):
    return xor(*(TABLES[i][b] for i,b in enumerate(state)))

def sub(state):
    return bytes(SBOX[b] for b in state)

class Oracle:
    def __init__(self,key):
        if len(key)!=16: raise ValueError('key16 required')
        prev,curr=key[:8],key[8:]
        self.forward=[]
        for r in range(9):
            prev,curr=curr,xor(mix(curr),prev,SBOX[r*8:r*8+8])
            self.forward.append(curr)
        self.reverse=[self.forward[-1]]+[mix(sub(k)) for k in self.forward[-2:0:-1]]+[self.forward[0]]

    def block(self,data,decrypt=False):
        if len(data)!=8:raise ValueError('block8 required')
        schedule=self.reverse if decrypt else self.forward
        state=xor(data,schedule[0])
        for key in schedule[1:-1]:state=xor(mix(state),key)
        return xor(sub(state),schedule[-1])

    def payload(self,data,decrypt=False):
        if decrypt:
            if len(data)%8:raise ValueError('alignment8 required')
        else:data+=b'\0'*((-len(data))%8)
        return b''.join(self.block(data[i:i+8],decrypt) for i in range(0,len(data),8))

def checksum(data):
    crc=0xffffffff
    for b in data:
        crc^=b
        for _ in range(8):crc=(crc>>1)^(0x4db89129 if crc&1 else 0)
    crc^=0xffffffff
    return (crc^(crc>>8)^(crc>>16)^(crc>>24)^0x18)&255

class CombatTests(unittest.TestCase):
    def test_native_vectors(self):
        for row in json.loads((FIX/'native_combat_cipher.json').read_text()):
            c=Oracle(bytes.fromhex(row['key']))
            plain,cipher=bytes.fromhex(row['plain']),bytes.fromhex(row['cipher'])
            self.assertEqual(c.payload(plain),cipher)
            self.assertEqual(c.payload(cipher,True),plain)

    def test_captured_direction_checksum(self):
        row=json.loads((FIX/'captured_combat.json').read_text())
        frame=bytes.fromhex(row['cipher_frame'])
        self.assertEqual(int.from_bytes(frame[1:3],'little'),39)
        self.assertEqual(int.from_bytes(frame[3:7],'little'),len(frame))
        seed=bytes(i%127+1 for i in range(1024))
        c=Oracle(seed[262:278])
        plain=c.payload(frame[13:],True)
        self.assertEqual(plain.hex(),row['plain_hex'])
        self.assertEqual(checksum(frame[11:13]+plain),frame[7])
        self.assertNotEqual(c.payload(frame[13:]),plain)
        damaged=bytearray(plain);damaged[0]^=1
        self.assertNotEqual(checksum(frame[11:13]+damaged),frame[7])

    def test_alignment_and_rejection(self):
        c=Oracle(bytes(range(16)))
        for n in range(34):
            data=bytes(range(n));padded=data+b'\0'*((-n)%8)
            self.assertEqual(len(c.payload(data)),((n+7)//8)*8)
            self.assertEqual(c.payload(c.payload(data),True),padded)
            if n%8:
                with self.assertRaises(ValueError):c.payload(data,True)
        self.assertEqual(len(c.payload(bytes(8))),8) # decisively not 16-byte padding
        for n in [0,1,15,17,32]:
            with self.assertRaises(ValueError):Oracle(bytes(n))

    def test_cpp_differential(self):
        result=subprocess.run([str(BIN),'--vectors'],capture_output=True,text=True,check=True)
        rows=json.loads(result.stdout)
        self.assertTrue(rows['success'])
        self.assertEqual(rows['alignment'],8)
        self.assertEqual(len(rows['vectors']),64)
        for row in rows['vectors']:
            c=Oracle(bytes.fromhex(row['key']))
            plain,cipher=bytes.fromhex(row['plain']),bytes.fromhex(row['cipher'])
            self.assertEqual(c.block(plain),cipher)
            self.assertEqual(c.block(cipher,True),plain)

if __name__=='__main__':unittest.main()
