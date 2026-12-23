import json
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]

class NativeTown(unittest.TestCase):
    def test_store_migration_ownership_and_restart(self):
        with tempfile.TemporaryDirectory(prefix='dfo115-town-') as temp:
            p=subprocess.run([ROOT/'build/Release/dfo115_native_store_selftest.exe',Path(temp)/'test.sqlite'],capture_output=True,timeout=30)
            self.assertEqual(p.returncode,0,p.stderr.decode())
            for k,v in json.loads(p.stdout).items(): self.assertTrue(v,k)

    def test_strict_candidate_decoders(self):
        p=subprocess.run([ROOT/'build/Release/dfo115_native_town_layout_selftest.exe'],capture_output=True,timeout=10)
        self.assertEqual(p.returncode,0,p.stderr.decode())
        self.assertTrue(json.loads(p.stdout)['self_test'])
