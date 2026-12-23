"""Isolated birth-state regression: ONLY newly created synthetic temp databases."""
import concurrent.futures
import json
import os
from pathlib import Path
import sqlite3
import subprocess
import tempfile
import unittest
from test_native_store import database
ROOT=Path(__file__).resolve().parents[1]
BIN=Path(os.environ.get('DFO115_NATIVE_BIRTH_STORE_SELFTEST',ROOT/'build/Release/dfo115_native_birth_store_selftest.exe'))
OLD=['accounts','characters','native_positions','native_tutorials','native_account_options','native_account_u16_options','native_inventory','native_equipment','native_vitals','native_recovery','native_cooldown','native_consumable_receipts']
MAX=9223372036854775807
class BirthStoreTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory(prefix='dfo115-birth-synthetic-');self.addCleanup(self.temp.cleanup)
        self.path=Path(self.temp.name)/'synthetic.sqlite';self.tool('fresh')
    def tool(self,mode,*args,code=0):
        p=subprocess.run([str(BIN),str(self.path),mode,*map(str,args)],text=True,capture_output=True,timeout=30)
        self.assertEqual(p.returncode,code,(p.stdout,p.stderr));return json.loads(p.stdout) if code==0 else p.stderr
    def snapshot(self,tables=OLD+['native_birth']):
        with database(self.path) as db:return {t:db.execute('SELECT * FROM '+t+' ORDER BY 1,2').fetchall() for t in tables}
    def setup_role(self):self.tool('setup');self.assertEqual(self.tool('create')['id'],3)
    def schema8(self):
        self.tool('setup')
        with database(self.path) as db:db.executescript('DROP TABLE native_birth;PRAGMA user_version=8;')
    def test_fresh_stays_http1_and_original_create_unchanged(self):
        self.tool('legacy');self.tool('create',code=1)
        with database(self.path) as db:
            self.assertEqual(db.execute('PRAGMA user_version').fetchone()[0],1)
            self.assertEqual(db.execute('SELECT count(*) FROM characters').fetchone()[0],3)
            self.assertEqual(db.execute("SELECT name FROM sqlite_master WHERE name='native_birth'").fetchall(),[])
    def test_schema8_migrates_empty_and_preserves_every_old_row(self):
        self.schema8();before=self.snapshot(OLD);self.tool('open');self.tool('enable');self.tool('enable');self.tool('open')
        self.assertEqual(self.snapshot(OLD),before);self.assertTrue(self.tool('get',1)['untracked'])
        with database(self.path) as db:
            self.assertEqual(db.execute('PRAGMA user_version').fetchone()[0],9)
            self.assertEqual(db.execute('SELECT * FROM native_birth').fetchall(),[])
    def test_migration_collision_rollback(self):
        self.schema8();before=self.snapshot(OLD)
        with database(self.path) as db:db.execute('CREATE TABLE native_birth(blocker INTEGER)')
        self.tool('enable',code=1);self.assertEqual(self.snapshot(OLD),before)
        with database(self.path) as db:self.assertEqual(db.execute('PRAGMA user_version').fetchone()[0],8)
    def test_explicit_create_only_pending_no_position_or_grant(self):
        self.tool('setup');before=self.snapshot();self.tool('create');b=self.tool('get')
        self.assertEqual((b['route'],b['stage'],b['attempts'],b['revision']),(7115,0,0,1))
        after=self.snapshot()
        for t in OLD:
            if t!='characters':self.assertEqual(after[t],before[t])
        self.assertEqual(after['characters'][:2],before['characters'])
        self.assertTrue(self.tool('get',1)['untracked']);self.assertTrue(self.tool('get',2,2)['untracked'])
        self.tool('legacy');self.assertTrue(self.tool('get',4)['untracked'])
    def test_creation_rejections_and_insert_failure_atomic(self):
        self.tool('setup');before=self.snapshot()
        self.tool('create','WrongRoute',7116,code=2);self.tool('create','InvalidOwner',7115,999,code=2)
        self.tool('create','LabSlayer9',code=3);self.tool('create','',code=2);self.assertEqual(self.snapshot(),before)
        with database(self.path) as db:db.executescript("CREATE TRIGGER fail_birth BEFORE INSERT ON native_birth BEGIN SELECT RAISE(ABORT,'synthetic');END;")
        self.tool('create',code=1);self.assertEqual(self.snapshot(),before)
    def test_capacity_enforced_without_orphan_birth(self):
        self.tool('setup')
        with database(self.path) as db:
            for i in range(15):db.execute('INSERT INTO characters(account,name) VALUES(1,?)',('Capacity'+str(i),))
        before=self.snapshot();self.tool('create',code=3);self.assertEqual(self.snapshot(),before)
    def test_begin_resume_retries_stale_revision_and_clear_guard(self):
        self.setup_role();before=self.snapshot();self.tool('complete',code=2);self.assertEqual(self.snapshot(),before)
        b=self.tool('begin');self.assertEqual((b['stage'],b['attempts'],b['revision']),(1,1,2))
        before=self.snapshot();self.assertEqual(self.tool('begin'),b);self.assertEqual(self.snapshot(),before)
        self.tool('begin',3,'attempt-B',1,code=2);self.assertEqual(self.snapshot(),before)
        b=self.tool('begin',3,'attempt-B',2);self.assertEqual((b['attempts'],b['revision']),(2,3))
        self.tool('open');self.assertEqual(self.tool('get'),b);before=self.snapshot()
        self.tool('complete',3,'attempt-A','clear-A',1,7115,code=2)
        self.tool('complete',3,'attempt-B','clear-B',0,7115,code=2)
        self.tool('complete',3,'attempt-B','clear-B',1,7116,code=2)
        self.assertEqual(self.snapshot(),before)
    def test_atomic_complete_fixed_return_and_duplicate_no_teleport(self):
        self.setup_role();preserved=self.snapshot();self.tool('begin');b=self.tool('complete');self.assertEqual((b['stage'],b['attempts'],b['revision']),(2,1,3))
        with database(self.path) as db:
            self.assertEqual(db.execute('SELECT town,area,x,y,revision FROM native_positions WHERE role=3').fetchone(),(38,0,1677,222,1))
            self.assertEqual(db.execute('SELECT x,y FROM characters WHERE id=3').fetchone(),(1677,222))
        after=self.snapshot()
        for t in OLD:
            if t not in ('characters','native_positions'):self.assertEqual(after[t],preserved[t])
        self.assertEqual(after['characters'][:2],preserved['characters'][:2]);self.assertEqual(after['native_positions'][0],preserved['native_positions'][0])
        self.tool('move');before=self.snapshot();self.assertEqual(self.tool('complete'),b);self.assertEqual(self.snapshot(),before)
        self.tool('complete',3,'attempt-A','different',code=2);self.tool('begin',3,'attempt-B',3,code=2);self.assertEqual(self.snapshot(),before)
    def test_ownership_and_legacy_untracked_are_not_completion(self):
        self.setup_role();before=self.snapshot()
        self.tool('get',3,2,code=2);self.tool('begin',3,'attempt-A',1,2,code=2);self.tool('complete',3,'attempt-A','clear-A',1,7115,2,code=2)
        for role in [1,999]:
            self.tool('begin',role,code=2);self.tool('complete',role,code=2)
        self.assertEqual(self.snapshot(),before)
    def test_complete_trigger_failure_rolls_back_both_coordinate_tables(self):
        self.setup_role();self.tool('begin');self.tool('move');before=self.snapshot()
        with database(self.path) as db:db.executescript("CREATE TRIGGER fail_finish BEFORE UPDATE ON native_birth WHEN NEW.stage=2 BEGIN SELECT RAISE(ABORT,'synthetic');END;")
        self.tool('complete',code=1);self.assertEqual(self.snapshot(),before)
    def test_postcondition_trigger_corruption_rolls_back(self):
        self.setup_role();self.tool('begin');before=self.snapshot()
        with database(self.path) as db:db.executescript("CREATE TRIGGER corrupt_return AFTER INSERT ON native_positions WHEN NEW.role=3 BEGIN UPDATE native_positions SET x=1 WHERE role=3;END;")
        self.tool('complete',code=1);self.assertEqual(self.snapshot(),before)
    def test_revision_overflow_does_not_move_or_complete(self):
        self.setup_role();self.tool('begin')
        with database(self.path) as db:db.execute('UPDATE native_birth SET revision=? WHERE role=3',(MAX,))
        before=self.snapshot();self.tool('begin',3,'attempt-B',MAX,code=1);self.tool('complete',code=1);self.assertEqual(self.snapshot(),before)
        with database(self.path) as db:db.execute('UPDATE native_birth SET revision=2 WHERE role=3')
        self.tool('move')
        with database(self.path) as db:db.execute('UPDATE native_positions SET revision=? WHERE role=3',(MAX,))
        before=self.snapshot();self.tool('complete',code=1);self.assertEqual(self.snapshot(),before)
    def test_concurrent_begin_cas_then_duplicate_completion(self):
        self.setup_role()
        def invoke(args):
            p=subprocess.run([str(BIN),str(self.path),*args],capture_output=True,text=True,timeout=30);return p.returncode,p.stdout,p.stderr
        with concurrent.futures.ThreadPoolExecutor(2) as pool:out=list(pool.map(invoke,[['begin','3','attempt-A','1'],['begin','3','attempt-B','1']]))
        self.assertEqual(sorted(r[0] for r in out),[0,2],out);b=self.tool('get');self.assertEqual(b['attempts'],1)
        args=['complete','3',b['attempt'],'clear-final']
        with concurrent.futures.ThreadPoolExecutor(2) as pool:out=list(pool.map(invoke,[args,args]))
        self.assertEqual([r[0] for r in out],[0,0],out);self.assertEqual(self.tool('get')['revision'],3)
        with database(self.path) as db:self.assertEqual(db.execute('SELECT revision FROM native_positions WHERE role=3').fetchone()[0],1)
    def test_constructor_rejects_unknown_route_state_and_bad_schema(self):
        self.setup_role()
        with database(self.path) as db:
            db.execute('PRAGMA ignore_check_constraints=ON');db.execute('UPDATE native_birth SET route=7116')
        self.tool('open',code=1)
        with database(self.path) as db:
            db.execute('PRAGMA ignore_check_constraints=ON');db.execute('UPDATE native_birth SET route=7115,stage=2')
        self.tool('open',code=1)
        with database(self.path) as db:
            db.execute('DROP TABLE native_birth');db.execute('CREATE TABLE native_birth(role INTEGER,route INTEGER,stage INTEGER,attempts INTEGER,revision INTEGER,attempt_id TEXT,clear_event_id TEXT)')
        self.tool('open',code=1)
if __name__=='__main__':unittest.main()
