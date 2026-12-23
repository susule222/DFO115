"""Offline Twofish C++ standard vectors plus independent installed Libgcrypt oracle."""
import ctypes as C
import json
import os
from pathlib import Path
import subprocess
import unittest
ROOT=Path(__file__).resolve().parents[1]
GCRYPT=Path(r'E:\Wireshark\libgcrypt-20.dll')

class GcryptOracle:
    def __init__(self):
        with os.add_dll_directory(str(GCRYPT.parent)):self.lib=C.CDLL(str(GCRYPT))
        lib=self.lib
        lib.gcry_check_version.argtypes=[C.c_char_p];lib.gcry_check_version.restype=C.c_char_p
        self.version=lib.gcry_check_version(None).decode('ascii')
        lib.gcry_cipher_map_name.argtypes=[C.c_char_p];lib.gcry_cipher_map_name.restype=C.c_int
        self.algorithm=lib.gcry_cipher_map_name(b'TWOFISH')
        if not self.algorithm:raise RuntimeError('Libgcrypt Twofish unavailable')
        lib.gcry_cipher_open.argtypes=[C.POINTER(C.c_void_p),C.c_int,C.c_int,C.c_uint];lib.gcry_cipher_open.restype=C.c_uint
        lib.gcry_cipher_setkey.argtypes=[C.c_void_p,C.c_void_p,C.c_size_t];lib.gcry_cipher_setkey.restype=C.c_uint
        for name in ('gcry_cipher_encrypt','gcry_cipher_decrypt'):
            fn=getattr(lib,name);fn.argtypes=[C.c_void_p,C.c_void_p,C.c_size_t,C.c_void_p,C.c_size_t];fn.restype=C.c_uint
        lib.gcry_cipher_close.argtypes=[C.c_void_p];lib.gcry_cipher_close.restype=None
    def block(self,key,input,decrypt=False):
        if len(key)!=32 or len(input)!=16:raise ValueError('oracle exact sizes')
        handle=C.c_void_p()
        if self.lib.gcry_cipher_open(C.byref(handle),self.algorithm,1,0):raise RuntimeError('gcrypt ECB open failed')
        try:
            k=C.create_string_buffer(key);source=C.create_string_buffer(input);out=C.create_string_buffer(16)
            if self.lib.gcry_cipher_setkey(handle,k,32):raise RuntimeError('gcrypt key failed')
            fn=self.lib.gcry_cipher_decrypt if decrypt else self.lib.gcry_cipher_encrypt
            if fn(handle,out,16,source,16):raise RuntimeError('gcrypt block operation failed')
            return out.raw
        finally:self.lib.gcry_cipher_close(handle)

class Twofish(unittest.TestCase):
    def test_cpp_standard_vectors_and_bounds(self):
        r=subprocess.run([ROOT/'build/Release/dfo115_twofish_selftest.exe','--self-test'],capture_output=True,timeout=20,check=True)
        result=json.loads(r.stdout);self.assertEqual(result['standard_vectors'],2)
        for flag in ('self_test','in_place','exact_spans_enforced'):self.assertTrue(result[flag])
    @unittest.skipUnless(GCRYPT.is_file(),'independent installed Libgcrypt oracle unavailable')
    def test_independent_libgcrypt(self):
        oracle=GcryptOracle()
        self.assertEqual(oracle.block(bytes(32),bytes(16)).hex(),'57ff739d4dc92c1bd7fc01700cc8216f')
        r=subprocess.run([ROOT/'build/Release/dfo115_twofish_selftest.exe','--vectors'],capture_output=True,timeout=20,check=True)
        matrix=json.loads(r.stdout);self.assertEqual(len(matrix),256)
        fixture=json.loads((ROOT/'tests/fixtures/twofish_standard_vectors.json').read_text())
        for v in matrix+fixture:
            k,p,e=(bytes.fromhex(v[n]) for n in ('key','plain','cipher'))
            self.assertEqual(oracle.block(k,p),e)
            self.assertEqual(oracle.block(k,e,True),p)
if __name__=='__main__':unittest.main(verbosity=2)
