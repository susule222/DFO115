"""Hash-pinned read-only original115 health investigation. Never executes target."""
import hashlib,json,struct,re
from pathlib import Path
from investigate_contents_guide import Image,CLIENT
EXPECTED='4cc903fe720a702580b7e10a87bf097278046727e181016e3b0784e56ad57ca0'
RANGES={
 'ack4_registration':(0x14534f720,0x14534f73c),
 'ack4_receive':(0x14534aaf0,0x14534c5b2),
 'noti2_mode0_row':(0x145731600,0x145733a40),
 'noti2_mode1_row':(0x14572fda0,0x145730c19),
 'noti4_registration':(0x145404c2c,0x145404c42),
 'noti4_stamina_receive':(0x1454020e0,0x14540217d),
 'noti33_registration':(0x1453ab5d0,0x1453ab5e6),
 'noti33_stamina_receive':(0x1453a0210,0x1453a0306),
 'stamina_setter':(0x145e30870,0x145e308a4),
 'core_finalize':(0x145dc3d20,0x145dc4b40),
 'ratio_preserving_recalculate':(0x145dc4b40,0x145dc4c23),
 'object_message_dispatch_header':(0x146737a10,0x146737b7d),
 'object_message12_hp_receive':(0x14673b451,0x14673b631),
 'object_message13_mp_receive':(0x14673b631,0x14673b6b3),
 'object_message12_hp_send':(0x145d2c364,0x145d2c439),
 'object_message12_delta_derivation':(0x145d2bb21,0x145d2bd4e),
 'object_message13_mp_send':(0x145d2c730,0x145d2c901),
 'object_key_type_getter':(0x145c7e9a0,0x145c7e9a8),
 'object_key_instance_getter':(0x145c80be0,0x145c80c3d),
 'object_message_world_getter':(0x1467539b0,0x1467539e0),
 'object_message_context_getter':(0x146753eb0,0x146753eb8),
 'object_message_context_setter':(0x14675a9d0,0x14675aa4d),
 'context_weak_world_getter':(0x145f8a130,0x145f8a14d),
 'object_lookup':(0x145eea110,0x145eea28a),
 'object_transport_callback':(0x147187322,0x14718733a),
 'object_transport_callback_binding':(0x145b198e5,0x145b19948),
 'object_transport_outer_receive':(0x146750d80,0x146750ebc),
 'object_transport_strip18':(0x14718ac40,0x14718ac8d),
 'object_transport_peer_dispatch':(0x14718a670,0x14718ac3d),
 'object_record0_parse':(0x1471933e0,0x147193496),
 'object_record12_parse':(0x1471934a0,0x1471935f8),
 'object_record0_serialize':(0x147193790,0x147193820),
 'object_record12_serialize':(0x147193820,0x1471938ec),
 'object_payload_decode':(0x146727c50,0x146727c8d),
 'object_payload_encode':(0x146727c90,0x146727ccd),
 'object_record_checksum':(0x146e6e370,0x146e6e3cb),
 'object_record_checksum_lowbyte_fold':(0x1401bfab0,0x1401bfac1),
 'object_peer_key_getter':(0x140c718c0,0x140c718c4),
 'object_peer_key_setter':(0x14117ac80,0x14117ac84),
 'object_peer_enqueue':(0x147189fb0,0x14718a0a8),
 'object_peer_install':(0x14718a190,0x14718a37a),
 'object_peer_transport_add':(0x147186e60,0x147186ea5),
 'object_manager_peer_add':(0x1467522d0,0x14675295e),
 'noti244_peer_setup_registration':(0x1453930f4,0x14539310b),
 'noti244_peer_setup_callback':(0x145373980,0x145373a45),
 'actor_initialization_shared_helper':(0x14572c5c0,0x14572c75f),
 'special_noti1829_registration':(0x142ffd7d2,0x142ffd7ed),
 'special_noti1829_health':(0x142fff060,0x142fff16b),
 'object_delayed_queue_dispatch':(0x146de4740,0x146de4898),
 'object_delayed_queue_eligibility':(0x146de65e0,0x146de66ba),
 'object_send_finalize':(0x1467535f0,0x146753619),
 'object_send_transport_routing':(0x146757fda,0x14675820b),
 'noti2_mode_dispatch':(0x14572a9c4,0x14572b0d2),
 'noti2_mode3_row':(0x145733a40,0x14573443b),
 'noti2_mode6_record_copy':(0x145ffe910,0x145ffe946),
 'noti2_mode6_apply':(0x145ce73f0,0x145ce7432),
 'noti2_mode6_actor_noop':(0x14014f6e0,0x14014f6e3),
 'hp_setter':(0x145d6bd50,0x145d6be84),
 'hp_base_setter':(0x145e2a3e0,0x145e2aafb),
 'hp_core_setter':(0x145d2fc80,0x145d317e3),
 'mp_setter':(0x145d338f0,0x145d33c5d),
 'vitals_getter':(0x145d08f40,0x145d08f48),
}
TARGETS={0x145d6bd50,0x145e2a3e0,0x145d2fc80,0x145d338f0,0x145d08f40}
READERS={0x146f9ad60,0x146f9bc90,0x146f9af10,0x146f9af50}
def rows(im,a,b):
 o=im.offset(a)
 return [dict(va=hex(i.address),mnemonic=i.mnemonic,op=i.op_str,bytes=i.bytes.hex())
         for i in im.md.disasm(im.data[o:o+b-a],a)]
def main():
 im=Image();sha=hashlib.sha256(im.data).hexdigest()
 if sha!=EXPECTED:raise SystemExit('refuse changed original client')
 # Collapse chained x64 unwind fragments to their actual parent entry. Without
 # this, a late setter and an early packet reader can appear unrelated.
 logical={}; extent={}
 for a,b,u in im.funcs:
  root=a; seen=set()
  while u not in seen:
   seen.add(u);o=im.offset(im.base+u);h=im.data[o:o+4]
   if not h[0]>>3&4:break
   q=o+4+((h[2]+1)//2)*4
   root,unused,u=struct.unpack_from('<III',im.data,q)
  logical[im.base+a]=im.base+root
  extent[im.base+root]=max(extent.get(im.base+root,0),im.base+b)
 def bounds(a):
  b=im.containing(a)
  if not b:return None
  root=logical.get(b[0],b[0]);return(root,extent.get(root,b[1]))
 calls={};by_func={}
 for o in im.find_all(b'\xe8',b'.text'):
  a=im.va(o);t=a+5+struct.unpack_from('<i',im.data,o+1)[0]
  calls.setdefault(t,[]).append(a)
  b=bounds(a)
  if b:by_func.setdefault(b[0],set()).add(t)
 refs={};functions={}
 for d in [0xbc0,0x14f0,0x1320,0x14d0,0x14e8]:
  found=[]
  for o in im.find_all(struct.pack('<I',d),b'.text'):
   # exact x86 FF /2 [register+disp32] call, plus MOV reg,[register+disp32]
   if not ((im.data[o-2]==0xff and im.data[o-1]&0xf8==0x90) or
           (im.data[o-2]==0x8b and im.data[o-1]&0xc0==0x80 and im.data[o-1]&7!=4)):
    continue
   va=im.va(o-2);b=bounds(va)
   r=dict(candidate_instruction=hex(va),bounds=[hex(x) for x in b] if b else None)
   found.append(r)
   if b:
    functions[b[0]]=b
  refs[hex(d)]=found
 # Backward callers of setter-containing functions: raw E8 index supplies
 # candidates, NOT proof of an instruction boundary or semantic actor type.
 frontier=set(functions)|TARGETS;network_candidates={}
 for depth in range(3):
  nextlevel=set()
  for f in frontier:
   if READERS&by_func.get(f,set()):network_candidates[f]=min(depth,network_candidates.get(f,depth))
   if depth<2:
    for c in calls.get(f,[]):
     b=bounds(c)
     if b and b[1]-b[0]<100000:nextlevel.add(b[0]);functions[b[0]]=b
  frontier=nextlevel
 result=dict(client=str(CLIENT),sha256=sha,executed_client=False,
   object_message_dispatch=dict(vtable='0x14b271bc0',dispatcher='0x146737a10',
      hp_case=hex(im.base+struct.unpack_from('<I',im.data,im.offset(0x146750830+12*4))[0]),
      mp_case=hex(im.base+struct.unpack_from('<I',im.data,im.offset(0x146750830+13*4))[0]),
      header_bytes=3,opcode_offset=1,hp_body_bytes=24,mp_body_bytes=8,
      is_game_noti=False,tcp_carrier_verified=False,town_usable_verified=False),
   instruction_ranges={k:rows(im,*v) for k,v in RANGES.items()},
   virtual_displacement_candidates=refs,
   direct_setter_call_candidates={hex(t):[hex(c) for c in calls.get(t,[])] for t in TARGETS},
   packet_reader_backward_candidates=[dict(function=hex(f),depth=d,bounds=[hex(x) for x in functions[f]],
     readers=[hex(t) for t in sorted(READERS&by_func.get(f,set()))]) for f,d in sorted(network_candidates.items())],
   limitation='Raw call-index and virtual displacements are candidates; semantic/registration validation required.')
 # Exact RIP operands in the row parsers, including CMP/CMOV/MOVZX omitted
 # by Image.xrefs' deliberately narrow LEA/MOV index. This is not whole-program
 # dataflow proof, but it reproduces which raw-prefix bytes are directly used.
 result['initialization_prefix_references']={}
 for name,base,size,range_name in [('mode0_raw160',0x14de96320,160,'noti2_mode0_row'),
                                  ('mode1_raw250',0x14e8d2fa0,250,'noti2_mode1_row')]:
  found=[]
  for r in result['instruction_ranges'][range_name]:
   m=re.search(r'\[rip ([+-]) (0x[0-9a-f]+)\]',r['op'])
   if m:
    target=int(r['va'],16)+len(bytes.fromhex(r['bytes']))+int(m[2],16)*(1 if m[1]=='+' else -1)
    if base<=target<base+size:found.append(dict(offset=target-base,**r))
  result['initialization_prefix_references'][name]=dict(address=hex(base),size=size,references=found)
 p=Path(__file__).resolve().parents[1]/'evidence'/'health-native-xrefs.json'
 p.write_text(json.dumps(result,indent=2),encoding='utf-8')
 print(p)
 print(json.dumps(result['packet_reader_backward_candidates'],indent=2))
if __name__=='__main__':main()
