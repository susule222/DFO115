import idapro
import sys,hashlib,json,gzip,struct,collections,re,warnings
from pathlib import Path
import pefile,ida_ua,idc,ida_bytes,ida_nalt,ida_lines,ida_kernwin,ida_name
warnings.filterwarnings('ignore',category=DeprecationWarning)
case=Path(sys.argv[1]).resolve()
d=case/'frame-slot-0807'
def sha(p):
 with p.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()
def load(p):return json.loads(p.read_text(encoding='utf-8-sig'))
v=load(case/'verification.json');src=Path(load(case/'pe-inventory.json')['source'])
db=case/'DFO.exe.i64';pe=pefile.PE(str(src),fast_load=True);pe.parse_data_directories(directories=[1,13])
want='4cc903fe720a702580b7e10a87bf097278046727e181016e3b0784e56ad57ca0'
assert sha(src)==want and sha(db)==v['database_sha256']
assert idapro.open_database(str(db),False)==0
try:
 b=ida_nalt.get_imagebase();assert b==0x140000000 and ida_nalt.retrieve_input_file_sha256().hex()==want
 seeds=load(d/'render-seeds.json');graph=json.loads(gzip.decompress((d/'render-edges.json.gz').read_bytes()));evidence=[];rows=[]
 def V(r):return f'0x{b+r:X}'
 def A(r):
  i=ida_ua.insn_t();n=ida_ua.decode_insn(i,b+r);assert n>0,V(r);return i
 def emit(r):
  i=A(r);n=i.size;raw=ida_bytes.get_bytes(b+r,n);assert raw==pe.get_data(r,n)
  ida_ua.create_insn(b+r)
  line=ida_lines.tag_remove(idc.generate_disasm_line(b+r,0) or '')
  evidence.append(f'{V(r)}  {raw.hex(" "):<27} {line}')
  return line
 def span(lo,hi):
  while lo<hi:emit(lo);lo+=A(lo).size
 def ref(site,k,target):
  emit(site);assert idc.get_operand_value(b+site,k)==b+target,(V(site),V(target))
 def label(s):evidence.append('\n; '+s)
 label('Bind receiver of registrar to the same game object as the loop')
 for site,k,t in [(0x6ee02ed,0,0x6edd7a0),(0x6eddb16,1,0xe8cfdd0),(0x6eddb1d,0,0x5a8a5b0),(0x5a8c832,0,0x5a98950),(0x6ee07f8,1,0xe8cfdd0)]:ref(site,k,t)
 for r in (0x5a8a5f2,0x5a8c82f,0x5a9896b):emit(r)
 label('Index source and successive reads: earlier checks do not freeze the final read')
 for r in [0x5a99cba,0x5a9a5b6,0x5a9a5c5,0x5a9a5fe,0x5a9a601,0x5a9a60f,0x5a9a64a,0x5a9a64d,0x5a9a65b,0x5a9a699,0x5a9a6a1,0x5a9a6ae,0x5a9a6b5,0x5a9a6e5]:emit(r)
 span(0x5a9a6e9,0x5a9a6ff)
 assert ida_bytes.get_bytes(b+0x5a9a6ec,14)==bytes.fromhex('488b8cc710010000488b01ff5008')
 label('Registrar clears all slots')
 span(0x5a9896e,0x5a98a8f);emit(0x5a98cc9)
 for j in range(41): assert A(0x5a98970+j*7).ops[0].addr==0x110+j*8
 for s in seeds:
  j=s['idx'];f=s['ctor'];vt=s['vt'];t=s['dest']; label('index %d (non-null construction path)'%j)
  ref(s['ctorcall'],0,f);store=s['store'];emit(store);assert A(store).ops[0].addr==0x110+j*8
  if j==40:emit(0x5a99060)
  emit(s['bind']);ref(s['lea'],1,vt);emit(s['vstore']);emit(s['retreg'])
  # Constructor binds incoming 'this', installs the RIP-relative primary table, and returns same saved register.
  reg=s['reg']
  norm=lambda r:[idc.print_operand(b+r,k).lower().replace(' ','') for k in [0,1]]
  assert norm(s['bind'])==[reg,'rcx'] and norm(s['retreg'])==['rax',reg]
  assert '['+reg+']' in norm(s['vstore'])[0] and norm(s['vstore'])[1]==norm(s['lea'])[0]
  assert A(s['vstore']).ops[0].type in (ida_ua.o_phrase,ida_ua.o_displ) and A(s['vstore']).ops[0].addr==0
  assert idc.get_segm_name(b+vt)=='.rdata' and idc.get_segm_name(b+t)=='.text'
  val=ida_bytes.get_qword(b+vt+8);assert val==b+t==pe.get_qword_at_rva(vt+8)
  evidence.append(f'{V(vt+8)}  dq {V(t)}');emit(t)
  rows.append('| %d | %s | %s → %s | %s | %s | %s → %s |'%(j,hex(0x110+8*j),V(s['ctorcall']),V(f),V(store),V(s['vstore']),V(vt+8),V(t)))
 label('Exact deeper paths and return-only case');span(0x6e14c30,0x6e14c54);span(0x31237d0,0x31237e9);span(0x5a9ce60,0x5a9ce68);emit(0x1ca3e70);span(0x6ddbf09,0x6ddbf2c)
 for site,t in [(0x1ca3e70,0x6ddbef0),(0x31237d4,0x6ddbef0),(0x31237e4,0x5a9ce60),(0x6ddbf13,0x6e7f450),(0x6ddbf1b,0x6ddd640),(0x6ddbf27,0x5f92c00),(0x6e14c44,0x6e167a0),(0x6e14c49,0x6e15060),(0x6e14c4e,0x6e17950)]:ref(site,0,t)
 label('Index 16: apparent +0x88 dispatch is an application-owned table, not a proven Present')
 span(0x531edc0,0x531eddb);span(0x531efd5,0x531eff0);span(0x5b198e5,0x5b1990d)
 for r in [0x67369bc,0x67369bf,0x67369c6,0x67369c9,0x67369d0,0x6736ce6]:emit(r)
 for s,k,t in [(0x531edc0,1,0xe8e7a20),(0x531efd5,1,0xe8e7a20),(0x5b19906,0,0xe8e7a20),(0x5b198fc,0,0x67369a0),(0x67369c9,1,0xb271bc0),(0x6753c0a,0,0x5ff2c00)]:ref(s,k,t)
 for off,dst in [(0x88,0x6753bf0),(0x90,0x6753790)]:
  slot=0xb271bc0+off;assert ida_bytes.get_qword(b+slot)==b+dst==pe.get_qword_at_rva(slot);evidence.append(f'{V(slot)}  dq {V(dst)}')
 span(0x6753bf0,0x6753c21);span(0x6753790,0x67537cc);span(0x6753805,0x675380f)
 label('Index 4: third receiver +0x400 is a pointer, binding to graphics API not established');span(0x6de3697,0x6de36b9)
 imports={i.address:(m.dll.decode(),i.name.decode() if i.name else '#'+str(i.ordinal)) for fam in ['DIRECTORY_ENTRY_IMPORT','DIRECTORY_ENTRY_DELAY_IMPORT'] for m in getattr(pe,fam,[]) for i in m.imports}
 endpoint=re.compile(r'(^|[^a-z])(Present(1|Ex)?|ExecuteCommandLists|SwapBuffers|wglSwapLayerBuffers|Draw(Indexed|Primitive|Instanced|Auto)?\w*)($|[^a-z])|DXGI|Direct3D|D3D(9|11|12)',re.I)
 direct=0;ind=0;unmatched=0;hits=[];tested={}
 for f,site,m,t in graph['edges']:
  ins=A(site)
  if ins.ops[0].type==ida_ua.o_near and ins.ops[0].addr==b+t:
   direct+=1
   if t not in tested:tested[t]=ida_name.get_name(b+t) or ''
   if endpoint.search(tested[t]):hits.append([V(site),tested[t]])
  else:unmatched+=1
 for f,site,m,op,slot,unused in graph['indirect']:
  i=A(site)
  if i.get_canon_mnem().lower()!=m:unmatched+=1;continue
  ind+=1
  if slot is not None and b+slot in imports and endpoint.search('!'.join(imports[b+slot])):hits.append([V(site),imports[b+slot]])
 assert len(seeds)==34 and len(set(s['dest'] for s in seeds))==24
 evidence.append('\n; END: unresolved indirect transfers are not renamed as graphics APIs.')
 (d/'render-chain.asm').write_text('\n'.join(evidence)+'\n',encoding='utf8')
 audit={'input_sha256':want,'ida':ida_kernwin.get_kernel_version(),'indices_initialized':sorted(s['idx'] for s in seeds),'slot_targets':24,'levels':dict(collections.Counter(graph['visited'].values())),'verified_direct_operand_sites':direct,'verified_indirect_transfer_records':ind,'decode_mismatches':unmatched,'recognized_graphics_symbols_or_iat_hits':hits,'coverage_gaps':graph['gaps'],'raw_data':'render-edges.json.gz','address_mode':'RVA in graph; VA in ASM and tables'}
 (d/'render-index-rows.md').write_text('\n'.join(rows),encoding='utf8')
finally:idapro.close_database(False)
assert sha(src)==want and sha(db)==v['database_sha256']
audit['unchanged_idb_sha256']=v['database_sha256'];(d/'render-audit.json').write_text(json.dumps(audit,indent=2)+'\n',encoding='utf8');print(json.dumps(audit))

