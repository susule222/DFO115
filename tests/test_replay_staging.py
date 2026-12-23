"""Isolated replay startup guards. No sandbox, original client, or real save required."""
import importlib.util
from contextlib import closing
from hashlib import sha256
from pathlib import Path
import sqlite3
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location('stage', ROOT / 'tools/stage_replay_snapshot.py')
stage = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(stage)


class ReplayGuards(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.src = Path(folder.name) / 'source.sqlite'
        self.copy = Path(folder.name) / 'replay.sqlite'
        with closing(sqlite3.connect(self.src)) as db:
            db.executescript("""
                PRAGMA user_version=9;
                CREATE TABLE characters(id,account,name,level);
                INSERT INTO characters VALUES(1,1,'LabSlayer9',1);
                CREATE TABLE native_positions(role,town,area,x,y);
                INSERT INTO native_positions VALUES(1,38,0,1096,207);
                CREATE TABLE native_birth(role,route,stage,attempts,revision,clear_event_id);
                INSERT INTO native_birth VALUES(1,7115,1,2,3,'');
            """)
            for table in stage.UNCHANGED:
                db.execute('CREATE TABLE IF NOT EXISTS '+table+'(value)')
            db.commit()
        self.copy.write_bytes(self.src.read_bytes())

    def test_identity_and_unfinished_stage(self):
        self.assertEqual(stage.audit(self.src, self.copy)['role'], 'LabSlayer9')
        with closing(sqlite3.connect(self.copy)) as db:
            db.executescript("UPDATE native_birth SET stage=2,clear_event_id='wrong';")
        with self.assertRaisesRegex(ValueError, 'unfinished'):
            stage.audit(self.src, self.copy)

    def test_cannot_substitute_other_role(self):
        for path in (self.src,self.copy):
            with closing(sqlite3.connect(path)) as db:
                db.executescript("UPDATE characters SET name='TrialSlayer7115';")
        with self.assertRaisesRegex(ValueError, 'roster'):
            stage.audit(self.src, self.copy)

    def test_no_inventory_or_settings_drift(self):
        for table in ('native_inventory','native_equipment','native_account_u16_options'):
            self.copy.write_bytes(self.src.read_bytes())
            with closing(sqlite3.connect(self.copy)) as db:
                db.executescript('INSERT INTO '+table+' VALUES(5);')
            with self.assertRaisesRegex(ValueError, table):
                stage.audit(self.src, self.copy)

    def test_reject_live_or_changed_files(self):
        digest=sha256(self.src.read_bytes()).hexdigest()
        self.assertEqual(stage.closed_bytes(self.copy,digest),self.src.read_bytes())
        with self.assertRaisesRegex(ValueError, 'hash'):
            stage.closed_bytes(self.copy,'0'*64)
        Path(str(self.copy)+'-wal').touch()
        with self.assertRaisesRegex(ValueError, 'closed'):
            stage.closed_bytes(self.copy,digest)

    def test_replay_modes_refuse_host(self):
        for name,mode in [('native_service','--offline-sandbox-prologue-replay'),
                          ('native_directory_live','--offline-sandbox-prologue-replay'),
                          ('firstflight','--guest-native-prologue-client')]:
            run=subprocess.run([ROOT/'build/Release'/('dfo115_'+name+'.exe'),mode],
                               capture_output=True,timeout=5)
            self.assertNotEqual(run.returncode,0)
            self.assertIn(b'outside Windows Sandbox',run.stderr)


if __name__=='__main__':
    unittest.main()
