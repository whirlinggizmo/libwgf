"""Serves the web build (build-web/@NAME@/) at http://127.0.0.1:<port>/ until stopped, and on the
LAN at this machine's address (it prints it), so a phone or another machine can open it;
--host 127.0.0.1 keeps it to this machine.

A server already on the port (the last launch's, left running) is used as it is: it serves the
same folder, so the new build. Either way it prints a line starting "Serving HTTP", which
VS Code's "serve @NAME@-web" task waits for. Standard library only, on any platform.

  python3 tools/serve_web.py [--port 8000] [--host 0.0.0.0] [--directory build-web/@NAME@]
"""
import argparse
import functools
import http.server
import socket
import sys
from pathlib import Path


def in_use(port):
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.settimeout(0.5)
        return s.connect_ex(('127.0.0.1', port)) == 0


def lan_address():
    """This machine's address on its LAN, or None: the one a packet out would leave from (a UDP
    socket's connect sends nothing)."""
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        try:
            s.connect(('192.0.2.1', 9))  # a documentation address, never reached
            return s.getsockname()[0]
        except OSError:
            return None


def main():
    root = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--port', type=int, default=8000)
    parser.add_argument('--host', default='0.0.0.0', help='the address to serve on (default: every one)')
    parser.add_argument('--directory', default=str(root / 'build-web' / '@NAME@'))
    args = parser.parse_args()

    if in_use(args.port):
        print(f'Serving HTTP: already running on port {args.port} (http://127.0.0.1:{args.port}/)', flush=True)
        return 0
    directory = Path(args.directory)
    if not (directory / 'index.html').exists():
        print(f'serve_web: no web build in {directory}: build it first (the "build @NAME@-web" task)',
              file=sys.stderr, flush=True)
        return 1
    class Handler(http.server.SimpleHTTPRequestHandler):
        # wasm's own type, which WebAssembly.instantiateStreaming needs, whatever the platform's
        # registry says (Windows' may have none)
        extensions_map = {**http.server.SimpleHTTPRequestHandler.extensions_map,
                          '.wasm': 'application/wasm', '.js': 'text/javascript'}

    handler = functools.partial(Handler, directory=str(directory))
    with http.server.ThreadingHTTPServer((args.host, args.port), handler) as httpd:
        lan = lan_address() if args.host == '0.0.0.0' else None
        also = f', on the LAN at http://{lan}:{args.port}/' if lan else ''
        print(f'Serving HTTP on http://127.0.0.1:{args.port}/{also} from {directory}', flush=True)
        try:
            httpd.serve_forever()
        except KeyboardInterrupt:
            pass
    return 0


if __name__ == '__main__':
    sys.exit(main())
