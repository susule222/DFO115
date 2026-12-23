"""Passive C++ loopback observer tests; no game client or official traffic."""
import hashlib
import json
from pathlib import Path
import socket
import subprocess
import unittest

ROOT=Path(__file__).resolve().parents[1]
BIN=ROOT/'build'/'Release'/'dfo115_firstflight.exe'

class FirstFlight(unittest.TestCase):
    def observer(self, wait, idle):
        proc=subprocess.Popen([BIN,'0',str(wait),str(idle)], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        self.addCleanup(proc.stdout.close)
        self.addCleanup(proc.stderr.close)
        self.addCleanup(lambda: proc.kill() if proc.poll() is None else None)
        r=json.loads(proc.stdout.readline())
        self.assertEqual(r['bind'],'127.0.0.1')
        return proc,int(r['port'])

    def result(self,proc):
        out,err=proc.communicate(timeout=7)
        self.assertEqual(proc.returncode,0,err)
        result=json.loads(out)
        self.assertEqual(result['server_bytes_sent'],0)
        return result

    def test_client_first_bounded_hash(self):
        proc,port=self.observer(2000,700)
        sample=b'LOCAL SYNTHETIC ONLY'
        with socket.create_connection(('127.0.0.1',port),timeout=2) as peer:
            peer.sendall(sample)
            r=self.result(proc)
        self.assertTrue(r['connection'])
        self.assertEqual(r['first_read'],'bytes')
        self.assertEqual((r['prefix_bytes'],r['prefix_sha256']),(len(sample), hashlib.sha256(sample).hexdigest()))
        self.assertNotIn(sample.decode(),str(r))

    def test_no_client_is_not_idle_socket(self):
        proc,_=self.observer(200,300)
        r=self.result(proc)
        self.assertEqual(r['first_read'],'not_observed')
        self.assertFalse(r['connection'])

    def test_server_sends_no_reply_on_idle_socket(self):
        proc,port=self.observer(2000,350)
        with socket.create_connection(('127.0.0.1',port),timeout=2) as peer:
            self.assertEqual(peer.recv(64), b'')
            r=self.result(proc)
        self.assertTrue(r['connection'])
        self.assertEqual(r['first_read'],'idle')

    def test_host_cannot_use_guest_mode(self):
        for mode in ('--guest-boot','--guest-detail','--guest-schema','--guest-wire','--guest-channel','--guest-channel-preview','--guest-channel-preview-altip','--guest-game-preface','--guest-native-login','--guest-native-auth','--guest-native-auth-bad','--guest-native-auth-missing','--guest-native-entry'):
            result=subprocess.run([BIN,mode],capture_output=True,timeout=3)
            self.assertNotEqual(result.returncode,0)
            self.assertIn(b'outside Windows Sandbox',result.stderr)

    def test_static_launch_schema_not_authentication(self):
        result=subprocess.run([BIN,'--describe-template'],capture_output=True,timeout=3)
        self.assertEqual(result.returncode,0,result.stderr)
        obj=json.loads(result.stdout)
        fields=obj['synthetic_example'].split('?')
        self.assertEqual(len(obj['fields']),21)
        self.assertEqual(len(fields),21)
        self.assertEqual((fields[0],fields[10]),('9','2'))
        self.assertEqual(fields[1:3],['127.0.0.1','12345'])
        self.assertEqual(fields[3:5],['LAB_NO_ACCOUNT','LAB_INVALID_AUTH'])
        self.assertEqual(fields[11:17],['0']*6)
        self.assertFalse(obj['authentication_implemented'])

if __name__=='__main__':
    unittest.main(verbosity=2)
