import sys,struct,json
from pathlib import Path
sys.path.insert(0,'tools')
from investigate_contents_guide import Image
im=Image(); targets={0x1404500a0,0x14044ab30}; refs=[]
s=im.sections[b'.text'];lo=s.PointerToRawData;end=lo+s.SizeOfRawData
while True:
 lo=im.data.find(b'\xe8',lo,end)
 if lo<0:break
 va=im.va(lo); target=va+5+struct.unpack_from('<i',im.data,lo+1)[0]
 if target in targets:refs.append({'call':hex(va),'target':hex(target),'bounds':im.containing(va),'asm':im.disasm(im.containing(va)[0],20000) if im.containing(va) else []})
 lo+=1
Path('evidence/options-save-trigger-xrefs.json').write_text(json.dumps(refs,indent=2))
for r in refs:
 print(r['call'],r['target'],r['bounds']);print('\n'.join(x['va']+' '+x['mnemonic']+' '+x['op'] for x in r['asm']))
i=im.data[im.offset(0x14045c6d4)+198]; print('SIDE_EFFECT198',hex(im.base+struct.unpack_from('<I',im.data,im.offset(0x14045c61c)+i*4)[0]))
