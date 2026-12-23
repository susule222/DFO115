"""Compare emitted wire units against independently retained original115 PVF."""
import json,struct,subprocess,unittest
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
class NativeBaseline(unittest.TestCase):
    def test_pvf_bound_level1(self):
        src=json.loads((ROOT/'evidence/native-basic-swordman-source.json').read_text(encoding='utf8'))
        p=subprocess.run([ROOT/'build/Release/dfo115_native_baseline_selftest.exe'],capture_output=True,check=True,timeout=10)
        got=json.loads(p.stdout);self.assertEqual(got['source_sha256'],src['entry_sha256'].lower())
        b=bytes.fromhex(got['packed_hex']);a=src['attributes'];self.assertEqual(len(b),91)
        self.assertEqual(struct.unpack_from('<II',b),(round(a['hp max']*10),round(a['mp max']*10)))
        self.assertEqual(struct.unpack_from('<4H',b,8),tuple(round(a[k]*10) for k in ('physical attack','physical defense','magical attack','magical defense')))
        self.assertEqual(struct.unpack_from('<4h',b,16),(0,0,round(a['dark resistance']*10),round(a['light resistance']*10)))
        self.assertEqual(b[86],100)
        self.assertEqual(got['skills'],[[i,r,65535] for i,r,c in src['initial_skill_triples']])
