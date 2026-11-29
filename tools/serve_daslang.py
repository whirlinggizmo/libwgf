#!/usr/bin/env python3
"""Serve a daslang app's web dev page: the page, the app's scripts, and their changes
pushed to the page over a websocket (/ws), so it reloads them as they are saved.

    tools/serve_daslang.py [options]   (run from the app's folder: --help lists them)

The app is built for the web with bindings/daslang/host/wgf_daslang.cmake (wgf_daslang_app):
its dev page (build-web/web/ by default) fetches every script at start through
GET /__list?dir=scripts&ext=.das, then each file, and takes changes over /ws:
  page -> server  {"type":"watch","data":{"watch":[{"dir":"scripts","ext":".das","recursive":true}]}}
  server -> page  {"type":"file_changed","data":{"path":"scripts/main.das","ext":".das"}}
Changes are found by checking file times every --interval-ms, so new files and editors
that save by renaming a temp file over the original are both seen. This differs from
tools/wgf/devserver.py (`wgf serve`, for Haxe games), whose page learns of changes by long
poll and which rebuilds the app.

Every option falls back to an environment variable, then to a .env file, then to its
default: a command-line flag beats the environment, which beats .env. Standard library only.
"""
import argparse
import base64
import hashlib
import http.server
import json
import os
import socket
import ssl
import struct
import sys
import threading
import time
import urllib.parse

APP = os.getcwd()  # the app's folder: where it is run from

TRUE = ("1", "true", "yes", "on")
FALSE = ("0", "false", "no", "off", "")

# in a .env file these are relative to the file's folder, not to where you run from
PATH_KEYS = ("WG_REMOTE_PUBLIC_ROOT", "WG_REMOTE_HTTP_ROOT", "KEYS_DIR")

TLS_HANDSHAKE_TIMEOUT_S = 10
WS_MAX_FRAME = 1 << 20          # what a page sends is a small JSON message
WS_GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"

EPILOG = """\
environment (each option's fallback; also read from --env-file, default ./.env;
.env.example lists them all):
  WG_REMOTE_HOST               --host
  WG_REMOTE_PORT, PORT         --port
  WG_REMOTE_ENABLE_TLS         --tls / --no-tls      (1/0, true/false, yes/no, on/off)
  WG_REMOTE_TLS_PORT           --tls-port
  KEYS_DIR                     --keys-dir            (holds cert.pem and privkey.pem)
  WG_REMOTE_WATCH_INTERVAL_MS  --interval-ms
  WG_REMOTE_WATCH_DEBOUNCE_MS  --debounce-ms
  WG_REMOTE_PUBLIC_ROOT        --public-root
  WG_REMOTE_HTTP_ROOT          --site-root
  WG_REMOTE_HTTP_MOUNTS        --mount               (/prefix=path;/prefix2=path2)

The public root is what changes are reported relative to, and it is served first, so the
default (the app's folder) serves the whole app: keep --host 127.0.0.1 unless you mean
to reach it from another device. The page watches scripts/**/*.das under it.

examples, from the app's folder:
  python3 <libwgf>/tools/serve_daslang.py
  python3 <libwgf>/tools/serve_daslang.py --site-root build-web/web-release
  python3 <libwgf>/tools/serve_daslang.py --host 0.0.0.0 --tls --keys-dir ~/certs
"""


def log(msg):
    print(f"[{time.strftime('%H:%M:%S')}] {msg}", flush=True)


# ---- configuration --------------------------------------------------------------------

def read_env_file(path):
    """KEY=value lines; # comments; optional quotes; no interpolation."""
    values = {}
    if not path or not os.path.isfile(path):
        return values
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith("#") or "=" not in line:
                continue
            key, value = line.split("=", 1)
            key = key.strip()
            if key.startswith("export "):
                key = key[len("export "):].strip()
            value = value.strip()
            if len(value) >= 2 and value[0] == value[-1] and value[0] in "\"'":
                value = value[1:-1]
            if key in PATH_KEYS and value:
                value = os.path.expanduser(value)
                if not os.path.isabs(value):
                    value = os.path.join(os.path.dirname(os.path.abspath(path)), value)
            values[key] = value
    return values


def parse_mounts(raw):
    """'/a=dir;/b=dir2' -> [(prefix, abs dir)], longest prefix first; dirs from the app's folder."""
    mounts = []
    for entry in (raw or "").split(";"):
        entry = entry.strip()
        if not entry:
            continue
        prefix, eq, path = entry.partition("=")
        if not eq or not prefix.strip() or not path.strip():
            sys.exit(f"serve: bad mount (expected /prefix=dir): {entry}")
        prefix = "/" + prefix.strip().strip("/")
        mounts.append((prefix, os.path.normpath(os.path.join(APP, os.path.expanduser(path.strip())))))
    return sorted(mounts, key=lambda m: -len(m[0]))


# ---- watching: file times, checked every interval ---------------------------------------

class Watcher:
    """Scans each watched (dir, ext, recursive) every interval; a file whose time or size
    changed (or that is new) is reported once it has been still for the debounce time."""

    def __init__(self, public_root, interval_s, debounce_s):
        self.public_root = public_root
        self.interval_s = interval_s
        self.debounce_s = debounce_s
        self.lock = threading.Lock()
        self.clients = {}       # client -> [spec]
        self.snapshots = {}     # spec -> {abs path: (mtime_ns, size)}
        self.pending = {}       # (spec, abs path) -> time of last change

    def resolve(self, entry):
        """A watch entry from a page -> (abs dir, ext, recursive), or None."""
        if not isinstance(entry, dict) or not entry.get("dir") or not entry.get("ext"):
            return None
        d = os.path.normpath(os.path.join(self.public_root, str(entry["dir"])))
        root = os.path.normpath(self.public_root)
        if not (d == root or d.startswith(root + os.sep)):
            return None  # only under the public root, which is what's served anyway
        ext = str(entry["ext"]).strip().lower()
        ext = ext if ext.startswith(".") else "." + ext
        return (d, ext, bool(entry.get("recursive", False)))

    def set_watch(self, client, specs):
        with self.lock:
            self.clients[client] = specs
            for spec in specs:
                if spec not in self.snapshots:
                    self.snapshots[spec] = self.scan(spec)  # a baseline: nothing is reported for it

    def remove(self, client):
        with self.lock:
            self.clients.pop(client, None)
            live = {s for specs in self.clients.values() for s in specs}
            for spec in list(self.snapshots):
                if spec not in live:
                    del self.snapshots[spec]
            self.pending = {k: t for k, t in self.pending.items() if k[0] in live}

    @staticmethod
    def scan(spec):
        d, ext, recursive = spec
        found = {}
        stack = [d]
        while stack:
            cur = stack.pop()
            try:
                with os.scandir(cur) as it:
                    for e in it:
                        try:
                            if e.is_dir(follow_symlinks=False):
                                if recursive:
                                    stack.append(e.path)
                            elif e.name.lower().endswith(ext) and e.is_file():
                                st = e.stat()
                                found[e.path] = (st.st_mtime_ns, st.st_size)
                        except OSError:
                            pass  # vanished mid-scan (an editor's temp file)
            except OSError:
                pass
        return found

    def run(self):
        while True:
            time.sleep(self.interval_s)
            now = time.monotonic()
            due = []
            with self.lock:
                for spec in list(self.snapshots):
                    before, after = self.snapshots[spec], self.scan(spec)
                    for path, stamp in after.items():
                        if before.get(path) != stamp:
                            self.pending[(spec, path)] = now
                    self.snapshots[spec] = after
                for key, t in list(self.pending.items()):
                    if now - t >= self.debounce_s:
                        del self.pending[key]
                        due.append(key)
                targets = [(c, specs) for c, specs in self.clients.items()]
            for spec, path in due:
                rel = os.path.relpath(path, self.public_root).replace(os.sep, "/")
                msg = json.dumps({"type": "file_changed", "data": {"path": rel, "ext": spec[1]}})
                for client, specs in targets:
                    if spec in specs and client.send_text(msg):
                        log(f"changed -> {client.name}: {rel}")


# ---- websocket (RFC 6455): text frames out, small text frames in ------------------------

class WsClient:
    def __init__(self, handler, name):
        self.rfile = handler.rfile
        self.wfile = handler.wfile
        self.name = name
        self.write_lock = threading.Lock()
        self.open = True

    def send_frame(self, opcode, payload):
        header = bytearray([0x80 | opcode])  # FIN; server frames are not masked
        n = len(payload)
        if n < 126:
            header.append(n)
        elif n < 1 << 16:
            header.append(126)
            header += struct.pack("!H", n)
        else:
            header.append(127)
            header += struct.pack("!Q", n)
        with self.write_lock:
            if not self.open:
                return False
            try:
                self.wfile.write(bytes(header) + payload)
                self.wfile.flush()
                return True
            except OSError:
                self.open = False
                return False

    def send_text(self, text):
        return self.send_frame(0x1, text.encode("utf-8"))

    def read_exact(self, n):
        data = self.rfile.read(n)
        if data is None or len(data) < n:
            raise ConnectionError("closed")
        return data

    def read_message(self):
        """-> (opcode, payload) of the next whole message; fragments are joined."""
        opcode, chunks = None, []
        while True:
            b0, b1 = self.read_exact(2)
            fin, op = b0 & 0x80, b0 & 0x0F
            masked, n = b1 & 0x80, b1 & 0x7F
            if n == 126:
                n = struct.unpack("!H", self.read_exact(2))[0]
            elif n == 127:
                n = struct.unpack("!Q", self.read_exact(8))[0]
            if n > WS_MAX_FRAME or not masked:  # clients must mask (RFC 6455 5.1)
                raise ConnectionError("bad frame")
            mask = self.read_exact(4)
            data = bytearray(self.read_exact(n))
            for i in range(n):
                data[i] ^= mask[i & 3]
            if op >= 0x8:  # control frames come whole, even between fragments
                return op, bytes(data)
            if op != 0x0:
                opcode = op
            chunks.append(bytes(data))
            if fin:
                return opcode, b"".join(chunks)


# ---- http: static files, and the upgrade to /ws -----------------------------------------

def safe_join(root, rel):
    """root/rel, or None if rel climbs out of root."""
    rel = rel.lstrip("/")
    if "\0" in rel or any(part == ".." for part in rel.replace("\\", "/").split("/")):
        return None
    full = os.path.normpath(os.path.join(root, rel))
    root = os.path.normpath(root)
    return full if full == root or full.startswith(root + os.sep) else None


class Handler(http.server.SimpleHTTPRequestHandler):
    # set per server by make_handler: public_root, site_root, mounts, watcher
    public_root = site_root = watcher = None
    mounts = ()
    protocol_version = "HTTP/1.1"  # browsers refuse a websocket upgrade answered as HTTP/1.0
    extensions_map = {**http.server.SimpleHTTPRequestHandler.extensions_map,
                      ".wasm": "application/wasm", ".das": "text/plain; charset=utf-8"}

    def setup(self):
        # TLS: handshake here, on this connection's own thread, so a client that stalls
        # mid-handshake can't hold up accepting others
        if isinstance(self.request, ssl.SSLSocket):
            self.request.settimeout(TLS_HANDSHAKE_TIMEOUT_S)
            self.request.do_handshake()
            self.request.settimeout(None)
        super().setup()

    def do_GET(self):
        route = self.path.split("?", 1)[0].rstrip("/")
        if route == "/ws":
            return self.websocket()
        if route == "/__list":
            return self.list_files()
        return super().do_GET()

    def list_files(self):
        """GET /__list?dir=scripts&ext=.das -> JSON array of the matching files' paths under the
        public root (recursive), e.g. ["scripts/main.das"]: what a dev page fetches at startup."""
        query = urllib.parse.parse_qs(self.path.split("?", 1)[1] if "?" in self.path else "")
        spec = self.watcher.resolve({"dir": (query.get("dir") or [""])[0],
                                     "ext": (query.get("ext") or [""])[0], "recursive": True})
        if not spec:
            self.send_error(400, "need dir= (under the public root) and ext=")
            return
        files = sorted(os.path.relpath(p, self.public_root).replace(os.sep, "/") for p in Watcher.scan(spec))
        body = json.dumps(files).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def websocket(self):
        key = self.headers.get("Sec-WebSocket-Key")
        if "websocket" not in self.headers.get("Upgrade", "").lower() or not key:
            self.send_error(426, "Expected WebSocket Upgrade request")
            return
        accept = base64.b64encode(hashlib.sha1((key + WS_GUID).encode()).digest()).decode()
        self.send_response(101, "Switching Protocols")
        self.send_header("Upgrade", "websocket")
        self.send_header("Connection", "Upgrade")
        self.send_header("Sec-WebSocket-Accept", accept)
        self.end_headers()
        self.wfile.flush()
        self.close_connection = True

        client = WsClient(self, f"{self.client_address[0]}:{self.client_address[1]}")
        log(f"connected: {client.name}")
        try:
            while True:
                op, payload = client.read_message()
                if op == 0x8:  # close: answer it and stop
                    client.send_frame(0x8, payload[:2])
                    break
                if op == 0x9:  # ping
                    client.send_frame(0xA, payload)
                elif op == 0x1:
                    self.on_ws_text(client, payload)
        except (ConnectionError, OSError, ValueError):
            pass
        finally:
            client.open = False
            self.watcher.remove(client)
            log(f"disconnected: {client.name}")

    def on_ws_text(self, client, payload):
        try:
            msg = json.loads(payload.decode("utf-8"))
        except (UnicodeDecodeError, json.JSONDecodeError):
            return
        if not isinstance(msg, dict) or msg.get("type") != "watch":
            return
        entries = (msg.get("data") or {}).get("watch") if isinstance(msg.get("data"), dict) else None
        specs = [s for s in (self.watcher.resolve(e) for e in (entries or [])) if s]
        if not specs:
            log(f"{client.name}: watch message with no usable entries")
            return
        self.watcher.set_watch(client, specs)
        for d, ext, recursive in specs:
            shown = os.path.relpath(d, self.public_root).replace(os.sep, "/")
            log(f"{client.name} watching {shown}/{'**/' if recursive else ''}*{ext}")

    def translate_path(self, path):
        clean = path.split("?", 1)[0].split("#", 1)[0]
        for prefix, root in self.mounts:
            if clean == prefix or clean.startswith(prefix + "/"):
                found = safe_join(root, clean[len(prefix):] or "index.html")
                return found or os.path.join(root, "__forbidden__")
        rel = clean.strip("/") or "index.html"
        for root in (self.public_root, self.site_root):  # the public root shadows the site
            found = safe_join(root, rel)
            if found and os.path.isfile(found):
                return found
        return os.path.join(self.site_root, "__not_found__")

    def end_headers(self):
        if getattr(self, "_status", 0) != 101:
            self.send_header("Cache-Control", "no-store")
        super().end_headers()

    def send_response(self, code, message=None):
        self._status = code
        super().send_response(code, message)

    def log_request(self, code="-", size="-"):
        # the page fetches scripts as they change; log those only when they fail
        path = getattr(self, "path", "")
        succeeded = str(int(code)).startswith(("2", "3"))
        if path.startswith(("/ws", "/__list")) or (path.startswith("/scripts/") and succeeded):
            return
        super().log_request(code, size)


class Server(http.server.ThreadingHTTPServer):
    daemon_threads = True
    tls_context = None

    def get_request(self):
        sock, addr = self.socket.accept()
        if self.tls_context:
            sock = self.tls_context.wrap_socket(sock, server_side=True, do_handshake_on_connect=False)
        return sock, addr

    def handle_error(self, request, client_address):
        # page reloads abort requests, and plain http to the TLS port fails its handshake:
        # neither is worth a traceback
        if isinstance(sys.exc_info()[1], (ConnectionError, ssl.SSLError, socket.timeout, OSError)):
            return
        super().handle_error(request, client_address)


# ---- main ---------------------------------------------------------------------------------

def reachable_names(host):
    """Names to open the page by. 0.0.0.0 / :: only mean 'every interface': a browser can't
    use them, and no certificate lists them, so offer localhost, this machine's name and
    its LAN address instead (the first is the one to open here)."""
    if host not in ("0.0.0.0", "::", ""):
        return [host]
    names = ["localhost", socket.gethostname()]
    try:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            s.connect(("192.0.2.1", 9))  # TEST-NET address: picks the LAN interface, sends nothing
            names.append(s.getsockname()[0])
    except OSError:
        pass
    return list(dict.fromkeys(names))


def main():
    # --env-file first, since it supplies the other options' defaults
    pre = argparse.ArgumentParser(add_help=False)
    pre.add_argument("--env-file", default=os.path.join(APP, ".env"))
    known, _ = pre.parse_known_args()
    file_env = read_env_file(known.env_file)

    def env(*names, default=None):
        for source in (os.environ, file_env):
            for name in names:
                if source.get(name, "") != "":
                    return source[name]
        return default

    def env_bool(name, default):
        raw = env(name)
        if raw is None:
            return default
        if raw.strip().lower() in TRUE:
            return True
        if raw.strip().lower() in FALSE:
            return False
        sys.exit(f"serve: {name}={raw!r} is not a boolean")

    def env_int(*names, default):
        raw = env(*names)
        if raw is None:
            return default
        try:
            return int(raw)
        except ValueError:
            sys.exit(f"serve: {'/'.join(names)}={raw!r} is not an integer")

    ap = argparse.ArgumentParser(
        prog="serve_daslang.py",
        description=__doc__,
        epilog=EPILOG,
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    ap.add_argument("--env-file", default=known.env_file, metavar="PATH",
                    help="a .env file for the defaults below (default: %(default)s; absent is fine)")
    ap.add_argument("--host", default=env("WG_REMOTE_HOST", default="127.0.0.1"),
                    help="address to bind (default: %(default)s)")
    ap.add_argument("--port", type=int, default=env_int("WG_REMOTE_PORT", "PORT", default=9001),
                    help="http + ws port (default: %(default)s)")
    tls = ap.add_mutually_exclusive_group()
    tls.add_argument("--tls", dest="tls", action="store_true", default=env_bool("WG_REMOTE_ENABLE_TLS", False),
                     help="also serve https + wss on --tls-port (default: %(default)s)")
    tls.add_argument("--no-tls", dest="tls", action="store_false", help="don't, whatever the environment says")
    ap.add_argument("--tls-port", type=int, default=env_int("WG_REMOTE_TLS_PORT", default=9443),
                    help="https + wss port (default: %(default)s)")
    ap.add_argument("--keys-dir", default=env("KEYS_DIR", default=""), metavar="DIR",
                    help="folder with cert.pem and privkey.pem, for --tls (default: %(default)r)")
    ap.add_argument("--interval-ms", type=int, default=env_int("WG_REMOTE_WATCH_INTERVAL_MS", default=100),
                    help="check file times this often (default: %(default)s)")
    ap.add_argument("--debounce-ms", type=int, default=env_int("WG_REMOTE_WATCH_DEBOUNCE_MS", default=150),
                    help="report a file once it has been still this long (default: %(default)s)")
    ap.add_argument("--public-root", default=env("WG_REMOTE_PUBLIC_ROOT", default=APP), metavar="DIR",
                    help="changes are reported relative to this; served first (default: the app's folder)")
    ap.add_argument("--site-root", default=env("WG_REMOTE_HTTP_ROOT", default=os.path.join(APP, "build-web", "web")),
                    metavar="DIR", help="the page: index.html, its .js and .wasm (default: build-web/web/)")
    ap.add_argument("--mount", action="append", metavar="/PREFIX=DIR",
                    help="serve DIR at /PREFIX; repeatable (default: WG_REMOTE_HTTP_MOUNTS, else none)")
    a = ap.parse_args()

    a.keys_dir = os.path.expanduser(a.keys_dir) if a.keys_dir else ""
    mounts = parse_mounts(";".join(a.mount) if a.mount else env("WG_REMOTE_HTTP_MOUNTS", default=""))

    for label, path in (("--public-root", a.public_root), ("--site-root", a.site_root)):
        if not os.path.isdir(path):
            sys.exit(f"serve: {label} is not a folder: {path}")
    for prefix, path in mounts:
        if not os.path.isdir(path):
            sys.exit(f"serve: mount {prefix} is not a folder: {path}")
    if a.interval_ms < 10 or a.debounce_ms < 0:
        sys.exit("serve: --interval-ms must be at least 10 and --debounce-ms at least 0")
    tls_context = None
    if a.tls:
        missing = [f for f in ("cert.pem", "privkey.pem") if not os.path.isfile(os.path.join(a.keys_dir, f))]
        if not a.keys_dir or missing:
            sys.exit(f"serve: --tls needs cert.pem and privkey.pem in --keys-dir / KEYS_DIR "
                     f"(got {a.keys_dir or 'nothing'}; missing {', '.join(missing)})")
        tls_context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        try:
            tls_context.load_cert_chain(os.path.join(a.keys_dir, "cert.pem"), os.path.join(a.keys_dir, "privkey.pem"))
        except (ssl.SSLError, OSError) as e:
            sys.exit(f"serve: can't load the TLS keys from {a.keys_dir}: {e}")

    public_root = os.path.abspath(a.public_root)
    watcher = Watcher(public_root, a.interval_ms / 1000.0, a.debounce_ms / 1000.0)
    handler = type("BoundHandler", (Handler,), {
        "public_root": public_root,
        "site_root": os.path.abspath(a.site_root),
        "mounts": tuple(mounts),
        "watcher": watcher,
    })

    try:
        servers = [Server((a.host, a.port), handler)]
        if tls_context:
            secure = Server((a.host, a.tls_port), handler)
            secure.tls_context = tls_context
            servers.append(secure)
    except OSError as e:
        sys.exit(f"serve: can't listen on {a.host}: {e}")

    # one bare URL per line, so terminals make each one a link
    names = reachable_names(a.host)
    urls = []
    if tls_context:
        urls += [f"https://{n}:{a.tls_port}/" for n in names]
    urls += [f"http://{n}:{a.port}/" for n in names]
    print("serve_daslang: open the page at", flush=True)
    for url in urls:
        print(f"  {url}", flush=True)
    if tls_context:
        print(f"serve_daslang: TLS keys from {os.path.abspath(a.keys_dir)}", flush=True)
    print(f"serve_daslang: public root {public_root}, site root {os.path.abspath(a.site_root)}", flush=True)

    threading.Thread(target=watcher.run, daemon=True).start()
    for srv in servers[1:]:
        threading.Thread(target=srv.serve_forever, daemon=True).start()
    try:
        servers[0].serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        for srv in servers:
            srv.server_close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
