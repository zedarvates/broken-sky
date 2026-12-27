"""Launch a development West Field character and bind the F8 panel to its TLS link."""
import argparse
import getpass
import hmac
import json
import os
import sys
import threading
from contextlib import contextmanager
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from server.odycer.bridge import Provider
from server.odycer.client import compatible_zone, launch_zone, LocalAccount
from server.odycer.gateway import Gateway
from zig_panel import open_board


class Native(BaseHTTPRequestHandler):
    """Loopback transport for one pre-authenticated Unreal development process."""
    protocol_version = 'HTTP/1.1'

    def log_message(self, *args):
        pass

    def do_POST(self):
        self.connection.settimeout(45)
        ask = 0
        try:
            size = int(self.headers.get('Content-Length', 0))
            if (not 0 < size <= 8192 or self.path not in Gateway.paths or
                    self.path in ('/uo/login', '/uo/create') or self.headers.get('Origin')):
                return self.send_error(403)
            body = json.loads(self.rfile.read(size))
            if type(body) is not dict or type(body.get('ask')) is not int or body['ask'] <= 0:
                raise ValueError
            ask = body['ask']
            session = body.get('session')
            if type(session) is not str or not hmac.compare_digest(session, self.server.session):
                raise ValueError
            data = self.server.gateway.call(self.path, body, lambda _: None)
            self.server.observe(self.path, data)
            reply = dict(ok=True, ask=ask, **data)
        except (ValueError, KeyError, TypeError, OSError, RecursionError):
            reply = dict(ok=False, ask=ask, why='unavailable')
        raw = json.dumps(reply).encode()
        self.send_response(200)
        self.send_header('Content-Type', 'application/json')
        self.send_header('Content-Length', str(len(raw)))
        self.end_headers()
        self.wfile.write(raw)


def native_listener(gateway, session, observe=lambda path, data: None):
    listener = ThreadingHTTPServer(('127.0.0.1', 0), Native)
    listener.gateway = gateway
    listener.session = session
    listener.observe = observe
    return listener


@contextmanager
def serving(listener):
    thread = threading.Thread(target=listener.serve_forever, daemon=True)
    thread.start()
    try:
        yield listener
    finally:
        listener.shutdown()
        listener.server_close()
        thread.join()


def environment(bridge, session, hero):
    return dict(os.environ, BS_UO_TEST_SESSION=session, BS_UO_TEST_HERO=hero,
                BS_CALDEIRA_ADDON=f'1:1:{bridge.server_port}:normal:45:1',
                BS_CALDEIRA_BIND=bridge.board.key)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--engine', type=Path, required=True)
    parser.add_argument('--hero', required=True, help='Existing owned character on the private server')
    args = parser.parse_args()
    editor = args.engine / 'Engine/Binaries/Win64/UnrealEditor.exe'
    project = ROOT / 'game/BrokenSky.uproject'
    if not editor.is_file() or not compatible_zone(project):
        parser.error('Check the UE installation and L_Zone content')
    gateway = Gateway(Provider(), os.environ['BS_ODYCER_WORLD_MANIFEST'])
    try:
        session = gateway.login(input('UO user: '), getpass.getpass())['session']
        data = gateway.call('/uo/heroes', dict(ask=1, session=session), lambda _: None)
        hero, = [h['id'] for h in data['heroes'] if h['name']==args.hero]
        with serving(native_listener(gateway, session)) as native, serving(open_board(gateway, session)) as board:
            account = LocalAccount(native.server_port)
            account.session = session
            command = [editor, project, '/Game/BrokenSky/Maps/L_Zone?game=/Script/BrokenSky.BSOdycerMode',
                       '-game', '-BSOdycerWestField', '-BSNoLoading', '-NoLiveCoding',
                       f'-BSAccountsPort={native.server_port}', '-Multiprocess', '-MultiprocessSaveConfig']
            return launch_zone(command, environment(board, session, hero), account)
    except (ValueError, OSError, KeyError):
        parser.error('Check the private server, identity and owned character')
    finally:
        gateway.close()


if __name__ == '__main__':
    raise SystemExit(main())
