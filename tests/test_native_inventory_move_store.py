"""No target/UI/network: synthetic temp DB transaction and preservation tests."""
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from test_native_store import database

ROOT=Path(__file__).resolve().parents[1]
BIN=Path(os.environ.get('DFO115_NATIVE_INVENTORY_MOVE_STORE_SELFTEST',ROOT/'build/Release/dfo115_native_inventory_move_store_selftest.exe'))

class InventoryMoveTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory(prefix='dfo115-inventory-move-');self.addCleanup(self.temp.cleanup)
        self.path=Path(self.temp.name)/'disposable.sqlite';self.run_tool('--fresh')

    def run_tool(self,mode):
        p=subprocess.run([str(BIN),str(self.path),mode],capture_output=True,text=True,timeout=30)
        self.assertEqual(p.returncode,0,p.stderr);self.assertTrue(json.loads(p.stdout)['success'])

    def snapshot(self,inventory=False):
        with database(self.path) as db:
            tables=['accounts','characters','native_positions','native_tutorials','native_account_options','native_account_u16_options']
            if inventory:tables.append('native_inventory')
            return {t:db.execute('SELECT * FROM '+t+' ORDER BY 1,2').fetchall() for t in tables}

    def test_move_revision_boundary_and_reopen_preserves_other_state(self):
        before=self.snapshot();self.run_tool('--move');self.run_tool('--read');self.assertEqual(self.snapshot(),before)
        with database(self.path) as db:
            self.assertEqual(db.execute('PRAGMA user_version').fetchone()[0],9)
            self.assertEqual(db.execute('SELECT * FROM native_inventory WHERE role=1 AND slot IN(65,66)').fetchall(),[])
            self.assertEqual(db.execute('SELECT * FROM native_inventory WHERE role=1 AND slot=104').fetchall(),[(1,104,1000,30,0,3)])
            self.assertEqual(db.execute('PRAGMA foreign_key_check').fetchall(),[])

    def test_rejections_are_atomic(self):
        before=self.snapshot(True);self.run_tool('--reject');self.assertEqual(self.snapshot(True),before)

    def test_after_update_failure_rolls_back(self):
        before=self.snapshot(True)
        with database(self.path) as db:
            db.executescript("CREATE TRIGGER injected_move_failure AFTER UPDATE OF slot ON native_inventory BEGIN SELECT RAISE(ABORT,'test move failure');END;")
        self.run_tool('--fail');self.assertEqual(self.snapshot(True),before)

    def test_revision_overflow_rejected_without_deletion(self):
        with database(self.path) as db:db.execute('UPDATE native_inventory SET revision=9223372036854775807 WHERE role=1 AND slot=65')
        before=self.snapshot(True);self.run_tool('--fail');self.assertEqual(self.snapshot(True),before)

    def test_nonbaseline_quantity_or_durability_is_business_rejection(self):
        for quantity,durability in [(0,0),(1001,0),(30,1),(30,65535)]:
            with database(self.path) as db:db.execute('UPDATE native_inventory SET data=?,durability=? WHERE role=1 AND slot=65',(quantity,durability))
            before=self.snapshot(True);self.run_tool('--reject-baseline');self.assertEqual(self.snapshot(True),before)

    def test_two_connections_cannot_duplicate_source(self):
        before=self.snapshot()
        procs=[subprocess.Popen([str(BIN),str(self.path),mode],stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True) for mode in ['--single66','--single67']]
        results=[p.communicate(timeout=30) for p in procs]
        self.assertEqual(sorted(p.returncode for p in procs),[0,1],results)
        with database(self.path) as db:
            rows=db.execute('SELECT slot,template_id,data,revision FROM native_inventory WHERE role=1 AND slot IN(65,66,67)').fetchall()
            self.assertEqual(len(rows),1);self.assertIn(rows[0][0],[66,67]);self.assertEqual(rows[0][1:],(1000,30,2))
        self.assertEqual(self.snapshot(),before)

if __name__=='__main__':unittest.main()
