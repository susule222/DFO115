"""Black-box tests: Windows C++ service, real TCP, temporary SQLite, two process launches."""
import concurrent.futures
from contextlib import closing
import hashlib
import http.client
import json
from pathlib import Path
import queue
import secrets
import socket
import sqlite3
import subprocess
import tempfile
import threading
import unittest
from urllib.parse import urlencode

EXE = Path(__file__).resolve().parents[1] / 'build' / 'Release' / 'dfo115us.exe'


class Worker:
    def __init__(self, runtime):
        self.process = subprocess.Popen(
            [EXE, '--runtime', runtime, '--port', '0'], stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT, text=True, encoding='utf-8', errors='replace')
        lines = queue.Queue()
        threading.Thread(target=lambda: lines.put(self.process.stdout.readline()), daemon=True).start()
        try:
            line = lines.get(timeout=10).strip()
            assert line.startswith('READY http://127.0.0.1:'), line
            self.port = int(line.split()[1].rsplit(':', 1)[1])
        except BaseException:
            self.close()
            raise

    def close(self):
        if self.process.poll() is None:
            self.process.terminate()
        self.process.wait(timeout=10)
        self.process.stdout.close()

    def call(self, method, uri, params=None, token=None, extra=None, body=None):
        conn = http.client.HTTPConnection('127.0.0.1', self.port, timeout=6)
        headers = {}
        if params is not None:
            body = urlencode(params)
        if body is not None:
            headers['Content-Type'] = 'application/x-www-form-urlencoded'
        if token is not None:
            headers['Authorization'] = 'Bearer ' + token
        if extra:
            headers.update(extra)
        try:
            conn.request(method, uri, body, headers)
            response = conn.getresponse()
            return response.status, json.loads(response.read())
        finally:
            conn.close()


class Integration(unittest.TestCase):
    def test_real_tcp_ownership_sqlite_and_restart(self):
        with tempfile.TemporaryDirectory(prefix='dfo115-test-') as runtime:
            a = Worker(runtime)
            # Keep before/after calls at the same test boundary.
            pw = secrets.token_urlsafe(20)
            first = {'username':'tester_a', 'password':pw}
            second = {'username':'tester_b', 'password':pw}
            try:
                status, health = a.call('GET', '/health')
                self.assertEqual(status, 200)
                self.assertEqual((health['core'], health['native_dfo'], health['catalog']),
                                 ('C++20', False, 'development_fixture'))
                self.assertEqual(a.call('GET','/v1/native')[0],501)
                self.assertEqual(a.call('GET','/v1/channels')[0],401)
                self.assertEqual(a.call('POST','/v1/accounts',first)[0],201)
                self.assertEqual(a.call('POST','/v1/accounts',{**first,'username':'TESTER_A'})[0],409)
                self.assertEqual(a.call('POST','/v1/accounts',second)[0],201)
                self.assertEqual(a.call('POST','/v1/session',{**first,'password':'not-the-local-password'})[0],401)
                status, login = a.call('POST','/v1/session',first)
                self.assertEqual(status,200)
                token = login['token']
                token_b = a.call('POST','/v1/session',second)[1]['token']
                self.assertEqual(a.call('GET','/v1/channels',token=token)[1]['channels'][0]['id'],1)
                self.assertEqual(a.call('GET','/v1/world',token=token)[0],409)
                self.assertEqual(a.call('GET','/v1/characters',token=token)[1]['characters'],[])
                status, created = a.call('POST','/v1/characters',{'name':'Hero'},token)
                self.assertEqual(status,201)
                target = {'channel':1,'character':created['id']}
                self.assertEqual(a.call('POST','/v1/characters',{'name':'hero'},token_b)[0],409)
                self.assertEqual(a.call('GET','/v1/characters',token=token_b)[1]['characters'],[])
                self.assertEqual(a.call('POST','/v1/enter',target,token_b)[0],404)
                self.assertEqual(a.call('POST','/v1/enter',{**target,'channel':2},token)[0],404)
                self.assertEqual(a.call('POST','/v1/enter',target,token)[1]['zone'],'development-room')
                self.assertEqual(a.call('POST','/v1/world',{'x':4097,'y':-15},token)[0],400)
                self.assertEqual(a.call('POST','/v1/world',{'x':123,'y':-15},token)[0],200)
                self.assertEqual(a.call('GET','/v1/world',token=token)[1]['x'],123)
                self.assertEqual(a.call('POST','/v1/logout',token=token_b)[0],200)
                self.assertEqual(a.call('GET','/v1/characters',token=token_b)[0],401)
            finally:
                a.close()
            a = Worker(runtime)
            try:
                self.assertEqual(a.call('GET','/v1/channels',token=token)[0],401)
                new_token = a.call('POST','/v1/session',first)[1]['token']
                status, entered = a.call('POST','/v1/enter',target,new_token)
                self.assertEqual(status,200)
                self.assertEqual((entered['id'],entered['x'],entered['y']), (created['id'],123,-15))
            finally:
                a.close()
            with closing(sqlite3.connect(Path(runtime) / 'dfo115us.sqlite')) as db:
                self.assertEqual(db.execute('PRAGMA integrity_check').fetchone()[0], 'ok')
                self.assertEqual(db.execute('PRAGMA application_id').fetchone()[0], 0x44463135)
                rights = db.execute('SELECT salt,verifier,rounds FROM accounts ORDER BY id').fetchall()
                self.assertEqual(len(rights), 2)
                self.assertNotEqual(rights[0][0],rights[1][0])
                self.assertNotEqual(rights[0][1],rights[1][1])
                for salt, verifier, rounds in rights:
                    self.assertEqual(hashlib.pbkdf2_hmac('sha256',pw.encode(),salt,rounds),verifier)
                    self.assertEqual(rounds,600_000)

    def test_rejects_malformed_and_browser_cross_origin(self):
        with tempfile.TemporaryDirectory(prefix='dfo115-test-') as runtime:
            a = Worker(runtime)
            try:
                self.assertEqual(a.call('GET','/health',extra={'Origin':'http://example.invalid'})[0],400)
                self.assertEqual(a.call('GET','/health',extra={'Host':'localhost'})[0],400)
                self.assertEqual(a.call('POST','/v1/accounts',body='x='+'z'*4096)[0],413)
                self.assertEqual(a.call('POST','/v1/accounts',body='a=b&a=c')[0],400)
                self.assertEqual(a.call('POST','/v1/accounts',body='a=%GG')[0],400)
                self.assertEqual(a.call('POST','/v1/accounts',body='a=b',extra={'Content-Type':'text/plain'})[0],415)
                with socket.create_connection(('127.0.0.1',a.port),timeout=3) as s:
                    s.sendall(f'GET /health HTTP/1.1\r\nHost: 127.0.0.1:{a.port}\r\nHost: duplicate\r\n\r\n'.encode())
                    self.assertIn(b'400 Bad Request',s.recv(1024))
                self.assertEqual(a.call('GET','/health')[0],200)
            finally:
                a.close()

    def test_concurrent_single_account(self):
        with tempfile.TemporaryDirectory(prefix='dfo115-test-') as runtime:
            a = Worker(runtime)
            try:
                params = {'username':'raceprobe','password':secrets.token_urlsafe(20)}
                def attempt(_):
                    return a.call('POST','/v1/accounts',params)[0]
                with concurrent.futures.ThreadPoolExecutor(4) as pool:
                    result = sorted(pool.map(attempt, range(4)))
                self.assertEqual(result,[201,409,409,409])
            finally:
                a.close()

    def test_foreign_database_unmodified(self):
        with tempfile.TemporaryDirectory(prefix='dfo115-test-') as runtime:
            path = Path(runtime) / 'dfo115us.sqlite'
            with closing(sqlite3.connect(path)) as db:
                db.execute('CREATE TABLE other (data TEXT)')
                db.commit()
            before = path.read_bytes()
            p = subprocess.run([EXE,'--runtime',runtime,'--port','0'], capture_output=True, timeout=8)
            self.assertNotEqual(p.returncode,0)
            self.assertIn(b'not a supported 115US SQLite database',p.stderr)
            self.assertEqual(before,path.read_bytes())

    def test_second_listener_cannot_replace_first(self):
        with tempfile.TemporaryDirectory(prefix='dfo115-test-') as runtime, tempfile.TemporaryDirectory() as other:
            a=Worker(runtime)
            try:
                p=subprocess.run([EXE,'--runtime',other,'--port',str(a.port)],capture_output=True,timeout=8)
                self.assertNotEqual(p.returncode,0)
                self.assertIn(b'loopback bind',p.stderr)
                self.assertEqual(a.call('GET','/health')[0],200)
            finally:
                a.close()

if __name__ == '__main__':
    unittest.main(verbosity=2)
