// A small client for a real Chromium: starts it with its own empty profile and
// talks to it over the DevTools protocol. CHROME is the path of the browser.
import {spawn} from 'node:child_process';
import {existsSync, mkdtempSync, readFileSync, rmSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join} from 'node:path';

export const wait = ms => new Promise(done => setTimeout(done, ms));

async function connect(url) {
  const socket = new WebSocket(url), waiting = new Map(), listeners = new Map();
  await new Promise(done => (socket.onopen = done));
  let id = 0;
  socket.onmessage = ({data}) => {
    const message = JSON.parse(data);
    if (message.id) {
      const {resolve, reject} = waiting.get(message.id);
      waiting.delete(message.id);
      message.error ? reject(new Error(JSON.stringify(message.error))) : resolve(message.result);
    } else {
      listeners.get(message.method)?.(message.params);
    }
  };
  return {
    send: (method, params = {}) => new Promise((resolve, reject) => {
      waiting.set(++id, {resolve, reject});
      socket.send(JSON.stringify({id, method, params}));
    }),
    on: (method, listener) => listeners.set(method, listener),
  };
}

export async function launch(url, {x = 0, y = 33, width = 1440, height = 900, headless = true, flags = []} = {}) {
  const profile = mkdtempSync(join(tmpdir(), 'open-site-'));
  const child = spawn(process.env.CHROME, [
    `--user-data-dir=${profile}`, '--remote-debugging-port=0', '--no-first-run', '--no-default-browser-check', '--disable-sync',
    '--disable-component-update', '--disable-background-networking', '--password-store=basic', '--use-mock-keychain',
    '--disable-search-engine-choice-screen', '--disable-infobars', '--test-type', ...(headless ? ['--headless=new'] : []),
    ...(process.platform === 'darwin' ? ['--use-angle=metal'] : []),
    `--window-position=${x},${y}`, `--window-size=${width},${height}`, ...flags, headless ? url : `--app=${url}`], {stdio: 'ignore'});
  const file = join(profile, 'DevToolsActivePort');
  while (!existsSync(file) || !readFileSync(file, 'utf8').includes('\n')) {
    await wait(50);
  }
  const port = readFileSync(file, 'utf8').split('\n')[0], ask = async path => (await fetch(`http://127.0.0.1:${port}/json${path}`)).json();
  let target;
  while (!(target = (await ask('')).find(t => t.type === 'page'))) {
    await wait(30);
  }
  const page = await connect(target.webSocketDebuggerUrl), browser = await connect((await ask('/version')).webSocketDebuggerUrl);
  const errors = [], requests = [];
  page.on('Runtime.exceptionThrown', ({exceptionDetails: e}) => errors.push(`${e.text} ${e.exception?.description ?? ''}`));
  page.on('Runtime.consoleAPICalled', ({type, args}) => type === 'error' && errors.push(args.map(a => a.value ?? a.description).join(' ')));
  page.on('Log.entryAdded', ({entry}) => entry.level === 'error' && errors.push(`${entry.text} ${entry.url ?? ''}`));
  page.on('Network.requestWillBeSent', ({request}) => requests.push(request.url));
  for (const domain of ['Runtime', 'Log', 'Network', 'Page']) {
    await page.send(`${domain}.enable`);
  }
  return {
    page, browser, errors, requests, pid: child.pid,
    async js(expression) {
      const {result, exceptionDetails} = await page.send('Runtime.evaluate', {expression, awaitPromise: true, returnByValue: true});
      if (exceptionDetails) {
        throw new Error(JSON.stringify(exceptionDetails).slice(0, 1500));
      }
      return result.value;
    },
    async picture(options = {}) {
      return Buffer.from((await page.send('Page.captureScreenshot', {format: 'png', ...options})).data, 'base64');
    },
    async quit() {
      const gone = new Promise(done => child.on('exit', done));
      browser.send('Browser.close').catch(() => {});
      await gone;
      rmSync(profile, {recursive: true, force: true});
    },
  };
}
