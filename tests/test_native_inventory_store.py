"""Inventory schema5 tests exclusively create disposable synthetic databases."""
from pathlib import Path
import json
import os
import sqlite3
import subprocess
import tempfile
import unittest
from test_native_store import database,SCHEMA2,SCHEMA3

ROOT=Path(__file__).resolve().parents[1]
BIN=Path(os.environ.get('DFO115_NATIVE_INVENTORY_STORE_SELFTEST',ROOT/'build/Release/dfo115_native_inventory_store_selftest.exe'))
SCHEMA4='''
CREATE TABLE native_account_u16_options(account INTEGER NOT NULL REFERENCES accounts(id) CHECK(account>0),
"index" INTEGER NOT NULL CHECK(typeof("index")='integer' AND "index" BETWEEN 0 AND 285 AND "index"!=263),
value INTEGER NOT NULL CHECK(typeof(value)='integer' AND value BETWEEN 0 AND 65535 AND ("index"!=198 OR value IN(0,1))),
revision INTEGER NOT NULL CHECK(typeof(revision)='integer' AND revision>0),PRIMARY KEY(account,"index"));
INSERT INTO native_account_u16_options SELECT account,198,option198,revision FROM native_account_options;
INSERT INTO native_account_u16_options VALUES(1,20,456,9),(2,285,65535,2);
PRAGMA user_version=4;
'''

class InventoryStoreTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory(prefix='dfo115-inventory-store-schema5-');self.addCleanup(self.temp.cleanup)
        self.path=Path(self.temp.name)/'disposable.sqlite';self.run_tool('--fresh')

    def run_tool(self,mode,success=True):
        p=subprocess.run([str(BIN),str(self.path),mode],capture_output=True,text=True,timeout=30)
        if success:self.assertEqual(p.returncode,0,p.stderr);self.assertTrue(json.loads(p.stdout)['success'])
        else:self.assertNotEqual(p.returncode,0,p.stdout)

    def schema4(self):
        with database(self.path) as db:db.executescript(SCHEMA2+SCHEMA3+SCHEMA4)

    def old_rows(self):
        with database(self.path) as db:
            return {t:db.execute('SELECT * FROM '+t+' ORDER BY 1,2').fetchall() for t in
                    ['accounts','characters','native_positions','native_tutorials','native_account_options','native_account_u16_options']}

    def test_fresh_no_native_state(self):
        self.run_tool('--open')
        with database(self.path) as db:
            self.assertEqual(db.execute('PRAGMA user_version').fetchone()[0],1)
            self.assertEqual(db.execute("SELECT count(*) FROM sqlite_master WHERE name='native_inventory'").fetchone()[0],0)

    def test_schema4_preservation_empty_migration_and_persistence(self):
        self.schema4();before=self.old_rows();self.run_tool('--enable')
        with database(self.path) as db:
            self.assertEqual(db.execute('PRAGMA user_version').fetchone()[0],9)
            self.assertEqual(db.execute('SELECT * FROM native_inventory').fetchall(),[])
        self.assertEqual(self.old_rows(),before)
        self.run_tool('--exercise');self.run_tool('--read');self.run_tool('--open')
        self.assertEqual(self.old_rows(),before)

    def test_schema1_full_migration(self):
        self.run_tool('--exercise');self.run_tool('--read')
        with database(self.path) as db:self.assertEqual(db.execute('PRAGMA user_version').fetchone()[0],9)

    def test_schema4_failed_migration_rolls_back(self):
        self.schema4();before=self.old_rows()
        with database(self.path) as db:db.execute('CREATE TABLE native_inventory(blocker INTEGER)')
        self.run_tool('--enable',False)
        self.assertEqual(self.old_rows(),before)
        with database(self.path) as db:self.assertEqual(db.execute('PRAGMA user_version').fetchone()[0],4)

    def test_failed_update_and_sql_bounds(self):
        self.schema4();self.run_tool('--exercise')
        with database(self.path) as db:
            old=db.execute('SELECT * FROM native_inventory ORDER BY role,slot').fetchall()
            db.executescript("CREATE TRIGGER test_abort BEFORE UPDATE ON native_inventory BEGIN SELECT RAISE(ABORT,'test failure');END;")
        self.run_tool('--write-failure')
        with database(self.path) as db:
            self.assertEqual(db.execute('SELECT * FROM native_inventory ORDER BY role,slot').fetchall(),old)
            db.execute('DROP TRIGGER test_abort');db.commit();db.execute('PRAGMA foreign_keys=ON')
            for row in [(999999,2,1,0,0,1),(1,0,1,0,0,1),(1,32768,1,0,0,1),(1,2,0,0,0,1),
                        (1,2,4294967296,0,0,1),(1,2,1,-1,0,1),(1,2,1,4294967296,0,1),
                        (1,2,1,0,65536,1),(1,2,1,0,0,0),(1,2,1,0.5,0,1)]:
                with self.assertRaises(sqlite3.IntegrityError):db.execute('INSERT INTO native_inventory VALUES(?,?,?,?,?,?)',row)
                db.rollback()
            self.assertEqual(db.execute('PRAGMA foreign_key_check').fetchall(),[])

    def test_constructor_rejects_malformed_inventory(self):
        self.schema4()
        with database(self.path) as db:
            db.executescript('CREATE TABLE native_inventory(role INTEGER,slot INTEGER,template_id INTEGER,data INTEGER,durability INTEGER,revision INTEGER);PRAGMA user_version=5;')
        self.run_tool('--open',False)

if __name__=='__main__':unittest.main()
