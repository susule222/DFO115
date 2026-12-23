"""Only new temp SQLite files; no real role, UI, network, or live database access."""
import json
import os
from pathlib import Path
import sqlite3
import subprocess
import tempfile
import unittest
from test_native_store import database,SCHEMA2,SCHEMA3
from test_native_inventory_store import SCHEMA4

ROOT=Path(__file__).resolve().parents[1]
BIN=Path(os.environ.get('DFO115_NATIVE_EQUIPMENT_STORE_SELFTEST',ROOT/'build/Release/dfo115_native_equipment_store_selftest.exe'))
SCHEMA5='''
CREATE TABLE native_inventory(role INTEGER NOT NULL REFERENCES characters(id) CHECK(typeof(role)='integer' AND role>0),
slot INTEGER NOT NULL CHECK(typeof(slot)='integer' AND slot BETWEEN 1 AND 32767),
template_id INTEGER NOT NULL CHECK(typeof(template_id)='integer' AND template_id BETWEEN 1 AND 4294967295),
data INTEGER NOT NULL CHECK(typeof(data)='integer' AND data BETWEEN 0 AND 4294967295),
durability INTEGER NOT NULL CHECK(typeof(durability)='integer' AND durability BETWEEN 0 AND 65535),
revision INTEGER NOT NULL CHECK(typeof(revision)='integer' AND revision>0),PRIMARY KEY(role,slot));
INSERT INTO native_inventory VALUES(1,9,10400,0,60,7),(1,65,1000,30,0,9),(2,9,10400,0,1,3);
PRAGMA user_version=5;
'''

SCHEMA6='''
CREATE TABLE native_equipment(role INTEGER NOT NULL REFERENCES characters(id) CHECK(typeof(role)='integer' AND role>0),
slot INTEGER NOT NULL CHECK(typeof(slot)='integer' AND slot=15),
template_id INTEGER NOT NULL CHECK(typeof(template_id)='integer' AND template_id=10400),
data INTEGER NOT NULL CHECK(typeof(data)='integer' AND data=0),
durability INTEGER NOT NULL CHECK(typeof(durability)='integer' AND durability BETWEEN 1 AND 60),
revision INTEGER NOT NULL CHECK(typeof(revision)='integer' AND revision>0),PRIMARY KEY(role,slot));
INSERT INTO native_equipment VALUES(1,15,10400,0,37,9223372036854775807),(2,15,10400,0,1,13);
PRAGMA user_version=6;
'''

class EquipmentStoreTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory(prefix='dfo115-equipment-store-');self.addCleanup(self.temp.cleanup)
        self.path=Path(self.temp.name)/'disposable.sqlite';self.run_tool('--fresh')

    def run_tool(self,mode,success=True):
        p=subprocess.run([str(BIN),str(self.path),mode],capture_output=True,text=True,timeout=30)
        if success:self.assertEqual(p.returncode,0,p.stderr);self.assertTrue(json.loads(p.stdout)['success'])
        else:self.assertNotEqual(p.returncode,0,p.stdout)

    def snapshot(self,inventory=True,equipment=False):
        tables=['accounts','characters','native_positions','native_tutorials','native_account_options','native_account_u16_options']
        if inventory:tables.append('native_inventory')
        if equipment:tables.append('native_equipment')
        with database(self.path) as db:return {t:db.execute('SELECT * FROM '+t+' ORDER BY 1,2').fetchall() for t in tables}

    def schema5(self):
        with database(self.path) as db:db.executescript(SCHEMA2+SCHEMA3+SCHEMA4+SCHEMA5)

    def test_schema5_migration_preserves_all_seven_tables_and_grants_nothing(self):
        self.schema5();before=self.snapshot();self.run_tool('--enable');self.run_tool('--enable');self.run_tool('--open')
        self.assertEqual(self.snapshot(),before)
        with database(self.path) as db:
            self.assertEqual(db.execute('PRAGMA user_version').fetchone()[0],9)
            self.assertEqual(db.execute('SELECT * FROM native_equipment').fetchall(),[])

    def schema6(self):
        self.schema5()
        with database(self.path) as db:db.executescript(SCHEMA6)

    def test_schema6_to7_maps_only_slot_and_keeps_all_fields(self):
        self.schema6();before=self.snapshot();self.run_tool('--open')
        with database(self.path) as db:
            old=db.execute('SELECT * FROM native_equipment ORDER BY role').fetchall()
            self.assertEqual(db.execute('PRAGMA user_version').fetchone()[0],6)
        self.run_tool('--enable');self.run_tool('--open');self.run_tool('--enable')
        self.assertEqual(self.snapshot(),before)
        with database(self.path) as db:
            self.assertEqual(db.execute('PRAGMA user_version').fetchone()[0],9)
            self.assertEqual(db.execute('SELECT * FROM native_equipment ORDER BY role').fetchall(),[(r[0],14,*r[2:]) for r in old])
            self.assertEqual(db.execute('PRAGMA foreign_key_check').fetchall(),[])
            self.assertEqual(db.execute("SELECT name FROM sqlite_master WHERE name='native_equipment_v7'").fetchall(),[])
            with self.assertRaises(sqlite3.IntegrityError):db.execute('UPDATE native_equipment SET slot=15')

    def test_schema6_unknown_slot_rejected_without_rewrite(self):
        self.schema6()
        with database(self.path) as db:
            db.execute('PRAGMA ignore_check_constraints=ON');db.execute('UPDATE native_equipment SET slot=14 WHERE role=1')
        before=self.snapshot(equipment=True);self.run_tool('--open',False);self.run_tool('--enable',False)
        self.assertEqual(self.snapshot(equipment=True),before)
        with database(self.path) as db:self.assertEqual(db.execute('PRAGMA user_version').fetchone()[0],6)

    def test_schema7_rejects_legacy_slot_corruption(self):
        self.schema6();self.run_tool('--enable')
        with database(self.path) as db:
            db.execute('PRAGMA ignore_check_constraints=ON');db.execute('UPDATE native_equipment SET slot=15 WHERE role=1')
        before=self.snapshot(equipment=True);self.run_tool('--open',False);self.run_tool('--enable',False)
        self.assertEqual(self.snapshot(equipment=True),before)

    def test_schema6_rebuild_collision_rolls_back(self):
        self.schema6()
        with database(self.path) as db:db.execute('CREATE TABLE native_equipment_v7(blocker INTEGER)')
        before=self.snapshot(equipment=True);self.run_tool('--enable',False)
        self.assertEqual(self.snapshot(equipment=True),before)
        with database(self.path) as db:self.assertEqual(db.execute('PRAGMA user_version').fetchone()[0],6)

    def test_schema6_rebuild_fk_drop_failure_rolls_back_copy(self):
        self.schema6()
        with database(self.path) as db:
            db.executescript('CREATE TABLE synthetic_dependency(role INTEGER,slot INTEGER,FOREIGN KEY(role,slot) REFERENCES native_equipment(role,slot));INSERT INTO synthetic_dependency VALUES(1,15);')
        before=self.snapshot(equipment=True);self.run_tool('--enable',False)
        self.assertEqual(self.snapshot(equipment=True),before)
        with database(self.path) as db:
            self.assertEqual(db.execute('PRAGMA user_version').fetchone()[0],6)
            self.assertEqual(db.execute('SELECT * FROM synthetic_dependency').fetchall(),[(1,15)])
            self.assertEqual(db.execute("SELECT name FROM sqlite_master WHERE name='native_equipment_v7'").fetchall(),[])

    def test_http_fresh_remains1(self):
        self.run_tool('--open')
        with database(self.path) as db:
            self.assertEqual(db.execute('PRAGMA user_version').fetchone()[0],1)
            self.assertEqual(db.execute("SELECT count(*) FROM sqlite_master WHERE name LIKE 'native_%'").fetchone()[0],0)

    def test_migration_conflict_rolls_back(self):
        self.schema5();before=self.snapshot()
        with database(self.path) as db:db.execute('CREATE TABLE native_equipment(blocker INTEGER)')
        self.run_tool('--enable',False);self.assertEqual(self.snapshot(),before)
        with database(self.path) as db:self.assertEqual(db.execute('PRAGMA user_version').fetchone()[0],5)

    def test_wear_unwear_new_connections_and_preservation(self):
        self.run_tool('--setup');before=self.snapshot(inventory=False)
        self.run_tool('--equip9');self.run_tool('--readwear');self.run_tool('--unequip10');self.run_tool('--readunwear')
        self.assertEqual(self.snapshot(inventory=False),before)
        with database(self.path) as db:
            self.assertEqual(db.execute('SELECT * FROM native_inventory WHERE role=1 AND slot=9').fetchall(),[])
            self.assertEqual(db.execute('SELECT * FROM native_inventory WHERE role=1 AND slot=10').fetchall(),[(1,10,10400,0,60,3)])
            self.assertEqual(db.execute('SELECT * FROM native_inventory WHERE role=2').fetchall(),[(2,9,10400,0,30,1)])

    def test_business_rejections_preserve_all_rows(self):
        self.run_tool('--setup');before=self.snapshot(equipment=True);self.run_tool('--reject-common');self.assertEqual(self.snapshot(equipment=True),before)
        for template,data,durability in [(1000,0,30),(10400,1,30),(10400,0,0),(10400,0,61)]:
            with database(self.path) as db:db.execute('UPDATE native_inventory SET template_id=?,data=?,durability=? WHERE role=1 AND slot=9',(template,data,durability))
            before=self.snapshot(equipment=True);self.run_tool('--reject-source');self.assertEqual(self.snapshot(equipment=True),before)

    def test_transfer_delete_failure_rolls_back_inserted_destination(self):
        self.run_tool('--setup');before=self.snapshot(equipment=True)
        with database(self.path) as db:db.executescript("CREATE TRIGGER injected_failure BEFORE DELETE ON native_inventory BEGIN SELECT RAISE(ABORT,'wear failure');END;")
        self.run_tool('--failwear');self.assertEqual(self.snapshot(equipment=True),before)
        with database(self.path) as db:db.execute('DROP TRIGGER injected_failure')
        self.run_tool('--equip9');before=self.snapshot(equipment=True)
        with database(self.path) as db:db.executescript("CREATE TRIGGER injected_failure BEFORE DELETE ON native_equipment BEGIN SELECT RAISE(ABORT,'unwear failure');END;")
        self.run_tool('--failunwear');self.assertEqual(self.snapshot(equipment=True),before)

    def test_revision_overflow_both_directions(self):
        self.run_tool('--setup')
        with database(self.path) as db:db.execute('UPDATE native_inventory SET revision=9223372036854775807 WHERE role=1 AND slot=9')
        before=self.snapshot(equipment=True);self.run_tool('--failwear');self.assertEqual(self.snapshot(equipment=True),before)
        with database(self.path) as db:db.execute('UPDATE native_inventory SET revision=1 WHERE role=1 AND slot=9')
        self.run_tool('--equip9')
        with database(self.path) as db:db.execute('UPDATE native_equipment SET revision=9223372036854775807 WHERE role=1')
        before=self.snapshot(equipment=True);self.run_tool('--failunwear');self.assertEqual(self.snapshot(equipment=True),before)

    def race(self,modes):
        procs=[subprocess.Popen([str(BIN),str(self.path),m],stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True) for m in modes]
        outputs=[p.communicate(timeout=30) for p in procs];self.assertEqual(sorted(p.returncode for p in procs),[0,1],outputs)

    def test_concurrent_transfers_cannot_duplicate_or_overwrite(self):
        self.run_tool('--setup');before=self.snapshot(inventory=False)
        self.race(['--equip9','--equip48'])
        with database(self.path) as db:
            self.assertEqual(db.execute('SELECT count(*) FROM native_equipment WHERE role=1').fetchone()[0],1)
            self.assertEqual(db.execute('SELECT count(*) FROM native_inventory WHERE role=1 AND template_id=10400').fetchone()[0],1)
        self.race(['--unequip10','--unequip11'])
        with database(self.path) as db:
            self.assertEqual(db.execute('SELECT count(*) FROM native_equipment WHERE role=1').fetchone()[0],0)
            self.assertEqual(db.execute('SELECT count(*) FROM native_inventory WHERE role=1 AND template_id=10400').fetchone()[0],2)
            self.assertEqual(db.execute('SELECT count(*) FROM native_inventory WHERE role=1 AND slot IN(10,11)').fetchone()[0],1)
        self.assertEqual(self.snapshot(inventory=False),before)

    def test_sql_constraints_and_malformed_constructor(self):
        self.run_tool('--setup')
        with database(self.path) as db:
            db.execute('PRAGMA foreign_keys=ON')
            for row in [(99999,14,10400,0,30,1),(1,15,10400,0,30,1),(1,14,10401,0,30,1),(1,14,10400,1,30,1),(1,14,10400,0,0,1),(1,14,10400,0,61,1),(1,14,10400,0,30,0)]:
                with self.assertRaises(sqlite3.IntegrityError):db.execute('INSERT INTO native_equipment VALUES(?,?,?,?,?,?)',row)
                db.rollback()
            db.execute('DROP TABLE native_equipment')
            db.execute('CREATE TABLE native_equipment(role INTEGER,slot INTEGER,template_id INTEGER,data INTEGER,durability INTEGER,revision INTEGER)')
        self.run_tool('--open',False)

if __name__=='__main__':unittest.main()
