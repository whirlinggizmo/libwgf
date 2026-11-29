// Web hot reload (linked with --pre-js when WGF_DASLANG_WEB_HOT is on).
//
// The dev page packs no scripts: before main runs it fetches every .das under scripts/ from
// tools/serve_daslang.py (GET /__list, then each file) into the wasm's /scripts. After that,
// tools/serve_daslang.py pushes script changes over its websocket:
//   page -> server  {"type":"watch","data":{"watch":[{"dir":"scripts","ext":".das","recursive":true}]}}
//   server -> page  {"type":"file_changed","data":{"path":"scripts/x.das","ext":".das"}}
// The page fetches the changed file from the same server, writes it into the wasm's /scripts (new
// files and folders too), and asks the host to recompile (wgf_daslang_request_reload), which it
// does before the next frame. Every request has a timeout and is retried with backoff on failures
// that may pass; at startup long enough to start serve_daslang.py after the page. The websocket retries
// for as long as the page is open and resyncs on reconnect, so serve_daslang.py can be restarted
// freely. Without the dev server there are no scripts to run: the page says so (#status).

(function () {
  const ROOT = '/scripts';
  const RELOAD_SETTLE_MS = 30; // gather a burst of changes into one recompile

  // A save can change several files (main.das and a new module it requires), and the server
  // reports each one: recompile once every fetch is in, so main never compiles without them.
  let reloadTimer = null;
  let fetching = 0;
  let changedSinceReload = false;
  function maybeReload() {
    if (reloadTimer) clearTimeout(reloadTimer);
    if (fetching > 0 || !changedSinceReload) return;
    reloadTimer = setTimeout(() => {
      reloadTimer = null;
      if (fetching > 0 || !changedSinceReload) return;
      changedSinceReload = false;
      Module['_wgf_daslang_request_reload']();
    }, RELOAD_SETTLE_MS);
  }
  async function refreshThenReload(path) {
    ++fetching;
    if (reloadTimer) { clearTimeout(reloadTimer); reloadTimer = null; }
    try {
      if (await refresh(path, '/' + path)) changedSinceReload = true;
    } finally {
      --fetching;
      maybeReload();
    }
  }

  function mkdirTree(dir) {
    let cur = '';
    for (const part of dir.split('/').filter(Boolean)) {
      cur += '/' + part;
      try { FS.mkdir(cur); } catch (e) { /* exists */ }
    }
  }

  function readText(path) {
    try { return FS.readFile(path, { encoding: 'utf8' }); } catch (e) { return null; }
  }

  // Every request has a timeout, and is retried with backoff when the failure may pass: no
  // answer, a timeout, a 5xx or 429. Any other status (a 404: not the dev server) is final.
  const REQUEST_TIMEOUT_MS = 5000;
  const STARTUP_ATTEMPTS = 8;   // ~15 s of retries: room to start serve_daslang.py after the page
  const CHANGE_ATTEMPTS = 3;
  const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

  async function fetchWithRetry(url, attempts, onRetry) {
    let delay = 250, lastError = null;
    for (let attempt = 1; attempt <= attempts; ++attempt) {
      const abort = new AbortController();
      const timer = setTimeout(() => abort.abort(), REQUEST_TIMEOUT_MS);
      try {
        const res = await fetch(url, { cache: 'no-store', signal: abort.signal });
        if (res.ok) return await res.text();   // the body too, inside the timeout
        lastError = new Error(url + ' answered ' + res.status);
        if (res.status < 500 && res.status !== 429) throw Object.assign(lastError, { final: true });
      } catch (e) {
        if (e.final) throw e;
        lastError = new Error(e.name === 'AbortError'
          ? url + ' timed out after ' + REQUEST_TIMEOUT_MS + ' ms'
          : url + ': ' + e.message);
      } finally {
        clearTimeout(timer);
      }
      if (attempt < attempts) {
        if (onRetry) onRetry(attempt + 1, attempts, lastError);
        await sleep(delay);
        delay = Math.min(delay * 2, 2000);
      }
    }
    throw lastError;
  }

  // writes `text` to fsPath (folders too) when it differs; true if it did
  function store(fsPath, text) {
    if (text === readText(fsPath)) return false;
    mkdirTree(fsPath.slice(0, fsPath.lastIndexOf('/')));
    FS.writeFile(fsPath, text);
    return true;
  }

  // url: 'scripts/x.das' as served; fsPath: '/scripts/x.das' in the wasm
  async function refresh(url, fsPath) {
    let text;
    try {
      text = await fetchWithRetry(url, CHANGE_ATTEMPTS, (n, of, e) =>
        console.warn('daslang host: ' + e.message + '; retrying (' + n + '/' + of + ')'));
    } catch (e) {
      console.warn('daslang host: could not fetch ' + url + ', keeping the running script: ' + e.message);
      return false;
    }
    if (!store(fsPath, text)) return false;
    console.log('daslang host: changed ' + fsPath);
    return true;
  }

  let noDevServer = false;

  // ---- startup: the dev page packs no scripts; it fetches them all before main runs ----
  function showStatus(text) {
    const el = document.getElementById('status');
    if (el) el.textContent = text;
  }

  async function fetchAllScripts() {
    const waiting = (n, of, e) => {
      console.warn('daslang host: ' + e.message + '; retrying (' + n + '/' + of + ')');
      showStatus('waiting for the dev server (attempt ' + n + ' of ' + of + ')');
    };
    const list = await fetchWithRetry('__list?dir=' + ROOT.slice(1) + '&ext=.das', STARTUP_ATTEMPTS, waiting);
    const paths = JSON.parse(list);   // ['scripts/main.das', ...], relative to the served root
    await Promise.all(paths.map(async (path) => {
      store('/' + path, await fetchWithRetry(path, STARTUP_ATTEMPTS, waiting));
    }));
    return paths.length;
  }

  Module['preRun'] = [].concat(Module['preRun'] || [], () => {
    addRunDependency('wgf-daslang-scripts');   // main waits until the scripts are in /scripts
    mkdirTree(ROOT);
    fetchAllScripts().then((n) => {
      console.log('daslang host: fetched ' + n + ' script(s) from the dev server');
    }).catch((e) => {
      // through the page's own error output, which opens its log panel; the status line is
      // set after startup (postRun), since the page clears it when the program starts
      const msg = 'daslang host: this dev page needs the dev server (python3 tools/serve_daslang.py) for its '
        + 'scripts: ' + e.message;
      (Module['printErr'] || console.error)(msg);
      noDevServer = true;
    }).finally(() => removeRunDependency('wgf-daslang-scripts'));
  });

  // ---- after startup: script changes pushed over the websocket ----
  // The socket is retried for as long as the page is open, with backoff, so restarting
  // serve_daslang.py during development just reconnects. Each reconnect resyncs: what changed or
  // appeared while it was down is fetched (one recompile). An attempt that doesn't open
  // within the request timeout is dropped and retried.
  const RECONNECT_MIN_MS = 500;
  const RECONNECT_MAX_MS = 5000;
  let reconnectDelay = RECONNECT_MIN_MS;
  let everConnected = false;
  let announced = false;

  async function resync() {
    let paths;
    try {
      paths = JSON.parse(await fetchWithRetry('__list?dir=' + ROOT.slice(1) + '&ext=.das', CHANGE_ATTEMPTS));
    } catch (e) {
      console.warn('daslang host: resync failed, keeping the running script: ' + e.message);
      return;
    }
    paths.forEach((path) => refreshThenReload(path));   // only changed files count
  }

  function scheduleReconnect() {
    setTimeout(connect, reconnectDelay);
    reconnectDelay = Math.min(reconnectDelay * 2, RECONNECT_MAX_MS);
  }

  function connect() {
    const proto = location.protocol === 'https:' ? 'wss:' : 'ws:';
    let ws;
    try {
      ws = new WebSocket(proto + '//' + location.host + '/ws');
    } catch (e) {
      scheduleReconnect();
      return;
    }
    let opened = false;
    const openTimer = setTimeout(() => { if (!opened) ws.close(); }, REQUEST_TIMEOUT_MS);
    ws.onopen = () => {
      opened = true;
      clearTimeout(openTimer);
      reconnectDelay = RECONNECT_MIN_MS;
      if (noDevServer) {
        // startup found no scripts, so nothing is running to reload into: start over
        console.log('daslang host: dev server is up, reloading the page');
        location.reload();
        return;
      }
      ws.send(JSON.stringify({
        type: 'watch',
        data: { watch: [{ dir: ROOT.slice(1), ext: '.das', recursive: true }] },
      }));
      if (everConnected) {
        console.log('daslang host: hot reload reconnected, resyncing');
        resync();
      } else {
        console.log('daslang host: web hot reload connected');
      }
      everConnected = true;
      announced = false;
    };
    ws.onmessage = async (ev) => {
      let msg;
      try { msg = JSON.parse(ev.data); } catch (e) { return; }
      if (msg.type !== 'file_changed' || !msg.data || typeof msg.data.path !== 'string') return;
      const path = msg.data.path; // relative to the served root: 'scripts/...'
      if (!path.startsWith(ROOT.slice(1) + '/') || !path.endsWith('.das')) return;
      refreshThenReload(path);
    };
    ws.onclose = () => {
      clearTimeout(openTimer);
      if (opened) console.log('daslang host: hot reload disconnected, retrying');
      else if (!announced) {
        console.log('daslang host: no dev server websocket (tools/serve_daslang.py); retrying until one answers');
      }
      announced = true;
      scheduleReconnect();
    };
  }

  Module['postRun'] = [].concat(Module['postRun'] || [], () => {
    if (noDevServer) showStatus('no scripts: this dev page needs python3 tools/serve_daslang.py');
    connect();
  });
})();
