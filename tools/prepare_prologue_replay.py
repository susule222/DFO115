"""Copy the verified R19 save without opening it writable. Never change its role."""
import argparse
import hashlib
import json
import sqlite3
import subprocess
from contextlib import closing
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TABLES = ('accounts', 'characters', 'native_account_options', 'native_account_u16_options',
          'native_positions', 'native_tutorials', 'native_inventory', 'native_equipment')
def digest(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()

def prepare(source, outdir):
    source = source.resolve(strict=True)
    outdir = outdir.resolve(strict=True)
    if not (outdir.is_relative_to(ROOT/'build'/'115us-isolation') and source.is_relative_to(ROOT)):
        raise ValueError('workspace-only copy/isolated destination')
    dest = outdir/'prologue-replay.sqlite'
    if source == dest or any(Path(str(source)+s).exists() for s in ('-journal','-wal')):
        raise ValueError('closed reference required')
    original_hash = digest(source)
    with closing(sqlite3.connect(source.as_uri()+'?mode=ro', uri=True)) as original:
        if original.execute('PRAGMA user_version').fetchone() != (7,):
            raise ValueError('expected the original verified schema7 save')
        roles = original.execute('SELECT id,account,name,level FROM characters').fetchall()
        if len(roles)!=1 or roles[0][2:]!=('LabSlayer9',1):
            raise ValueError('not the verified LabSlayer9 roster')
        role, account = roles[0][:2]
        if original.execute('select town,area,x,y from native_positions where role=?',(role,)).fetchone()!=(38,0,1096,207):
            raise ValueError('checkpoint differs from approved baseline')
        with dest.open('xb'): pass
        with closing(sqlite3.connect(dest)) as copy:
            original.backup(copy)
        subprocess.run([ROOT/'build/Release/dfo115_native_prologue_fixture.exe','--migrate-replay-copy',dest],check=True)
        with closing(sqlite3.connect(dest)) as copy, copy:
            if copy.execute('select count(*) from native_birth').fetchone()!=(0,):
                raise ValueError('copy already has a birth state')
            same = {t: original.execute(f'select * from {t} order by rowid').fetchall()
                    == copy.execute(f'select * from {t} order by rowid').fetchall() for t in TABLES}
            if not all(same.values()): raise ValueError('baseline mismatch')
            copy.execute("insert into native_birth(role,route,stage,attempts,revision,attempt_id,clear_event_id) values(?,7115,0,0,1,'','')",(role,))
            if copy.execute('pragma integrity_check').fetchall()!=[('ok',)]: raise ValueError('copy integrity')
    if digest(source)!=original_hash: raise RuntimeError('original changed during copy')
    return dict(source=str(source),source_sha256=original_hash,copy=str(dest),copy_sha256=digest(dest),
                role='LabSlayer9',role_id=role,account_id=account,original_tables_equal=same,
                source_written=False,copy_only_birth_route=7115,town_checkpoint=[38,0,1096,207])

if __name__=='__main__':
    p=argparse.ArgumentParser()
    p.add_argument('source',type=Path);p.add_argument('outdir',type=Path)
    args=p.parse_args();print(json.dumps(prepare(args.source,args.outdir),indent=2,ensure_ascii=False))
