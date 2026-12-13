// A WebSocket echo server in Bun on libwgf's network listener (libwgf-net-listener.so), through bun:ffi,
// without libwgf's frame: the polling design from another language. Bun's WebSocket checks it (tools/check_ffi.py).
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
});

const REQUEST = 1, OPEN = 2, MESSAGE = 3, CLOSED = 5;
const listener = wgf.wgf_net_listener_create_websocket(0, null, null);
if (!listener) { console.log("FAIL: no listener"); process.exit(1); }
const port = wgf.wgf_net_listener_get_port(listener);
const log: string[] = [];

function tick() {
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
const timer = setInterval(tick, 5);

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
clearInterval(timer);
tick();
wgf.wgf_net_listener_destroy(listener);
console.log("server:", log.join(" | "));
console.log("client:", got.join(" | "));
const ok = got.join("|") === "refused|echo hello from bun|close 4000 bye"
  && log.includes("request /play?token=ok") && log.includes("message hello from bun") && log.includes("closed 4000");
console.log(ok ? "PASS" : "FAIL");
process.exit(ok ? 0 : 1);
