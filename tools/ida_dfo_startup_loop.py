"""Validate ordinary .text startup / GUI-loop sites in the saved IDB, without running
DFO or saving changes. Usage: set IDADIR; python tools/ida_dfo_startup_loop.py <case-dir>.
All addresses below are RVAs against the pinned input, not runtime addresses.
"""
import idapro
import hashlib, json, struct, sys, warnings
from collections import deque
from pathlib import Path
import ida_bytes, ida_funcs, ida_gdl, ida_hexrays, ida_kernwin, ida_lines, ida_nalt, ida_ua, idc
import pefile
warnings.filterwarnings('ignore',category=DeprecationWarning)

def digest(p):
    with p.open('rb') as f: return hashlib.file_digest(f,'sha256').hexdigest()

def main():
    case=Path(sys.argv[1]).resolve(); out=case/'startup-loop'; out.mkdir(exist_ok=True)
    old=json.loads((case/'verification.json').read_text(encoding='utf8'))
    meta=json.loads((case/'pe-inventory.json').read_text(encoding='utf8'))
    db=case/'DFO.exe.i64'; source=Path(meta['source'])
    want='4cc903fe720a702580b7e10a87bf097278046727e181016e3b0784e56ad57ca0'
    assert digest(db)==old['database_sha256'] and digest(source)==meta['sha256']==want
    pe=pefile.PE(str(source),fast_load=True)
    assert idapro.open_database(str(db),False)==0
    try:
        base=ida_nalt.get_imagebase()
        assert base==pe.OPTIONAL_HEADER.ImageBase and ida_nalt.retrieve_input_file_sha256().hex()==want
        assert ida_hexrays.init_hexrays_plugin()
        sections={
            'CRT_GUI_caller':(0x89a164c,0x89a17bd),'GUI_application_body':(0x6edff80,0x6ee0a4e),
            'show_mode_helper':(0x89a1a78,0x89a1ab2),'wide_argument_tail':(0x8c21bd0,0x8c21c24),
            'main_message_pump':(0x6fbe090,0x6fbe10a),'step_accumulator':(0x6fbd5f0,0x6fbd64f),
            'other_message_pump':(0x6fbe120,0x6fbe18d)}
        for key,(lo,hi) in sections.items():
            assert idc.get_segm_name(base+lo)=='.text' and ida_bytes.get_bytes(base+lo,hi-lo)==pe.get_data(lo,hi-lo)
            ea=base+lo
            while ea<base+hi:
                inst=ida_ua.insn_t(); n=ida_ua.decode_insn(inst,ea)
                if n<=0: raise ValueError(f'bad instruction {key} {ea:x}')
                ida_ua.create_insn(ea)
                ea+=n
            assert ea==base+hi
            if not ida_funcs.get_func(base+lo): ida_funcs.add_func(base+lo,base+hi)
        desc={
            0x89a1731:('call',0x89a1a78,'obtain show mode'),0x89a1739:('call',0x8c21bd0,'obtain UTF-16 argument tail'),
            0x89a174d:('call',0x6edff80,'call GUI application body'),
            0x6ee0703:('call',0x6fbe090,'outer loop: drain messages'),
            0x6ee070a:('jz',0x6ee0840,'pump returned false: leave loop'),
            0x6fbe0c5:('jz',0x6fbe103,'message == 0x12: return false'),
            0x6fbe0fa:('jnz',0x6fbe0c0,'inner message drain back-edge'),
            0x6ee07c7:('call',0x6fbd5f0,'get number of elapsed steps'),
            0x6ee07ce:('jnz',0x6ee07dd,'nonzero steps: enter work path'),
            0x6ee07d8:('jmp',0x6ee06c0,'zero-step back-edge'),
            0x6ee083b:('jmp',0x6ee06c0,'work-path back-edge')}
        edges=[]
        for site,(op,target,role) in desc.items():
            m=idc.print_insn_mnem(base+site).lower()
            assert m==op,(hex(site),m,op)
            assert idc.get_operand_value(base+site,0)==base+target
            edges.append({'from_rva':hex(site),'instruction':m,'to_rva':hex(target),'role':role})
        # Independent of direct-branch checks, walk IDA's intraprocedural CFG.
        f=ida_funcs.get_func(base+0x6edff80)
        flow=ida_gdl.FlowChart(f)
        graph={q.start_ea:[s.start_ea for s in q.succs()] for q in flow}
        ranges=[(q.start_ea,q.end_ea) for q in flow]
        def block(r): return next(a for a,e in ranges if a<=base+r<e)
        def path(s,t):
            q=deque([s]); parent={s:None}
            while q:
                u=q.popleft()
                if u==t:
                    hits=[]
                    while u is not None:
                        hits.append(hex(u-base));u=parent[u]
                    return hits[::-1]
                for v in graph.get(u,[]):
                    if v not in parent:parent[v]=u;q.append(v)
            return None
        walks={}
        for label,x,y in [('entry_to_loop',0x6edff80,0x6ee06c0),
                          ('header_to_pump',0x6ee06c0,0x6ee0703),('pump_to_exit',0x6ee0703,0x6ee0840),
                          ('header_to_idle_back_edge',0x6ee06c0,0x6ee07d8),('header_to_work_back_edge',0x6ee06c0,0x6ee083b)]:
            walks[label]=path(block(x),block(y))
            assert walks[label],label
        def dump(lo,hi):
            a=base+lo; body=[]
            while a<base+hi:
                ins=ida_ua.insn_t(); n=ida_ua.decode_insn(ins,a); assert n>0
                body.append(f'{a:016X}  {ida_bytes.get_bytes(a,n).hex(" "):<25} {ida_lines.tag_remove(idc.generate_disasm_line(a,0))}')
                a+=n
            return '\n'.join(body)
        chunks=[('GUI call site',0x89a1731,0x89a1754),('outer loop and exit landing',0x6ee06a8,0x6ee084d),
                ('message pump',*sections['main_message_pump']),('step accumulation',*sections['step_accumulator'])]
        (out/'sites.asm').write_text('\n\n'.join('; '+k+'\n'+dump(lo,hi) for k,lo,hi in chunks)+'\n',encoding='utf8')
        pseudo=[]
        for key in ('show_mode_helper','wide_argument_tail','main_message_pump','step_accumulator'):
            cf=ida_hexrays.decompile(base+sections[key][0]); assert cf
            (out/(key+'.c')).write_text('/* Hex-Rays pseudocode; types and names are inferred. */\n'+str(cf)+'\n',encoding='utf8')
            pseudo.append(key+'.c')
        assert idc.get_operand_value(base+0x89a1746,1)==base
        const=idc.get_operand_value(base+0x6fbd60c,1)
        scale=struct.unpack('<f',ida_bytes.get_bytes(const,4))[0]
        result={'ida_version':ida_kernwin.get_kernel_version(),'source_sha256':want,'imagebase':hex(base),'cfg_engine':'IDA FlowChart',
                'body_cfg_blocks':len(graph),'cfg_witness_paths_rva':walks,'edges':edges,
                'step_delta_scale':scale,'pseudocode_files':pseudo,'source_executed':False}
    finally:
        idapro.close_database(False)
    assert digest(db)==old['database_sha256'] and digest(source)==want
    result['original_idb_sha256_unchanged']=old['database_sha256']
    result['original_pe_sha256_unchanged']=want
    (out/'verified.json').write_text(json.dumps(result,ensure_ascii=False,indent=2)+'\n',encoding='utf8')
    print(f"IDA verified {len(edges)} branch/call edges, {len(walks)} CFG paths, scale={scale}, {len(pseudo)} pseudocode exports.")

if __name__=='__main__':main()
