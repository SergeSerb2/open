#!/usr/bin/env node
// Render the command bar page in a real Chromium window and check what it draws.
//
// The page is the product page. Only the browser side of its pipe is replaced,
// so these frames prove layout, color and page behavior. They do not prove what
// the C++ side sends, nor how a hosted view composites in the real browser.
//
// Usage: node Desktop/tools/urlbar-states.mjs [--only NAME[,NAME]] [--out DIR]
//            [--page DIR]   take urlbar/*.ts and *.css from another tree
// Needs Xvfb and Chrome for Testing. Writes PNGs, sheet.png and checks.json.

import {spawn, execFileSync} from 'node:child_process';
import {cpSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync} from 'node:fs';
import {createServer} from 'node:http';
import {homedir, tmpdir} from 'node:os';
import {dirname, extname, join, resolve} from 'node:path';
import {fileURLToPath} from 'node:url';

const kRepo = resolve(dirname(fileURLToPath(import.meta.url)), '../..');
const kWeb = join(kRepo, 'Desktop/webui');
const kChrome = join(homedir(),
    '.cache/open-desktop/cft/160.0.8195.19/chrome-linux-arm64/chrome');
const args = process.argv.slice(2);
const option = (name, value) => args.includes(name) ? args[args.indexOf(name) + 1] : value;
const only = option('--only', '').split(',').filter(Boolean);
const out = resolve(option('--out', join(kRepo, '.re/urlbar')));
const sleep = ms => new Promise(done => setTimeout(done, ms));

// --- Data ---------------------------------------------------------------------

const Kind = {history: 0, bookmark: 1, search: 2, page: 3, tab: 4, split: 5, action: 6,
              space: 7, extension: 8, folder: 9, word: 10};
const Mode = {none: 0, commands: 1, site: 2, tabs: 3, history: 4, bookmarks: 5};
const icon = (letter, color) => 'data:image/svg+xml,' + encodeURIComponent(
    `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16"><rect width="16" height="16" rx="4" fill="${color}"/><text x="8" y="11.6" font-family="sans-serif" font-size="10" font-weight="700" text-anchor="middle" fill="white">${letter}</text></svg>`);
const icons = {
  'github.com': icon('G', '#24292f'), 'linear.app': icon('L', '#5e6ad2'),
  'figma.com': icon('F', '#c2410c'), 'news.ycombinator.com': icon('Y', '#ea580c'),
  'docs.rs': icon('D', '#0f766e'), 'en.wikipedia.org': icon('W', '#57534e'),
  'mail.example.com': icon('M', '#b91c1c'), 'calendar.example.com': icon('C', '#2563eb'),
  'youtube.com': icon('Y', '#dc2626'), 'git-scm.com': icon('S', '#c2410c'),
};
let serial = 0;
function row(kind, title, detail = '', extra = {}) {
  const host = detail.split('/')[0];
  const web = kind <= Kind.tab && kind !== Kind.search;
  return {id: `${kind}-${++serial}`, kind, title, detail, hint: '',
          url: web ? `https://${detail}` : null, tabId: null, shortcut: null,
          favicons: web && icons[host] ? [icons[host]] : [], accent: '', selected: false,
          ...extra};
}
const tab = (title, detail) => row(Kind.tab, title, detail, {hint: 'Switch to Tab', tabId: title});
const action = (id, title, shortcut = null) => row(Kind.action, title, '', {id, shortcut});
const search = title => row(Kind.search, title, '');
const space = (name, accent) => row(Kind.space, name, 'Space', {hint: 'Switch to Space', accent});
const tabs = () => [
  tab('Command bar redesign · Pull Request #412', 'github.com/open/desktop/pull/412'),
  tab('Inbox (3)', 'mail.example.com/inbox'),
  tab('M2 polish board', 'linear.app/open/project/m2-polish'),
  tab('Sidebar explorations', 'figma.com/file/sidebar-explorations'),
  tab('std::ranges - docs', 'docs.rs/ranges/latest'),
  tab('Hacker News', 'news.ycombinator.com'),
  tab('Week of 21 December', 'calendar.example.com/week'),
  tab('Oklab color space', 'en.wikipedia.org/wiki/Oklab_color_space'),
];
function model(value, results, extra = {}) {
  const selected = extra.selected ?? 0;
  return {notification: null, newtab: true, accent: '', start: value.length, end: value.length,
          mode: Mode.none, site: '', siteFavicon: '', tabSite: '', value,
          results: results.map((r, i) => ({...r, selected: i === selected})), ...extra};
}
const kLong = 'A very long page title that goes on about distributed consensus, clock skew, leader leases and why the third replica was asleep during the incident review';
const kStates = {
  'empty-tabs': () => model('', tabs()),
  'empty-no-tabs': () => model('', []),
  'current-page': () => {
    const url = 'https://github.com/open/desktop/pull/412';
    return model(url, [
      row(Kind.page, 'Command bar redesign · Pull Request #412', 'github.com/open/desktop/pull/412',
          {hint: 'Current Page'}), ...tabs().slice(1, 6)], {newtab: false, start: 0});
  },
  'completion': () => model('github.com', [
    row(Kind.history, 'GitHub', 'github.com'),
    tab('Command bar redesign · Pull Request #412', 'github.com/open/desktop/pull/412'),
    search('git rebase onto'), search('git worktree'),
    row(Kind.bookmark, 'Git - Reference', 'git-scm.com/docs'),
    row(Kind.history, 'Issues · open/desktop', 'github.com/open/desktop/issues'),
  ], {start: 3, tabSite: 'GitHub'}),
  'site-empty': () => model('', [row(Kind.history, 'GitHub', 'github.com')], {mode: Mode.site, site: 'GitHub',
                                     siteFavicon: icons['github.com']}),
  'site-search': () => model('zero knowledge sync', [
    row(Kind.search, 'zero knowledge sync', 'Search GitHub', {favicons: [icons['github.com']]}),
    row(Kind.history, 'zero-knowledge · Topics', 'github.com/topics/zero-knowledge'),
    row(Kind.history, 'open/sync: zero knowledge server', 'github.com/open/sync'),
  ], {mode: Mode.site, site: 'GitHub', siteFavicon: icons['github.com']}),
  'search-words': () => model('@', [
    row(Kind.word, 'Search open tabs', '@tabs', {id: '@tabs'}),
    row(Kind.word, 'Search history', '@history', {id: '@history'}),
    row(Kind.word, 'Search bookmarks', '@bookmarks', {id: '@bookmarks'}),
  ]),
  'tabs-mode': () => model('in', [tabs()[1], tabs()[0], tabs()[3]], {mode: Mode.tabs}),
  'history-mode': () => model('color', [
    row(Kind.history, 'Oklab color space', 'en.wikipedia.org/wiki/Oklab_color_space'),
    row(Kind.history, 'color-mix() in practice', 'news.ycombinator.com/item?id=4210'),
    row(Kind.history, 'Color tokens', 'figma.com/file/color-tokens'),
  ], {mode: Mode.history}),
  'history-empty': () => model('', [], {mode: Mode.history}),
  'tabs-none': () => model('', [], {mode: Mode.tabs}),
  'no-match': () => model('quarterly', [], {mode: Mode.bookmarks}),
  'commands-mode': () => model('', [
    action('new-split-view', 'New Split View', '⌃⇧='), action('copy-url', 'Copy Current URL', '⇧⌘C'),
    action('compact-mode-toggle', 'Toggle Compact Mode', '⌘S'), action('new-space', 'New Space'),
    action('theme-picker', 'Open Theme Picker'), action('duplicate-tab', 'Duplicate Current Tab'),
    action('screenshot', 'Capture Screenshot', '⇧⌘5'), action('key_preferences', 'Settings', '⌘,'),
  ], {mode: Mode.commands, selected: 1}),
  'mixed': () => model('res', [
    search('res'),
    row(Kind.split, 'Research notes + Oklab color space', 'Split View',
        {hint: 'Switch to Split View', favicons: [icons['docs.rs'], icons['en.wikipedia.org']]}),
    space('Research', '#2f9e6e'),
    row(Kind.folder, 'Resources', 'Work / Design', {hint: 'Show in Sidebar'}),
    action('key_restoreLastClosedTabOrWindowOrSession', 'Reopen Closed Tab', '⇧⌘T'),
    row(Kind.extension, 'Restyle', 'Extension'), search('restaurants near me'),
  ], {selected: 1}),
  'long-titles': () => model('distributed', [
    row(Kind.history, kLong, 'en.wikipedia.org/wiki/Consensus_(computer_science)/a/very/long/path/that/does/not/fit'),
    tab(kLong, 'news.ycombinator.com/item?id=39210421&utm_source=weekly&utm_medium=email'),
    search(kLong.toLowerCase()), row(Kind.history, 'Raft', 'docs.rs/raft/latest/raft/struct.RawNode.html'),
  ]),
  'long-address': () => model(
      'https://calendar.example.com/week/2026/12/21?view=agenda&filter=team&timezone=Europe%2FLisbon&highlight=today', [
        row(Kind.history, 'Week of 21 December', 'calendar.example.com/week/2026/12/21')]),
  'offline': () => model('docs', [
    search('docs'), row(Kind.history, 'std::ranges - docs', 'docs.rs/ranges/latest'),
    row(Kind.bookmark, 'Git - Reference', 'git-scm.com/docs')]),
  'first-time': () => model('', tabs(), {
    notification: {revision: 1, title: 'About these results',
                   description: 'They come from your open tabs, history, bookmarks and search engine.',
                   buttons: ['Search Settings', 'Done']}}),
  'scrolled': () => model('', [...tabs(), ...tabs(), ...tabs()].map((t, i) => ({...t, id: `t${i}`})),
                          {mode: Mode.tabs, selected: 13}),
};
const kThemes = {
  'light-ocean': ['light', '#3b82c4'], 'dark-ocean': ['dark', '#3b82c4'],
  'light-clay': ['light', '#c8553d'], 'dark-clay': ['dark', '#c8553d'],
};
// Accents that stress the color formulas. These run without frames.
const kStress = ['', '#ffd500', '#00ff5a', '#ff00c8', '#0000ff', '#000000', '#ffffff', '#808080'];

// --- Page and browser -----------------------------------------------------------

const kStub = `
const on = {};
const listen = name => ({addListener: cb => (on[name] ??= []).push(cb)});
window.calls = [];
window.send = (name, value) => on[name].forEach(cb => cb(value));
const handler = new Proxy({}, {get: (_, name) => (...values) => {
  if (name !== 'setSolidRects') window.calls.push([name, ...values]);
}});
export const UrlbarHandler = {getRemote: () => handler};
export class UrlbarPageCallbackRouter {
  $ = {bindNewPipeAndPassRemote: () => ({})};
  update = listen('update');
  close = listen('close');
}
const names = (...all) => Object.fromEntries(all.map((name, i) => [name, i]));
export const ResultKind = names('kHistory', 'kBookmark', 'kSearch', 'kPage', 'kSwitchTab',
    'kSwitchSplit', 'kAction', 'kSpace', 'kExtension', 'kFolder', 'kSearchWord');
export const SearchMode = names('kNone', 'kCommands', 'kSite', 'kTabs', 'kHistory', 'kBookmarks');
`;
// A plain window behind the bar: sidebar, page card and text lines.
const kBackdrop = `(accent, dark) => {
  document.getElementById('backdrop')?.remove();
  const page = dark ? '#16181b' : '#ffffff', line = dark ? '#2a2d32' : '#e8eaed';
  const shade = dark ? 'oklch(from ' + (accent || '#888') + ' .27 min(c,.04) h)' : 'oklch(from ' + (accent || '#888') + ' .9 min(c,.05) h)';
  const node = document.createElement('div');
  node.id = 'backdrop';
  node.style.cssText = 'position:fixed;inset:0;z-index:-1;background:' + shade;
  const bars = [92, 78, 88, 64, 0, 94, 81, 90, 72, 0, 86, 93, 58].map(w => '<p style="height:12px;margin:0 0 16px;border-radius:4px;width:' + w + '%;background:' + (w ? line : 'none') + '"></p>').join('');
  const items = Array(9).fill('<p style="height:32px;margin:0 0 6px;border-radius:8px;background:color-mix(in srgb,' + (dark ? 'white 8%' : 'black 6%') + ',transparent)"></p>').join('');
  node.innerHTML = '<div style="position:absolute;inset:60px auto 0 12px;width:216px">' + items + '</div><div style="position:absolute;inset:8px 8px 8px 240px;border-radius:10px;padding:64px 80px;background:' + page + '">' + bars + '</div>';
  document.body.prepend(node);
}`;
const kContrast = `(() => {
  const paint = document.createElement('canvas').getContext('2d', {willReadFrequently: true});
  const rgb = color => {
    paint.clearRect(0, 0, 1, 1); paint.fillStyle = color; paint.fillRect(0, 0, 1, 1);
    return [...paint.getImageData(0, 0, 1, 1).data];
  };
  const light = c => c.slice(0, 3).map(v => v / 255)
      .map(v => v <= .04045 ? v / 12.92 : ((v + .055) / 1.055) ** 2.4)
      .reduce((sum, v, i) => sum + v * [.2126, .7152, .0722][i], 0);
  const behind = node => {
    for (let at = node; at; at = at.parentElement) {
      if (at.matches('[data-open=urlbar-row][selected]'))
        return rgb(getComputedStyle(document.querySelector('[data-open=urlbar-selection]')).backgroundColor);
      const c = rgb(getComputedStyle(at).backgroundColor);
      if (c[3] === 255) return c;
    }
  };
  const found = {};
  const check = (name, color, node) => {
    const [a, b] = [light(rgb(color)), light(behind(node))].sort((x, y) => y - x);
    const ratio = (a + .05) / (b + .05);
    found[name] = Math.min(found[name] ?? 99, Math.round(ratio * 100) / 100);
  };
  const bar = document.querySelector('[data-open=urlbar]');
  const walk = document.createTreeWalker(bar, NodeFilter.SHOW_TEXT);
  while (walk.nextNode()) {
    const node = walk.currentNode.parentElement, style = getComputedStyle(node);
    if (!walk.currentNode.data.trim() || !node.checkVisibility({visibilityProperty: true}) ||
        rgb(style.color)[3] === 0) continue;
    const owner = node.closest('[data-open]').dataset.open;
    check(owner + (node.closest('[selected]') ? ' selected' : ''), style.color, node);
  }
  const input = document.querySelector('[data-open=urlbar-input]');
  input.value ? check('input text', getComputedStyle(input).color, input)
              : check('placeholder', getComputedStyle(input, '::placeholder').color, input);
  return found;
})()`;

const work = mkdtempSync(join(tmpdir(), 'open-urlbar-'));
const children = [];
process.on('exit', () => {
  for (const child of children) child.kill('SIGKILL');
  rmSync(work, {recursive: true, force: true, maxRetries: 5});
});

function serve() {
  cpSync(kWeb, join(work, 'web'), {recursive: true});
  const from = option('--page');
  if (from) cpSync(resolve(from), join(work, 'web/overlays/urlbar'), {recursive: true});
  // An older page does not match the current pipe types. Emit it anyway.
  try {
    execFileSync('npx', ['-y', 'tsrs', '-p', join(work, 'web/tsconfig.json'), '--noEmit', 'false',
                         '--outDir', join(work, 'js')], {stdio: from ? 'ignore' : 'inherit'});
  } catch (error) {
    if (!from) throw error;
  }
  const types = {'.js': 'text/javascript', '.css': 'text/css', '.html': 'text/html'};
  const server = createServer((request, response) => {
    const path = new URL(request.url, 'http://x').pathname;
    let body;
    try {
      body = path === '/overlays.mojom-webui.js' ? kStub
          : readFileSync(path === '/tokens.css' ? join(work, 'web/sidebar/tokens.css')
          : join(work, extname(path) === '.js' ? 'js' : 'web', path));
    } catch {
      response.writeHead(404).end();
      return;
    }
    response.writeHead(200, {'content-type': types[extname(path)] ?? 'text/plain'}).end(body);
  });
  return new Promise(done => server.listen(0, '127.0.0.1', () => done(server)));
}

async function browser() {
  // The server picks a free display, because other runs have their own.
  const xvfb = spawn('Xvfb', ['-displayfd', '3', '-screen', '0', '1600x1000x24'],
      {stdio: ['ignore', 'ignore', 'ignore', 'pipe']});
  children.push(xvfb);
  const display = `:${String(await new Promise(done => xvfb.stdio[3].once('data', done))).trim()}`;
  const chrome = spawn(kChrome, ['--no-sandbox', '--no-first-run', '--ozone-platform=x11',
    '--force-color-profile=srgb', '--remote-debugging-port=0', '--window-size=1400,960',
    `--user-data-dir=${join(work, `profile${display}`)}`, 'about:blank'],
    {env: {...process.env, DISPLAY: display}, stdio: ['ignore', 'ignore', 'pipe']});
  children.push(chrome);
  const url = await new Promise(done => {
    let text = '';
    chrome.stderr.on('data', chunk => {
      const found = /ws:\/\/\S+/.exec(text += chunk);
      if (found) done(found[0]);
    });
  });
  return new URL(url).host;
}

async function open(host) {
  const target = await (await fetch(`http://${host}/json/new?about:blank`, {method: 'PUT'})).json();
  const socket = new WebSocket(target.webSocketDebuggerUrl);
  await new Promise(done => socket.addEventListener('open', done, {once: true}));
  const waiting = new Map();
  let last = 0;
  socket.addEventListener('message', event => {
    const reply = JSON.parse(event.data);
    if (reply.method === 'Runtime.exceptionThrown') {
      console.error('page error:', reply.params.exceptionDetails.exception?.description);
      process.exitCode = 1;
    }
    waiting.get(reply.id)?.(reply);
  });
  const send = (method, params = {}) => new Promise((done, fail) => {
    waiting.set(++last, reply => reply.error ? fail(new Error(reply.error.message)) : done(reply.result));
    socket.send(JSON.stringify({id: last, method, params}));
  });
  const run = async expression => {
    const {result, exceptionDetails} = await send('Runtime.evaluate',
        {expression, awaitPromise: true, returnByValue: true});
    if (exceptionDetails) throw new Error(exceptionDetails.exception?.description ?? expression);
    return result.value;
  };
  await send('Page.enable');
  await send('Runtime.enable');
  await send('Page.bringToFront');
  return {
    send, run,
    media: features => send('Emulation.setEmulatedMedia', {features: Object.entries(features)
        .map(([name, value]) => ({name, value}))}),
    size: (width, height) => send('Emulation.setDeviceMetricsOverride',
        {width, height, deviceScaleFactor: 1, mobile: false}),
    async load(url) {
      await send('Page.navigate', {url});
      while (!await run('document.readyState === "complete" && !!window.calls?.length')) await sleep(10);
    },
    // Returns the page's time at the update.
    update: value => run(`(at => (send('update', ${JSON.stringify(value)}), at))(performance.now())`),
    async shot(file, clip) {
      const {data} = await send('Page.captureScreenshot',
          {format: 'png', ...(clip && {clip: {...clip, scale: 1}})});
      writeFileSync(file, Buffer.from(data, 'base64'));
    },
    // The target can go away before it answers.
    close: () => void send('Page.close').catch(() => {}),
  };
}

// --- Runs -------------------------------------------------------------------------

const checks = [];
function check(name, pass, detail) {
  checks.push({name, pass, detail});
  if (!pass) process.exitCode = 1;
  console.log(`${pass ? 'PASS' : 'FAIL'} ${name}: ${typeof detail === 'string' ? detail : JSON.stringify(detail)}`);
}

// Text that is cut without an ellipsis, and a selected row that is out of view.
const kLayout = `(() => {
  const box = node => node.getBoundingClientRect();
  const view = box(document.querySelector('[data-open=urlbar-view]'));
  const wrong = [];
  for (const node of document.querySelectorAll('[data-open=urlbar-status], [data-open=urlbar-row][selected]')) {
    const {top, bottom, height} = box(node);
    if (node.checkVisibility() && (top < view.top || bottom > view.bottom || node.scrollHeight > height + 1))
      wrong.push(node.dataset.open);
  }
  return wrong;
})()`;

async function frames(host, url, theme) {
  const [scheme, accent] = kThemes[theme];
  const page = await open(host);
  await page.size(1280, 800);
  await page.media({'prefers-color-scheme': scheme});
  const low = {}, wrong = {};
  for (const [name, state] of Object.entries(kStates)) {
    if (only.length && !only.includes(name)) continue;
    await page.send('Network.emulateNetworkConditions',
        {offline: false, latency: 0, downloadThroughput: -1, uploadThroughput: -1});
    await page.load(url);
    if (name === 'offline') {
      await page.send('Network.emulateNetworkConditions',
          {offline: true, latency: 0, downloadThroughput: 0, uploadThroughput: 0});
    }
    await page.run(`(${kBackdrop})(${JSON.stringify(accent)}, ${scheme === 'dark'})`);
    await page.update({...state(), accent});
    await sleep(300);
    await page.shot(join(out, `${name}.${theme}.png`));
    const cut = await page.run(kLayout);
    if (cut.length) wrong[name] = cut;
    for (const [role, ratio] of Object.entries(await page.run(kContrast))) {
      low[role] = Math.min(low[role] ?? 99, ratio);
    }
  }
  check(`layout ${theme}`, !Object.keys(wrong).length, wrong);
  check(`contrast ${theme}`, Object.values(low).every(ratio => ratio >= 4.5), low);
  page.close();
}

async function stress(host, url) {
  const page = await open(host);
  await page.size(1280, 800);
  for (const scheme of ['light', 'dark']) {
    await page.media({'prefers-color-scheme': scheme});
    await page.load(url);
    const low = {};
    for (const accent of kStress) {
      for (const name of ['mixed', 'completion', 'site-search', 'first-time', 'no-match']) {
        await page.update({...kStates[name](), accent});
        for (const [role, ratio] of Object.entries(await page.run(kContrast))) {
          if (ratio < (low[role]?.[0] ?? 99)) low[role] = [ratio, accent || 'default'];
        }
      }
    }
    check(`contrast ${scheme}, ${kStress.length} hard accents`,
          Object.values(low).every(([ratio]) => ratio >= 4.5), low);
  }
  page.close();
}

// Records where the bar is in every frame, from before the first model.
const kRecord = `(() => {
  window.log = [];
  (function frame() {
    const bar = document.querySelector('[data-open=urlbar]');
    const box = bar?.checkVisibility() && bar.getBoundingClientRect();
    log.push(box ? {t: performance.now(), x: Math.round(box.x + box.width / 2), y: Math.round(box.y),
        width: Math.round(box.width), height: Math.round(box.height), opacity: +getComputedStyle(bar).opacity,
        scale: getComputedStyle(bar).scale} : {t: performance.now()});
    requestAnimationFrame(frame);
  })();
})()`;

async function behavior(host, url) {
  const page = await open(host);
  await page.size(1280, 800);
  await page.media({'prefers-color-scheme': 'light'});

  await page.load(url);
  await page.run(kRecord);
  await sleep(150);
  await page.shot(join(out, 'before-model.png'));
  await page.update(kStates['empty-tabs']());
  await sleep(300);
  let log = await page.run('log');
  const seen = log.filter(f => f.width);
  const last = seen.at(-1);
  check('first frame is in place', log[0].width === undefined && seen.every(f =>
      Math.abs(f.x - last.x) <= 1 && Math.abs(f.y - last.y) <= 1 && f.height >= last.height * 0.98),
      {first: seen[0], last, framesBeforeModel: log.length - seen.length});
  const done = seen.find(f => f.opacity === 1 && f.scale === 'none');
  check('opens in 120 ms', done && done.t - seen[0].t <= 137, `${Math.round(done?.t - seen[0].t)} ms, one frame of tolerance`);

  const height = 'document.querySelector("[data-open=urlbar]").getBoundingClientRect().height';
  const tall = await page.run(height);
  await page.run('log.length = 0');
  const at0 = await page.update(kStates['search-words']());
  await sleep(380);
  const short = await page.run(height);
  await page.update(kStates['empty-tabs']());
  await sleep(200);
  log = await page.run('log');
  const wait = log.find(f => f.height < tall - 1)?.t - at0;
  check('height follows without a jump', wait >= 150 && short === 64 + 16 + 3 * 44 &&
      Math.max(...log.slice(1).map((f, i) => Math.abs(f.height - log[i].height))) < (tall - short) * 0.6 &&
      log.every(f => f.y === log[0].y),
      {tall, short, 'shrinks after ms': Math.round(wait), heights: log.map(f => Math.round(f.height)).filter((h, i, all) => h !== all[i - 1]).join(' '), tops: [...new Set(log.map(f => f.y))]});

  // Rows that change under a still pointer must not take the selection.
  await page.load(url);
  const mouse = (type, x, y, extra = {}) =>
    page.send('Input.dispatchMouseEvent', {type, x, y, ...extra});
  await mouse('mouseMoved', 640, 380);
  await page.update(kStates['empty-tabs']());
  await sleep(200);
  await page.update(kStates['mixed']());
  await sleep(200);
  const still = await page.run('calls.filter(c => c[0] === "selectResult").length');
  await mouse('mouseMoved', 640, 381);
  await mouse('mouseMoved', 640, 383);
  await sleep(50);
  const moved = await page.run('calls.filter(c => c[0] === "selectResult")');
  check('a still pointer selects nothing', still === 0 && moved.length > 0, {still, moved: moved.length});

  const click = async (x, y, modifiers = 0) => {
    await page.run('calls.length = 0');
    await mouse('mousePressed', x, y, {button: 'left', clickCount: 1, modifiers});
    await mouse('mouseReleased', x, y, {button: 'left', clickCount: 1, modifiers});
    return page.run('calls.filter(c => c[0] !== "selectResult")');
  };
  const plain = await click(640, 383), held2 = await click(640, 383, 4);
  check('click opens, Cmd+click opens behind', plain.some(c => c[0] === 'pickResult' && c[2] === false) &&
      held2.some(c => c[0] === 'pickResult' && c[2] === true), {plain, held: held2});

  await page.update(kStates['completion']());
  await sleep(50);
  const at = async name => page.run(`(r => [r.x + r.width / 2, r.y + r.height / 2])(document.querySelector('[data-open=${name}]').getBoundingClientRect())`);
  const hint = await click(...await at('urlbar-site-hint'));
  await page.update(kStates['site-search']());
  const chip = await click(...await at('urlbar-lead'));
  check('hint and mode buttons', hint.some(c => c[0] === 'searchSite') &&
      chip.some(c => c[0] === 'clearSearchMode'), {hint, chip});

  // A right click anywhere gives the keyboard back. Only the text has a menu.
  await page.update(kStates['empty-tabs']());
  await sleep(200);
  await page.run(`window.blocked = [];
      window.addEventListener('contextmenu', event => blocked.push(event.defaultPrevented))`);
  const menus = {};
  for (const name of ['urlbar-input', 'urlbar-row', 'urlbar-lead', 'urlbar-view']) {
    const [x, y] = name === 'urlbar-view' ? await page.run(`(r => [r.x + 3, r.bottom - 3])(document.querySelector('[data-open=urlbar-view]').getBoundingClientRect())`) : await at(name);
    await page.run('calls.length = blocked.length = 0');
    // Without the release, because a native menu can take it.
    await mouse('mousePressed', x, y, {button: 'right', clickCount: 1});
    await sleep(50);
    menus[name] = [await page.run('blocked.join()'),
                   ...await page.run('calls.map(c => c[0]).filter(c => c !== "selectResult")')].join(' ');
    await mouse('mouseReleased', x, y, {button: 'right', clickCount: 1});
  }
  check('right click keeps the keyboard', menus['urlbar-input'] === 'true focusField showEditMenu' &&
      ['urlbar-row', 'urlbar-lead', 'urlbar-view'].every(name => menus[name] === 'true focusField'), menus);

  // Only the Tab hint may stand at the right of the field.
  const right = `Array.from(document.querySelector('[data-open=urlbar-field]').parentElement.children)
      .filter(n => n.checkVisibility() && n.getBoundingClientRect().left >= document.querySelector('[data-open=urlbar-field]').getBoundingClientRect().right - 1)
      .map(n => n.dataset.open).join()`;
  const beside = [];
  for (const name of ['empty-tabs', 'current-page', 'site-search', 'first-time', 'completion']) {
    await page.update(kStates[name]());
    beside.push(await page.run(right));
  }
  check('the right side is empty, except for the Tab hint', beside.join('|') === '||||urlbar-site-hint', beside);

  await page.run('log = undefined; ' + kRecord);
  const closed = await page.run('(at => (send("close"), at))(performance.now())');
  await sleep(200);
  log = await page.run('log');
  const fade = log.filter(f => f.t >= closed);
  const gone = fade.find(f => f.opacity === 0);
  check('fades out within 80 ms', gone && gone.t - closed <= 97 &&
      fade.some(f => f.opacity > 0 && f.opacity < 1),
      `${Math.round(gone?.t - closed)} ms, one frame of tolerance; ` +
      fade.slice(0, 6).map(f => f.opacity.toFixed(2)).join(' '));

  await page.media({'prefers-color-scheme': 'light', 'prefers-reduced-motion': 'reduce'});
  await page.load(url);
  await page.run(kRecord);
  await page.update(kStates['empty-tabs']());
  await sleep(200);
  log = (await page.run('log')).filter(f => f.width);
  check('reduced motion does not scale', log.length > 0 && log.every(f => f.scale === 'none'),
        [...new Set(log.map(f => f.scale))].join());

  // The bar stays inside a small window and the selected row stays in view.
  await page.media({'prefers-color-scheme': 'light'});
  await page.size(560, 360);
  await page.load(url);
  await page.run(`(${kBackdrop})('#3b82c4', false)`);
  const {notification} = kStates['first-time']();
  await page.update({...kStates['scrolled'](), notification, accent: '#3b82c4'});
  await sleep(300);
  await page.shot(join(out, 'small-window.png'));
  const fit = await page.run(`(() => { const b = document.querySelector('[data-open=urlbar]').getBoundingClientRect(), r = document.querySelector('[data-open=urlbar-row][selected]').getBoundingClientRect();
    return {bottom: b.bottom, left: b.left, right: b.right, row: [r.top, r.bottom], top: b.top}; })()`);
  check('fits a small window', fit.bottom <= 360 && fit.left >= 0 && fit.right <= 560 &&
      fit.row[0] >= fit.top + 64 && fit.row[1] <= fit.bottom, fit);
  page.close();
}

async function sheet(host) {
  const page = await open(host);
  const names = Object.keys(kStates).filter(name => !only.length || only.includes(name));
  const cell = (name, theme) => `<img src="data:image/png;base64,${readFileSync(join(out, `${name}.${theme}.png`)).toString('base64')}">`;
  const html = `<style>body{margin:24px;background:#777;font:600 22px system-ui;color:#fff}section{display:grid;grid-template-columns:repeat(4,820px);gap:12px;margin-bottom:28px}h2{grid-column:1/-1;font-size:22px;margin:0}img{width:820px;height:540px;object-fit:none;object-position:50% 50%;border-radius:8px}</style>` +
      names.map(name => `<section><h2>${name}</h2>${Object.keys(kThemes).map(t => cell(name, t)).join('')}</section>`).join('');
  await page.size(3380, 800);
  await page.run(`document.documentElement.innerHTML = ${JSON.stringify(html)}; Promise.all([...document.images].map(i => i.decode()))`);
  const height = await page.run('document.documentElement.scrollHeight');
  await page.send('Page.captureScreenshot', {format: 'png', captureBeyondViewport: true,
    clip: {x: 0, y: 0, width: 3380, height, scale: 0.5}})
      .then(({data}) => writeFileSync(join(out, 'sheet.png'), Buffer.from(data, 'base64')));
  page.close();
}

mkdirSync(out, {recursive: true});
const server = await serve();
const url = `http://127.0.0.1:${server.address().port}/overlays/urlbar/urlbar.html`;
// Only the front page of a browser draws, so each run gets its own browser.
const runs = [];
if (!args.includes('--no-behavior')) runs.push(host => behavior(host, url));
if (!args.includes('--no-frames')) {
  runs.push(host => stress(host, url));
  for (const theme of Object.keys(kThemes)) runs.push(host => frames(host, url, theme));
}
if (args.includes('--no-frames')) {
  await Promise.all(runs.map(async run => run(await browser())));
} else {
  // Timing first, on a quiet machine.
  const [first, ...rest] = runs;
  await first(await browser());
  await Promise.all(rest.map(async run => run(await browser())));
  await sheet(await browser());
}
writeFileSync(join(out, 'checks.json'), JSON.stringify(checks, null, 1));
process.exit();
