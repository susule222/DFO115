"""PVF-backed DISPLAY fixture only. No database access, item grant or client run."""
import json
import re
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
EVIDENCE = ROOT / 'evidence'

def entry(name):
    return json.loads((EVIDENCE / name).read_text(encoding='utf-8-sig'))['selected']

def section(text, tag):
    match = re.search(r'^\[' + re.escape(tag) + r'\]\s*\n(.*?)(?=^\[|\Z)',
                      text.replace('\r', ''), re.M | re.S)
    if not match:
        raise AssertionError('Missing PVF tag ' + tag)
    return match.group(1).strip()

equipment = entry('pvf-inventory-equipment-10400.json')
stackable = entry('pvf-inventory-stackable-1000.json')
eq_list = entry('pvf-inventory-equipment-list.json')
stk_list = entry('pvf-inventory-stackable-list.json')
assert '10400\t`' + equipment['path'] + '`' in eq_list['text']
assert '1000\t`' + stackable['path'] + '`' in stk_list['text']
for item in [equipment, stackable]:
    assert section(item['text'], 'minimum level') == '1'
    assert section(item['text'], 'usable job') == '`[all]`'
    assert section(item['text'], 'attach type') == '`[free]`'
assert section(equipment['text'], 'durability') == '60'
assert '`[coat]`' in section(equipment['text'], 'equipment type')
assert section(stackable['text'], 'stack limit') == '1000'
assert '`[waste]`' in section(stackable['text'], 'stackable type')

# Ordinary stackable candidate at the first consumable slot, with quantity1.
# No synthetic template and no assumption that it is an official birth reward.
row = bytearray(181)
struct.pack_into('<HII', row, 0, 65, 1000, 1)
body = struct.pack('<BHH', 0, 0, 1) + row
assert len(body) == 186 and body[:15].hex() == '00000001004100e803000001000000'
gear_row = bytearray(181)
struct.pack_into('<HII', gear_row, 0, 9, 10400, 0)
struct.pack_into('<H', gear_row, 11, 60)
dual_body = struct.pack('<BHH', 0, 0, 2) + gear_row + row
assert len(dual_body) == 367 and dual_body[15] == 0 and dual_body[16:18] == b'\x3c\x00'
result = dict(
    build='2.38.8.22', purpose='local test display candidate, not official birth equipment',
    executed_client=False, modified_database=False,
    template_1000=dict(path=stackable['path'], sha256=stackable['sha256'],
        minimum_level=1, usable_job='all', attach_type='free', stack_limit=1000,
        slot=65, quantity=1, durability=0, row_bytes=181, body_bytes=len(body),
        noti13_body_hex=body.hex(), localized_name='unresolved new:8 string reference'),
    template_10400=dict(path=equipment['path'], sha256=equipment['sha256'],
        minimum_level=1, usable_job='all', attach_type='free', equipment_type='coat',
        equipment_type_number=15, durability=60, slot=9,
        data_field=0, data_grade='bounded unenhanced ordinary-equipment display candidate, not final attribute semantics',
        upgrade_byte=0, row_bytes=181,
        localized_name='unresolved new:8 string reference'),
    dual_display_candidate=dict(row_count=2,body_bytes=len(dual_body),
        noti13_body_hex=dual_body.hex(), multi2_padded_bytes=368,server_frame_bytes=384),
    currency_mapping=dict(template=0,path='stackable/gold.stk',slot=0,
        source='list/stackable.lst + original constructor 0x145bc5d2c..0x145bc5d3d'),
    boundary='Wire layout verified statically only. Display, tooltip and item-use require isolated client tests.')
(EVIDENCE / 'inventory115-pvf-candidate-fixtures.json').write_text(
    json.dumps(result,indent=2)+'\n', encoding='utf-8')
print('PASS: current PVF identity/type/level/stack checks; 186-byte display fixture; no grant')
