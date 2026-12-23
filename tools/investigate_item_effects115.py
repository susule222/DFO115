"""Pinned original115 read-only item-effect investigation. Never executes target."""
import argparse,json,struct
from pathlib import Path
from investigate_contents_guide import Image

def main():
 p=argparse.ArgumentParser();p.add_argument('--dump',type=lambda x:int(x,0));p.add_argument('--size',type=lambda x:int(x,0),default=0x800);p.add_argument('--calls',type=lambda x:int(x,0));p.add_argument('--tag',required=True);a=p.parse_args();im=Image();out={}
 if a.dump:
  b=im.containing(a.dump);off=im.offset(a.dump);end=min(a.dump+a.size,b[1]) if b else a.dump+a.size
  out={'bounds':[hex(x) for x in b] if b else None,'instructions':im.disasm(a.dump,end-a.dump)}
 if a.calls:
  out=[]
  for off in im.find_all(b'\xe8',b'.text'):
   va=im.va(off)
   if va+5+struct.unpack_from('<i',im.data,off+1)[0]==a.calls:
    b=im.containing(va);out.append({'call':hex(va),'bounds':[hex(x) for x in b] if b else None})
 path=Path('evidence')/('item-effects-'+a.tag+'.json');path.write_text(json.dumps(out,indent=2));print(path)
 if a.calls:print(json.dumps(out))
if __name__=='__main__':main()
