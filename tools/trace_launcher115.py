"""Read-only static literal and instruction evidence for pinned NeopleLauncher 2.1.1.35.

No process launch, network, or source mutation. Literal codec recovered from
VA 0x43ecf0 / accessor 0x43efe0; this is not an account or ticket decoder.
"""
import argparse
import hashlib
import json
from pathlib import Path
import struct

import capstone
import pefile

SHA256 = '40602e7835046342d5d97ed5b159775bafcd19e16ced0a6e9fc80bd0de303a4a'
DEFAULT = Path(r'D:\DNF\client\115US\DFO261006.zip\NeopleLauncher.exe')


class Image:
    def __init__(self, path=DEFAULT):
        self.data = path.read_bytes()
        self.sha256 = hashlib.sha256(self.data).hexdigest()
        if self.sha256 != SHA256:
            raise ValueError('Unrecognized launcher build')
        self.pe = pefile.PE(data=self.data, fast_load=True)
        self.base = self.pe.OPTIONAL_HEADER.ImageBase

    def offset(self, va):
        return self.pe.get_offset_from_rva(va - self.base)

    def literal(self, va):
        o = self.offset(va)
        src = self.data[o:o + 8196]
        if src[0] == 0xa1:
            raw = src[4:src.index(0, 4)]
            codec = 'plain-marked'
        elif src[:2] == b'\x00\x55':
            b = src[1] & 0xfe
            n = ((b << 7) | b) ^ struct.unpack_from('<H', src, 2)[0]
            if not 1 <= n <= 8192 or len(src) < n + 4:
                raise ValueError('Invalid static literal length')
            state = b | 0x9a714ca0
            out = bytearray()
            q = n & ~3
            for i in range(0, q, 4):
                word = struct.unpack_from('<I', src, 4 + i)[0] ^ state
                out += struct.pack('<I', word)
                state = (state * 0x1003f + word) & 0xffffffff
            for i in range(q, n):
                byte = src[4 + i] ^ (state & 255)
                out.append(byte)
                state = (state * 0x107 + byte) & 0xffffffff
            if not out.endswith(b'\0'):
                raise ValueError('Missing literal terminator')
            raw = bytes(out[:-1])
            codec = 'static-xor-feedback'
        else:
            raw = src[:src.index(0)]
            codec = 'plain'
        return {'va': hex(va), 'file_offset': o, 'codec': codec,
                'text': raw.decode('utf-8', 'backslashreplace')}

    def instructions(self, start, end):
        if not start < end or end - start > 0x10000:
            raise ValueError('Bounded disassembly only')
        cs = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
        cs.detail = True
        off = self.offset(start)
        rows = []
        for i in cs.disasm(self.data[off:off + end - start], start):
            row = {'va': hex(i.address), 'bytes': i.bytes.hex(),
                   'instruction': i.mnemonic + ' ' + i.op_str}
            # Literal candidates only in the original read-only data range.
            for operand in i.operands:
                if operand.type == capstone.x86.X86_OP_IMM and 0x48b500 <= operand.imm < 0x492000:
                    try:
                        row['literal_candidate'] = self.literal(operand.imm)
                    except (ValueError, IndexError, pefile.PEFormatError):
                        pass
            rows.append(row)
        return rows


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--literal', action='append', type=lambda s: int(s, 0), default=[])
    p.add_argument('--range', nargs=2, type=lambda s: int(s, 0))
    p.add_argument('--output', type=Path)
    a = p.parse_args()
    im = Image()
    r = {'sha256': im.sha256, 'evidence_type': 'static, not runtime',
         'literals': [im.literal(v) for v in a.literal]}
    if a.range:
        r['instructions'] = im.instructions(*a.range)
    text = json.dumps(r, ensure_ascii=False, indent=2) + '\n'
    if a.output:
        a.output.write_text(text, encoding='utf-8')
    else:
        print(text)


if __name__ == '__main__':
    main()
