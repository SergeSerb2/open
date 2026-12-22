// Runs the sidebar demo in a real Chromium for the flows in this folder:
// serves Desktop/webui on a loopback port, starts the browser with a
// disposable profile and drives it over the DevTools protocol.
//
//   CHROME=<path to Chrome for Testing>  [CHROME_ARGS="--headless=new ..."]
import {execFileSync, spawn} from 'node:child_process';
import {createReadStream, existsSync, mkdtempSync, rmSync} from 'node:fs';
import {createServer} from 'node:http';
import {tmpdir} from 'node:os';
import {extname, join, normalize} from 'node:path';
import {fileURLToPath} from 'node:url';

const kRoot = process.env.WEBUI ?? fileURLToPath(new URL('../../webui', import.meta.url));
const kTypes = {'.html': 'text/html', '.js': 'text/javascript', '.css': 'text/css'};

export const sleep = ms => new Promise(resolve => setTimeout(resolve, ms));

// The demo from the sources of now. A demo.js in the tree can be older than they are.
let demo;
function buildDemo() {
  if (demo) return demo;
  demo = mkdtempSync(join(tmpdir(), 'open-demo-'));
  process.on('exit', () => rmSync(demo, {recursive: true, force: true}));
  execFileSync('npx', ['-y', 'tsrs', '-p', join(kRoot, 'sidebar/tsconfig.json'), '--outDir', join(demo, 'sidebar')],
               {stdio: 'inherit'});
  return demo;
}

// Opens the sidebar demo. `media` sets media features, for example {'prefers-contrast': 'more'}.
export async function openDemo(query, options = {}) {
  const page = await openPage('sidebar/demo.html?' + query, {built: buildDemo(), ...options});
  // `demo` is the module of the page; `$` finds one element by data-open name.
  await page.evaluate(`(async () => {
    window.demo = await import('./demo.js');
    window.$ = (name, root = document) => root.querySelector('[data-open="' + name + '"]');
    window.pager = $('space-pager');
    window.frames = count => new Promise(function step(resolve) {
      count-- ? requestAnimationFrame(() => step(resolve)) : resolve();
    });
  })()`);
  return page;
}

const running = new Set();
process.on('exit', () => running.forEach(chrome => chrome.kill('SIGKILL')));
for (const signal of ['SIGINT', 'SIGTERM', 'SIGHUP']) process.on(signal, () => process.exit(1));

export async function openPage(path, {root = kRoot, built = root, width = 186, height = 700, scale = 1, reducedMotion = false, media = {}} = {}) {
  const server = createServer((request, response) => {
    const path = normalize(new URL(request.url, 'http://x').pathname);
    response.setHeader('content-type', kTypes[extname(path)] ?? 'application/octet-stream');
    createReadStream(join(existsSync(join(built, path)) ? built : root, path)).on('error', () => response.writeHead(404).end()).pipe(response);
  });
  await new Promise(resolve => server.listen(0, '127.0.0.1', resolve));
  const profile = mkdtempSync(join(tmpdir(), 'open-webui-'));
  const chrome = spawn(process.env.CHROME, [
    '--remote-debugging-port=0', '--user-data-dir=' + profile, '--no-first-run',
    // Chrome drops a key that comes before the page has drawn its first frame.
    '--allow-pre-commit-input',
    // Windows of tests that run side by side cover each other, and Chrome
    // stops the frames of a covered window.
    '--disable-backgrounding-occluded-windows', '--disable-renderer-backgrounding',
    '--no-default-browser-check', '--no-sandbox', '--use-mock-keychain',
    `--window-size=${Math.max(width, 500)},${height + 100}`,
    ...(process.env.CHROME_ARGS ?? '').split(' ').filter(Boolean), 'about:blank',
  ], {stdio: ['ignore', 'ignore', 'pipe']});
  // A stopped test takes its Chrome along.
  running.add(chrome);
  chrome.on('exit', () => running.delete(chrome));
  const exited = new Promise(resolve => chrome.on('exit', resolve));
  const endpoint = await new Promise((resolve, reject) => {
    let log = '';
    chrome.stderr.on('data', data => {
      log += data;
      const found = log.match(/ws:\/\/\S+/);
      if (found) resolve(found[0]);
    });
    chrome.on('exit', () => reject(Error('Chrome did not start: ' + log.slice(-500))));
  });
  const socket = new WebSocket(endpoint);
  await new Promise(resolve => socket.onopen = resolve);
  const pending = new Map();
  const listeners = new Set();
  let last = 0;
  let session;
  socket.onmessage = ({data}) => {
    const message = JSON.parse(data);
    if (!message.id) {
      listeners.forEach(listener => listener(message));
      return;
    }
    const {resolve, reject} = pending.get(message.id);
    pending.delete(message.id);
    message.error ? reject(Error(JSON.stringify(message.error))) : resolve(message.result);
  };
  const send = (method, params = {}, sessionId = session) => new Promise((resolve, reject) => {
    pending.set(++last, {resolve, reject});
    socket.send(JSON.stringify({id: last, method, params, sessionId}));
  });
  const errors = [];
  listeners.add(({method, params}) => {
    if (method === 'Runtime.exceptionThrown') {
      errors.push(params.exceptionDetails.exception?.description ?? params.exceptionDetails.text);
    }
  });
  const {targetInfos} = await send('Target.getTargets');
  const {targetId} = targetInfos.find(target => target.type === 'page');
  session = (await send('Target.attachToTarget', {targetId, flatten: true})).sessionId;
  await send('Page.enable');
  await send('Runtime.enable');
  await send('Emulation.setDeviceMetricsOverride', {width, height, deviceScaleFactor: scale, mobile: false});
  const features = Object.entries({...media, ...(reducedMotion && {'prefers-reduced-motion': 'reduce'})});
  await send('Emulation.setEmulatedMedia', {features: features.map(([name, value]) => ({name, value}))});
  const loaded = new Promise(resolve => listeners.add(({method}) => method === 'Page.loadEventFired' && resolve()));
  await send('Page.navigate', {url: `http://127.0.0.1:${server.address().port}/${path}`});
  await loaded;

  async function evaluate(expression) {
    const {result, exceptionDetails} = await send('Runtime.evaluate', {expression, awaitPromise: true, returnByValue: true});
    if (exceptionDetails) {
      throw Error(exceptionDetails.exception?.description ?? exceptionDetails.text);
    }
    return result.value;
  }
  return {
    send, evaluate, errors,
    onEvent: listener => listeners.add(listener),
    async screenshot() {
      return Buffer.from((await send('Page.captureScreenshot', {format: 'png'})).data, 'base64');
    },
    async close() {
      // Chrome can exit before it answers.
      send('Browser.close', {}, undefined).catch(() => chrome.kill());
      await exited;
      server.close();
      rmSync(profile, {recursive: true, force: true});
    },
  };
}
