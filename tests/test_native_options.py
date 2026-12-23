"""Offline native option layout regressions; no client, socket or database.

The C++ executables print PASS text, not JSON. Save inputs include source-shaped
bytes and transcribed live semantic records, not a complete captured frame:
passing these tests does not verify a live ACK or relogin.
"""
import os
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[1]


class NativeOptions(unittest.TestCase):
    def run_selftest(self, variable, target, expected):
        executable = Path(os.environ.get(variable, ROOT / 'build/Release' / target))
        run = subprocess.run(
            [str(executable), '--self-test'], cwd=ROOT,
            capture_output=True, text=True, timeout=30, check=True,
        )
        self.assertEqual(run.stdout.strip(), expected)
        self.assertEqual(run.stderr.strip(), '')

    def test_original_constructor_and_sparse_preference(self):
        self.run_selftest(
            'DFO115_NATIVE_OPTIONS_LAYOUT_SELFTEST',
            'dfo115_native_options_layout_selftest.exe',
            'native options: original115 constructor fixture, sparse198, NOTI2827 and validation PASS',
        )

    def test_source_shaped_save_request_and_batch_ack(self):
        self.run_selftest(
            'DFO115_NATIVE_OPTIONS_SAVE_SELFTEST',
            'dfo115_native_options_save_selftest.exe',
            'native options save: group1 batch ACK, transcribed21, character scope0 and bounds PASS',
        )


if __name__ == '__main__':
    unittest.main(verbosity=2)
