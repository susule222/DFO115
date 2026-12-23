"""Read the original version.ini offline; validate before decoding, never rewrite it.

NeopleLauncher 2.1.1.35 static sites: ctor 0x45479a, loader 0x454d4c,
checksum 0x454a40, XOR loop 0x454af0. This is a patch configuration reader,
not an account/session decoder and not a network client.
"""
import argparse
import hashlib
import json
from pathlib import Path
import struct

DEFAULT = Path(r'D:\DNF\client\115US\DFO261006.zip\version.ini')
CODEC_WORD = 0xB8A9C7D2
SELECTED = ('ApplicataionUniqueId', 'BuildInfo', 'ExecuteFileName',
            'LauncherUpdatorFileName', 'InstallPath', 'PackageListFileName',
            'NewServerSelection', 'ServerIP', 'ServerPort', 'SourceURL',
            'ChannelServerIp0_0', 'ChannelServerPort0_0',
            'ChannelServerIp0_1', 'ChannelServerPort0_1',
            'ChannelServerIp0_2', 'ChannelServerPort0_2',
            'ServiceId', 'ScreenMode', 'SiteType', 'UserAge', 'UserSex',
            'isUseMouseSecurity', 'DownloadIndexUrl', 'DownloadIndexProb')


def decode(raw):
    if not 36 < len(raw) <= 1048576 or (len(raw) - 36) % 4:
        raise ValueError('Invalid version.ini size/alignment')
    ciphertext = raw[36:]
    if hashlib.sha256(ciphertext).digest() != raw[:32]:
        raise ValueError('Configuration checksum mismatch')
    salt, = struct.unpack_from('<I', raw, 32)
    word = CODEC_WORD ^ salt
    key = struct.pack('<I', word)
    plaintext = bytes(c ^ key[i % 4] for i, c in enumerate(ciphertext))
    text = plaintext.rstrip(b'\0').decode('utf-8')
    if '\0' in text:
        raise ValueError('Unexpected interior terminator')
    fields = {}
    for line in text.splitlines():
        if not line.strip():
            continue
        name, sep, value = line.partition('=')
        if not sep or not name or name in fields:
            raise ValueError('Invalid or duplicate configuration field')
        fields[name] = value
    return fields, plaintext


def inspect(path):
    raw = path.read_bytes()
    fields, plaintext = decode(raw)
    return {
        'path': str(path.resolve()), 'size': len(raw),
        'sha256': hashlib.sha256(raw).hexdigest(),
        'checksum_matches': True,
        'plaintext_size_with_padding': len(plaintext),
        'plaintext_sha256': hashlib.sha256(plaintext).hexdigest(),
        'field_count': len(fields),
        'selected_fields': {k: fields.get(k) for k in SELECTED},
        'static_code_sites': {'constructor': '0x45479a', 'loader': '0x454d4c',
                              'checksum': '0x454a40', 'xor_loop': '0x454af0'},
        'scope': 'Original local file only. Addresses are historical configuration, not live verification.',
    }


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('path', nargs='?', type=Path, default=DEFAULT)
    p.add_argument('--output', type=Path)
    a = p.parse_args()
    data = json.dumps(inspect(a.path), indent=2, ensure_ascii=False) + '\n'
    if a.output:
        with a.output.open('x', encoding='utf-8') as f:
            f.write(data)
    else:
        print(data)
