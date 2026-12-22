// Checks both states of the page: CHROME=... node tools/check.mjs
// 1. The content in the repository. 2. A test content with a local file as the Mac download.
import {execFileSync, spawnSync} from 'node:child_process';
import {createHash, randomBytes} from 'node:crypto';
import {existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, rmSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {dirname, join} from 'node:path';
import {fileURLToPath} from 'node:url';
import {launch, wait} from './browser.mjs';
import {serve} from './serve.mjs';

const SITE = join(dirname(fileURLToPath(import.meta.url)), '..'), work = mkdtempSync(join(tmpdir(), 'open-site-check-'));
let bad = 0;
const check = (name, fine, more = '') => {
  bad += !fine;
  console.log(`${fine ? 'ok  ' : 'BAD '} ${name}${fine ? '' : ` ${more}`}`);
};
const build = (content, out) => execFileSync('node', [join(SITE, 'build.mjs'), '--content', content, '--out', join(out, 'dist')]);
const put = (folder, name, value) => writeFileSync(join(folder, name), JSON.stringify(value));
const json = name => JSON.parse(readFileSync(join(SITE, 'content', name), 'utf8'));

// Every address in the pages must lead to a file of the site.
function links(root) {
  const lost = [], outside = [];
  for (const page of ['index.html', 'releases/index.html', '404.html']) {
    const html = readFileSync(join(root, page), 'utf8');
    for (const [, url] of html.matchAll(/(?:href|src|srcset)="([^"]+)"/g)) {
      const {origin, pathname, hash} = new URL(url, `http://site/${page}`);
      const file = join(root, pathname.endsWith('/') ? `${pathname}index.html` : pathname);
      if (origin !== 'http://site') {
        outside.push(url);
      } else if (!existsSync(file) || hash && !readFileSync(file, 'utf8').includes(`id="${hash.slice(1)}"`)) {
        lost.push(`${page}: ${url}`);
      }
    }
  }
  return {lost, outside};
}

async function look(root, {reduced = false, width = 1440, height = 900} = {}, visit) {
  const server = await serve(root), home = `http://127.0.0.1:${server.port}/`, browser = await launch('about:blank', {width, height});
  if (reduced) {
    await browser.page.send('Emulation.setEmulatedMedia', {features: [{name: 'prefers-reduced-motion', value: 'reduce'}]});
  }
  await browser.page.send('Page.navigate', {url: home});
  while (!await browser.js('location.protocol === "http:" && document.readyState === "complete"').catch(() => false)) {
    await wait(50);
  }
  await visit(browser, home);
  const foreign = browser.requests.filter(url => !url.startsWith(home) && !/^(about|blob):/.test(url));
  check('no request leaves the site', !foreign.length, foreign.join(' '));
  check('no errors in the console', !browser.errors.length, browser.errors.join(' | '));
  await browser.quit();
  server.close();
}

const press = async (page, key, code, modifiers = 0) => {
  for (const type of ['keyDown', 'keyUp']) {
    await page.send('Input.dispatchKeyEvent', {type, key, code: key, windowsVirtualKeyCode: code, modifiers, ...(key === 'Enter' ? {text: '\r'} : {})});
  }
};

async function empty() {
  const out = join(work, 'empty');
  build(join(SITE, 'content'), out);
  const root = join(out, 'dist'), html = readFileSync(join(root, 'index.html'), 'utf8'), {lost, outside} = links(root);
  check('repository: every address leads to a file', !lost.length, lost.join(', '));
  check('repository: no address of another site', !outside.length, outside.join(', '));
  if (!json('downloads.json').mac.url) {
    check('no build: no download link in the page', !/<a[^>]*\sdownload[\s>]/.test(html));
    check('no build: the page says so', html.includes('not available yet'));
  }
  const {preview} = json('site.json'), headers = JSON.parse(readFileSync(join(out, 'headers.json'), 'utf8'));
  check(`preview is ${preview}: noindex in the pages and in the header`,
    ['index.html', 'releases/index.html', '404.html'].every(f => /name="robots" content="noindex/.test(readFileSync(join(root, f), 'utf8')) === preview) && 'X-Robots-Tag' in headers === preview);
  await look(root, {reduced: true}, async ({page, js}) => {
    // The first Tab is the way to the download, and every stop shows where it is.
    const seen = [];
    for (let i = 0; i < 24; i++) {
      await press(page, 'Tab', 9);
      seen.push(await js(`(() => {
        const e = document.activeElement, box = e.getBoundingClientRect(), style = getComputedStyle(e.matches('.cloths input') ? e.parentElement : e);
        return {name: (e.ariaLabel || e.textContent || e.closest('label')?.textContent || '').trim(), body: e === document.body, ring: style.outlineStyle !== 'none', size: box.width * box.height};
      })()`));
      if (seen.at(-1).body) {
        break;
      }
    }
    const stops = seen.filter(s => !s.body);
    check('keyboard: the first stop is the way to the download', stops[0]?.name === 'Skip to the download', JSON.stringify(stops[0]));
    check(`keyboard: all ${stops.length} stops have a name, a size and a visible ring`, stops.every(s => s.name && s.ring && s.size > 0), JSON.stringify(stops.filter(s => !(s.name && s.ring && s.size > 0))));
    const page1 = await js(`({h1: document.querySelectorAll('h1').length, h2: document.querySelectorAll('h2').length, flying: document.documentElement.classList.contains('flying'),
      wide: document.documentElement.scrollWidth - innerWidth, words: document.querySelector('main').innerText.length})`);
    check('reduced motion: no scene, still pictures, all text', !page1.flying && page1.h1 === 1 && page1.h2 === 9 && page1.words > 1200, JSON.stringify(page1));
  });
  for (const [width, height] of [[320, 568], [390, 844], [844, 390], [700, 500], [1024, 640]]) {
    await look(root, {reduced: true, width, height}, async ({page, js}) => {
      await page.send('Emulation.setDeviceMetricsOverride', {width, height, deviceScaleFactor: 1, mobile: width < 900});
      const wide = await js(`[...document.querySelectorAll('h1, h2, p, .get, dl, .later')].filter(e => { const b = e.getBoundingClientRect(); return b.width && (b.right > ${width} + 1 || b.left < -1); }).map(e => e.textContent.slice(0, 40))`);
      check(`${width}x${height}: no text leaves the window`, !wide.length, wide.join(' | '));
    });
  }
}

async function available() {
  const content = join(work, 'content'), out = join(work, 'full'), file = randomBytes(3_000_000), sha256 = createHash('sha256').update(file).digest('hex');
  mkdirSync(content);
  put(content, 'site.json', {preview: false, address: 'https://open.example'});
  const mac = {...json('downloads.json').mac, version: '1.0.0', date: '2027-01-15', bytes: file.length, sha256, url: '/files/Open-1.0.0-test.dmg'};
  put(content, 'downloads.json', {...json('downloads.json'), mac});
  put(content, 'releases.json', {releases: [
    {version: '1.0.0', date: '2027-01-15', kind: 'feature', title: 'Up we go', summary: 'A test entry with <marks> & signs.',
      changes: [{kind: 'new', title: 'A new thing', text: 'What it does.'}, {kind: 'better', title: 'A better thing'}, {kind: 'fixed', title: 'A fixed thing'}]},
    {version: '0.9.0', date: '2027-01-02', kind: 'fix', title: 'Mended seams', summary: 'A second test entry.', changes: [{kind: 'fixed', title: 'A seam'}]},
  ]});
  build(content, out);
  const root = join(out, 'dist');
  mkdirSync(join(root, 'files'));
  writeFileSync(join(root, 'files/Open-1.0.0-test.dmg'), file);
  const {lost} = links(root), html = readFileSync(join(root, 'index.html'), 'utf8'), log = readFileSync(join(root, 'releases/index.html'), 'utf8');
  check('test build: every address leads to a file', !lost.length, lost.join(', '));
  check('test build: three download links, no "not available"', html.match(/<a[^>]*\sdownload[\s>]/g)?.length === 3 && !html.includes('not available'));
  check('test build: version, date, size, checksum and system are in the page', ['1.0.0', 'January 15, 2027', '3 MB', sha256, mac.needs].every(t => html.includes(t)));
  check('preview off: no noindex', !/noindex/.test(html + readFileSync(join(out, 'headers.json'), 'utf8')));
  check('releases: two entries, safe text', log.match(/<article/g)?.length === 2 && !log.includes('<marks>'));
  await look(root, {reduced: true}, async ({page, js, browser}, home) => {
    const got = await js(`(async () => {
      const link = document.querySelector('.panel a[download]'), body = await (await fetch(link.href)).arrayBuffer(), sum = await crypto.subtle.digest('SHA-256', body);
      return {bytes: body.byteLength, sha256: [...new Uint8Array(sum)].map(b => b.toString(16).padStart(2, '0')).join(''), shown: document.querySelector('.panel code').textContent};
    })()`);
    check('the file behind the button has the size and checksum of the page', got.bytes === file.length && got.sha256 === sha256 && got.shown === sha256, JSON.stringify(got));
    const place = join(work, 'saved');
    mkdirSync(place);
    await browser.send('Browser.setDownloadBehavior', {behavior: 'allow', downloadPath: place, eventsEnabled: true});
    await js(`document.querySelector('.top a[download]').focus()`);
    await press(page, 'Enter', 13);
    for (let i = 0; i < 50 && !readdirSync(place).some(f => f.endsWith('.dmg')); i++) {
      await wait(100);
    }
    const saved = join(place, 'Open-1.0.0-test.dmg');
    check('Enter on the button in the header saves the file', existsSync(saved) && readFileSync(saved).equals(file), readdirSync(place).join(', '));
  });
  put(content, 'downloads.json', {...json('downloads.json'), mac: {...mac, sha256: ''}});
  const {status, stderr} = spawnSync('node', [join(SITE, 'build.mjs'), '--content', content, '--out', join(work, 'no/dist')]);
  check('a URL without a checksum stops the build', status !== 0 && String(stderr).includes('sha256'));
}

try {
  await Promise.all([empty(), available()]);
} finally {
  rmSync(work, {recursive: true, force: true});
}
console.log(bad ? `${bad} bad` : 'all ok');
process.exitCode = bad ? 1 : 0;
