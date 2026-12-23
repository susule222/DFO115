"""Read-only, hash-pinned115 equipment and cipher evidence; no target execution."""
import hashlib,json,struct
from pathlib import Path
from investigate_contents_guide import Image,CLIENT
EXPECTED='4cc903fe720a702580b7e10a87bf097278046727e181016e3b0784e56ad57ca0'
RANGES={
 'wear_unwear_sender':(0x145bd51cb,0x145bd546a),
 'unwear_empty_bag_caller':(0x1468c3b34,0x1468c3b90),
 'unwear_existing_worn_path':(0x145bd43e5,0x145bd449f),
 'ack_bag_to_worn_branch':(0x145374a44,0x145374c0c),
 'noti14_delete_worn':(0x1453da95b,0x1453dab2a),
 'noti14_optional_trailer_predicate':(0x145b78330,0x145b78361),
 'cipher_manager_construct':(0x146da4e40,0x146da4ee8),
 'cipher_manager_route_align_decrypt_encrypt_keys':(0x146da4fb0,0x146da5249),
 'cipher_factory':(0x146e8ace0,0x146e8aeef),
 'slot0_wrapper_construct':(0x146e89ea0,0x146e89f8c),
 'slot0_wrapper_decrypt':(0x146e8a000,0x146e8a094),
 'slot0_key_setter':(0x146e8a170,0x146e8a1a2),
 'slot0_alignment_and_key_length':(0x146e86e60,0x146e86e66),
 'xtea_construct':(0x146f62b90,0x146f62be2),
 'xtea_encrypt_primitive':(0x146f63560,0x146f63ab2),
 'xtea_read_be32':(0x146e91db0,0x146e91de2),
 'native_receive_decrypt_call':(0x146e72782,0x146e727be),
 'native_send_encrypt_call':(0x146e72f89,0x146e72fd5),
 'health_candidate32':(0x14539aa50,0x14539cb40),
 'health_candidate120':(0x1453a36c0,0x1453a3b12),
 'health_candidate_zero':(0x1453ac120,0x1453af51e),
 'health_32_120_registration':(0x1453ab5a4,0x1453ab5d0),
}
def main():
 im=Image();sha=hashlib.sha256(im.data).hexdigest()
 if sha!=EXPECTED:raise SystemExit('refuse changed original client')
 out={}
 for name,(a,b) in RANGES.items():
  o=im.offset(a)
  out[name]=[dict(va=hex(i.address),mnemonic=i.mnemonic,op=i.op_str,bytes=i.bytes.hex())
             for i in im.md.disasm(im.data[o:o+b-a],a)]
 table=list(struct.unpack_from('<14I',im.data,im.offset(0x146e8aef0)))
 assert table[0]==0x6e8ad0c
 vt={hex(i):hex(struct.unpack_from('<Q',im.data,im.offset(0x14b3441c0+i))[0])
     for i in range(0,0x48,8)}
 assert vt['0x38']==vt['0x40']=='0x146e86e60'
 report=dict(client=str(CLIENT),sha256=sha,executed_client=False,instructions=out,
             cipher_factory_jump_table_rvas=[hex(x) for x in table],slot0_vtable=vt,
             status='static protocol and cipher-route evidence, not live wear acceptance')
 p=Path(__file__).resolve().parents[1]/'evidence'/'equipment-native-evidence.json'
 p.write_text(json.dumps(report,indent=2),encoding='utf-8');print(p)
if __name__=='__main__':main()
