"""Pure session replay tests: real isolatedSQLite; no sockets or original client."""
import json
import sqlite3
from contextlib import closing
from pathlib import Path
import subprocess
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[1]

class NativeSession(unittest.TestCase):
    def test_native_session_state_and_persistence(self):
        with tempfile.TemporaryDirectory(prefix='dfo115-native-session-') as directory:
            db=Path(directory)/'isolated.sqlite'
            run=subprocess.run([ROOT/'build/Release/dfo115_native_session_selftest.exe',db],capture_output=True,timeout=40,check=True)
            result=json.loads(run.stdout)
            for field in ('self_test','real_sqlite_auth','roster_ownership','create_role','select_existing_role','persistent_coordinate_restore','movement_map_bounds','tutorial_committed_before_ack','motion623_decode_only','explicit124_only','wrong_password_rejected','sequence_replay_rejected','checksum_failure_poisoned','metadata_forgery_rejected','emit_failure_poisoned'):
                self.assertTrue(result[field],field)
            for field in ('network_operations','target_execution','native_client_acceptance'):
                self.assertFalse(result[field],field)
            self.assertTrue(db.is_file())
            with closing(sqlite3.connect(db.as_uri()+'?mode=ro',uri=True)) as check:
                # Five independent connections and a simulated superseding
                # attempt; combat reports must not complete the tutorial.
                rows=check.execute("""SELECT b.stage,b.attempts,b.revision,b.clear_event_id,p.x,p.y
                    FROM native_birth b JOIN native_positions p ON p.role=b.role
                    JOIN characters c ON c.id=b.role WHERE c.name='LabSlayer9'""").fetchall()
                self.assertEqual(rows,[(1,6,7,'',1096,207)])

if __name__=='__main__':unittest.main(verbosity=2)
