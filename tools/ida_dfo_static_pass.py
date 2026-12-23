"""Offline, bounded IDA pass on the 2.38.8.22 DFO client. Never executes the PE.

Usage: set IDADIR to IDA Pro 9.4; python ida_dfo_static_pass.py <original> <new case dir>
Requires IDA/IDAPython/Hex-Rays x64, the idapro binding and pefile.
The case retains the input copy and the resumable database; never opens the original in IDA.
"""
import idapro
import hashlib, json, shutil, struct, sys
from pathlib import Path
import pefile
import ida_auto, ida_bytes, ida_funcs, ida_hexrays, ida_ida, ida_idaapi
import ida_kernwin, ida_lines, ida_loader, ida_name, ida_nalt, ida_segment, ida_ua
import idautils, idc

EXPECTED = '4cc903fe720a702580b7e10a87bf097278046727e181016e3b0784e56ad57ca0'
WANTED = ['createAIDll','createActionDll','LZ4_compressBound','LZ4_versionNumber',
          'LZ4_versionString','sqlite3_libversion','sqlite3_libversion_number']
def sha(p):
    with p.open('rb') as f:
        return hashlib.file_digest(f,'sha256').hexdigest()
def hx(x): return hex(x)
def info(s): print(s, flush=True)
def save(file, data):
    file.write_text(json.dumps(data, indent=2, ensure_ascii=False)+'\n', encoding='utf-8')
def main():
    src, out = (Path(x).resolve() for x in sys.argv[1:])
    out.mkdir(parents=True,exist_ok=True)
    sample=out/'DFO.exe'
    if sha(src)!=EXPECTED or sample.exists() or any(out.glob('*.i64')) or any(out.glob('*.id0')):
        raise ValueError('wrong sample or output in use; choose a fresh case directory')
    shutil.copyfile(src,sample)
    assert sha(sample)==EXPECTED
    p=pefile.PE(str(sample),fast_load=True)
    p.parse_data_directories(directories=[0,1,9])
    opt=p.OPTIONAL_HEADER; base=opt.ImageBase; ep=base+opt.AddressOfEntryPoint
    exports={(s.name or b'').decode('ascii','replace'):s.address for s in p.DIRECTORY_ENTRY_EXPORT.symbols}
    dirs=opt.DATA_DIRECTORY; exc=dirs[3]
    bounds={a:b for a,b,_ in struct.iter_unpack('<III',p.get_data(exc.VirtualAddress,exc.Size))}
    tls=p.DIRECTORY_ENTRY_TLS.struct.AddressOfCallBacks
    save(out/'pe-inventory.json',{
        'source':str(src),'sha256':EXPECTED,'base':hx(base),'entry':hx(ep),
        'sections':[{'name':s.Name.rstrip(b'\0').decode(),'rva':hx(s.VirtualAddress),'virtual_size':s.Misc_VirtualSize,
                     'file_offset':s.PointerToRawData,'raw_size':s.SizeOfRawData} for s in p.sections],
        'tls_callback_table_va':hx(tls),'tls_callback_first_qword':hx(p.get_qword_at_rva(tls-base)) if tls else None,
        'exception_records':exc.Size//12,
        'exports':[{'name':(s.name or b'').decode(),'ordinal':s.ordinal,'rva':hx(s.address)} for s in p.DIRECTORY_ENTRY_EXPORT.symbols],
        'imports':[{'dll':m.dll.decode(),'symbols':[(s.name.decode() if s.name else '#'+str(s.ordinal)) for s in m.imports]} for m in p.DIRECTORY_ENTRY_IMPORT]})
    info('Opening private PE copy with the IDA PE loader; not waiting for whole-image autoanalysis.')
    rc=idapro.open_database(str(sample),False)
    if rc!=0: raise RuntimeError(f'IDA open_database rc={rc}')
    try:
        dbhash=ida_nalt.retrieve_input_file_sha256().hex()
        assert dbhash==EXPECTED and ida_nalt.get_imagebase()==base
        inf={'ida':ida_kernwin.get_kernel_version(),'sha256':dbhash,'base':hx(base),'entry':hx(ep),
             'processor':ida_ida.inf_get_procname(),'db_path':ida_loader.get_path(ida_loader.PATH_TYPE_IDB),
             'full_autoanalysis_requested':False,'hexrays':bool(ida_hexrays.init_hexrays_plugin()),'functions':[]}
        inf['segments']=[{'name':idc.get_segm_name(x),'start':hx(x),'end':hx(ida_segment.getseg(x).end_ea)} for x in idautils.Segments()]
        def line(e):
            return ida_lines.tag_remove(idc.generate_disasm_line(e,0) or '')
        cursor=ep; stub=[]
        for _ in range(8):
            if ida_ua.create_insn(cursor)<=0 and not ida_bytes.is_code(ida_bytes.get_flags(cursor)): break
            stub.append({'va':hx(cursor),'section':idc.get_segm_name(cursor),'insn':line(cursor)})
            if idc.print_insn_mnem(cursor).lower() in ('jmp','call','ret','retn'):
                value=idc.get_operand_value(cursor,0)
                stub[-1].update(target=hx(value),target_section=idc.get_segm_name(value))
                break
            cursor+=ida_bytes.get_item_size(cursor)
        inf['entry_first_block']=stub
        # Keep protected entry as a boundary, not as a fake WinMain.
        ida_bytes.set_cmt(ep,'PE entry. Protected startup section; no application entry established.',True)
        for name in WANTED:
            rva=exports[name]; start=base+rva; addr=start; off_end=bounds.get(rva)
            stop=base+off_end if off_end else start+128
            insns=[]; row={'export':name,'rva':hx(rva),'va':hx(start),'boundary':'PE exception entry' if off_end else 'through first return',
                           'insns':insns}
            while addr<stop:
                length=ida_ua.create_insn(addr)
                if length<=0:
                    inst=ida_ua.insn_t();length=ida_ua.decode_insn(inst,addr)
                if length<=0: break
                mnem=idc.print_insn_mnem(addr).lower()
                d={'va':hx(addr),'asm':line(addr)}
                if mnem=='call' and idc.get_operand_type(addr,0)==ida_ua.o_near:
                    d['direct_call']=hx(idc.get_operand_value(addr,0))
                insns.append(d); addr+=length
                # compressBound has an early return and a forward branch.
                if not off_end and mnem in ('ret','retn') and not (name=='LZ4_compressBound' and addr<start+12): break
            f=ida_funcs.get_func(start)
            if not f: ida_funcs.add_func(start,addr)
            f=ida_funcs.get_func(start)
            row['ida_function_start']=hx(f.start_ea) if f else None
            row['ida_function_end']=hx(f.end_ea) if f else None
            inf['functions'].append(row)
            if inf['hexrays'] and f and f.start_ea==start:
                try:
                    cf=ida_hexrays.decompile(start)
                    assert cf
                    (out/(name+'.c')).write_text('/* IDA / Hex-Rays pseudocode, not original source. */\n'+str(cf)+'\n',encoding='utf-8')
                    row['pseudocode']=name+'.c'
                except Exception as err: row['decompilation_error']=str(err)
            info(f'{name} => {row.get("pseudocode") or row.get("decompilation_error") or "assembly only"}')
        inf['functions_recognized_at_save']=ida_funcs.get_func_qty()
        save(out/'ida-static.json',inf)
        info('Saving packed IDA database.')
    finally:
        idapro.close_database(True)
    info('Closed IDA database.')

if __name__=='__main__': main()
