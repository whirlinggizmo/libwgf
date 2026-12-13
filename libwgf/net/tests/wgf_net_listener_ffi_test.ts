// A WebSocket echo server in Bun on libwgf's network library (libwgf-net.so), through bun:ffi,
// without libwgf's frame: the polling design from another language. Bun's WebSocket checks it, then
// libwgf's own client from the same library, advanced by wgf_net_update (tools/check_ffi.py).
import { dlopen, FFIType, CString, toArrayBuffer, ptr } from "bun:ffi";

const path = process.argv[2];
const { symbols: wgf } = dlopen(path, {
  wgf_net_listener_create_websocket: { args: [FFIType.i32, FFIType.ptr, FFIType.ptr], returns: FFIType.u32 },
  wgf_net_listener_get_port: { args: [FFIType.u32], returns: FFIType.i32 },
  wgf_net_listener_update: { args: [FFIType.u32], returns: FFIType.bool },
  wgf_net_listener_pop_event: { args: [FFIType.u32], returns: FFIType.bool },
  wgf_net_listener_get_event_type: { args: [FFIType.u32], returns: FFIType.i32 },
  wgf_net_listener_get_event_session: { args: [FFIType.u32], returns: FFIType.u32 },
  wgf_net_listener_get_data: { args: [FFIType.u32], returns: FFIType.ptr },
  wgf_net_listener_get_data_size: { args: [FFIType.u32], returns: FFIType.i32 },
  wgf_net_listener_is_event_text: { args: [FFIType.u32], returns: FFIType.bool },
  wgf_net_listener_get_event_close_code: { args: [FFIType.u32], returns: FFIType.i32 },
  wgf_net_listener_accept_session: { args: [FFIType.u32, FFIType.u32], returns: FFIType.bool },
  wgf_net_listener_reject_session: { args: [FFIType.u32, FFIType.u32, FFIType.i32], returns: FFIType.bool },
  wgf_net_listener_get_session_path: { args: [FFIType.u32, FFIType.u32], returns: FFIType.ptr },
  wgf_net_listener_get_session_stat: { args: [FFIType.u32, FFIType.u32, FFIType.i32], returns: FFIType.f64 },
  wgf_net_listener_send_message: { args: [FFIType.u32, FFIType.u32, FFIType.ptr, FFIType.i32, FFIType.bool], returns: FFIType.bool },
  wgf_net_listener_close_session: { args: [FFIType.u32, FFIType.u32, FFIType.i32, FFIType.ptr], returns: FFIType.bool },
  wgf_net_listener_destroy: { args: [FFIType.u32], returns: FFIType.bool },
  wgf_net_update: { args: [], returns: FFIType.bool },
  wgf_websocket_create: { args: [FFIType.ptr], returns: FFIType.u32 },
  wgf_websocket_destroy: { args: [FFIType.u32], returns: FFIType.bool },
  wgf_websocket_get_status: { args: [FFIType.u32], returns: FFIType.i32 },
  wgf_websocket_get_close_code: { args: [FFIType.u32], returns: FFIType.i32 },
  wgf_websocket_get_close_reason: { args: [FFIType.u32], returns: FFIType.ptr },
  wgf_websocket_send_text: { args: [FFIType.u32, FFIType.ptr], returns: FFIType.bool },
  wgf_websocket_pop_message: { args: [FFIType.u32], returns: FFIType.bool },
  wgf_websocket_get_text: { args: [FFIType.u32], returns: FFIType.ptr },
  wgf_net_listener_create_webtransport: { args: [FFIType.i32, FFIType.ptr, FFIType.ptr], returns: FFIType.u32 },
  wgf_webtransport_create: { args: [FFIType.ptr, FFIType.ptr], returns: FFIType.u32 },
  wgf_webtransport_destroy: { args: [FFIType.u32], returns: FFIType.bool },
  wgf_webtransport_get_status: { args: [FFIType.u32], returns: FFIType.i32 },
  wgf_webtransport_get_close_code: { args: [FFIType.u32], returns: FFIType.i32 },
  wgf_webtransport_get_close_reason: { args: [FFIType.u32], returns: FFIType.ptr },
  wgf_webtransport_send_message: { args: [FFIType.u32, FFIType.ptr, FFIType.i32], returns: FFIType.bool },
  wgf_webtransport_pop_message: { args: [FFIType.u32], returns: FFIType.bool },
  wgf_webtransport_get_data: { args: [FFIType.u32], returns: FFIType.ptr },
  wgf_webtransport_get_data_size: { args: [FFIType.u32], returns: FFIType.i32 },
});

const REQUEST = 1, OPEN = 2, MESSAGE = 3, CLOSED = 5;
const listener = wgf.wgf_net_listener_create_websocket(0, null, null);
if (!listener) { console.log("FAIL: no listener"); process.exit(1); }
const port = wgf.wgf_net_listener_get_port(listener);
const log: string[] = [];

function tickInto(listener: number, log: string[]) {
  wgf.wgf_net_listener_update(listener);
  while (wgf.wgf_net_listener_pop_event(listener)) {
    const session = wgf.wgf_net_listener_get_event_session(listener);
    switch (wgf.wgf_net_listener_get_event_type(listener)) {
      case REQUEST: {
        const path = new CString(wgf.wgf_net_listener_get_session_path(listener, session)).toString();
        log.push(`request ${path}`);
        if (path.includes("token=ok")) wgf.wgf_net_listener_accept_session(listener, session);
        else wgf.wgf_net_listener_reject_session(listener, session, 403);
        break;
      }
      case OPEN: log.push("open"); break;
      case MESSAGE: {
        const size = wgf.wgf_net_listener_get_data_size(listener);
        const bytes = new Uint8Array(toArrayBuffer(wgf.wgf_net_listener_get_data(listener)!, 0, size));
        const text = new TextDecoder().decode(bytes);
        log.push(`message ${text}`);
        if (text === "close") {
          const reason = Buffer.from("bye\0");
          wgf.wgf_net_listener_close_session(listener, session, 4000, ptr(reason));
        } else {
          const back = Buffer.from(`echo ${text}`);
          wgf.wgf_net_listener_send_message(listener, session, ptr(back), back.length, true);
        }
        break;
      }
      case CLOSED: log.push(`closed ${wgf.wgf_net_listener_get_event_close_code(listener)}`); break;
    }
  }
}
const tick = (listener: number) => tickInto(listener, log);
const timer = setInterval(() => tick(listener), 5);

// Bun's own client
const got: string[] = [];
await new Promise<void>((done) => {
  const refused = new WebSocket(`ws://127.0.0.1:${port}/play?token=no`);
  refused.onerror = () => got.push("refused");
  refused.onclose = () => {
    const ws = new WebSocket(`ws://127.0.0.1:${port}/play?token=ok`);
    ws.onopen = () => ws.send("hello from bun");
    ws.onmessage = (e) => { got.push(String(e.data)); ws.send("close"); };
    ws.onclose = (e) => { got.push(`close ${e.code} ${e.reason}`); setTimeout(done, 100); };
  };
});

// libwgf's own client, from the same library: nothing runs libwgf's frame, so wgf_net_update advances it
const OPEN_STATUS = 2, CLOSED_STATUS = 3;
const cstr = (text: string) => Buffer.from(`${text}\0`);
const mine: string[] = [];
const socket = wgf.wgf_websocket_create(ptr(cstr(`ws://127.0.0.1:${port}/play?token=ok`)));
let sent = false;
const deadline = Date.now() + 10000;
while (Date.now() < deadline) {
  if (!wgf.wgf_net_update()) { mine.push("not advanced"); break; }
  const status = wgf.wgf_websocket_get_status(socket);
  if (status === OPEN_STATUS && !sent) { wgf.wgf_websocket_send_text(socket, ptr(cstr("hello from libwgf"))); sent = true; }
  while (wgf.wgf_websocket_pop_message(socket)) {
    mine.push(new CString(wgf.wgf_websocket_get_text(socket)).toString());
    wgf.wgf_websocket_send_text(socket, ptr(cstr("close")));
  }
  if (status === CLOSED_STATUS) {
    const reason = new CString(wgf.wgf_websocket_get_close_reason(socket)).toString();
    mine.push(`close ${wgf.wgf_websocket_get_close_code(socket)} ${reason}`);
    break;
  }
  await Bun.sleep(5);
}
wgf.wgf_websocket_destroy(socket);
clearInterval(timer);
tick(listener);
wgf.wgf_net_listener_destroy(listener);
// WebTransport, where the check gave a certificate (MsQuic beside the library): a listener and libwgf's client
let wtOk = true;
const [certPath, keyPath] = [process.argv[3], process.argv[4]];
if (certPath && keyPath) {
  const pem = await Bun.file(certPath).text();
  const der = Buffer.from(pem.replace(/-----[^-]+-----/g, "").replace(/\s+/g, ""), "base64");
  const hash = new Bun.CryptoHasher("sha256").update(der).digest("hex");
  const wtListener = wgf.wgf_net_listener_create_webtransport(0, ptr(cstr(certPath)), ptr(cstr(keyPath)));
  const wtLog: string[] = [];
  const wtMine: string[] = [];
  if (!wtListener) { wtMine.push("no listener"); } else {
    const wtPort = wgf.wgf_net_listener_get_port(wtListener);
    const session = wgf.wgf_webtransport_create(ptr(cstr(`https://127.0.0.1:${wtPort}/play?token=ok`)), ptr(cstr(hash)));
    let wtSent = false;
    const wtDeadline = Date.now() + 15000;
    while (Date.now() < wtDeadline) {
      tickInto(wtListener, wtLog);
      wgf.wgf_net_update();
      const status = wgf.wgf_webtransport_get_status(session);
      if (status === OPEN_STATUS && !wtSent) {
        const hello = Buffer.from("hello over quic");
        wgf.wgf_webtransport_send_message(session, ptr(hello), hello.length);
        wtSent = true;
      }
      while (wgf.wgf_webtransport_pop_message(session)) {
        const size = wgf.wgf_webtransport_get_data_size(session);
        wtMine.push(new TextDecoder().decode(new Uint8Array(toArrayBuffer(wgf.wgf_webtransport_get_data(session)!, 0, size))));
        const close = Buffer.from("close");
        wgf.wgf_webtransport_send_message(session, ptr(close), close.length);
      }
      if (status === CLOSED_STATUS) {
        const reason = new CString(wgf.wgf_webtransport_get_close_reason(session)).toString();
        wtMine.push(`close ${wgf.wgf_webtransport_get_close_code(session)} ${reason}`);
        break;
      }
      await Bun.sleep(5);
    }
    wgf.wgf_webtransport_destroy(session);
    for (let i = 0; i < 20; i++) { tickInto(wtListener, wtLog); wgf.wgf_net_update(); await Bun.sleep(5); }
    wgf.wgf_net_listener_destroy(wtListener);
  }
  console.log("WebTransport server:", wtLog.join(" | "));
  console.log("WebTransport client:", wtMine.join(" | "));
  wtOk = wtMine.join("|") === "echo hello over quic|close 4000 bye" && wtLog.includes("message hello over quic");
} else {
  console.log("WebTransport: SKIPPING (no certificate given: no MsQuic beside the library)");
}

console.log("server:", log.join(" | "));
console.log("client:", got.join(" | "));
console.log("libwgf's client:", mine.join(" | "));
const ok = got.join("|") === "refused|echo hello from bun|close 4000 bye"
  && log.includes("request /play?token=ok") && log.includes("message hello from bun") && log.includes("closed 4000")
  && mine.join("|") === "echo hello from libwgf|close 4000 bye" && log.includes("message hello from libwgf")
  && wtOk;
console.log(ok ? "PASS" : "FAIL");
process.exit(ok ? 0 : 1);
