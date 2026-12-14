// Run on the M5 from the pinned src/ checkout. Only Chromium's two loopback
// DevTools servers receive input. Each invocation uses a new profile.
import assert from 'node:assert/strict';
import { execFileSync, spawn } from 'node:child_process';
import fs from 'node:fs';
import { createServer } from 'node:http';
import os from 'node:os';
import { resolve } from 'node:path';
import { setTimeout as sleep } from 'node:timers/promises';

const [mode, output] = process.argv.slice(2);
assert(['startup', 'memory', 'tabs', 'keys', 'drop'].includes(mode));
fs.mkdirSync(output, { recursive: true });
const record = (name, data) =>
  fs.writeFileSync(resolve(output, name + '.json'), JSON.stringify(data, null, 2));
const profile = fs.mkdtempSync(os.tmpdir() + '/open-p2-');
const server = createServer((req, res) => {
  const name = req.url.slice(1);
  res.writeHead(200, { 'Content-Type': 'text/html', 'Cache-Control': 'no-store' });
  res.end(`<!doctype html><title>${name}</title>
    <style>body{margin:0;background:${name === 'Alpha' ? '#50a5ea' : '#e69b54'}}
    a{display:block;margin:120px 60px;width:160px;height:80px}</style>
    <a href="/Drop">Drag link</a>
    <script>window.log=[];for(const k of ['dragstart','dragend','keydown'])addEventListener(k,e=>log.push([k,e.isTrusted,e.key]));</script>`);
});
await new Promise((r) => server.listen(0, '127.0.0.1', r));
const root = 'http://127.0.0.1:' + server.address().port + '/';
const sidebar = 'chrome://open-sidebar/',
  overlay = 'chrome://open-overlay/';
const binary = resolve('out/Open/Chromium.app/Contents/MacOS/Chromium');
const args = [
  '--headless',
  '--window-size=1200,840',
  '--user-data-dir=' + profile,
  '--no-first-run',
  '--no-default-browser-check',
  '--disable-background-networking',
  '--use-mock-keychain',
  '--disable-sync',
  '--disable-search-engine-choice-screen',
  '--force-renderer-accessibility=complete',
  '--remote-debugging-port=0',
  ...(['keys', 'tabs'].includes(mode) ? ['--enable-ui-devtools=0'] : []),
  ...(mode === 'keys' ? ['--enable-features=ui-debug-tools-enable-synthetic-events'] : []),
  root + 'Alpha',
];
record('launch', { binary, args });
const log = fs.openSync(resolve(output, 'chrome.log'), 'w');
const start = performance.now();
const browser = spawn(binary, args, { stdio: ['ignore', log, log] });
const ended = new Promise((r) => browser.once('exit', (code, signal) => r({ code, signal })));
const elapsed = () => +(performance.now() - start).toFixed(3);
const events = [];
const sockets = [];
async function wait(check, limit = 10000) {
  const deadline = performance.now() + limit;
  do {
    assert(browser.exitCode === null && !browser.signalCode, 'Browser exited');
    const result = await check();
    if (result) return result;
    await sleep(10);
  } while (performance.now() < deadline);
  throw Error('Timeout waiting for ' + check);
}
async function client(file, path) {
  const active = profile + '/' + file;
  await wait(() => fs.existsSync(active));
  const [port, endpoint] = fs.readFileSync(active, 'utf8').trim().split('\n');
  const socket = new WebSocket('ws://127.0.0.1:' + port + (path ?? endpoint));
  sockets.push(socket);
  const pending = new Map();
  let id = 0;
  socket.onmessage = (msg) => {
    const message = JSON.parse(msg.data);
    if (!message.id) {
      events.push(message);
      return;
    }
    const { resolve, reject } = pending.get(message.id);
    pending.delete(message.id);
    if (message.error) reject(Error(JSON.stringify(message.error)));
    else resolve(message.result);
  };
  socket.onclose = () => {
    for (const p of pending.values()) p.reject(Error('Disconnected'));
  };
  await new Promise((resolve, reject) => {
    socket.onopen = resolve;
    socket.onerror = reject;
  });
  return (method, params = {}, sessionId) =>
    new Promise((resolve, reject) => {
      const request = ++id;
      pending.set(request, { resolve, reject });
      socket.send(JSON.stringify({ id, method, params, sessionId }));
      setTimeout(() => {
        if (pending.has(request)) reject(Error('Timeout ' + method));
      }, 10000).unref();
    });
}
let cdp, a, b, alpha, beta, side;
const targets = async () => (await cdp('Target.getTargets')).targetInfos;
const find = (url) => wait(async () => (await targets()).find((t) => t.url === url)?.targetId);
const attach = async (targetId) =>
  (await cdp('Target.attachToTarget', { targetId, flatten: true })).sessionId;
const activate = (targetId) => cdp('Target.activateTarget', { targetId });
async function evaluate(session, expression) {
  const r = await cdp(
    'Runtime.evaluate',
    { expression, returnByValue: true, awaitPromise: true },
    session
  );
  if (r.exceptionDetails) throw Error(JSON.stringify(r.exceptionDetails));
  return r.result.value;
}
const rows = () =>
  evaluate(
    side,
    `Array.from(document.querySelectorAll('[role=tab]'), el=>{
  const r=el.getBoundingClientRect(), s=getComputedStyle(el);
  return {title:el.textContent,selected:el.ariaSelected,x:r.x,y:r.y,width:r.width,height:r.height,
    padding:s.padding,radius:s.borderRadius,shape:s.cornerShape,font:s.fontSize,
    shadow:s.boxShadow,fill:s.backgroundColor};
})`
  );
async function launch() {
  cdp = await client('DevToolsActivePort');
  const time = { connected: elapsed() };
  a = await find(root + 'Alpha');
  alpha = await attach(a);
  await wait(() => evaluate(alpha, "document.title==='Alpha' && document.readyState==='complete'"));
  time.page = elapsed();
  side = await attach(await find(sidebar));
  await cdp('Runtime.enable', {}, side);
  await wait(async () => (await rows()).some((r) => r.title === 'Alpha' && r.selected === 'true'));
  time.row = elapsed();
  const layer = await attach(await find(overlay));
  await wait(() =>
    evaluate(layer, "document.readyState==='complete' && !!document.querySelector('button')")
  );
  time.both = elapsed();
  record('startup', time);
  console.log('startup ms', time);
  if (mode === 'startup') return;
  b = (await cdp('Target.createTarget', { url: root + 'Beta' })).targetId;
  beta = await attach(b);
  await wait(() => evaluate(beta, "document.title==='Beta'"));
  await activate(a);
  await wait(async () => (await rows()).map((r) => r.title).join() === 'Alpha,Beta');
  await sleep(1000);
  record('targets', await targets());
}

async function memory(count) {
  const all = await targets();
  const pages = all.filter((t) => t.url.startsWith(root));
  const windows = await Promise.all(
    pages.map(
      async (t) => (await cdp('Browser.getWindowForTarget', { targetId: t.targetId })).windowId
    )
  );
  assert.equal(new Set(windows).size, count);
  const surfaces = all.filter((t) => [sidebar, overlay].includes(t.url));
  for (const url of [sidebar, overlay])
    assert.equal(surfaces.filter((t) => t.url === url).length, count);
  events.length = 0;
  await cdp('Tracing.start', { categories: 'blink.user_timing', transferMode: 'ReportEvents' });
  for (const t of surfaces) {
    await evaluate(await attach(t.targetId), `performance.mark("p2-${t.targetId}")`);
  }
  await cdp('Tracing.end');
  await wait(() => events.some((e) => e.method === 'Tracing.tracingComplete'));
  const marks = events
    .filter((e) => e.method === 'Tracing.dataCollected')
    .flatMap((e) => e.params.value)
    .filter((e) => e.name.startsWith('p2-'));
  const { processInfo } = await cdp('SystemInfo.getProcessInfo');
  const renderers = processInfo.filter((p) => p.type === 'renderer').map((p) => p.id);
  const hosts = surfaces.map(({ url, targetId }) => {
    const ids = new Set(marks.filter((e) => e.name === 'p2-' + targetId).map((e) => e.pid));
    assert.equal(ids.size, 1);
    const [pid] = ids;
    assert(renderers.includes(pid));
    return { url, targetId, pid };
  });
  const ps = (pid, key) =>
    execFileSync('ps', ['-o', key + '=', '-p', String(pid)], { encoding: 'utf8' });
  const topChrome = renderers.filter((pid) => ps(pid, 'command').includes('--top-chrome-webui'));
  const pids = [...new Set([...hosts.map((h) => h.pid), ...topChrome])];
  const samples = [];
  for (let i = 0; i < 3; i++) {
    const rss = pids.map((pid) => +ps(pid, 'rss'));
    assert(rss.every((x) => x > 0));
    samples.push({
      rss,
      totalKiB: rss.reduce((a, b) => a + b),
      browserKiB: +ps(browser.pid, 'rss'),
    });
    await sleep(200);
  }
  record('memory-' + count, { windows, hosts, marks, topChrome, pids, samples });
  console.log(count, hosts, topChrome, samples);
}

async function click(session, x, y, button = 'left') {
  for (const type of ['mousePressed', 'mouseReleased'])
    await cdp('Input.dispatchMouseEvent', { type, x, y, button, clickCount: 1 }, session);
}

async function tabs() {
  const ui = await views();
  const bounds = {};
  for (const node of ui.nodes.filter(
    (n) =>
      n.attributes?.includes('VerticalTabStripRegionView') ||
      n.attributes?.includes('Surface') ||
      n.attributes?.includes('Overlay')
  )) {
    const { ClassName, X, Y, Width, Height, IsDrawn, FocusBehavior } = await ui.props(node.nodeId);
    bounds[ClassName] = { X, Y, Width, Height, IsDrawn, FocusBehavior };
  }
  const metrics = await evaluate(
    side,
    `[innerWidth,innerHeight,devicePixelRatio,getComputedStyle(document.documentElement).fontSize]`
  );
  console.log(bounds, metrics, await rows());
  record('metrics', { bounds, metrics, rows: await rows() });
  assert.equal(bounds.Surface.IsDrawn, 'true');
  assert(metrics[0] > 0 && metrics[1] >= 80);
  const capture = await cdp('Page.captureScreenshot', {}, side);
  fs.writeFileSync(resolve(output, 'sidebar.png'), Buffer.from(capture.data, 'base64'));
  for (const [name, session] of [
    ['Alpha', alpha],
    ['Beta', beta],
  ]) {
    const row = (await rows()).find((r) => r.title === name);
    await click(side, row.x + row.width / 2, row.y + row.height / 2);
    await wait(() => evaluate(session, "document.visibilityState==='visible'"));
    await wait(async () => (await rows()).find((r) => r.title === name).selected === 'true');
    const tree = await cdp('Accessibility.getFullAXTree', {}, side);
    record('ax-' + name, tree);
    const tabs = tree.nodes
      .filter((n) => n.role.value === 'tab')
      .map((n) => [n.name.value, n.properties.find((p) => p.name === 'selected')?.value.value]);
    console.log(name, tabs);
    assert.deepEqual(tabs, [
      ['Alpha', name === 'Alpha'],
      ['Beta', name === 'Beta'],
    ]);
  }
  const extra = (await cdp('Target.createTarget', { url: root + 'Extra' })).targetId;
  const third = await wait(async () => (await rows()).find((r) => r.title === 'Extra'));
  await click(side, third.x + third.width / 2, third.y + third.height / 2, 'middle');
  await wait(
    async () => !(await targets()).some((t) => t.targetId === extra) && (await rows()).length === 2
  );
  console.log(
    'closed Extra',
    (await rows()).map((r) => r.title)
  );
}

async function drop() {
  await cdp('Input.setInterceptDrags', { enabled: true }, alpha);
  await evaluate(
    side,
    `window.drops=[];addEventListener('drop',e=>drops.push([e.isTrusted,e.target.textContent,e.dataTransfer.getData('URL')]))`
  );
  const receipts = [];
  for (let i = 0; i < 20; i++) {
    await activate(a);
    const url = root + 'Drop' + i;
    await evaluate(alpha, `document.querySelector('a').href='${url}';log.length=0`);
    const row = await wait(async () => (await rows()).find((r) => r.title === 'Beta'));
    events.length = 0;
    for (const [type, x, button, buttons] of [
      ['mouseMoved', 100, 'none', 0],
      ['mousePressed', 100, 'left', 1],
      ['mouseMoved', 140, 'left', 1],
    ]) {
      await cdp(
        'Input.dispatchMouseEvent',
        { type, x, y: 150, button, buttons, clickCount: 1 },
        alpha
      );
      await sleep(50);
    }
    const data = await wait(
      () =>
        events.find((e) => e.method === 'Input.dragIntercepted' && e.sessionId === alpha)?.params
          .data
    );
    assert(data.items.some((d) => d.mimeType === 'text/uri-list' && d.data.trim() === url));
    for (const type of ['dragEnter', 'dragOver', 'drop']) {
      await cdp(
        'Input.dispatchDragEvent',
        { type, x: row.x + row.width / 2, y: row.y + row.height / 2, data },
        side
      );
    }
    // CDP completes the drag on the destination widget only. Release the
    // intercepted drag in the source widget before starting the next trial.
    await cdp('Input.dispatchDragEvent', { type: 'dragCancel', x: 140, y: 150, data }, alpha);
    await cdp(
      'Input.dispatchMouseEvent',
      { type: 'mouseReleased', x: 140, y: 150, button: 'left', buttons: 0, clickCount: 1 },
      alpha
    );
    await sleep(400);
    const current = (await targets())
      .filter((t) => t.url.startsWith(root))
      .map(({ targetId, url }) => ({ targetId, url }));
    const correct =
      current.length === 2 &&
      current.some((t) => t.targetId === a && t.url === root + 'Alpha') &&
      current.some((t) => t.targetId === b && t.url === url);
    receipts.push({
      i,
      a,
      b,
      url,
      current,
      correct,
      source: await evaluate(alpha, 'log'),
      drop: await evaluate(side, 'drops.splice(0)'),
    });
    record('drops', receipts);
    const trial = receipts.at(-1);
    assert(correct, JSON.stringify(trial));
    assert(trial.source.some(([name, trusted]) => name === 'dragstart' && trusted));
    assert.deepEqual(trial.drop, [[true, 'Beta', url]]);
    await cdp('Page.navigate', { url: root + 'Beta' }, beta);
    await wait(() => evaluate(beta, "document.title==='Beta'"));
  }
  console.log('correct drops', receipts.filter((t) => t.correct).length);
  // A text payload can reach the sidebar but cannot navigate to a non-HTTP URL.
  const row = (await rows()).find((r) => r.title === 'Beta');
  for (const type of ['dragEnter', 'dragOver', 'drop']) {
    await cdp(
      'Input.dispatchDragEvent',
      {
        type,
        x: row.x + row.width / 2,
        y: row.y + row.height / 2,
        data: { items: [{ mimeType: 'text/plain', data: 'about:blank' }], dragOperationsMask: 1 },
      },
      side
    );
  }
  await wait(() =>
    events.some(
      (e) =>
        e.method === 'Runtime.consoleAPICalled' &&
        e.params.args.some((a) => a.value === 'Dropped URL or tab is invalid')
    )
  );
  assert.equal((await targets()).find((t) => t.targetId === b).url, root + 'Beta');
  console.log('invalid drop rejected');
}

async function views() {
  const send = await client('UIDevToolsActivePort', '/0');
  await send('DOM.enable');
  const tree = (await send('DOM.getDocument')).root;
  record('views', tree);
  const walk = (n) => [n, ...(n.children ?? []).flatMap(walk)];
  const nodes = walk(tree);
  const props = async (nodeId) => {
    const { matchedCSSRules } = await send('CSS.getMatchedStylesForNode', { nodeId });
    return Object.fromEntries(
      matchedCSSRules.flatMap((m) => m.rule.style.cssProperties).map((p) => [p.name, p.value])
    );
  };
  return { nodes, props, send, walk };
}

async function keys() {
  const { nodes, props, send, walk } = await views();
  const field = nodes.find((n) => n.attributes?.includes('OmniboxViewViews'));
  assert(field);
  const widget = nodes.find((n) => n.nodeName === 'Widget' && walk(n).includes(field));
  assert(widget);
  const info = async () => {
    const p = await props(field.nodeId);
    return {
      text: p.Text,
      range: p.SelectedRange,
      page: await evaluate(alpha, '[document.hasFocus(),log]'),
    };
  };
  record('omnibox', await props(field.nodeId));
  async function windowKey(keyCode, code, unicode, isChar = false) {
    for (const type of ['keyPressed', 'keyReleased']) {
      await send('DOM.dispatchKeyEvent', {
        nodeId: widget.nodeId,
        event: {
          type,
          keyCode,
          code,
          flags: 0,
          key: isChar ? unicode : (1 << 22) | unicode,
          isChar,
        },
      });
    }
    await sleep(90);
  }
  for (const [key, modifiers] of [
    ['Ctrl-L', 2],
    ['Cmd-L', 4],
  ]) {
    await activate(b);
    await wait(() => evaluate(beta, "document.visibilityState==='visible'"));
    await activate(a);
    await wait(() => evaluate(alpha, "document.visibilityState==='visible'"));
    await click(alpha, 400, 100);
    await evaluate(alpha, 'log.length=0');
    const before = await info();
    for (const type of ['rawKeyDown', 'keyUp']) {
      await cdp(
        'Input.dispatchKeyEvent',
        {
          type,
          modifiers,
          key: 'l',
          text: 'l',
          code: 'KeyL',
          windowsVirtualKeyCode: 76,
          nativeVirtualKeyCode: 37,
        },
        alpha
      );
    }
    await sleep(100);
    const shortcut = await info();
    // Send z to the whole window. Targeting a specific text field would
    // insert the letter there even when the page retained focus.
    await windowKey(90, 0x7001d, 122, true);
    const typed = await info();
    // Widget dispatch bypasses the IME. Test a non-character editing key
    // through the same window and check whether Escape restores the URL.
    await windowKey(8, 0x7002a, 8);
    const backspace = await info();
    await windowKey(27, 0x70029, 27);
    await windowKey(27, 0x70029, 27);
    const restored = await info();
    record(key, { before, shortcut, typed, backspace, restored });
    console.log(key, before.range, shortcut.range, typed.text, backspace.text, restored.text);
    assert.equal(before.range, '{0,0}');
    assert(before.text.endsWith('/Alpha'));
  }
}

try {
  await launch();
  if (mode === 'memory') {
    await memory(1);
    for (let i = 0; i < 2; i++)
      await cdp('Target.createTarget', { url: root + 'Alpha', newWindow: true });
    await sleep(2000);
    await memory(3);
  }
  if (mode === 'tabs') await tabs();
  if (mode === 'drop') await drop();
  if (mode === 'keys') await keys();
} finally {
  record(
    'errors',
    events.filter((e) =>
      ['Runtime.exceptionThrown', 'Runtime.consoleAPICalled', 'Inspector.targetCrashed'].includes(
        e.method
      )
    )
  );
  try {
    if (cdp && sockets[0].readyState === WebSocket.OPEN) {
      record('last-targets', await targets());
      await cdp('Browser.close');
    }
  } finally {
    sockets.forEach((s) => s.close());
    if (!(await Promise.race([ended, sleep(2500, {}, { ref: false }).then(() => false)])))
      browser.kill('SIGTERM');
    const exit = await ended;
    record('exit', exit);
    server.close();
    fs.rmSync(profile, { recursive: true, force: true });
    assert.equal(exit.code, 0, JSON.stringify(exit));
  }
}
