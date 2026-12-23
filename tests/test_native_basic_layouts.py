import json,subprocess,unittest
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
class BasicLayouts(unittest.TestCase):
    def test_stats_layout_cpp(self):
        p=subprocess.run([ROOT/'build/Release/dfo115_native_stats_layout_selftest.exe'],capture_output=True,check=True,timeout=10)
        self.assertIn(b"PASS",p.stdout)
        self.assertFalse(p.stderr)
    def test_inventory_layout_cpp(self):
        p=subprocess.run([ROOT/'build/Release/dfo115_native_inventory_layout_selftest.exe'],capture_output=True,check=True,timeout=10)
        self.assertIn(b"PASS",p.stdout)
        self.assertFalse(p.stderr)
    def test_stats_probe_cpp(self):
        p=subprocess.run([ROOT/'build/Release/dfo115_native_stats_probe_selftest.exe'],capture_output=True,check=True,timeout=10)
        self.assertIn(b"PASS",p.stdout)
        self.assertFalse(p.stderr)
    def test_inventory_move_layout_cpp(self):
        p=subprocess.run([ROOT/'build/Release/dfo115_native_inventory_move_layout_selftest.exe'],capture_output=True,check=True,timeout=10)
        self.assertIn(b"PASS",p.stdout)
        self.assertFalse(p.stderr)
    def test_inventory_use_wear_static_layout_cpp(self):
        p=subprocess.run([ROOT/'build/Release/dfo115_native_inventory_use_layout_selftest.exe'],capture_output=True,check=True,timeout=10)
        self.assertIn(b"PASS",p.stdout)
        self.assertFalse(p.stderr)
    def test_equipment_layout_cpp(self):
        p=subprocess.run([ROOT/'build/Release/dfo115_native_equipment_layout_selftest.exe'],capture_output=True,check=True,timeout=10)
        self.assertIn(b"PASS",p.stdout)
        self.assertFalse(p.stderr)
    def test_item_effects_profile_cpp(self):
        p=subprocess.run([ROOT/'build/Release/dfo115_native_item_effects_selftest.exe'],capture_output=True,check=True,timeout=10)
        self.assertIn(b"PASS",p.stdout)
        self.assertFalse(p.stderr)
    def test_prologue_layout_cpp(self):
        p=subprocess.run([ROOT/'build/Release/dfo115_native_prologue_layout_selftest.exe'],capture_output=True,check=True,timeout=10)
        self.assertIn(b"PASS",p.stdout)
        self.assertFalse(p.stderr)
