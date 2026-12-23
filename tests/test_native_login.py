"""Offline wire guards; original client acceptance is separate evidence."""
import json
from pathlib import Path
import subprocess
import unittest
import tempfile

class NativeLogin(unittest.TestCase):
    def test_entry_layout_candidate(self):
        exe=Path(__file__).resolve().parents[1]/'build/Release/dfo115_native_entry_layout_selftest.exe'
        result=subprocess.run([exe],capture_output=True,timeout=10)
        self.assertEqual(result.returncode,0,result.stderr.decode())
        report=json.loads(result.stdout)
        self.assertEqual(report['select_body_bytes'],240)
        self.assertEqual(report['actor_fixed_bytes'],307)
        self.assertEqual(report['town_body_bytes'],19)
        self.assertFalse(report['native_115_layout_verified'])

    def test_character_layout_candidate(self):
        exe=Path(__file__).resolve().parents[1]/'build/Release/dfo115_native_character_layout_selftest.exe'
        result=subprocess.run([exe],capture_output=True,timeout=10)
        self.assertEqual(result.returncode,0,result.stderr.decode())
        report=json.loads(result.stdout)
        self.assertTrue(report['self_test'])
        self.assertEqual(report['row_fixed_bytes'],111)
        self.assertFalse(report['native_115_layout_verified'])

    def test_real_account_and_session_gates(self):
        exe=Path(__file__).resolve().parents[1]/'build/Release/dfo115_native_auth_selftest.exe'
        with tempfile.TemporaryDirectory(prefix='dfo115-auth-') as temp:
            result=subprocess.run([exe,Path(temp)/'accounts.sqlite'],capture_output=True,timeout=30)
            self.assertEqual(result.returncode,0,result.stderr.decode())
            report=json.loads(result.stdout)
            for key,value in report.items():
                if key!='pbkdf2_rounds':self.assertTrue(value,key)
            self.assertEqual(report['pbkdf2_rounds'],600000)

    def test_native_login_wire(self):
        exe=Path(__file__).resolve().parents[1]/'build/Release/dfo115_native_login_selftest.exe'
        result=subprocess.run([exe],capture_output=True,timeout=15)
        self.assertEqual(result.returncode,0,result.stderr.decode())
        report=json.loads(result.stdout)
        self.assertTrue(report['self_test'])
        self.assertTrue(report['bad_checksum_rejected'])
        self.assertEqual(report['roundtrips'],2540)
        self.assertFalse(report['account_authenticated'])
