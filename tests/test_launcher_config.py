import hashlib
import struct
import unittest

from tools.read_launcher115_config import CODEC_WORD, decode


def fixture(text):
    p = text.encode('utf-8')
    p += b'\0' * ((-len(p)) % 4)
    salt = 0x12345678
    key = struct.pack('<I', CODEC_WORD ^ salt)
    c = bytes(x ^ key[i % 4] for i, x in enumerate(p))
    return hashlib.sha256(c).digest() + struct.pack('<I', salt) + c


class ConfigReaderTests(unittest.TestCase):
    def test_synthetic_round_trip(self):
        f, _ = decode(fixture('BuildInfo=2\nSourceURL=http://127.0.0.1/\n'))
        self.assertEqual(f['BuildInfo'], '2')
        self.assertEqual(f['SourceURL'], 'http://127.0.0.1/')

    def test_corruption_rejected(self):
        b = bytearray(fixture('BuildInfo=2\n'))
        b[-1] ^= 1
        with self.assertRaisesRegex(ValueError, 'checksum'):
            decode(bytes(b))

    def test_bad_lengths_rejected(self):
        for b in (b'', b'\0' * 36, b'\0' * 39):
            with self.assertRaisesRegex(ValueError, 'size/alignment'):
                decode(b)

    def test_duplicate_key_rejected(self):
        with self.assertRaisesRegex(ValueError, 'duplicate'):
            decode(fixture('BuildInfo=2\nBuildInfo=3\n'))


if __name__ == '__main__':
    unittest.main()
