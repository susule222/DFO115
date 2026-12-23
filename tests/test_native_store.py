"""Schema5 migration tests only on newly generated disposable SQLite databases."""
from contextlib import contextmanager
import json
import os
from pathlib import Path
import sqlite3
import subprocess
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[1]
BIN=Path(os.environ.get('DFO115_NATIVE_STORE_SELFTEST',ROOT/'build/Release/dfo115_native_store_selftest.exe'))
SCHEMA2='''
CREATE TABLE native_positions(role INTEGER PRIMARY KEY REFERENCES characters(id),
town INTEGER NOT NULL CHECK(town BETWEEN 1 AND 65535),area INTEGER NOT NULL CHECK(area BETWEEN 0 AND 65535),
x INTEGER NOT NULL CHECK(x BETWEEN 0 AND 4096),y INTEGER NOT NULL CHECK(y BETWEEN 0 AND 4096),
revision INTEGER NOT NULL CHECK(revision>0));
CREATE TABLE native_tutorials(role INTEGER NOT NULL REFERENCES characters(id),
guide_index INTEGER NOT NULL CHECK(guide_index BETWEEN 0 AND 100),
completed INTEGER NOT NULL CHECK(completed IN(0,1)),PRIMARY KEY(role,guide_index));
UPDATE characters SET x=611,y=234 WHERE id=1;
INSERT INTO native_positions VALUES(1,38,0,611,234,2);
INSERT INTO native_tutorials VALUES(1,9,1),(1,10,0);
PRAGMA user_version=2;
'''
SCHEMA3='''
CREATE TABLE native_account_options(account INTEGER PRIMARY KEY REFERENCES accounts(id) CHECK(account>0),
option198 INTEGER NOT NULL CHECK(typeof(option198)='integer' AND option198 IN(0,1)),
revision INTEGER NOT NULL CHECK(typeof(revision)='integer' AND revision>0));
INSERT INTO native_account_options VALUES(1,1,7),(2,0,3);
PRAGMA user_version=3;
'''

@contextmanager
def database(path):
    db=sqlite3.connect(path)
    try:
        with db:yield db
    finally:db.close()

class NativeStoreTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory(prefix='dfo115-native-store-schema5-')
        self.addCleanup(self.temp.cleanup)
        self.path=Path(self.temp.name)/'disposable.sqlite'

    def run_tool(self,mode=None,success=True):
        args=[str(BIN),str(self.path)]+([mode] if mode else [])
        p=subprocess.run(args,capture_output=True,text=True,timeout=30)
        if success:
            self.assertEqual(p.returncode,0,p.stderr)
            self.assertTrue(all(json.loads(p.stdout).values()))
        else:self.assertNotEqual(p.returncode,0,p.stdout)

    def fresh(self):self.run_tool('--fresh-only')

    def snapshot(self):
        with database(self.path) as db:
            return {t:db.execute('SELECT * FROM '+t+' ORDER BY 1,2').fetchall()
                    for t in ('accounts','characters','native_positions','native_tutorials')}

    def test_fresh_http_stays_schema1(self):
        self.fresh();self.run_tool('--open')
        with database(self.path) as db:
            self.assertEqual(db.execute('PRAGMA user_version').fetchone()[0],1)
            self.assertEqual(db.execute("SELECT count(*) FROM sqlite_master WHERE name LIKE 'native_%'").fetchone()[0],0)

    def test_schema1_full_migration(self):
        self.run_tool()
        with database(self.path) as db:
            self.assertEqual(db.execute('PRAGMA user_version').fetchone()[0],9)
            self.assertEqual(db.execute('SELECT option198,revision FROM native_account_options').fetchall(),[(1,1)])

    def test_schema2_preservation_isolation_restart_constraints(self):
        self.fresh()
        with database(self.path) as db:db.executescript(SCHEMA2)
        before=self.snapshot()
        self.run_tool('--migrate-schema2');self.run_tool('--open');self.run_tool('--enable')
        self.assertEqual(self.snapshot(),before) # byte-identical credential blobs and all role/native state
        with database(self.path) as db:
            self.assertEqual(db.execute('PRAGMA user_version').fetchone()[0],9)
            self.assertEqual(db.execute('SELECT account,option198,revision FROM native_account_options ORDER BY account').fetchall(),[(1,0,2),(2,0,1)])
            db.execute('PRAGMA foreign_keys=ON')
            for sql in ["INSERT INTO native_account_options VALUES(999999,1,1)",
                        "UPDATE native_account_options SET option198=2 WHERE account=1",
                        "UPDATE native_account_options SET option198=0.5 WHERE account=1",
                        "UPDATE native_account_options SET revision=0 WHERE account=1"]:
                with self.assertRaises(sqlite3.IntegrityError):db.execute(sql)
                db.rollback()
            self.assertEqual(db.execute('PRAGMA foreign_key_check').fetchall(),[])

    def test_migration_rollback_from1_and2(self):
        self.fresh()
        with database(self.path) as db:db.execute('CREATE TABLE native_account_options(blocker INTEGER)')
        self.run_tool('--enable',False)
        with database(self.path) as db:
            self.assertEqual(db.execute('PRAGMA user_version').fetchone()[0],1)
            self.assertEqual(db.execute("SELECT count(*) FROM sqlite_master WHERE name IN('native_positions','native_tutorials')").fetchone()[0],0)
            db.executescript(SCHEMA2)
        before=self.snapshot();self.run_tool('--enable',False)
        self.assertEqual(self.snapshot(),before)
        with database(self.path) as db:self.assertEqual(db.execute('PRAGMA user_version').fetchone()[0],2)

    def test_schema3_malformed_table_rejected(self):
        self.fresh()
        with database(self.path) as db:
            db.executescript(SCHEMA2)
            db.executescript('CREATE TABLE native_account_options(account INTEGER PRIMARY KEY, option198 INTEGER NOT NULL,revision INTEGER NOT NULL);PRAGMA user_version=3;')
        self.run_tool('--open',False)

    def schema3(self):
        self.fresh()
        with database(self.path) as db:db.executescript(SCHEMA2+SCHEMA3)

    def option_snapshot(self):
        with database(self.path) as db:
            return [db.execute('SELECT * FROM '+t+' ORDER BY 1,2').fetchall() for t in
                    ('native_account_options','native_account_u16_options')]

    def test_schema3_to4_batch_isolation_restart_and_sql_constraints(self):
        self.schema3();before=self.snapshot();self.run_tool('--enable')
        with database(self.path) as db:
            self.assertEqual(db.execute('PRAGMA user_version').fetchone()[0],9)
            self.assertEqual(db.execute('SELECT * FROM native_account_u16_options ORDER BY account').fetchall(),[(1,198,1,7),(2,198,0,3)])
        self.run_tool('--batch');self.run_tool('--open');self.run_tool('--enable')
        self.assertEqual(self.snapshot(),before)
        mirror,rows=self.option_snapshot()
        self.assertEqual(mirror,[(1,0,8),(2,0,3)])
        self.assertEqual(rows,[(1,0,0,1),(1,20,456,1),(1,198,0,8),(1,285,65535,1),(2,198,0,3)])
        with database(self.path) as db:
            db.execute('PRAGMA foreign_keys=ON')
            for row in [(1,263,1,1),(1,286,1,1),(1,-1,1,1),(1,21,-1,1),(1,21,65536,1),(1,21,0.5,1),(99999,21,1,1),(1,21,1,0)]:
                with self.assertRaises(sqlite3.IntegrityError):db.execute('INSERT INTO native_account_u16_options VALUES(?,?,?,?)',row)
                db.rollback()

    def test_mid_transaction_failure_rolls_back_both_tables(self):
        self.schema3();self.run_tool('--enable');before=self.option_snapshot()
        with database(self.path) as db:
            db.executescript('''CREATE TRIGGER test_fail_second BEFORE INSERT ON native_account_u16_options
WHEN NEW."index"=20 BEGIN SELECT RAISE(ABORT,'injected second-row failure');END;''')
        self.run_tool('--batch-fail');self.assertEqual(self.option_snapshot(),before)
        self.run_tool('--open')

    def test_schema3_migration_failure_rolls_back(self):
        self.schema3();before=self.snapshot()
        with database(self.path) as db:db.execute('CREATE TABLE native_account_u16_options(blocker INTEGER)')
        self.run_tool('--enable',False);self.assertEqual(self.snapshot(),before)
        with database(self.path) as db:
            self.assertEqual(db.execute('PRAGMA user_version').fetchone()[0],3)
            self.assertEqual(db.execute('SELECT * FROM native_account_options ORDER BY account').fetchall(),[(1,1,7),(2,0,3)])

    def test_schema4_mirror_divergence_rejected(self):
        self.schema3();self.run_tool('--enable')
        with database(self.path) as db:db.execute('UPDATE native_account_options SET option198=0 WHERE account=1')
        self.run_tool('--open',False)

if __name__=='__main__':unittest.main()
