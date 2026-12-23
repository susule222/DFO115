"""IDA library: verify the 0x146EE0807 slot against the pinned original; do not execute DFO.
Run: python tools/ida_dfo_frame_slot.py evidence/ida-dfo-2.38.8.22 (set IDADIR first).
Temporary IDB analysis is discarded on close. Artifacts are written under frame-slot-0807.
"""
import idapro
import hashlib, json, re, struct, sys, warnings
from pathlib import Path
import pefile
import ida_bytes, ida_funcs, ida_gdl, ida_hexrays, ida_kernwin, ida_lines, ida_nalt, ida_ua, idc
warnings.filterwarnings("ignore",category=DeprecationWarning)
def sha(p):
    with p.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()
def main():
    case=Path(sys.argv[1]).resolve(); out=case/'frame-slot-0807';out.mkdir(exist_ok=True)
    old=json.loads((case/'verification.json').read_text()); src=Path(json.loads((case/'pe-inventory.json').read_text(encoding='utf8'))['source'])
    db=case/'DFO.exe.i64'; want='4cc903fe720a702580b7e10a87bf097278046727e181016e3b0784e56ad57ca0'
    assert sha(src)==want and sha(db)==old['database_sha256']
    pe=pefile.PE(str(src),fast_load=True)
    assert idapro.open_database(str(db),False)==0
    try:
        b=ida_nalt.get_imagebase(); assert b==0x140000000 and ida_nalt.retrieve_input_file_sha256().hex()==want
        assert ida_hexrays.init_hexrays_plugin()
        spans={'global_initializer':(0x48800,0x48815),'singleton_getter':(0x5a8d160,0x5a8d1ef),
               'constructor':(0x5331e90,0x53321bd),'selected_slot_body':(0x5a99c80,0x5a9b3f5),
               'clock_sample':(0x6f90750,0x6f9076a),'difference':(0x6f90720,0x6f90725),'delta_compare':(0x6f90730,0x6f90738),
               'record_sample':(0x1546fd0,0x1546fd6),'subsystem_worker':(0x6fb2730,0x6fb2ab7),
               'outer_loop_slice':(0x6ee076a,0x6ee0822)}
        code={}
        for key,(lo,hi) in spans.items():
            assert ida_bytes.get_bytes(b+lo,hi-lo)==pe.get_data(lo,hi-lo),(key,'bytes')
            pos=b+lo
            while pos<b+hi:
                ins=ida_ua.insn_t(); n=ida_ua.decode_insn(ins,pos);assert n>0,hex(pos)
                ida_ua.create_insn(pos)
                code[pos]=ida_lines.tag_remove(idc.generate_disasm_line(pos,0) or '')
                pos+=n
            assert pos==b+hi,(key,hex(pos))
            if key!='outer_loop_slice' and not ida_funcs.get_func(b+lo):
                assert ida_funcs.add_func(b+lo,b+hi)
        refs=[(0x48804,0,0x5a8d160),(0x48809,0,0xe8cfdd0),(0x5a8d1e7,0,0x5331e90),
              (0x5a8d19c,0,0xe8e7528),(0x5a8d190,1,0xe8e7528),(0x5a8d1af,1,0xe8e7528),
              (0x5331eae,1,0xa965030),(0x6ee07f8,1,0xe8cfdd0),(0x6ee076f,0,0x6f90750),
              (0x5a99cc7,1,0xe8e75a4),(0x5a99cd8,0,0xe8e75a4),
              (0x5a9a318,0,0x6fb2730),(0x6fb285a,0,0x6f90720),(0x6fb2865,0,0x1546fd0),(0x6fb2871,0,0x6f90730),
              (0x5a9af49,0,0x6f90720),(0x5a9af63,0,0x1546fd0),(0x5a9a206,0,0x46d7d0),(0x5a9b0c7,0,0x46d7d0)]
        for r,k,t in refs: assert idc.get_operand_value(b+r,k)==b+t,(hex(r),k)
        # Bind the precise register dataflows as well as the RIP-relative operands.
        samples={0x6ee07ff:'488b01',0x6ee0802:'488d542458',0x6ee0807:'ff5010',0x5331ea5:'488bf9',
                 0x5331eb5:'488907',0x53321b2:'488bc7',0x5a8d1d0:'b900150000',0x5a99cb7:'4c8bfa',
                 0x5a9a30e:'418b17',0x5a9af59:'418b17',0x5a9a6f7:'ff5008'}
        for r,h in samples.items(): assert ida_bytes.get_bytes(b+r,len(bytes.fromhex(h)))==bytes.fromhex(h),hex(r)
        vt=b+0xa965030; dst=b+0x5a99c80; assert idc.get_segm_name(vt)=='.rdata' and idc.get_segm_name(dst)=='.text'
        assert ida_bytes.get_qword(vt+16)==dst==pe.get_qword_at_rva(0xa965040)
        # Probe only common 64-bit RIP-relative MOV stores to these two globals.
        # Not an alias proof; indirect writes, self-modification, etc. are outside this scan.
        sec=next(x for x in pe.sections if x.Name.rstrip(b'\0')==b'.text')
        data=sec.get_data(); global_targets={0xe8cfdd0:[],0xe8e7528:[]}
        for rx,n in [(rb'[\x48\x4c]\x89[\x05\x0d\x15\x1d\x25\x2d\x35\x3d]',7),(rb'\x48\xc7\x05',11)]:
            for hit in re.finditer(rx,data):
                pos=hit.start()
                if pos+n>len(data): continue
                r=sec.VirtualAddress+pos; target=r+n+struct.unpack_from('<i',data,pos+3)[0]
                if target in global_targets:
                    assert idc.get_operand_value(b+r,0)==b+target
                    global_targets[target].append(hex(b+r))
        assert global_targets=={0xe8cfdd0:['0x140048809'],0xe8e7528:['0x145a8d19c']}
        words={}
        for r,s in [(0x5a9a1fc,'CONFIG_TITLE_BAR_MAGNETIC_ON_OFF'),(0x5a9b0bd,'COFNIG_LIMIT_FRAME_RATE')]:
            v=idc.get_operand_value(b+r,1);raw=(s+'\x00').encode('utf-16le')
            assert ida_bytes.get_bytes(v,len(raw))==pe.get_data(v-b,len(raw))==raw
            words[hex(b+r)]={'address':hex(v),'literal':s}
        # Count reachable call sites, not by scanning arbitrary bytes beyond the function.
        f=ida_funcs.get_func(dst); assert f and f.start_ea==dst
        chart=ida_gdl.FlowChart(f); g={x.start_ea:([y.start_ea for y in x.succs()],x.end_ea) for x in chart}
        todo=[dst];visited=set(); calls=[]; seen_instructions=set()
        while todo:
            x=todo.pop()
            if x in visited:continue
            visited.add(x); succ,end=g[x]; todo.extend(succ); ea=x
            while ea<end:
                n=ida_ua.insn_t();size=ida_ua.decode_insn(n,ea);assert size>0
                seen_instructions.add(ea)
                if idc.print_insn_mnem(ea)=='call':
                    direct=n.ops[0].type==ida_ua.o_near
                    calls.append({'site':hex(ea),'kind':'direct' if direct else 'indirect',
                                  'operand':hex(idc.get_operand_value(ea,0)) if direct else code.get(ea,idc.print_operand(ea,0))})
                ea+=size
        for r in [0x5a99cd8,0x5a9a318,0x5a9a1fc,0x5a9b0bd,0x5a9af49,0x5a9af63,0x5a9a6f7]:
            assert b+r in seen_instructions,hex(r)
        slices=[('receiver global initialization',0x48800,0x48815),('guarded allocation, construction and cache',0x5a8d160,0x5a8d1ef),
                ('install primary vptr',0x5331ea5,0x5331eb8),('return constructed object',0x53321a9,0x53321bd),
                ('sample used by caller',0x6ee076a,0x6ee0774),('virtual dispatch, then siblings',0x6ee07f8,0x6ee0822),
                ('preserve arguments; advance counter',0x5a99cb7,0x5a99cde),
                ('title-bar option',0x5a9a1f7,0x5a9a214),('forward time sample',0x5a9a30e,0x5a9a31d),
                ('indexed object dispatch',0x5a9a6e9,0x5a9a6fa),('conditional elapsed-time check',0x5a9af37,0x5a9af6f),
                ('frame limit option',0x5a9b0b8,0x5a9b0cf),
                ('child: compare record age and update indexed state',0x6fb2850,0x6fb2897),
                ('sample difference',0x6f90720,0x6f90725),('compare difference',0x6f90730,0x6f90738)]
        with (out/'chain.asm').open('w',encoding='utf8') as fs:
            for label,lo,hi in slices:
                fs.write('\n; '+label+'\n')
                for a in sorted(k for k in code if b+lo<=k<b+hi):
                    ins=ida_ua.insn_t();n=ida_ua.decode_insn(ins,a)
                    fs.write(f'{a:016X}  {ida_bytes.get_bytes(a,n).hex(" "):<25} {code[a]}\n')
            fs.write(f'\n; primary vtable[2]\n{vt+16:016X}  dq {dst:016X}h\n')
        pseudo={}
        for key in ['singleton_getter','selected_slot_body','subsystem_worker']:
            cf=ida_hexrays.decompile(b+spans[key][0])
            if not cf: raise RuntimeError('no pseudocode for '+key)
            p=out/(key+'.c');p.write_text('/* IDA Hex-Rays: inferred types/names, not source. */\n'+str(cf)+'\n',encoding='utf8')
            pseudo[p.name]=sha(p)
        report={'ida':ida_kernwin.get_kernel_version(),'input_sha256':want,'imagebase':hex(b),'dispatch_site':hex(b+0x6ee0807),
                'receiver_global':hex(b+0xe8cfdd0),'vtable':hex(vt),'vtable_slot_va':hex(vt+16),'slot_index_zero_based':2,
                'normal_construction_target':hex(dst),'subsystem':'static frame-work coordinator; not a demonstrated drawing or presentation entry',
                'runtime_observed':False,'reachable_direct_calls':sum(x['kind']=='direct' for x in calls),
                'reachable_indirect_calls':sum(x['kind']=='indirect' for x in calls),'call_sites':sorted(calls,key=lambda x:int(x['site'],16)),
                'validated_operands':[[hex(b+r),k,hex(b+t)] for r,k,t in refs],
                'common_rip_relative_qword_mov_store_scan':{hex(b+t):v for t,v in global_targets.items()},
                'verified_literals':words,'hexrays_exports':pseudo}
    finally: idapro.close_database(False)
    assert sha(db)==old['database_sha256'] and sha(src)==want
    report['unchanged_database_sha256']=old['database_sha256']
    (out/'verified.json').write_text(json.dumps(report,indent=2)+'\n',encoding='utf8')
    print('Verified target',report['normal_construction_target'],'direct / indirect sites:',report['reachable_direct_calls'],report['reachable_indirect_calls'])
if __name__=='__main__':main()
