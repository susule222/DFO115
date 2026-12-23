"""Read-only PE RTTI/vtable and bounded disassembly investigation. No execution."""
import argparse
import bisect
import json
import mmap
import re
import struct
from pathlib import Path
import capstone
import pefile

CLIENT = Path(r'D:\DNF\client\115US\DFO261006.zip\DFO.exe')

class Image:
    def __init__(self):
        self.pe = pefile.PE(str(CLIENT), fast_load=True)
        self.base = self.pe.OPTIONAL_HEADER.ImageBase
        self.file = CLIENT.open('rb')
        self.data = mmap.mmap(self.file.fileno(), 0, access=mmap.ACCESS_READ)
        self.sections = {s.Name.rstrip(b'\0'): s for s in self.pe.sections}
        pdata = self.sections[b'.pdata']
        self.funcs = sorted((a,b,c) for a,b,c in struct.iter_unpack('<III',self.data[pdata.PointerToRawData:pdata.PointerToRawData+pdata.Misc_VirtualSize]) if a and b>a)
        self.starts = [a for a,b,c in self.funcs]
        self.md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
        self.md.detail = True

    def literal(self, va, unit=2):
        """Static reimplementation of 146f86790/146f86450; never runs target."""
        o=self.offset(va); h=self.data[o:o+4]
        if struct.unpack_from('<H',h)[0]==0x2ca1:
            raw=self.data[o+4:o+2052]
            if unit==2:
                end=next((i for i in range(0,len(raw)-1,2) if raw[i:i+2]==b'\0\0'),len(raw))
            else:end=raw.find(b'\0')
            raw=raw[:end]
        else:
            c=h[1]&0xfe;key=c|0x9a714ca0
            n=(((c<<7)|c)^struct.unpack_from('<H',h,2)[0])*unit
            if n<0 or n>8192:raise ValueError('invalid string length')
            raw=bytearray();i=0
            while i+4<=n:
                v=struct.unpack_from('<I',self.data,o+4+i)[0]^key
                raw.extend(struct.pack('<I',v));key=(key*0x1003f+v)&0xffffffff;i+=4
            while i<n:
                v=self.data[o+4+i]^(key&255);raw.append(v);key=(key*0x107+v)&0xffffffff;i+=1
        return bytes(raw).decode('utf-16le' if unit==2 else 'utf-8',errors='replace').rstrip('\0')

    def offset(self, va):
        return self.pe.get_offset_from_rva(va-self.base)

    def va(self, offset):
        return self.base+self.pe.get_rva_from_offset(offset)

    def find_all(self, needle, section=None):
        lo,hi = 0,len(self.data)
        if section:
            s=self.sections[section];lo=s.PointerToRawData;hi=lo+s.SizeOfRawData
        while True:
            lo=self.data.find(needle,lo,hi)
            if lo<0:return
            yield lo
            lo+=1

    def containing(self, va):
        rva=va-self.base;i=bisect.bisect_right(self.starts,rva)-1
        if i>=0 and self.funcs[i][0]<=rva<self.funcs[i][1]:
            a,b,c=self.funcs[i];return (self.base+a,self.base+b)
        return None

    def disasm(self,va,limit=120,whole=False):
        bounds=self.containing(va)
        if whole and bounds:va=bounds[0]
        end=min(va+limit,bounds[1] if bounds else va+limit)
        off=self.offset(va)
        return [{'va':hex(i.address),'size':i.size,'mnemonic':i.mnemonic,'op':i.op_str,'bytes':i.bytes.hex()} for i in self.md.disasm(self.data[off:off+end-va],va)]

    def rtti(self,pattern):
        result=[]
        for s in re.finditer(rb'[\x20-\x7e]{8,700}', self.data):
            name=s.group().decode()
            if pattern not in name:continue
            td=self.va(s.start()-16)
            cols=[]
            for ref in self.find_all(struct.pack('<I',td-self.base), b'.rdata'):
                if ref<12:continue
                p=ref-12
                sig,offset,cd,type_rva,ch,self_rva=struct.unpack_from('<6I',self.data,p)
                if sig!=1 or self_rva!=self.va(p)-self.base:continue
                colva=self.va(p)
                vtables=[]
                for ptr in self.find_all(struct.pack('<Q',colva), b'.rdata'):
                    fns=[]
                    for slot in range(30):
                        fn=struct.unpack_from('<Q',self.data,ptr+8+8*slot)[0]
                        text=self.sections[b'.text']
                        if not self.base+text.VirtualAddress<=fn<self.base+text.VirtualAddress+text.Misc_VirtualSize:break
                        fns.append({'slot':slot,'function':hex(fn),'bounds':self.containing(fn),'asm':self.disasm(fn,160)})
                    vtables.append({'va':hex(self.va(ptr+8)),'functions':fns})
                cols.append({'va':hex(colva),'offset':offset,'vtables':vtables})
            result.append({'name':name,'file_offset':hex(s.start()),'type_descriptor':hex(td),'cols':cols})
        return result

    def xrefs(self,targets):
        targets=set(targets);text=self.sections[b'.text'];out=[]
        rip=re.compile(rb'[\x40-\x4f]?[\x8b\x8d][\x05\x0d\x15\x1d\x25\x2d\x35\x3d]....',re.S)
        for h in rip.finditer(self.data,text.PointerToRawData,text.PointerToRawData+text.SizeOfRawData):
            nxt=self.va(h.end());dest=nxt+struct.unpack_from('<i',self.data,h.end()-4)[0]
            if dest in targets:
                va=self.va(h.start());out.append({'instruction':hex(va),'target':hex(dest),'bounds':self.containing(va),'asm':self.disasm(max(va-20,self.containing(va)[0] if self.containing(va) else va),100)})
        return out

def main():
    ap=argparse.ArgumentParser();ap.add_argument('--rtti');ap.add_argument('--disasm');ap.add_argument('--limit',type=int,default=200);ap.add_argument('--xref',nargs='*');ap.add_argument('--out');a=ap.parse_args()
    image=Image()
    if a.rtti:result=image.rtti(a.rtti)
    elif a.disasm:result={'bounds':image.containing(int(a.disasm,0)),'instructions':image.disasm(int(a.disasm,0),a.limit)}
    elif a.xref:result=image.xrefs([int(v,0) for v in a.xref])
    else:raise SystemExit('mode required')
    if a.out:Path(a.out).write_text(json.dumps(result,indent=2),encoding='utf-8')
    else:print(json.dumps(result,indent=2))
    print('records',len(result))

if __name__=='__main__':main()
