"""Pinned read-only legacy Combat constants/fixtures; never executes US100."""
from pathlib import Path
import hashlib
import json
import re

ROOT = Path(__file__).resolve().parents[1]
SOURCE = Path(r'D:\DNF project\service\100服务端\100us\server-us100\internal\game\wire')
PINNED = {
    'combat_cipher.go': 'c1c2ed043a1dfa1ded04c1eee03d35378f1aa78b7fc17166166c650c6a05a4c0',
    'combat_cipher_tables.go': '74155f7ead37cc3495efc2ee2e3f02d7fc5b6cdaa9b0e087a0fe178b65676a09',
    'combat_cipher_test.go': '2d30cf58972373943af54686e652642eea7bb93131c8492b4a4a5cea9951e611',
    'cipher.go': 'd952f18c64d41a6c6f7c6ea3a167ea14059cc7c512816265abb958254b23c166',
    'testdata/native_combat_cipher.json': '7c34c095b274e7201e04ec59b8ccf3697fec1e4aa8d72020f4a1539d665db3d8',
    'testdata/captured_combat.json': 'aaed743d7f566ed3c125e163247eae9c13817cdd8fcac371003ab8457859f9eb',
}

def main():
    files = {}
    for name, digest in PINNED.items():
        data = (SOURCE / name).read_bytes()
        assert hashlib.sha256(data).hexdigest() == digest, name
        files[name] = data
    source = files['combat_cipher_tables.go'].decode('utf-8')
    tables = []
    for i in range(8):
        match = re.search(r'var combatT' + str(i) + r' = \[\.\.\.\]uint64\{(.*?)\}', source, re.S)
        values = [int(h, 16) for h in re.findall(r'0x[0-9a-fA-F]+', match[1])]
        assert len(values) == 256
        tables.append(values)
    header = ['#pragma once', '// Pinned legacy client-derived mathematical tables; see ../third_party/combat/PROVENANCE.json.', '#include <array>', '#include <cstdint>', 'namespace dfo115::combat::detail {', 'inline constexpr std::array<std::array<std::uint64_t,256>,8> tables{{']
    for values in tables:
        header.append('    {{')
        for i in range(0,256,4):
            header.append('        ' + ', '.join(f'0x{x:016x}ULL' for x in values[i:i+4]) + ',')
        header.append('    }},')
    header.extend(['}};', '}'])
    (ROOT / 'src/combat_tables.hpp').write_text('\n'.join(header)+'\n',encoding='utf-8')
    fixture = ROOT / 'tests/fixtures'
    (fixture / 'combat_tables.json').write_text(json.dumps(tables)+'\n',encoding='utf-8')
    for name in ['native_combat_cipher.json','captured_combat.json']:
        (fixture / name).write_bytes(files['testdata/'+name])
    prov = ROOT / 'third_party/combat'
    prov.mkdir(parents=True,exist_ok=True)
    (prov / 'PROVENANCE.json').write_text(json.dumps({
        'status':'legacy-derived interoperability candidate; not independently 115US live verified',
        'source_root':str(SOURCE),'sha256':PINNED,
        'slot':11,'key_offset':262,'key_bytes':16,'block_bytes':8,'transport_alignment':8,
        'transport_padding':'zero round-up to 8; no extra block for already aligned/empty payload; decoder preserves padding',
        'rounds':8,'endianness':'big-endian 64-bit',
        'direction':'encrypt=forward schedule; decrypt=transformed reverse schedule',
        'legacy_native_addresses':{'setup':'146d945d0','encrypt':'146d945c0','decrypt':'146d945a0'},
        'address_scope':'legacy fixture addresses, NOT established 115US addresses',
        'capture':'retained legacy synthetic pattern seed i%127+1; CMD39 checksum; not a fresh capture',
        'safety':'no network, target execution, production key/config/DB read, or US100 writes'
    },indent=2)+'\n',encoding='utf-8')
    print(json.dumps({'success':True,'tables':8,'entries':2048,'source_hashes_verified':len(PINNED)}))

if __name__ == '__main__':
    main()
