"""Read-only original PE instruction checks; does not execute or patch DFO.exe."""
import hashlib
import json
from pathlib import Path
from investigate_contents_guide import Image, CLIENT

EXPECTED_SHA256 = '4cc903fe720a702580b7e10a87bf097278046727e181016e3b0784e56ad57ca0'
image = Image()
digest = hashlib.sha256(image.data).hexdigest()
if digest != EXPECTED_SHA256:
    raise SystemExit('Original executable identity differs; refusing stale address assertions')

# Small static checks directly against pinned PE, independent of C++ serializer.
checks = [
    (0x1453c62d6, 'call', '0x146f9ad60', 'space:u8'),
    (0x1453c64e4, 'call', '0x146f9bc90', 'space0 expanded_slots:u16'),
    (0x1453c64ed, 'shr', 'ebx, 3', 'expanded rows = expanded slots / 8'),
    (0x1453c6656, 'call', '0x146f9bc90', 'row_count:u16'),
    (0x1453c6660, 'call', '0x145b02bb0', 'space container resolver'),
    (0x1453c6682, 'je', '0x1453c7c01', 'null container skips records'),
    (0x1453c69ca, 'mov', 'edx, 0xb5', 'ordinary record size 181'),
    (0x1453c69d6, 'call', '0x146f9af50', 'bounded raw record reader'),
    (0x1453c6a0b, 'movsx', 'eax, word ptr [rbp + 0xd0]', 'signed slot:u16 at row+0'),
    (0x1453c7919, 'mov', 'ecx, dword ptr [rbp + 0xd2]', 'template:u32 at row+2'),
]
verified = []
for va, mnemonic, operands, interpretation in checks:
    actual = image.disasm(va, limit=15)[0]
    if (actual['mnemonic'], actual['op']) != (mnemonic, operands):
        raise AssertionError((hex(va), actual, mnemonic, operands))
    verified.append(dict(va=hex(va), instruction=f'{mnemonic} {operands}',
                         interpretation=interpretation, bytes=actual['bytes']))
result = dict(source=str(CLIENT), sha256=digest, checks=verified,
              empty_space0_plaintext='0000000000', record_bytes=181,
              evidence_grade='static original parser only; no client execution')
out = Path(__file__).resolve().parents[1] / 'evidence/inventory115-layout-verification.json'
out.write_text(json.dumps(result, indent=2)+'\n', encoding='utf-8')
print(json.dumps(dict(verified=len(verified), sha256=digest, output=str(out))))
