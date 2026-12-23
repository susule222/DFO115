"""Regression for fixed-build, offline launcher literal analysis. Never launches DFO."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
from trace_launcher115 import Image, SHA256


class LauncherStatic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.image = Image()

    def test_pinned_identity(self):
        self.assertEqual(self.image.sha256, SHA256)

    def test_launch_field_keys(self):
        for va, expected in {
            0x48e118:'ApplicataionUniqueId', 0x48e15c:'BuildInfo',
            0x48e3b4:'ChannelServerIp0_', 0x48e3d0:'ChannelServerPort0_',
            0x48e438:'?', 0x48e444:' --graphics-api=dx9',
        }.items():
            self.assertEqual(self.image.literal(va)['text'],expected)

    def test_updater_is_not_game(self):
        self.assertEqual(self.image.literal(0x48e474)['text'],'LauncherUpdatorFileName')
        self.assertEqual(self.image.literal(0x48d950)['text'],'ExecuteFileName')
        self.assertEqual(self.image.literal(0x48de50)['text'],'DFO.exe')

    def test_read_only_download_literals(self):
        self.assertEqual(self.image.literal(0x48f7dc)['text'],'http://download.dfoneople.com/Patch/')
        self.assertEqual(self.image.literal(0x48f808)['text'],'version.ini')

    def test_static_call_sites_not_runtime_claims(self):
        instructions=self.image.instructions(0x41ec80,0x41ef7b)
        by_va={i['va']:i for i in instructions}
        self.assertEqual(by_va['0x41ecd1']['instruction'],'call 0x423220')
        self.assertEqual(by_va['0x41ee16']['instruction'],'call 0x455410')


if __name__=='__main__':
    unittest.main(verbosity=2)
