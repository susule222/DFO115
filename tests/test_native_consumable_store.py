"""Synthetic temp DB only. No native client, real database or network."""
import concurrent.futures
import json
import os
from pathlib import Path
import sqlite3
import struct
import subprocess
import tempfile
import unittest
from test_native_store import database,SCHEMA2,SCHEMA3
from test_native_inventory_store import SCHEMA4
from test_native_equipment_store import SCHEMA5,SCHEMA6
ROOT=Path(__file__).resolve().parents[1]
BIN=Path(os.environ.get('DFO115_NATIVE_CONSUMABLE_STORE_SELFTEST',ROOT/'build/Release/dfo115_native_consumable_store_selftest.exe'))
OLD=['accounts','characters','native_positions','native_tutorials','native_account_options','native_account_u16_options','native_inventory','native_equipment']
NEW=['native_vitals','native_recovery','native_cooldown','native_consumable_receipts']
MAX=9223372036854775807

def f32(n):return struct.unpack('<f',struct.pack('<f',n))[0]

class ConsumableTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory(prefix='dfo115-consumable-');self.addCleanup(self.temp.cleanup)
        self.path=Path(self.temp.name)/'synthetic.sqlite';self.tool('fresh')

    def tool(self,mode,*args,code=0):
        return self._call(mode,*args,code=code)

    def _call(self,mode,*args,code=0):
        p=subprocess.run([str(BIN),str(self.path),mode,*map(str,args)],capture_output=True,text=True,timeout=30)
        self.assertEqual(p.returncode,code,(p.stdout,p.stderr));return json.loads(p.stdout) if code==0 else p.stderr

    def snapshot(self,tables=OLD+NEW):
        with database(self.path) as db:return {t:db.execute('SELECT * FROM '+t+' ORDER BY 1,2').fetchall() for t in tables}

    def setup_health(self,quantity=2,hp=1000):self.tool('setup',quantity);self.tool('init',hp)
    def consume(self,slot=65,now=10000,token=1,total=60,duration=1000,cooldown=3000,enabled=1,full=0,session='session-A',account=1,role=1,rules='synthetic-strawberry',code=0):
        return self.tool('consume',slot,now,token,total,duration,cooldown,enabled,full,session,account,role,rules,code=code)

    def test_http_schema1_and_missing_vitals(self):
        with database(self.path) as db:self.assertEqual(db.execute('PRAGMA user_version').fetchone()[0],1)
        self.tool('enable');self.assertFalse(self.tool('get')['exists']);self.consume(code=2)
        with database(self.path) as db:
            self.assertEqual(db.execute('PRAGMA user_version').fetchone()[0],9)
            for t in NEW:self.assertEqual(db.execute('SELECT count(*) FROM '+t).fetchone()[0],0)

    def test_schema7_preservation_and_empty_migration(self):
        with database(self.path) as db:db.executescript(SCHEMA2+SCHEMA3+SCHEMA4+SCHEMA5+SCHEMA6.replace('slot=15','slot=14').replace(',15,10400',',14,10400').replace('user_version=6','user_version=7'))
        before=self.snapshot(OLD);self.tool('open');self.tool('enable');self.tool('enable');self.tool('open');self.assertEqual(self.snapshot(OLD),before)
        with database(self.path) as db:
            self.assertEqual(db.execute('PRAGMA user_version').fetchone()[0],9)
            for t in NEW:self.assertEqual(db.execute('SELECT * FROM '+t).fetchall(),[])

    def test_migration_conflict_rollback(self):
        with database(self.path) as db:
            db.executescript(SCHEMA2+SCHEMA3+SCHEMA4+SCHEMA5+SCHEMA6.replace('slot=15','slot=14').replace(',15,10400',',14,10400').replace('user_version=6','user_version=7'))
            db.execute('CREATE TABLE native_cooldown(blocker INTEGER)')
        before=self.snapshot(OLD);self.tool('enable',code=1);self.assertEqual(self.snapshot(OLD),before)
        with database(self.path) as db:
            self.assertEqual(db.execute('PRAGMA user_version').fetchone()[0],7)
            self.assertEqual(db.execute("SELECT name FROM sqlite_master WHERE name IN('native_vitals','native_recovery')").fetchall(),[])

    def test_initialize_preserves_current_rejects_changed_max_rules(self):
        self.setup_health();before=self.snapshot();self.assertEqual(self.tool('init',1310)['hp'],1000)
        self.tool('init',1000,1311,1179,1179,code=2);self.tool('init',1000,1310,1179,1179,'different',code=2)
        for hp,hmax,mp,mmax in [(-1,1310,1179,1179),(1311,1310,1179,1179),(1,0,1,1),(1000,1310,1180,1179)]:self.tool('init',hp,hmax,mp,mmax,code=2)
        self.assertEqual(self.snapshot(),before)

    def test_pending_float32_increment_reopen_and_cooldown(self):
        self.setup_health();old=self.snapshot(OLD[:-2]+['native_equipment'])
        r=self.consume();self.assertEqual((r['state'],r['hp'],r['remaining'],r['applied'],r['ready']),(0,1000,1,0,13000))
        for dt in [0,1,16,17,333,500,999,1000,1001]:
            expected=int(f32(f32(f32(60)*f32(min(dt,1000)))/f32(1000)))
            self.assertEqual(self.tool('refresh',10000+dt)['hp'],1000+expected)
        r=self.consume(now=11001,token=2);self.assertEqual(r['reason'],'cooldown_active')
        r=self.consume(now=13000,token=3);self.assertEqual((r['state'],r['hp'],r['remaining']),(0,1060,-1))
        self.tool('open');self.assertEqual(self.snapshot(OLD[:-2]+['native_equipment']),old)

    def test_duplicate_receipt_after_source_deleted_and_token_collision(self):
        self.setup_health(quantity=1);self.consume();before=self.snapshot()
        r=self.consume(now=1);self.assertEqual((r['state'],r['hp'],r['remaining']),(1,1000,-1));self.assertEqual(self.snapshot(),before)
        self.consume(slot=66,code=2);self.assertEqual(self.snapshot(),before)
        r=self.consume(now=14000,session='session-B');self.assertEqual(r['reason'],'source_missing')

    def test_pvf_strawberry_timing_after_process_restart(self):
        # Source-backed amounts and durations; synthetic HP, stock and sessions.
        self.setup_health(quantity=2,hp=1100)
        r=self.consume(cooldown=10000)
        self.assertEqual((r['state'],r['hp'],r['remaining'],r['ready']),(0,1100,1,20000))
        self.assertEqual(self.tool('refresh',10500)['hp'],1130)
        self.assertEqual(self.tool('get')['hp'],1130)
        self.assertEqual(self.tool('refresh',11000)['hp'],1160)
        before=self.snapshot(['native_inventory','native_equipment','native_positions','native_account_u16_options'])
        r=self.consume(now=19999,cooldown=10000,session='fresh-connection')
        self.assertEqual((r['state'],r['reason'],r['ready']),(2,'cooldown_active',20000))
        self.assertEqual(self.snapshot(list(before)),before)
        r=self.consume(now=20000,token=2,cooldown=10000,session='fresh-connection')
        self.assertEqual((r['state'],r['remaining'],r['ready']),(0,-1,30000))
        self.assertEqual(self.tool('refresh',21000)['hp'],1220)

    def test_disabled_full_dead_and_active_are_refused(self):
        self.setup_health();r=self.consume(enabled=0);self.assertEqual(r['reason'],'profile_disabled')
        with database(self.path) as db:
            self.assertEqual(db.execute('SELECT data FROM native_inventory WHERE role=1 AND slot=65').fetchone()[0],2)
            self.assertEqual(db.execute('SELECT count(*) FROM native_cooldown').fetchone()[0],0)
        self.consume(token=2);r=self.consume(now=10500,token=3);self.assertEqual((r['reason'],r['hp']),('active_recovery',1030))
        with database(self.path) as db:db.execute('UPDATE native_vitals SET hp=hp_max WHERE role=1')
        r=self.consume(now=14000,token=4);self.assertEqual(r['reason'],'full_hp')
        with database(self.path) as db:db.execute('UPDATE native_vitals SET hp=0 WHERE role=1')
        r=self.consume(now=14000,token=5,full=1);self.assertEqual(r['reason'],'dead_role')

    def test_clamped_planned_heal_never_regrants_and_dead_never_revives(self):
        self.setup_health(hp=1300);self.consume(full=1);self.assertEqual(self.tool('refresh',10500)['hp'],1310)
        with database(self.path) as db:
            self.assertEqual(db.execute('SELECT applied FROM native_recovery').fetchone()[0],30)
            db.execute('UPDATE native_vitals SET hp=1200 WHERE role=1')
        self.assertEqual(self.tool('refresh',10500)['hp'],1200);self.assertEqual(self.tool('refresh',10750)['hp'],1215)
        with database(self.path) as db:db.execute('UPDATE native_vitals SET hp=0 WHERE role=1')
        self.assertEqual(self.tool('refresh',11000)['hp'],0)
        with database(self.path) as db:self.assertEqual(db.execute('SELECT applied FROM native_recovery').fetchone()[0],60)

    def test_ownership_invalid_item_range_and_profile(self):
        self.setup_health();before=self.snapshot()
        self.consume(account=2,code=2);self.tool('refresh',10000,2,1,code=2);self.tool('get',2,1,code=2)
        self.tool('init',1000,1310,1179,1179,'synthetic-baseline',2,1,code=2)
        for slot in [-1,0,64,105,MAX]:self.consume(slot=slot,code=2)
        for kw in [dict(total=0),dict(total=16777217),dict(duration=0),dict(duration=2147483648),dict(cooldown=-1)]:self.consume(code=2,**kw)
        self.assertEqual(self.snapshot(),before)
        for token,(template,qty,dur) in enumerate([(1001,2,0),(1000,0,0),(1000,1001,0),(1000,2,1)],10):
            with database(self.path) as db:db.execute('UPDATE native_inventory SET template_id=?,data=?,durability=? WHERE role=1 AND slot=65',(template,qty,dur))
            r=self.consume(token=token);self.assertEqual(r['reason'],'nonbaseline_source')

    def test_clock_rollback_and_overflow(self):
        self.setup_health();self.consume();self.tool('refresh',10500);before=self.snapshot()
        self.tool('refresh',10499,code=2);self.consume(now=10499,token=2,code=2);self.assertEqual(self.snapshot(),before)
        self.consume(now=MAX,token=3,code=1);self.assertEqual(self.snapshot(),before)

    def test_receipt_failure_rolls_back_refresh_and_consume(self):
        self.setup_health();self.consume();before=self.snapshot()
        with database(self.path) as db:db.executescript("CREATE TRIGGER fail_receipt BEFORE INSERT ON native_consumable_receipts BEGIN SELECT RAISE(ABORT,'synthetic');END;")
        self.consume(now=14000,token=2,code=1);self.assertEqual(self.snapshot(),before)

    def test_concurrent_same_token_once_and_distinct_token_active_refusal(self):
        self.setup_health()
        def action(token):return self.consume(token=token)
        with concurrent.futures.ThreadPoolExecutor(2) as pool:results=list(pool.map(action,[1,1]))
        self.assertEqual(sorted(r['state'] for r in results),[0,1])
        with database(self.path) as db:self.assertEqual(db.execute('SELECT data FROM native_inventory WHERE role=1 AND slot=65').fetchone()[0],1)
        self.assertEqual(self.consume(token=2)['reason'],'active_recovery')

    def test_revision_overflow_rolls_back(self):
        self.setup_health()
        with database(self.path) as db:db.execute('UPDATE native_inventory SET revision=? WHERE role=1 AND slot=65',(MAX,))
        before=self.snapshot();self.consume(code=1);self.assertEqual(self.snapshot(),before)
        with database(self.path) as db:db.execute('UPDATE native_inventory SET revision=1 WHERE role=1 AND slot=65')
        self.consume()
        for table in ['native_vitals','native_recovery']:
            with database(self.path) as db:db.execute('UPDATE '+table+' SET revision=? WHERE role=1',(MAX,))
            before=self.snapshot();self.tool('refresh',10500,code=1);self.assertEqual(self.snapshot(),before)
            with database(self.path) as db:db.execute('UPDATE '+table+' SET revision=1 WHERE role=1')

    def test_concurrent_distinct_token_only_one_new_recovery(self):
        self.setup_health()
        with concurrent.futures.ThreadPoolExecutor(2) as pool:results=list(pool.map(lambda t:self.consume(token=t),[1,2]))
        self.assertEqual(sorted(r['state'] for r in results),[0,2])
        with database(self.path) as db:
            self.assertEqual(db.execute('SELECT data FROM native_inventory WHERE role=1 AND slot=65').fetchone()[0],1)
            self.assertEqual(db.execute('SELECT count(*) FROM native_consumable_receipts').fetchone()[0],2)

    def test_sql_failure_after_delete_and_refresh_rolls_back(self):
        self.setup_health(quantity=1);before=self.snapshot()
        with database(self.path) as db:db.executescript("CREATE TRIGGER fail_recovery BEFORE INSERT ON native_recovery BEGIN SELECT RAISE(ABORT,'synthetic');END;")
        self.consume(code=1);self.assertEqual(self.snapshot(),before)
        with database(self.path) as db:db.execute('DROP TRIGGER fail_recovery')
        self.consume();before=self.snapshot()
        with database(self.path) as db:db.executescript("CREATE TRIGGER fail_hp BEFORE UPDATE ON native_vitals BEGIN SELECT RAISE(ABORT,'synthetic');END;")
        self.tool('refresh',10500,code=1);self.assertEqual(self.snapshot(),before)

    def test_cooldown_revision_overflow_and_rejected_replay(self):
        self.setup_health();self.consume()
        with database(self.path) as db:db.execute('UPDATE native_cooldown SET revision=?',(MAX,))
        before=self.snapshot();self.consume(now=14000,token=2,code=1);self.assertEqual(self.snapshot(),before)
        r=self.consume(now=10500,token=3);self.assertEqual(r['reason'],'active_recovery')
        before=self.snapshot();r=self.consume(now=14000,token=3);self.assertEqual((r['state'],r['reason']),(1,'active_recovery'));self.assertEqual(self.snapshot(),before)

    def test_schema_layout_and_runtime_types_rejected(self):
        self.setup_health()
        with database(self.path) as db:
            db.execute('PRAGMA ignore_check_constraints=ON');db.execute('UPDATE native_vitals SET hp=1000.5')
        self.tool('open',code=1)
        with database(self.path) as db:
            db.execute('UPDATE native_vitals SET hp=1000');db.execute('DROP TABLE native_cooldown')
            db.execute('CREATE TABLE native_cooldown(role INTEGER REFERENCES characters(id),ready_utc_ms INTEGER,ruleset TEXT,revision INTEGER)')
        self.tool('open',code=1)

    def test_constructor_rejects_corrupt_state(self):
        self.setup_health()
        with database(self.path) as db:
            db.execute('PRAGMA ignore_check_constraints=ON');db.execute('UPDATE native_vitals SET mp=mp_max+1')
        self.tool('open',code=1)

if __name__=='__main__':unittest.main()
