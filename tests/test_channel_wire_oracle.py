"""Independent AES/zlib oracle for the standalone C++ candidate transport test.

Consumes only lab self-test output; does not access a client, account, or server.
"""
import argparse
import json
from pathlib import Path
import zlib

from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes


def verify(path):
    data = json.loads(path.read_text(encoding='utf-8-sig'))
    assert data['self_test'] is True and data['target_execution'] is False
    assert data['candidate_only'] is True and data['split_positions'] == 66
    assert bytes.fromhex(data['nist_cipher_hex']) == bytes.fromhex('69c4e0d86a7b0430d8cdb78070b4c55a')
    raw = bytes.fromhex(data['lab_id10_response_hex'])
    assert raw[0:2] == b'\x01\x0a' and raw[6:11] == b'\0\0\0\0\x01'
    assert int.from_bytes(raw[2:6], 'little') == len(raw)
    compressed_cipher = zlib.decompress(raw[11:])
    key_ascii = data['lab_key_ascii32'].encode('ascii')
    decrypt = Cipher(algorithms.AES(key_ascii[:16]), modes.ECB()).decryptor()
    plain = decrypt.update(compressed_cipher) + decrypt.finalize()
    expected = bytes.fromhex(data['lab_plain_hex'])
    assert plain == expected + b'\0' * (-len(expected) % 16)
    assert zlib.decompress(bytes.fromhex(data['empty_zlib_hex'])) == b''
    assert zlib.decompress(bytes.fromhex(data['large_zlib_hex'])) == b'Z' * 70000
    return {'independent_oracle': True, 'cryptography_aes128_ecb': True,
            'stdlib_zlib_empty_and_multiblock': True, 'zero_padding': True,
            'response_header': True, 'production_data': False,
            'target_execution': False, 'native_client_acceptance': 'not established by this test'}


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('json', type=Path)
    args = parser.parse_args()
    print(json.dumps(verify(args.json), indent=2))
