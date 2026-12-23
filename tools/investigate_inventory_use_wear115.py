"""Bounded, read-only original115 analysis; never executes target code."""
import argparse,json,struct
from pathlib import Path
from investigate_contents_guide import Image
from capstone import x86_const as X

def rows(xs):
    return [{'va':hex(x.address),'size':x.size,'mnemonic':x.mnemonic,'op':x.op_str} for x in xs]

def main():
    ap=argparse.ArgumentParser();ap.add_argument('--registrations',action='store_true');ap.add_argument('--common',action='store_true');ap.add_argument('--senders',action='store_true');ap.add_argument('--dump',type=lambda x:int(x,0));ap.add_argument('--size',type=lambda x:int(x,0),default=0x1000);ap.add_argument('--tag',default='analysis');a=ap.parse_args();im=Image();out=[]
    if a.dump:
        off=im.offset(a.dump);out=rows(im.md.disasm(im.data[off:off+a.size],a.dump))
    if a.registrations or a.senders:
        s=im.sections[b'.text'];lo=s.PointerToRawData;end=lo+s.SizeOfRawData;cache={}
        targets={0x146e702e0} if a.senders else {0x145a911d0,0x145a91350,0x145a97b50,0x145a96d30}
        while True:
            lo=im.data.find(b'\xe8',lo,end)
            if lo<0:break
            va=im.va(lo);dest=va+5+struct.unpack_from('<i',im.data,lo+1)[0];lo+=1
            if dest not in targets:continue
            b=im.containing(va)
            if not b:continue
            if b not in cache:
                off=im.offset(b[0]);cache[b]=list(im.md.disasm(im.data[off:off+b[1]-b[0]],b[0]))
            asm=cache[b];idx=next((i for i,x in enumerate(asm) if x.address==va),None)
            if idx is None:continue
            recent=asm[max(0,idx-10):idx];id_=None;handler=None
            for x in recent:
                if x.mnemonic=='mov' and x.op_str.startswith('edx, ') and x.operands[1].type==X.X86_OP_IMM:id_=x.operands[1].imm
                if x.mnemonic=='lea' and x.op_str.startswith('edx, [r9 + '):id_=x.operands[1].mem.disp
                if x.mnemonic=='lea' and x.op_str.startswith('r8, [rip '):handler=x.address+x.size+x.operands[1].mem.disp
            if id_ in {14,17,18,19,44,507} or (a.common and id_ is not None and id_<100):
                out.append({'registration':hex(va),'register':hex(dest),'id':id_,'handler':hex(handler) if handler else None,'asm':rows(recent)})
    path=Path('evidence')/('inventory-use-wear-'+a.tag+'.json');path.write_text(json.dumps(out,indent=2));print(path,len(out))
    if a.registrations or a.senders:
        for r in out:print({k:v for k,v in r.items() if k!='asm'})
if __name__=='__main__':main()

