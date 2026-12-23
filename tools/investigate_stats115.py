import sys,struct,json
from pathlib import Path
sys.path.insert(0,'tools');from investigate_contents_guide import Image
im=Image();s=im.sections[b'.text'];lo=s.PointerToRawData;end=lo+s.SizeOfRawData;out=[]
while True:
 lo=im.data.find(b'\xe8',lo,end)
 if lo<0:break
 va=im.va(lo);tar=va+5+struct.unpack_from('<i',im.data,lo+1)[0]
 if tar in (0x145a97b50,0x145a91350):
  # backwards window from known byte, capstone possible boundary mismatch use whole function
  b=im.containing(va)
  if b:
   asm=im.disasm(b[0],va+5-b[0]);j=len(asm)-1
   if j>=0:
    prev=asm[max(0,j-12):]
    if any(x['op'] in ('edx, 2','edx, [r9 + 2]','edx, 0x12','edx, [r9 + 0x12]') for x in prev):
     out.append({'va':hex(va),'target':hex(tar),'asm':prev});print('\n'.join(x['va']+' '+x['mnemonic']+' '+x['op'] for x in prev))
 lo+=1
Path('evidence/stats-noti2-registration.json').write_text(json.dumps(out,indent=2))
