#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 D-Modem Authors
"""The modem agent of the hardware test.

Run this program on the machine that has the physical modem.  It opens
the serial port of the modem and waits for the hardware test
(hwtest.py) on a TCP port.  hwtest.py sends requests, and the agent
operates the modem and sends the results.

    python modem-agent.py --port COM3 --listen 0.0.0.0:7356 --token abc

With --port ari://host:port (TCP) or ari:///path (a Unix socket), the
agent is the server end of a dmodem-ari profile (AriAgent) instead.

The agent needs modemlink.py in the same folder.  It runs on Python 3.4
and later, with no other packages.  Thus it runs on Windows XP.

The protocol is JSON, one object on each line.  docs/protocol.md
tells the requests and the replies.
"""

import argparse
import json
import os
import socket
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import modemlink  # noqa: E402


class Agent(object):
    """The requests that the agent obeys, on one modem."""

    def __init__(self, port_spec, token=None, log_file=None, echo=False):
        """Keep the settings.  The port opens at the first request that
        needs it."""
        self.port_spec = port_spec
        self.token = token
        self.log_file = log_file
        self.echo = echo
        self.modem = None
        self.lock = threading.Lock()

    def log(self, entry):
        """Write a transcript line to the log file and, with --verbose,
        to the console."""
        if self.echo:
            print(entry)
            sys.stdout.flush()
        if self.log_file:
            with open(self.log_file, 'a') as f:
                f.write(entry + '\n')

    def get_modem(self):
        """Return the Modem.  Open the port if it is not open."""
        if self.modem is None:
            port = modemlink.open_port(self.port_spec)
            self.modem = modemlink.Modem(port, 'hw', self.log)
            self.modem.note('#', 'port %s open' % self.port_spec)
        return self.modem

    def close_modem(self):
        """Close the port, if it is open."""
        if self.modem is not None:
            try:
                self.modem.port.close()
            finally:
                self.modem = None

    def handle(self, req):
        """Obey one request (a dict) and return the reply (a dict)."""
        op = req.get('op')
        if op == 'hello':
            return {'agent': 'd-modem-hwtest', 'version': modemlink.VERSION,
                    'port': self.port_spec, 'platform': sys.platform,
                    'python': sys.version.split()[0]}
        if op == 'close':
            self.close_modem()
            return {}
        modem = self.get_modem()
        if op == 'at':
            final, lines = modem.command(req['cmd'],
                                         float(req.get('timeout', 5)))
            return {'final': final, 'lines': lines}
        if op == 'dial':
            final, lines = modem.dial(req['cmd'], float(req['timeout']))
            return {'final': final, 'lines': lines,
                    'info': modemlink.parse_connect(lines + [final])}
        if op == 'answer':
            final, lines = modem.answer(float(req['timeout']),
                                        req.get('cmd', 'ATA'))
            return {'final': final, 'lines': lines,
                    'info': modemlink.parse_connect(lines + [final])}
        if op == 'hangup':
            return {'final': modem.hangup(float(req.get('guard', 1.2)))}
        if op == 'send':
            seconds = modem.send_pattern(int(req['seed']), int(req['count']))
            return {'seconds': seconds}
        if op == 'recv':
            return modem.recv_pattern(int(req['seed']), int(req['count']),
                                      float(req['timeout']),
                                      float(req.get('idle', 20)))
        if op == 'flush':
            modem.flush()
            return {}
        if op == 'transcript':
            return {'lines': modem.take_transcript()}
        raise ValueError('unknown op %r' % op)

    def serve_client(self, conn, addr):
        """Read requests from one TCP client and send the replies, until
        the client closes the connection."""
        self.log('# client %s:%d' % addr[:2])
        rfile = conn.makefile('rb')
        authorized = self.token is None
        try:
            for raw in rfile:
                try:
                    req = json.loads(raw.decode('utf-8'))
                except ValueError:
                    reply = {'ok': False, 'error': 'bad JSON'}
                else:
                    reply = self.reply_to(req, authorized)
                    if req.get('op') == 'hello' and reply.get('ok'):
                        authorized = True
                    reply['id'] = req.get('id')
                data = (json.dumps(reply) + '\n').encode('utf-8')
                conn.sendall(data)
        except (IOError, OSError) as e:
            self.log('# client %s:%d: %s' % (addr[0], addr[1], e))
        finally:
            conn.close()
            self.log('# client %s:%d closed' % addr[:2])

    def reply_to(self, req, authorized):
        """Check the token and obey req.  Return the reply with "ok"."""
        if req.get('op') == 'hello' and self.token is not None and \
                req.get('token') != self.token:
            return {'ok': False, 'error': 'wrong token'}
        if not authorized and req.get('op') != 'hello':
            return {'ok': False, 'error': 'send hello with the token first'}
        try:
            with self.lock:
                reply = self.handle(req)
        except Exception as e:      # the client gets each failure
            if isinstance(e, (IOError, OSError)):
                self.close_modem()
            return {'ok': False, 'error': '%s: %s' % (type(e).__name__, e)}
        reply['ok'] = True
        return reply


def read_header(sock, deadline):
    """Read the header of a call of dmodem-ari on sock: "NAME=value"
    lines, then an empty line.  Stop at the deadline (a time.time()
    value).  Return (lines, complete).  complete is True if the empty
    line came."""
    lines = []
    line = b''
    # (one byte at a time: the bytes of the caller come after the
    # header, and they stay in the socket for the data test)
    while len(line) < 4096:
        left = deadline - time.time()
        if left <= 0:
            break
        sock.settimeout(left)
        try:
            c = sock.recv(1)
        except socket.timeout:
            break
        if not c:
            break
        if c == b'\r':
            continue
        if c != b'\n':
            line += c
            continue
        if not line:
            return lines, True
        lines.append(line.decode('latin-1'))
        line = b''
    return lines, False


class AriAgent(Agent):
    """The server end of a dmodem-ari profile (mode = tcp or unix,
    header = yes).  It has no AT command port, and cannot dial.
    "answer" waits for a call and reads its header."""

    def __init__(self, port_spec, token=None, log_file=None, echo=False):
        """Listen on the address of port_spec: ari://host:port (TCP) or
        ari:///path (a Unix socket).  With no host, the end listens on
        127.0.0.1 only."""
        Agent.__init__(self, port_spec, token, log_file, echo)
        if not port_spec.startswith('ari://'):
            raise ValueError('not an ari:// address: %s' % port_spec)
        addr = port_spec[len('ari://'):]
        self.path = None
        if addr.startswith('/'):
            self.path = addr
            if os.path.exists(addr):
                os.unlink(addr)
            self.srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            self.srv.bind(addr)
        else:
            host, _, port = addr.rpartition(':')
            self.srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            self.srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            self.srv.bind((host or '127.0.0.1', int(port)))
        self.srv.listen(4)

    def call_address(self):
        """The address of the listen socket: "host:port", or the path
        of the Unix socket."""
        if self.path:
            return self.path
        return '%s:%d' % self.srv.getsockname()[:2]

    def stop(self):
        """Close the listen socket, and remove the file of a Unix
        socket."""
        self.srv.close()
        if self.path and os.path.exists(self.path):
            os.unlink(self.path)

    def get_modem(self):
        """Return the Modem of the calls (a CallPort, with no call at
        the start)."""
        if self.modem is None:
            self.modem = modemlink.Modem(modemlink.CallPort(), 'dmodem',
                                         self.log)
        return self.modem

    def pending(self, timeout):
        """Return True if a call waits on the listen socket."""
        import select
        r, _, _ = select.select([self.srv], [], [], max(timeout, 0))
        return bool(r)

    def answer(self, timeout):
        """Wait up to timeout seconds for a call, and read its header."""
        modem = self.get_modem()
        if modem.port.detach():
            modem.note('#', 'the last call closed')
        modem.note('#', 'wait for a call from dmodem-ari on %s'
                   % self.call_address())
        if not self.pending(timeout):
            modem.note('#', 'no call')
            return {'final': 'NO RING', 'lines': [], 'info': {}}
        conn, addr = self.srv.accept()
        modem.note('#', 'call from %s' % (
            '%s:%d' % addr[:2] if isinstance(addr, tuple) else 'unix'))
        try:
            # (dmodem-ari sends the header immediately)
            lines, complete = read_header(conn, time.time() + 5)
        except Exception:
            conn.close()
            raise
        for line in lines:
            modem.note('>', line)
        if not complete:
            modem.note('#', 'no complete header: set header = yes in the '
                            'profile of dmodem-ari')
        modem.port.attach(conn)
        info = modemlink.parse_ari_header(lines)
        return {'final': info.get('connect', 'CONNECT'), 'lines': lines,
                'info': info}

    def hangup(self):
        """End the call, and discard the calls that wait."""
        modem = self.get_modem()
        ended = modem.port.ended
        final = 'OK'
        if modem.port.detach():
            modem.note('#', 'the call ended (dmodem-ari closed it)' if ended
                       else 'hang up: close the call')
            if ended:
                final = 'NO CARRIER'
        # (a call of an earlier case that came too late)
        while self.pending(0):
            conn, _ = self.srv.accept()
            conn.close()
            modem.note('#', 'discard a late call')
        return {'final': final}

    def handle(self, req):
        """Obey one request.  "at" and "dial" are refused."""
        op = req.get('op')
        if op == 'hello':
            reply = Agent.handle(self, req)
            reply['end'] = 'dmodem-ari'
            reply['call_address'] = self.call_address()
            return reply
        if op in ('at', 'dial'):
            raise ValueError('%s: the dmodem-ari end has no AT command '
                             'port' % op)
        if op == 'answer':
            return self.answer(float(req['timeout']))
        if op == 'hangup':
            return self.hangup()
        if op == 'flush':
            if self.get_modem().port.call is not None:
                self.get_modem().flush()
            return {}
        reply = Agent.handle(self, req)
        if op == 'recv' and self.get_modem().port.ended and \
                reply['status'] != 'ok':
            reply['status'] = 'no carrier'
        return reply


def make_agent(port_spec, token=None, log_file=None, echo=False):
    """Return an AriAgent for ari://..., or else an Agent for the port
    port_spec."""
    cls = AriAgent if port_spec.startswith('ari://') else Agent
    return cls(port_spec, token, log_file, echo)


def parse_listen(text):
    """Split "host:port" (or "port") into a (host, port) tuple."""
    host, _, port = text.rpartition(':')
    return (host or '127.0.0.1', int(port))


def main(argv=None):
    """Read the command line and serve the clients, one at a time."""
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--port', required=True,
                    help='the serial port of the modem: COM3, '
                         '/dev/ttyUSB0, /dev/ttyACM0,115200 or '
                         'tcp://host:port; or ari://host:port or '
                         'ari:///path, where dmodem-ari sends its calls')
    ap.add_argument('--listen', default='127.0.0.1:7356',
                    help='the TCP address for hwtest.py '
                         '(default 127.0.0.1:7356; use 0.0.0.0:7356 to '
                         'accept other machines)')
    ap.add_argument('--token', help='a shared password; hwtest.py must '
                                    'send the same --token')
    ap.add_argument('--log', help='append the transcript to this file')
    ap.add_argument('-v', '--verbose', action='store_true',
                    help='print the transcript on the console')
    args = ap.parse_args(argv)

    agent = make_agent(args.port, args.token, args.log, args.verbose)
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(parse_listen(args.listen))
    srv.listen(1)
    print('modem agent: port %s, listen %s:%d' %
          ((args.port,) + srv.getsockname()[:2]))
    if args.token is None and not args.listen.startswith('127.'):
        print('modem agent: warning: no --token, so each machine that '
              'can connect can operate the modem')
    sys.stdout.flush()
    try:
        while True:
            conn, addr = srv.accept()
            conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            agent.serve_client(conn, addr)
    except KeyboardInterrupt:
        pass
    finally:
        agent.close_modem()
        if isinstance(agent, AriAgent):
            agent.stop()
        srv.close()
    return 0


if __name__ == '__main__':
    sys.exit(main())
