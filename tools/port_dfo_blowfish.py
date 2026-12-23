"""Copy only pinned mathematical constants/test fixtures from read-only US100.

No target execution, production configuration, keys or databases are accessed.
Writes only named 115US files below. The cipher implementation is maintained
separately in src/dfo_blowfish.hpp, not generated from source text.
"""
from pathlib import Path
import hashlib
import json
import re

ROOT = Path(__file__).resolve().parents[1]
SOURCE = Path(r'D:\DNF project\service\100服务端\100us\server-us100\internal\game\wire')
PINNED = {
    'blowfish.go': 'e7380cd8ee96694cdf4778133f660f387a5b4584887f6ca463afaef21acc0b64',
    'blowfish_constants.go': 'ba056e97677592bcc3d8af1deb49df5ae7b984528ff292c7df606cb13d5c6817',
    'LICENSE.blowfish': 'cfafa52502a751f278b6da9566fa8ec1f1dfaea516283ab56acbb7838f87384a',
    'cipher.go': 'd952f18c64d41a6c6f7c6ea3a167ea14059cc7c512816265abb958254b23c166',
    'testdata/native_world_ciphers.json': '356e864bb0e02467e1615648a932d14b63a17c3d2a027cb80c59b2a7fc408954',
}


def main():
    files = {}
    for name, expected in PINNED.items():
        data = (SOURCE / name).read_bytes()
        if hashlib.sha256(data).hexdigest() != expected:
            raise ValueError(f'pinned source changed: {name}')
        files[name] = data
    text = files['blowfish_constants.go'].decode('utf-8')
    tables = {}
    for name, count in [('P', 18), ('S0', 256), ('S1', 256), ('S2', 256), ('S3', 256)]:
        match = re.search(r'var blowfishPi' + name + r' = \[' + str(count) + r'\]uint32\{(.*?)\}', text, re.S)
        if not match:
            raise ValueError(f'missing table {name}')
        values = [int(h, 16) for h in re.findall(r'0x[0-9a-fA-F]+', match[1])]
        if len(values) != count:
            raise ValueError(f'wrong table count {name}')
        tables[name] = values
    header = ['#pragma once', '// Copyright 2010 The Go Authors. All rights reserved.',
              '// BSD-3-Clause terms retained in ../third_party/dfo-blowfish/LICENSE.blowfish.',
              '// Pi constants copied from the pinned user-supplied Go source; see PROVENANCE.json.',
              '#include <array>', '#include <cstdint>', 'namespace dfo115::blowfish::detail {']
    for name, values in tables.items():
        header.append(f'inline constexpr std::array<std::uint32_t, {len(values)}> pi_{name}{{')
        for i in range(0, len(values), 6):
            header.append('    ' + ', '.join(f'0x{x:08x}u' for x in values[i:i+6]) + ',')
        header.append('};')
    header.append('}')
    (ROOT / 'src/dfo_blowfish_tables.hpp').write_text('\n'.join(header) + '\n', encoding='utf-8')
    fixtures = ROOT / 'tests/fixtures'
    fixtures.mkdir(exist_ok=True)
    vectors = [x for x in json.loads(files['testdata/native_world_ciphers.json']) if x['algorithm'] == 'blowfish']
    assert len(vectors) == 3
    (fixtures / 'dfo_blowfish_native_vectors.json').write_text(json.dumps(vectors, indent=2) + '\n', encoding='utf-8')
    (fixtures / 'dfo_blowfish_pi_tables.json').write_text(json.dumps(tables, indent=2) + '\n', encoding='utf-8')
    out = ROOT / 'third_party/dfo-blowfish'
    out.mkdir(exist_ok=True, parents=True)
    (out / 'LICENSE.blowfish').write_bytes(files['LICENSE.blowfish'])
    provenance = {
        'source_root_read_only': str(SOURCE), 'source_sha256': PINNED,
        'algorithm_source': 'blowfish.go:8-76', 'constant_source': 'blowfish_constants.go:1-200',
        'slot_source': 'cipher.go:12-25,51-53', 'slot': 7, 'key_offset': 166,
        'key_bytes': 56, 'block_bytes': 8, 'alignment': 8,
        'variant': 'XOR all 18 P entries with cyclic key; expand only P[0:10] and S0..S3[0:128]; standard 16-round BE block transform',
        'not_standard_blowfish': True, 'source_native_setup_sites': ['146d90f70', '146d90fb0'],
        'source_native_encrypt_site': '146d91bf0', 'source_native_decrypt_site': '146d91450',
        'retained_legacy_native_vector_groups': 3, 'retained_legacy_native_blocks': 9,
        'constant_license': 'BSD-3-Clause; retained LICENSE.blowfish',
        'cipher_implementation': 'C++ adaptation of user-supplied variant; no production material',
        'network_operations': False, '100us_execution': False, '100us_modification': False,
        'native_115_compatibility_verified': False,
    }
    (out / 'PROVENANCE.json').write_text(json.dumps(provenance, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    print(json.dumps({'tables': len(tables), 'constant_words': sum(map(len, tables.values())),
                      'native_vector_groups': len(vectors), 'source_unchanged': True}))


if __name__ == '__main__':
    main()
