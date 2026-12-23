"""Pinned 115US read-only CMD19 evidence extraction; never executes the client."""
import hashlib
import json
import struct
from pathlib import Path
from investigate_contents_guide import Image, CLIENT

EXPECTED = '4cc903fe720a702580b7e10a87bf097278046727e181016e3b0784e56ad57ca0'

def main():
    image = Image()
    digest = hashlib.sha256(image.data).hexdigest()
    if digest != EXPECTED:
        raise SystemExit('Original client fingerprint changed; refuse stale addresses')
    ranges = {
        'ack19_registration': (0x145392aa1, 0x145392ab7),
        'ack19_success_reads': (0x14537410f, 0x1453741df),
        'ack19_same_space_apply': (0x145374702, 0x14537472b),
        'ack19_failure_reads': (0x145375f6c, 0x145375fc0),
        'same_container_sender': (0x145bd6056, 0x145bd6250),
        'slot_swap': (0x145bc18d8, 0x145bc1920),
        'writer_u8': (0x146e718c0, 0x146e718dd),
        'writer_u16': (0x146e71d80, 0x146e71d9e),
        'writer_u32': (0x146e718e0, 0x146e718fd),
        'common_ack_status': (0x145a95a19, 0x145a95aa0),
    }
    evidence = {}
    for name, (lo, hi) in ranges.items():
        off = image.offset(lo)
        evidence[name] = [dict(va=hex(i.address), mnemonic=i.mnemonic,
                              op=i.op_str, bytes=i.bytes.hex())
                          for i in image.md.disasm(image.data[off:off+hi-lo],lo)]
    by_va = {i['va']:i for rows in evidence.values() for i in rows}
    for va, op in [(0x145392ab2,'0x145a96d30'),(0x145bd605e,'0x146e702e0'),
                   (0x145bd612d,'0x146e718e0'),(0x145374722,'0x145bc14c0')]:
        if by_va[hex(va)]['op'] != op:
            raise SystemExit(f'Unexpected instruction at {va:x}')
    logical = struct.pack('<BHII B H III 3B',0,65,1000,0,0,66,0,0,0xffffffff,0,0,0)
    ack = struct.pack('<BBHIBHB',1,0,65,0,0,66,0)
    assert len(logical)==29 and len(ack)==12
    report = dict(client=str(CLIENT), sha256=digest, executed_client=False,
        ack_name=image.literal(0x14a96b250), instructions=evidence,
        synthetic_fixture=dict(request_logical_hex=logical.hex(),
            request_padded_hex=(logical+b'\0'*3).hex(), success_ack_hex=ack.hex()),
        limits=['Cipher route/padding policy derives from existing codec and 100US reference; CMD19 live confirmation pending.',
                'No failure-code mapping asserted; no DB/ownership checks implemented by layout.',
                'No inventory UI operation or client execution performed.'])
    out=Path(__file__).resolve().parents[1]/'evidence'/'inventory-move-native-layout.json'
    out.write_text(json.dumps(report,indent=2),encoding='utf-8')
    print(json.dumps(dict(output=str(out),sha256=digest,request_bytes=len(logical),ack_bytes=len(ack))))

if __name__=='__main__': main()
