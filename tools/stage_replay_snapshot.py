"""Stage a new private copy of the last closed LabSlayer9 replay, never the town DB."""
import argparse
from contextlib import closing
from hashlib import sha256
import json
from pathlib import Path
import sqlite3

ROOT = Path(__file__).resolve().parents[1]
LAB = ROOT / 'build' / '115us-isolation'
ORIGINAL = '5d410b36e68b8b49d276a130a7279b7231b4421eb048feabae872ea4d56aa083'
REPLAY = '151d8e967c466d5e17224cba9edea5315459fb8a34a84da81662f48c2815f2a4'
UNCHANGED = ('accounts', 'characters', 'native_positions', 'native_tutorials',
             'native_inventory', 'native_equipment', 'native_account_options',
             'native_account_u16_options')


def closed_bytes(path, expected):
    if path.stat().st_size > 16 * 1024 * 1024 or any(
            Path(str(path) + suffix).exists() for suffix in ('-wal', '-shm', '-journal')):
        raise ValueError('closed, bounded SQLite snapshot required')
    raw = path.read_bytes()
    if sha256(raw).hexdigest() != expected:
        raise ValueError('unrecognized snapshot hash: ' + path.name)
    return raw


def audit(original, replay):
    def ro(path):
        return closing(sqlite3.connect(path.as_uri() + '?mode=ro&immutable=1', uri=True))
    with ro(original) as src, ro(replay) as db:
        if db.execute('pragma quick_check').fetchall() != [('ok',)] or db.execute(
                'pragma user_version').fetchone() != (9,):
            raise ValueError('invalid schema or SQLite integrity')
        for table in UNCHANGED:
            sql = 'SELECT * FROM ' + table + ' ORDER BY rowid'
            if src.execute(sql).fetchall() != db.execute(sql).fetchall():
                raise ValueError('saved data differs in ' + table)
        if db.execute('SELECT id,account,name,level FROM characters').fetchall() != [(1, 1, 'LabSlayer9', 1)]:
            raise ValueError('wrong replay roster')
        checkpoint = db.execute('SELECT town,area,x,y FROM native_positions WHERE role=1').fetchone()
        if checkpoint != (38, 0, 1096, 207):
            raise ValueError('town checkpoint mismatch')
        born = db.execute('SELECT role,route,stage,attempts,revision,clear_event_id FROM native_birth').fetchall()
        if born != [(1, 7115, 1, 2, 3, '')]:
            raise ValueError('requires unfinished R23/R24 replay')
        return dict(role='LabSlayer9', checkpoint=checkpoint, birth=born[0], equal_tables=list(UNCHANGED),
                    options=db.execute('SELECT count(*) FROM native_account_u16_options').fetchone()[0])


def stage(out):
    meta = json.loads((ROOT / 'evidence/prologue-r22-save-copy.json').read_text(encoding='utf-8-sig'))
    original, replay, out = (Path(p).resolve(strict=True) for p in (meta['source'], meta['copy'], out))
    for d in (original.parent, replay.parent, out):
        if d.parent.parent != LAB or not d.parent.name.startswith('firstflight-') or d.name != 'guest-evidence':
            raise ValueError('only isolated guest-evidence folders are allowed')
    if out in (original.parent, replay.parent) or any(out.iterdir()):
        raise ValueError('fresh empty output directory required')
    closed_bytes(original, ORIGINAL)
    raw = closed_bytes(replay, REPLAY)
    dest = out / 'prologue-replay.sqlite'
    with dest.open('xb') as stream:
        stream.write(raw)
    closed_bytes(dest, REPLAY)
    result = audit(original, dest)
    closed_bytes(original, ORIGINAL)
    closed_bytes(replay, REPLAY)
    return dict(result, original_sha256=ORIGINAL, staged_sha256=REPLAY, source_unchanged=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('out', type=Path)
    print(json.dumps(stage(parser.parse_args().out), indent=2))
