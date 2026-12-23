"""Reopen the saved IDB (no changes saved), validate selected code, export a name/RVA index."""
import idapro
import hashlib, json, sys, warnings
from pathlib import Path
import pefile
import ida_bytes, ida_funcs, ida_hexrays, ida_kernwin, ida_nalt
warnings.filterwarnings('ignore',category=DeprecationWarning)
def sha(path):
    with path.open('rb') as f: return hashlib.file_digest(f,'sha256').hexdigest()
def main():
    out=Path(sys.argv[1]).resolve()
    data=json.loads((out/'ida-static.json').read_text(encoding='utf8'))
    meta=json.loads((out/'pe-inventory.json').read_text(encoding='utf8'))
    assert data['sha256']==meta['sha256']==sha(Path(meta['source']))==sha(out/'DFO.exe')
    db=out/Path(data['db_path']).name
    digest=sha(db)
    pe=pefile.PE(str(out/'DFO.exe'),fast_load=True)
    assert idapro.open_database(str(db),False)==0
    verified=[]
    try:
        base=ida_nalt.get_imagebase()
        assert ida_nalt.retrieve_input_file_sha256().hex()==data['sha256'] and base==int(data['base'],16)
        assert ida_hexrays.init_hexrays_plugin()
        for r in data['functions']:
            va=int(r['va'],16); end=int(r['ida_function_end'],16); f=ida_funcs.get_func(va)
            assert f and f.start_ea==va and f.end_ea==end
            code=ida_bytes.get_bytes(va,end-va)
            assert code==pe.get_data(va-base,end-va)
            cf=ida_hexrays.decompile(va); saved=(out/r['pseudocode']).read_text(encoding='utf8')
            # Local variable identifiers and type rendering need not be byte-stable between sessions.
            assert cf and saved.strip() and r['export'] in str(cf) and r['export'] in saved
            verified.append({'name':r['export'],'va':hex(va),'function_bytes':len(code),
                             'function_sha256':hashlib.sha256(code).hexdigest(),'pseudocode_file_sha256':sha(out/r['pseudocode'])})
        ep=int(data['entry'],16)
        assert ida_bytes.get_bytes(ep,6)==pe.get_data(ep-base,6)
        n=ida_funcs.get_func_qty()
        with (out/'functions-index.txt').open('w',encoding='utf8') as out_index:
            out_index.write('VA\tRVA\tEND_OF_ENTRY_CHUNK_VA\tIDA_NAME\n')
            for i in range(n):
                f=ida_funcs.getn_func(i)
                out_index.write(f'{f.start_ea:#x}\t{f.start_ea-base:#x}\t{f.end_ea:#x}\t{ida_funcs.get_func_name(f.start_ea)}\n')
        assert n==data['functions_recognized_at_save']
    finally: idapro.close_database(False)
    assert sha(db)==digest
    receipt={'database_reopened':True,'database_sha256':digest,'database_bytes':db.stat().st_size,
             'source_and_copy_sha256':data['sha256'],'index_rows':n,'index_sha256':sha(out/'functions-index.txt'),
             'entry_first_six_bytes_match':True,'checked_functions':verified,'target_executed':False,
             'coverage':'IDA loader + bounded static analysis; not whole-image completed autoanalysis.'}
    (out/'verification.json').write_text(json.dumps(receipt,indent=2)+'\n',encoding='utf8')
    print(f"Verified {n} index rows, {len(verified)} decompilations and the original input hash.")
if __name__=='__main__': main()
