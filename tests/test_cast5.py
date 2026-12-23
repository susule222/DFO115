"""C++ CAST5 independent OpenSSL-backed oracle; no game execution or network."""
import json
from pathlib import Path
import subprocess
import unittest
ROOT=Path(__file__).resolve().parents[1]
class Cast5(unittest.TestCase):
    def test_cpp_known_answers_and_bounds(self):
        r=subprocess.run([ROOT/'build/Release/dfo115_cast5_selftest.exe','--self-test'],capture_output=True,timeout=20,check=True)
        result=json.loads(r.stdout)
        for field in ('self_test','rfc2144_128bit','exact_spans_enforced','in_place'):
            self.assertTrue(result[field])
        self.assertEqual(result['iterations'],1000)
    def test_independent_openssl_vectors(self):
        try:
            from cryptography.hazmat.decrepit.ciphers.algorithms import CAST5
            from cryptography.hazmat.primitives.ciphers import Cipher,modes
        except ImportError:
            self.skipTest('Independent cryptography/OpenSSL oracle unavailable')
        r=subprocess.run([ROOT/'build/Release/dfo115_cast5_selftest.exe','--vectors'],capture_output=True,timeout=20,check=True)
        vectors=json.loads(r.stdout)
        self.assertEqual(len(vectors),256)
        for v in vectors:
            p=bytes.fromhex(v['plain']);e=bytes.fromhex(v['cipher'])
            cipher=Cipher(CAST5(bytes.fromhex(v['key'])),modes.ECB())
            encrypt=cipher.encryptor();decrypt=cipher.decryptor()
            self.assertEqual(encrypt.update(p)+encrypt.finalize(),e)
            self.assertEqual(decrypt.update(e)+decrypt.finalize(),p)
if __name__=='__main__':unittest.main(verbosity=2)
