"""Bounded, read-only original 2.38.8.22 first-room protocol evidence.

Never executes the client, calls target functions, or opens process memory.
Output contains original bytes, instructions and explicit address ranges.
Ranges deliberately cross chained .pdata fragments where needed.
"""
import hashlib
import json
from pathlib import Path
from investigate_contents_guide import Image

RANGES = {
    "noti27": (0x1453F3D90, 0x1453F4E50),
    "noti28": (0x14539D210, 0x14539E94E),
    "noti29": (0x1453A7920, 0x1453A94C3),
    "ack15_success_branch": (0x145342CE0, 0x145342CE8),
    "ack15_return": (0x145343567, 0x145343568),
    "ack16": (0x145337610, 0x145337775),
    "ack16_party_helper": (0x14596E260, 0x14596E2D0),
    "ack37": (0x145335570, 0x145335724),
    "cmd37_sender": (0x14586DB80, 0x14586DBBD),
    "cmd_u32_writer": (0x146E718E0, 0x146E71910),
    "entry_module_getter": (0x145A9D6F0, 0x145A9D73A),
    "module_table_getter": (0x145A9D8A0, 0x145A9D8B4),
    "global_mode_setter": (0x145AA9160, 0x145AA9630),
    "pending_module_and_stage_getters": (0x146E2F9A0, 0x146E2FA03),
    "ordinary_module_vtable_stage_getter": (0x144FC7450, 0x144FC7458),
    "choose_module_from_dungeon": (0x146E4C240, 0x146E4C6A7),
    "attach_pending_stage": (0x146E52BF0, 0x146E52CA4),
    "arm_first_map_load": (0x146E51070, 0x146E511A8),
    "raw18_converter": (0x145F9A0D0, 0x145F9A150),
    "normal_room_getter": (0x145C23A50, 0x145C23AE0),
    "monster_runtime_row_ctor": (0x145C01D80, 0x145C01E59),
    "native_pvf_monster_to_runtime_rows": (0x145A84914, 0x145A84AE6),
}

def main():
    im = Image()
    result = {
        "source": str(Path(im.file.name).resolve()),
        "sha256": hashlib.sha256(im.data).hexdigest(),
        "image_base": hex(im.base),
        "method": "Read-only PE bytes decoded using Capstone; no target execution",
        "ranges": {},
    }
    for name, (start, end) in RANGES.items():
        off = im.offset(start)
        result["ranges"][name] = {
            "start": hex(start), "end_exclusive": hex(end),
            "instructions": [
                {"va": hex(i.address), "mnemonic": i.mnemonic,
                 "operand": i.op_str, "bytes": i.bytes.hex()}
                for i in im.md.disasm(im.data[off:off+end-start], start)
            ],
        }
    out = Path(__file__).resolve().parents[1] / "evidence/prologue115-first-room-source.json"
    out.write_text(json.dumps(result, ensure_ascii=True, indent=2), encoding="utf-8")
    print(out)
    print(result["sha256"])

if __name__ == "__main__":
    main()
