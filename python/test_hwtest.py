#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 D-Modem Authors
"""Tests of the hardware test harness (modemlink.py, modem-agent.py and
hwtest.py), with two fake modems on a fake line.

Run: python3 python/test_hwtest.py
"""
import importlib.util
import json
import os
import shutil
import socket
import sys
import tempfile
import threading
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import modemlink  # noqa: E402


def load(name, file):
    """Load the Python file file of this folder as the module name."""
    spec = importlib.util.spec_from_file_location(
        name, os.path.join(HERE, file))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


hwtest = load('hwtest', 'hwtest.py')
agent_mod = hwtest.agent_mod


class FakeModem(object):
    """A modem with a few AT commands on a TCP port.  It calls its peer
    on the fake line with ATD, answers with ATA, sends the data of a
    call to the peer, and obeys +++ and ATH."""

    def __init__(self, name, rate=14400, mod='V32B', drop_every=0):
        """Listen on a free TCP port of 127.0.0.1.  drop_every > 0
        changes each byte at that interval, as a bad line does."""
        self.name = name
        self.rate = rate
        self.mod = mod
        self.drop_every = drop_every
        self.peer = None
        self.conn = None
        self.state = 'command'      # command, ringing, dialing, data
        self.lock = threading.Lock()
        self.srv = socket.socket()
        self.srv.bind(('127.0.0.1', 0))
        self.srv.listen(1)
        self.address = 'tcp://127.0.0.1:%d' % self.srv.getsockname()[1]
        self.sent = 0
        t = threading.Thread(target=self.serve)
        t.daemon = True
        t.start()

    def out(self, text):
        """Send text to the DTE."""
        if self.conn is not None:
            self.conn.sendall(text.encode('latin-1'))

    def serve(self):
        """Take one DTE connection and obey it."""
        self.conn, _ = self.srv.accept()
        line = b''
        last = time.time()
        while True:
            try:
                data = self.conn.recv(4096)
            except OSError:
                return
            if not data:
                return
            now = time.time()
            quiet = now - last
            last = now
            with self.lock:
                state = self.state
            if state == 'data':
                if data == b'+++' and quiet > 0.8:
                    time.sleep(1.0)
                    with self.lock:
                        self.state = 'online-command'
                    self.out('\r\nOK\r\n')
                    continue
                self.forward(data)
                continue
            line += data
            while b'\r' in line:
                cmd, _, line = line.partition(b'\r')
                self.command(cmd.decode('latin-1').strip().upper())

    def forward(self, data):
        """Send the data of the call to the peer, with the errors of the
        line."""
        out = bytearray(data)
        if self.drop_every:
            for i in range(len(out)):
                self.sent += 1
                if self.sent % self.drop_every == 0:
                    out[i] ^= 0x01
        self.peer.out(bytes(out).decode('latin-1'))

    def connect_text(self):
        """The result lines of a connection."""
        return ('\r\n+MCR: %s\r\n\r\n+MRR: %d\r\n\r\n+ER: LAPM\r\n'
                '\r\nCONNECT %d\r\n' % (self.mod, self.rate, self.rate))

    def command(self, cmd):
        """Obey one AT command."""
        if not cmd:
            return
        if cmd.startswith('ATD'):
            with self.lock:
                self.state = 'dialing'
            self.peer.ring()
            return
        if cmd == 'ATA':
            with self.lock:
                ringing = self.state == 'ringing'
            if not ringing:
                self.out('\r\nNO CARRIER\r\n')
                return
            time.sleep(0.3)
            for m in (self, self.peer):
                with m.lock:
                    m.state = 'data'
                m.out(m.connect_text())
            return
        if cmd.startswith('ATH'):
            with self.lock:
                was = self.state
                self.state = 'command'
            with self.peer.lock:
                peer_was = self.peer.state
                if was in ('data', 'online-command'):
                    self.peer.state = 'command'
            if was in ('data', 'online-command') and \
                    peer_was in ('data', 'online-command'):
                self.peer.out('\r\nNO CARRIER\r\n')
            self.out('\r\nOK\r\n')
            return
        if cmd == 'AT&V1':
            self.out('\r\nTERMINATION REASON.... LOCAL REQUEST\r\n'
                     '\r\nOK\r\n')
            return
        if cmd == 'AT+MS=K56':
            self.out('\r\nERROR\r\n')
            return
        self.out('\r\nOK\r\n')

    def ring(self):
        """A call from the peer: send RING."""
        with self.lock:
            self.state = 'ringing'
        self.out('\r\nRING\r\n')


def pair(**kw):
    """Make two fake modems on one fake line."""
    a = FakeModem('a', **kw)
    b = FakeModem('b', **kw)
    a.peer, b.peer = b, a
    return a, b


class FakeAri(object):
    """A fake dmodem-ari.  It answers the calls of a fake modem.  When
    the modem connects, it sends the call to the server end of the
    harness (ari://), with a header, and copies the bytes both ways."""

    HEADER = ['DMODEM_PROFILE=mtr', 'DMODEM_RATE=14400/14400',
              'DMODEM_MODULATION=V32bis', 'DMODEM_PROTOCOL=LAPM',
              'DMODEM_COMPRESSION=NONE']

    def __init__(self, modem_address, call_address):
        """Operate the fake modem at modem_address (tcp://host:port).
        Send each call to call_address (host:port, or the path of a
        Unix socket)."""
        host, _, port = modem_address[len('tcp://'):].rpartition(':')
        self.modem = socket.create_connection((host, int(port)), 5)
        self.call_address = call_address
        self.buf = b''
        self.stop = False
        self.thread = threading.Thread(target=self.run)
        self.thread.daemon = True
        self.thread.start()

    def close(self):
        """Stop the fake dmodem-ari."""
        self.stop = True
        self.thread.join(5)
        self.modem.close()

    def wait_for(self, word, timeout):
        """Read lines from the modem until one starts with word.  Return
        True if it came in timeout seconds."""
        deadline = time.time() + timeout
        while not self.stop and time.time() < deadline:
            while b'\n' in self.buf:
                line, _, self.buf = self.buf.partition(b'\n')
                if line.strip().startswith(word.encode()):
                    return True
            self.modem.settimeout(0.05)
            try:
                data = self.modem.recv(512)
            except socket.timeout:
                continue
            if not data:
                return False
            self.buf += data
        return False

    def connect_call(self):
        """Connect to the server end of the harness."""
        if self.call_address.startswith('/'):
            s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            s.connect(self.call_address)
            return s
        host, _, port = self.call_address.rpartition(':')
        return socket.create_connection((host, int(port)), 5)

    def bridge(self):
        """Copy the bytes of one call, then hang up the modem."""
        import select
        call = self.connect_call()
        call.sendall(('\n'.join(self.HEADER) + '\n\n').encode())
        self.buf = b''
        self.modem.settimeout(None)
        call.settimeout(None)
        while not self.stop:
            r, _, _ = select.select([self.modem, call], [], [], 0.05)
            if self.modem in r:
                data = self.modem.recv(4096)
                if not data or b'NO CARRIER' in data:
                    break
                call.sendall(data)
            if call in r:
                try:
                    data = call.recv(4096)
                except OSError:
                    data = b''
                if not data:
                    break
                self.modem.sendall(data)
        call.close()
        # (the escape of the fake modem: a quiet second, then +++)
        time.sleep(1.0)
        self.modem.sendall(b'+++')
        self.wait_for('OK', 4)
        self.modem.sendall(b'ATH\r')
        self.wait_for('OK', 4)

    def run(self):
        """Answer the calls, until stop."""
        try:
            while not self.stop:
                if not self.wait_for('RING', 0.5):
                    continue
                self.modem.sendall(b'ATA\r')
                if self.wait_for('CONNECT', 10):
                    self.bridge()
        except (IOError, OSError):
            pass                    # the fake modem stopped


class PatternTest(unittest.TestCase):
    """The test data stream."""

    def test_same_seed_same_stream(self):
        """Two streams with one seed are equal, in chunks of any
        size."""
        p, q = modemlink.Pattern(7), modemlink.Pattern(7)
        whole = p.take(1000)
        parts = q.take(1) + q.take(499) + q.take(500)
        self.assertEqual(whole, parts)

    def test_no_control_bytes(self):
        """The stream has only letters and digits."""
        data = modemlink.Pattern(1).take(5000)
        self.assertTrue(data.isalnum())
        self.assertNotEqual(modemlink.Pattern(2).take(100), data[:100])


class ParseTest(unittest.TestCase):
    """The reports of a connection."""

    def test_v250_reports(self):
        """+MCR, +MRR, +ER, +DR and CONNECT."""
        info = modemlink.parse_connect(
            ['+MCR: V90', '+MRR: 31200', '+ER: LAPM', '+DR: V42B',
             'CONNECT 50666/V42b'])
        self.assertEqual(info['modulation'], 'V90')
        self.assertEqual(info['rx_rate'], 31200)
        self.assertEqual(info['protocol'], 'LAPM')
        self.assertEqual(info['compression'], 'V42B')
        self.assertEqual(info['connect_rate'], 50666)

    def test_rockwell_reports(self):
        """CARRIER, PROTOCOL and COMPRESSION."""
        info = modemlink.parse_connect(
            ['CARRIER 48000', 'PROTOCOL: LAP-M', 'COMPRESSION: V.42BIS',
             'CONNECT 115200'])
        self.assertEqual(info['carrier'], 48000)
        self.assertEqual(info['protocol'], 'LAP-M')
        self.assertEqual(info['connect_rate'], 115200)


class AriHeaderTest(unittest.TestCase):
    """The header of a call of dmodem-ari."""

    def test_header(self):
        """The rates, the modulation as +MCR gives it, and all the
        variables."""
        info = modemlink.parse_ari_header(
            ['DMODEM_PROFILE=menu', 'DMODEM_RATE=33600/31200',
             'DMODEM_MODULATION=V32bis', 'DMODEM_PROTOCOL=LAPM',
             'DMODEM_COMPRESSION=V42bis', 'junk'])
        self.assertEqual(info['modulation'], 'V32B')
        self.assertEqual(info['tx_rate'], 33600)
        self.assertEqual(info['rx_rate'], 31200)
        self.assertEqual(info['connect_rate'], 31200)
        self.assertEqual(info['connect'], 'CONNECT 31200')
        self.assertEqual(info['protocol'], 'LAPM')
        self.assertEqual(info['compression'], 'V42BIS')
        self.assertEqual(len(info['header']), 5)
        self.assertEqual(modemlink.parse_ari_header(
            ['DMODEM_MODULATION=K56Flex'])['modulation'], 'K56')
        one = modemlink.parse_ari_header(['DMODEM_RATE=14400'])
        self.assertEqual(one['tx_rate'], 14400)
        self.assertEqual(one['connect_rate'], 14400)
        self.assertNotIn('connect', modemlink.parse_ari_header([]))


class HarnessTest(unittest.TestCase):
    """The whole harness: hwtest.py on one fake modem, the modem agent
    on the other."""

    def setUp(self):
        """Make the output folder."""
        self.out = tempfile.mkdtemp(prefix='hwtest-')

    def tearDown(self):
        """Remove the output folder."""
        shutil.rmtree(self.out, ignore_errors=True)

    def start_agent(self, port, token):
        """Start a modem agent on port (an ari:// address makes the
        dmodem-ari end).  Return its TCP address."""
        agent = agent_mod.make_agent(port, token)
        srv = socket.socket()
        srv.bind(('127.0.0.1', 0))
        srv.listen(1)

        def serve():
            """Serve one client."""
            conn, addr = srv.accept()
            agent.serve_client(conn, addr)
        t = threading.Thread(target=serve)
        t.daemon = True
        t.start()
        return '127.0.0.1:%d' % srv.getsockname()[1]

    def run_hwtest(self, extra, **kw):
        """Run hwtest.py with the fake modems.  Return its exit code and
        the results."""
        a, b = pair(**kw)
        agent = self.start_agent(b.address, 'secret')
        argv = ['--dmodem', a.address, '--agent', agent,
                '--token', 'secret', '--hw-profile', 'generic-v250',
                '--dial-dmodem', '100', '--dial-hw', 'sip:b@ata',
                '--bytes', '3000', '--pause', '0', '--idle', '3',
                '--out', self.out] + extra
        code = hwtest.main(argv)
        with open(os.path.join(self.out, 'results.json')) as f:
            return code, json.load(f)['results']

    def test_both_directions_pass(self):
        """A call each way connects, and the data arrives without
        errors."""
        code, results = self.run_hwtest(['--case', 'v32bis-*'])
        self.assertEqual(code, 0)
        self.assertEqual([r['verdict'] for r in results], ['pass', 'pass'])
        r = results[0]
        self.assertEqual(r['dmodem']['info']['modulation'], 'V32B')
        self.assertEqual(r['dm_to_hw']['received'], 3000)
        self.assertEqual(r['hw_to_dm']['errors'], 0)
        self.assertEqual(r['diag']['hw'][0]['cmd'], 'AT&V1')
        with open(os.path.join(self.out, 'summary.md')) as f:
            self.assertIn('2 of 2 runs passed', f.read())
        self.assertTrue(os.path.exists(
            os.path.join(self.out, 'v32bis-dm-calls-1.log')))

    def test_errors_and_skips(self):
        """A bad line fails the case.  A mode that the profile does not
        have is skipped."""
        code, results = self.run_hwtest(['--case', 'v22bis-hw-calls',
                                          '--case', 'k56flex-hw-calls'],
                                         drop_every=500, mod='V22B')
        self.assertEqual(code, 1)
        verdicts = dict((r['case'], r) for r in results)
        self.assertEqual(verdicts['k56flex-hw-calls']['verdict'], 'skipped')
        bad = verdicts['v22bis-hw-calls']
        self.assertEqual(bad['verdict'], 'fail')
        # The matrix sends 8000 bytes in v22bis: one bad byte in 500.
        self.assertEqual(bad['dm_to_hw']['received'], 8000)
        self.assertEqual(bad['dm_to_hw']['errors'], 16)

    def test_wrong_modulation(self):
        """A connection at a different modulation fails the case."""
        code, results = self.run_hwtest(['--case', 'v34-hw-calls'],
                                        mod='V32B')
        self.assertEqual(code, 1)
        self.assertIn('modulation V32B', results[0]['reason'])

    def run_ari(self, call, remote=False):
        """Run hwtest.py with a fake dmodem-ari as the D-Modem end, on
        the call address call: in this process (--dmodem ari://), or
        behind an agent (remote).  Return the exit code and the
        results."""
        a, b = pair()
        ari = FakeAri(a.address, call)
        try:
            agent = self.start_agent(b.address, 'secret')
            argv = ['--agent', agent, '--token', 'secret',
                    '--hw-profile', 'generic-v250', '--dial-dmodem', '100',
                    '--case', 'v32bis-*', '--bytes', '3000', '--pause',
                    '0', '--idle', '3', '--out', self.out]
            if remote:
                dm = self.start_agent('ari://' + call, 'secret')
                argv += ['--dmodem-agent', dm, '--dmodem-profile',
                         'dmodem-ari']
            else:
                argv += ['--dmodem', 'ari://' + call]
            code = hwtest.main(argv)
        finally:
            ari.close()
        with open(os.path.join(self.out, 'results.json')) as f:
            return code, json.load(f)['results']

    def check_ari(self, code, results):
        """The call of the physical modem passes.  The call of D-Modem
        is skipped."""
        self.assertEqual(code, 0)
        verdicts = dict((r['case'], r) for r in results)
        self.assertEqual(verdicts['v32bis-dm-calls']['verdict'], 'skipped')
        r = verdicts['v32bis-hw-calls']
        self.assertEqual(r['verdict'], 'pass')
        self.assertEqual(r['dmodem']['info']['modulation'], 'V32B')
        self.assertEqual(r['dmodem']['info']['header']['DMODEM_PROFILE'],
                         'mtr')
        self.assertEqual(r['dm_to_hw']['received'], 3000)
        self.assertEqual(r['hw_to_dm']['received'], 3000)
        self.assertEqual(r['hw_to_dm']['errors'], 0)
        self.assertEqual(r['diag']['dmodem'], [])

    def free_port(self):
        """A free TCP port of 127.0.0.1."""
        s = socket.socket()
        s.bind(('127.0.0.1', 0))
        port = s.getsockname()[1]
        s.close()
        return port

    def test_ari_tcp(self):
        """dmodem-ari (mode = tcp) answers the physical modem."""
        self.check_ari(*self.run_ari('127.0.0.1:%d' % self.free_port()))

    def test_ari_agent(self):
        """dmodem-ari behind modem-agent.py --port ari://..."""
        self.check_ari(*self.run_ari('127.0.0.1:%d' % self.free_port(),
                                     remote=True))

    @unittest.skipUnless(hasattr(socket, 'AF_UNIX'), 'no Unix sockets')
    def test_ari_unix(self):
        """dmodem-ari (mode = unix) answers the physical modem.  The end
        removes its socket file."""
        path = os.path.join(self.out, 'ari.sock')
        self.check_ari(*self.run_ari(path))
        self.assertFalse(os.path.exists(path))

    def test_wrong_token(self):
        """The agent refuses a client with a wrong token."""
        a, b = pair()
        agent = self.start_agent(b.address, 'secret')
        with self.assertRaises(RuntimeError):
            hwtest.RemoteEnd(agent, 'hw', 'wrong')


if __name__ == '__main__':
    unittest.main()
