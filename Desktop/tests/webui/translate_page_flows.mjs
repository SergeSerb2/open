// End-to-end isolated-world tests for Desktop/webui/translate/page.ts in real
// Chrome 160 using CDP Page.createIsolatedWorld.
//
// Usage:
//   CHROME=/home/serge/.cache/open-desktop/cft/160.0.8195.19/chrome-linux-arm64/chrome \
//     node Desktop/tests/webui/translate_page_flows.mjs
//
// Optional:
//   TRANSLATE_PROOF_DIR=/path/to/.re/translate  (runs real Bergamot WASM flow)

import assert from 'node:assert/strict';
import {execFileSync, spawn} from 'node:child_process';
import {createReadStream, existsSync, mkdtempSync, readFileSync, rmSync} from 'node:fs';
import {createServer} from 'node:http';
import {tmpdir} from 'node:os';
import {extname, join} from 'node:path';
import {fileURLToPath} from 'node:url';

const kRepoWebui = fileURLToPath(new URL('../../webui', import.meta.url));
const kPageTs = join(kRepoWebui, 'translate/page.ts');
const kDefaultProofDir =
    '/home/serge/.t3/worktrees/open/t3-0f6d33dc-1aacc657a8b5421f/.re/translate';
const kProofDir = process.env.TRANSLATE_PROOF_DIR ?? kDefaultProofDir;
const kChrome = process.env.CHROME ??
    '/home/serge/.cache/open-desktop/cft/160.0.8195.19/chrome-linux-arm64/chrome';

const runningChromes = new Set();
const tempDirs = new Set();
function cleanupAll() {
  for (const child of runningChromes) {
    try {
      child.kill('SIGKILL');
    } catch {}
  }
  for (const dir of tempDirs) {
    try {
      rmSync(dir, {recursive: true, force: true});
    } catch {}
  }
}
process.on('exit', cleanupAll);
for (const sig of ['SIGINT', 'SIGTERM', 'SIGHUP']) {
  process.on(sig, () => {
    cleanupAll();
    process.exit(1);
  });
}

const sleep = ms => new Promise(resolve => setTimeout(resolve, ms));

function compilePageScript() {
  const outDir = mkdtempSync(join(tmpdir(), 'open-translate-js-'));
  tempDirs.add(outDir);
  execFileSync(
      'npx',
      [
        '-y',
        'tsrs',
        '--target',
        'ES2022',
        '--lib',
        'ES2022,DOM,DOM.Iterable',
        '--module',
        'ES2022',
        '--strict',
        '--noUncheckedIndexedAccess',
        '--outDir',
        outDir,
        kPageTs,
      ],
      {stdio: 'inherit'},
  );
  const code = readFileSync(join(outDir, 'page.js'), 'utf8');
  assert.ok(!/\bexport\s/.test(code) && !/\bimport\s/.test(code),
            'Compiled page.js must be a classic script without import/export');
  return code;
}

async function launchChrome() {
  const profile = mkdtempSync(join(tmpdir(), 'open-translate-profile-'));
  tempDirs.add(profile);
  const chrome = spawn(
      kChrome,
      [
        '--headless=new',
        '--remote-debugging-port=0',
        '--user-data-dir=' + profile,
        '--no-first-run',
        '--no-default-browser-check',
        '--disable-backgrounding-occluded-windows',
        '--disable-renderer-backgrounding',
        '--use-mock-keychain',
        '--window-size=1280,900',
        'about:blank',
      ],
      {stdio: ['ignore', 'ignore', 'pipe']},
  );
  runningChromes.add(chrome);
  chrome.on('exit', () => runningChromes.delete(chrome));
  const exited = new Promise(resolve => chrome.on('exit', resolve));
  const wsUrl = await new Promise((resolve, reject) => {
    let log = '';
    chrome.stderr.on('data', chunk => {
      log += chunk;
      const m = log.match(/ws:\/\/\S+/);
      if (m) resolve(m[0]);
    });
    chrome.on('exit', () => reject(new Error('Chrome failed: ' + log.slice(-600))));
  });

  const ws = new WebSocket(wsUrl);
  await new Promise((resolve, reject) => {
    ws.onopen = resolve;
    ws.onerror = reject;
  });

  let nextId = 0;
  const pending = new Map();
  const listeners = new Set();
  ws.onmessage = ({data}) => {
    const msg = JSON.parse(data);
    if (!msg.id) {
      for (const fn of listeners) fn(msg);
      return;
    }
    const p = pending.get(msg.id);
    if (!p) return;
    pending.delete(msg.id);
    if (msg.error) p.reject(new Error(JSON.stringify(msg.error)));
    else p.resolve(msg.result);
  };

  const send = (method, params = {}, sessionId = undefined) =>
      new Promise((resolve, reject) => {
        const id = ++nextId;
        pending.set(id, {resolve, reject});
        ws.send(JSON.stringify({id, method, params, sessionId}));
      });

  async function newTab(url = 'about:blank') {
    const {targetId} = await send('Target.createTarget', {url});
    const {sessionId} =
        await send('Target.attachToTarget', {targetId, flatten: true});
    const tabSend = (m, p = {}) => send(m, p, sessionId);
    const errors = [];
    const tabListeners = new Set();
    const router = msg => {
      if (msg.sessionId !== sessionId) return;
      if (msg.method === 'Runtime.exceptionThrown') {
        const d = msg.params.exceptionDetails;
        errors.push(d.exception?.description ?? d.text);
      }
      for (const fn of tabListeners) fn(msg);
    };
    listeners.add(router);
    await tabSend('Page.enable');
    await tabSend('Runtime.enable');

    async function navigate(targetUrl) {
      const loaded = new Promise(resolve => {
        const onEv = msg => {
          if (msg.method === 'Page.loadEventFired') {
            tabListeners.delete(onEv);
            resolve();
          }
        };
        tabListeners.add(onEv);
      });
      await tabSend('Page.navigate', {url: targetUrl});
      await loaded;
    }

    async function createIsolatedWorld(worldName = 'open-translate') {
      const {frameTree} = await tabSend('Page.getFrameTree');
      const {executionContextId} = await tabSend('Page.createIsolatedWorld', {
        frameId: frameTree.frame.id,
        worldName,
        grantUniveralAccess: false,
      });
      return executionContextId;
    }

    async function evalMain(expression) {
      const {result, exceptionDetails} = await tabSend('Runtime.evaluate', {
        expression,
        awaitPromise: true,
        returnByValue: true,
      });
      if (exceptionDetails) {
        throw new Error(
            'Main eval failed: ' +
            (exceptionDetails.exception?.description ?? exceptionDetails.text));
      }
      return result.value;
    }

    async function evalWorld(contextId, expression) {
      const {result, exceptionDetails} = await tabSend('Runtime.evaluate', {
        contextId,
        timeout: 2500,
        expression,
        awaitPromise: true,
        returnByValue: true,
      });
      if (exceptionDetails) {
        throw new Error(
            'Isolated eval failed: ' +
            (exceptionDetails.exception?.description ?? exceptionDetails.text));
      }
      return result.value;
    }

    return {
      sessionId,
      targetId,
      errors,
      send: tabSend,
      navigate,
      createIsolatedWorld,
      evalMain,
      evalWorld,
      async close() {
        listeners.delete(router);
        await send('Target.closeTarget', {targetId}).catch(() => {});
      },
    };
  }

  return {
    newTab,
    async close() {
      send('Browser.close').catch(() => chrome.kill('SIGKILL'));
      await exited;
      rmSync(profile, {recursive: true, force: true});
      tempDirs.delete(profile);
    },
  };
}

// Simulates PageSide pull loop: start -> (next -> translate -> apply)* until
// `next()` settles with done OR no new batch arrives within `idleMs`.
async function pullAllAvailable(tab, worldId, session, translateBatch, {
  idleMs = 250,
  maxBatches = 50,
} = {}) {
  const batches = [];
  for (let i = 0; i < maxBatches; i++) {
    const nextPromise = tab.evalWorld(
        worldId, `globalThis.__openTranslate.next(${session})`);
    let timedOut = false;
    const batch = await Promise.race([
      nextPromise,
      sleep(idleMs).then(() => {
        timedOut = true;
        return null;
      }),
    ]);
    if (timedOut) {
      return {batches, pendingNext: nextPromise};
    }
    assert.equal(batch.session, session);
    if (batch.done) {
      return {batches, done: true, pendingNext: null};
    }
    assert.ok(batch.pieces.length >= 1 && batch.pieces.length <= 16,
              `Batch size ${batch.pieces.length} out of bounds 1..16`);
    batches.push(batch);
    const outputs = await translateBatch(batch.pieces, batch.htmlMode);
    assert.equal(outputs.length, batch.pieces.length);
    const applyPayload = {
      session,
      batchId: batch.batchId,
      pieces: batch.pieces.map((p, idx) => ({id: p.id, text: outputs[idx]})),
    };
    const applyRes = await tab.evalWorld(
        worldId,
        `globalThis.__openTranslate.apply(${JSON.stringify(applyPayload)})`);
    assert.equal(applyRes.ok, true);
    assert.equal(applyRes.session, session);
  }
  return {batches, pendingNext: null};
}

// Fake translator that preserves indexed tags (<a i="0">, <b i="1">, ...) and
// prefixes plain text spans with "[EN] ".
function fakeTranslate(pieces) {
  return pieces.map(p => {
    // Prefix text outside tags, preserving indexed tags verbatim.
    return p.text.replace(/(^|>)([^<]+)/g, (m, pre, txt) => {
      if (!/\p{L}/u.test(txt)) return m;
      return pre + txt.replace(/(\S.*?\S|\S)/, '[EN:$1]');
    });
  });
}

function startFixtureServer(routes) {
  const kMime = {
    '.html': 'text/html; charset=utf-8',
    '.js': 'text/javascript; charset=utf-8',
    '.wasm': 'application/wasm',
    '.bin': 'application/octet-stream',
    '.gz': 'application/gzip',
    '.spm': 'application/octet-stream',
  };
  const server = createServer((req, res) => {
    const url = new URL(req.url, 'http://127.0.0.1');
    const handler = routes[url.pathname];
    if (handler) {
      handler(req, res, url);
      return;
    }
    // Serve proof engine and models read-only for the real-engine flow.
    if (url.pathname.startsWith('/proof/engine/')) {
      const name = url.pathname.slice('/proof/engine/'.length);
      const file = join(kProofDir, 'engine-browsermt-0.4.5-321be8a', name);
      if (existsSync(file)) {
        res.writeHead(200, {'content-type': kMime[extname(file)] ?? 'application/octet-stream'});
        createReadStream(file).pipe(res);
        return;
      }
    }
    if (url.pathname.startsWith('/proof/models/')) {
      const rel = url.pathname.slice('/proof/models/'.length);
      const file = join(kProofDir, rel);
      if (existsSync(file)) {
        res.writeHead(200, {'content-type': 'application/octet-stream'});
        createReadStream(file).pipe(res);
        return;
      }
    }
    res.writeHead(404).end('Not found');
  });
  return new Promise(resolve => {
    server.listen(0, '127.0.0.1', () => {
      resolve({
        baseUrl: `http://127.0.0.1:${server.address().port}`,
        close: () => new Promise(r => server.close(r)),
      });
    });
  });
}

const pageScriptCode = compilePageScript();

const routes = {
  '/rich': (_req, res) => {
    res.writeHead(200, {'content-type': 'text/html; charset=utf-8'});
    res.end(`<!doctype html>
<html lang="fr">
<head><meta charset="utf-8"><title>Bonjour le monde</title></head>
<body>
  <article id="art">
    <h1 id="h1">La Tour Eiffel</h1>
    <p id="p1">La <b>Révolution française</b> en <a id="link1" href="https://example.test/fr" title="Page France">France</a> et <code>git status</code> avec <span translate="no" id="nt1">Open Desktop</span>.</p>
    <p id="p2">Lien imbriqué <strong><a id="link2" href="https://example.test/coup">coup d'État</a></strong>, <mark id="m1">remarque</mark> et <em>italique</em>.</p>
    <p id="p-long">${'Cette phrase française est répétée plusieurs fois pour dépasser six cents caractères dans un seul paragraphe. '.repeat(8)}</p>
    <button id="b1">Valider</button>
    <pre id="pre1">const x = "Bonjour";</pre>
    <div class="notranslate" id="nt2">Ne pas traduire</div>
    <div contenteditable="true" id="ce1">Texte saisi utilisateur</div>
    <input id="pw" type="password" value="SuperSecret123" placeholder="Mot de passe" aria-label="Secret">
    <input id="hid" type="hidden" value="csrf_token_xyz" aria-label="Jeton caché">
    <input id="txt" type="text" value="Ce que l'utilisateur a tapé" placeholder="Rechercher ici" aria-label="Barre de recherche">
    <textarea id="ta" placeholder="Votre commentaire">Texte écrit dans textarea</textarea>
    <img id="img1" src="data:image/gif;base64,R0lGODlhAQABAIAAAAAAAP///yH5BAEAAAAALAAAAAABAAEAAAIBRAA7" alt="Vue de Paris" title="Photographie">
  </article>
  <script>
    window.__link1 = document.getElementById('link1');
    window.__link2 = document.getElementById('link2');
    window.__mark1 = document.getElementById('m1');
    window.__btn1 = document.getElementById('b1');
    window.__clicks = 0;
    window.__link1.addEventListener('click', (e) => { e.preventDefault(); window.__clicks++; });
    window.__link1.focus();
  </script>
</body>
</html>`);
  },

  '/csp-tt': (_req, res) => {
    res.writeHead(200, {
      'content-type': 'text/html; charset=utf-8',
      'content-security-policy':
          "default-src 'none'; require-trusted-types-for 'script'; trusted-types 'none'",
    });
    res.end(`<!doctype html>
<html lang="fr">
<head><meta charset="utf-8"><title>Page stricte</title></head>
<body>
  <p id="p-tt">Visitez <a id="tt-link" href="https://example.test/safe">notre site</a> maintenant.</p>
</body>
</html>`);
  },

  '/spa': (_req, res) => {
    res.writeHead(200, {'content-type': 'text/html; charset=utf-8'});
    res.end(`<!doctype html>
<html lang="fr">
<head><meta charset="utf-8"><title>Application dynamique</title></head>
<body>
  <main id="app">
    <p id="static">Texte initial fixe.</p>
    <p id="status">En cours de chargement...</p>
    <button id="btn" aria-label="Actualiser">Rafraîchir</button>
  </main>
</body>
</html>`);
  },

  '/huge': (_req, res) => {
    res.writeHead(200, {'content-type': 'text/html; charset=utf-8'});
    const parts = [
      '<!doctype html><html lang="fr"><head><meta charset="utf-8"><title>Grand document</title>',
      '<style>p { margin: 8px 0; height: 24px; line-height: 24px; }</style></head><body>',
      '<script>window.__longTasks = []; new PerformanceObserver(l => { for (const e of l.getEntries()) window.__longTasks.push(e.duration); }).observe({type: "longtask", buffered: true});</script>',
    ];
    for (let i = 0; i < 20000; i++) {
      parts.push(`<p id="p-${i}">Paragraphe numéro ${i} avec du texte français.</p>`);
    }
    parts.push('</body></html>');
    res.end(parts.join(''));
  },

  '/rtl': (_req, res) => {
    res.writeHead(200, {'content-type': 'text/html; charset=utf-8'});
    res.end(`<!doctype html>
<html lang="en">
<head><meta charset="utf-8"><title>Hello World</title></head>
<body>
  <p id="p-en">Welcome to our browser.</p>
  <p id="p-explicit" dir="ltr" lang="en">Explicit LTR paragraph.</p>
</body>
</html>`);
  },

  '/rtl-source': (_req, res) => {
    res.writeHead(200, {'content-type': 'text/html; charset=utf-8'});
    res.end(`<!doctype html>
<html lang="ar" dir="rtl">
<head><meta charset="utf-8"><title>مرحبا بالعالم</title></head>
<body>
  <p id="p-ar">مرحبا بكم في المتصفح.</p>
</body>
</html>`);
  },

  '/shadow': (_req, res) => {
    res.writeHead(200, {'content-type': 'text/html; charset=utf-8'});
    res.end(`<!doctype html>
<html lang="fr">
<head><meta charset="utf-8"><title>Racines fantômes</title></head>
<body>
  <p id="light-p">Texte principal.</p>
  <div id="open-host"></div>
  <div id="closed-host"></div>
  <script>
    const openHost = document.getElementById('open-host');
    const sr = openHost.attachShadow({mode: 'open'});
    sr.innerHTML = '<h2 id="sh-h2">Titre dans Shadow</h2><p id="sh-p">Bonjour <a id="sh-a" href="https://example.test/s">le lien</a> ici.</p><img id="sh-img" alt="Image fantôme" src="data:image/gif;base64,R0lGODlhAQABAIAAAAAAAP///yH5BAEAAAAALAAAAAABAAEAAAIBRAA7"><div id="nested-host"></div>';
    const nested = sr.getElementById('nested-host').attachShadow({mode: 'open'});
    nested.innerHTML = '<p id="nested-p">Texte imbriqué.</p>';
    const closedHost = document.getElementById('closed-host');
    const csr = closedHost.attachShadow({mode: 'closed'});
    csr.innerHTML = '<p>Fermé</p>';
  </script>
</body>
</html>`);
  },

  '/links': (_req, res) => {
    res.writeHead(200, {'content-type': 'text/html; charset=utf-8'});
    res.end(`<!doctype html>
<html lang="fr">
<head><meta charset="utf-8"><title>Liens</title></head>
<body>
  <p id="p-links">Finir avec <a id="l0" href="https://example.test/napoleon">Napoléon</a> au <a id="l1" href="https://example.test/champ">Champ-de-Mars</a> près de la <a id="l2" href="https://example.test/seine">Seine</a>.</p>
  <script>
    window.__links = ['l0', 'l1', 'l2'].map(id => document.getElementById(id));
    window.__clicked = [];
    for (const a of window.__links) {
      a.addEventListener('click', e => { e.preventDefault(); window.__clicked.push(a.id); });
    }
  </script>
</body>
</html>`);
  },

  '/nav-b': (_req, res) => {
    res.writeHead(200, {'content-type': 'text/html; charset=utf-8'});
    res.end(`<!doctype html>
<html lang="fr">
<head><meta charset="utf-8"><title>Page B</title></head>
<body><p id="pb">Bienvenue sur la deuxième page.</p></body>
</html>`);
  },

  '/bfcache-a': (_req, res) => {
    res.writeHead(200, {'content-type': 'text/html; charset=utf-8'});
    res.end(`<!doctype html>
<html lang="fr">
<head><meta charset="utf-8"><title>Bonjour BFCache</title></head>
<body>
  <h1 id="h1">La Tour Eiffel</h1>
  <p id="p1">La <b>Révolution française</b> en <a id="link1" href="https://example.test/fr">France</a>.</p>
  <p id="p2">Deuxième paragraphe visible.</p>
  <div style="height: 2400px"></div>
  <p id="p-below">Paragraphe plus bas après retour.</p>
  <script>
    window.__link1 = document.getElementById('link1');
    window.__bfEvents = [];
    window.addEventListener('pagehide', (e) => {
      window.__bfEvents.push({type: 'pagehide', isTrusted: e.isTrusted, persisted: e.persisted});
    });
    window.addEventListener('pageshow', (e) => {
      window.__bfEvents.push({type: 'pageshow', isTrusted: e.isTrusted, persisted: e.persisted});
      if (e.persisted && typeof window.__onBFCacheShow === 'function') {
        window.__onBFCacheShow();
      }
    });
  </script>
</body>
</html>`);
  },

  '/bfcache-inflight': (_req, res) => {
    res.writeHead(200, {'content-type': 'text/html; charset=utf-8'});
    res.end(`<!doctype html>
<html lang="fr">
<head><meta charset="utf-8"><title>Titre initial</title></head>
<body>
  <p id="p1">Premier bloc traduit.</p>
  <p id="p2">Deuxième bloc en vol.</p>
  <p id="p3">Troisième bloc en attente.</p>
  <script>
    window.__bfEvents = [];
    window.addEventListener('pagehide', (e) => {
      window.__bfEvents.push({type: 'pagehide', isTrusted: e.isTrusted, persisted: e.persisted});
    });
    window.addEventListener('pageshow', (e) => {
      window.__bfEvents.push({type: 'pageshow', isTrusted: e.isTrusted, persisted: e.persisted});
    });
  </script>
</body>
</html>`);
  },

  '/proof-html': (_req, res) => {
    res.writeHead(200, {'content-type': 'text/html; charset=utf-8'});
    // Exact French Wikipedia HTML examples 1-6 from PROOF.md plus skipped code/notranslate.
    res.end(`<!doctype html>
<html lang="fr">
<head><meta charset="utf-8"><title>Révolution française et Tour Eiffel</title></head>
<body>
  <p id="ex1">La <b>Révolution française</b> (1789-1799) est une période d'intenses bouleversements politiques et sociaux en <a href="https://fr.wikipedia.org/wiki/France">France</a> et dans ses <a href="https://fr.wikipedia.org/wiki/Premier_Empire_colonial_fran%C3%A7ais">colonies</a>, ainsi qu'en <a href="https://fr.wikipedia.org/wiki/Europe">Europe</a> à la fin du XVIII siècle.</p>
  <p id="ex2">Le <b>Système solaire</b> (avec <a href="https://fr.wikipedia.org/wiki/Capitale_et_majuscule">majuscule</a>), ou <b>système solaire</b> (sans majuscule), est le <a href="https://fr.wikipedia.org/wiki/Syst%C3%A8me_plan%C3%A9taire">système planétaire</a> du <a href="https://fr.wikipedia.org/wiki/Soleil">Soleil</a>, étoile autour de laquelle tourne la planète <a href="https://fr.wikipedia.org/wiki/Terre">Terre</a>.</p>
  <p id="ex3">La <b>tour Eiffel</b> [tuʁɛfɛl] est une <a href="https://fr.wikipedia.org/wiki/Tour_autoportante">tour autoportante</a> de <a href="https://fr.wikipedia.org/wiki/Puddlage">fer puddlé</a> de 330 m de hauteur (avec antennes) située à <a href="https://fr.wikipedia.org/wiki/Paris">Paris</a>, à l’extrémité nord-ouest du parc du <a href="https://fr.wikipedia.org/wiki/Champ-de-Mars_(Paris)">Champ-de-Mars</a> en bordure de la <a href="https://fr.wikipedia.org/wiki/Seine">Seine</a> dans le <a href="https://fr.wikipedia.org/wiki/7e_arrondissement_de_Paris">7 arrondissement</a>.</p>
  <p id="ex4">Traditionnellement, on la fait commencer à l'ouverture des <a href="https://fr.wikipedia.org/wiki/%C3%89tats_g%C3%A9n%C3%A9raux_de_1789">États généraux</a> le 5 mai 1789 et finir au <b><a href="https://fr.wikipedia.org/wiki/Coup_d%27%C3%89tat_du_18_Brumaire">coup d'État</a></b> de <a href="https://fr.wikipedia.org/wiki/Napol%C3%A9on_Ier">Napoléon Bonaparte</a> le 9 novembre 1799 (<a href="https://fr.wikipedia.org/wiki/18_brumaire">18</a> <a href="https://fr.wikipedia.org/wiki/Brumaire">brumaire</a> de l'<a href="https://fr.wikipedia.org/wiki/An_VIII">an VIII</a>).</p>
  <p id="ex5">Elle a créé des divisions immédiates et durables entre les partisans des idées révolutionnaires et les défenseurs de l'ordre ancien, ainsi qu’entre les <a href="https://fr.wikipedia.org/wiki/Anticl%C3%A9ricalisme">anticléricaux</a> et l'<b><a href="https://fr.wikipedia.org/wiki/%C3%89glise_catholique">Église catholique</a></b>.</p>
  <p id="ex6">La monarchie en dépit de la pression fiscale demeure respectueuse de ces corps intermédiaires jusqu'au coup de force du chancelier <a href="https://fr.wikipedia.org/wiki/Ren%C3%A9-Nicolas_de_Maupeou">Maupeou</a> qui rompt l'équilibre en <b><a href="https://fr.wikipedia.org/wiki/1771_en_France">1771</a></b>.</p>
  <p id="ex-skip">Utilisez <code>git diff</code> sur <span translate="no">Open Desktop</span>.</p>
  <script>
    window.__origLinks = Array.from(document.querySelectorAll('a'));
    window.__origHrefs = window.__origLinks.map(a => a.getAttribute('href'));
    window.__clickedCount = 0;
    for (const a of window.__origLinks) {
      a.addEventListener('click', e => { e.preventDefault(); window.__clickedCount++; });
    }
  </script>
</body>
</html>`);
  },

  '/engine-host': (_req, res) => {
    res.writeHead(200, {'content-type': 'text/html; charset=utf-8'});
    res.end(`<!doctype html>
<html><head><meta charset="utf-8"><title>Bergamot Test Host</title></head>
<body><script>
let worker = null;
let reqId = 1;
const pending = new Map();
window.initBergamot = async (pair) => {
  worker = new Worker('/engine-worker.js');
  worker.onmessage = ev => {
    const {id, ok, result, error} = ev.data;
    const p = pending.get(id);
    if (!p) return;
    pending.delete(id);
    ok ? p.resolve(result) : p.reject(new Error(error));
  };
  const call = (cmd, payload) => new Promise((resolve, reject) => {
    const id = reqId++;
    pending.set(id, {resolve, reject});
    worker.postMessage({id, cmd, payload});
  });
  await call('init', {});
  await call('load', {pair});
  window.translatePieces = (pieces, htmlMode) => call('translate', {pair, pieces, htmlMode});
  return true;
};
</script></body></html>`);
  },

  '/engine-worker.js': (_req, res) => {
    res.writeHead(200, {'content-type': 'text/javascript; charset=utf-8'});
    res.end(`
let service = null;
const models = new Map();
let wasmReady = null;
var Module = {
  locateFile: p => '/proof/engine/' + p,
  onRuntimeInitialized: () => { if (wasmReady) wasmReady(); },
};
function toAligned(buf, align) {
  const bytes = new Int8Array(buf);
  const mem = new Module.AlignedMemory(bytes.byteLength, align);
  mem.getByteArrayView().set(bytes);
  return mem;
}
self.onmessage = async ev => {
  const {id, cmd, payload} = ev.data;
  try {
    if (cmd === 'init') {
      await new Promise(resolve => { wasmReady = resolve; importScripts('/proof/engine/bergamot-translator-worker.js'); });
      self.postMessage({id, ok: true, result: true});
    } else if (cmd === 'load') {
      const pair = payload.pair;
      if (!service) service = new Module.BlockingService({cacheSize: 0});
      const base = '/proof/models/models-' + pair + '-base-memory';
      const [m, l, v] = await Promise.all([
        fetch(base + '/model.' + pair + '.intgemm.alphas.bin').then(r => r.arrayBuffer()),
        fetch(base + '/lex.50.50.' + pair + '.s2t.bin').then(r => r.arrayBuffer()),
        fetch(base + '/vocab.' + pair + '.spm').then(r => r.arrayBuffer()),
      ]);
      const am = toAligned(m, 256), al = toAligned(l, 64), av = toAligned(v, 64);
      const vl = new Module.AlignedMemoryList();
      vl.push_back(av);
      const cfg = 'beam-size: 1\\nnormalize: 1.0\\nword-penalty: 0\\nmax-length-break: 128\\nmini-batch-words: 1024\\nworkspace: 128\\nmax-length-factor: 2.0\\nskip-cost: true\\ncpu-threads: 0\\nquiet: true\\nquiet-translation: true\\nalignment: soft\\ngemm-precision: int8shiftAlphaAll\\n';
      const model = new Module.TranslationModel(cfg, am, al, vl, null);
      vl.delete(); am.delete(); al.delete(); av.delete();
      models.set(pair, model);
      self.postMessage({id, ok: true, result: true});
    } else if (cmd === 'translate') {
      const model = models.get(payload.pair);
      const input = new Module.VectorString();
      const opts = new Module.VectorResponseOptions();
      for (const s of payload.pieces) {
        input.push_back(s.trim() || ' ');
        opts.push_back({qualityScores: false, alignment: !!payload.htmlMode, html: !!payload.htmlMode});
      }
      const res = service.translate(model, input, opts);
      const out = [];
      for (let i = 0; i < res.size(); i++) {
        const r = res.get(i);
        out.push(r.getTranslatedText());
        r.delete();
      }
      res.delete(); opts.delete(); input.delete();
      self.postMessage({id, ok: true, result: out});
    }
  } catch (err) {
    self.postMessage({id, ok: false, error: String(err && err.stack ? err.stack : err)});
  }
};
`);
  },
};

async function run() {
  const server = await startFixtureServer(routes);
  const browser = await launchChrome();
  const results = [];

  async function runFlow(name, fn) {
    const t0 = performance.now();
    try {
      await fn();
      const ms = Math.round(performance.now() - t0);
      console.log(`PASS ${name} (${ms} ms)`);
      results.push({name, ok: true, ms});
    } catch (err) {
      const ms = Math.round(performance.now() - t0);
      console.error(`FAIL ${name} (${ms} ms):`, err);
      results.push({name, ok: false, ms, error: String(err)});
    }
  }

  // Each review case starts in a fresh document. Keep the same next() pending
  // across idle periods so a mutation cannot race a second consumer.
  async function living(name, html, exercise, mime = 'text/html', instrument = '') {
    await runFlow(name, async () => {
      const tab = await browser.newTab();
      try {
        await tab.navigate(`data:${mime};charset=utf-8,${encodeURIComponent(html)}`);
        const world = await tab.createIsolatedWorld();
        const worldEval = expr => tab.evalWorld(world, expr);
        if (instrument) await worldEval(instrument);
        const call = expr => worldEval('globalThis.__openTranslate.' + expr);
        await tab.evalWorld(world, pageScriptCode);
        let session = 0;
        let pending;
        async function start() {
          pending = null;
          const result = await call(`start({session:${++session},sourceLang:'fr',targetLang:'en'})`);
          assert.equal(result.ok, true);
        }
        async function pull(ms) {
          pending ??= call(`next(${session})`);
          const batch = await Promise.race([pending, sleep(ms).then(() => null)]);
          if (batch) {
            pending = null;
            assert.equal(batch.done, false);
          }
          return batch;
        }
        async function next() {
          const batch = await pull(1200);
          assert.ok(batch?.pieces.length, 'Expected a translation batch');
          return batch;
        }
        async function apply(batch, texts = fakeTranslate(batch.pieces)) {
          const pieces = batch.pieces.map(({id}, i) => ({id, text: texts[i]}));
          const result = await call(`apply(${JSON.stringify({
            session, batchId: batch.batchId, pieces,
          })})`);
          assert.equal(result.ok, true);
        }
        async function drain() {
          const sent = [];
          for (let batch = await next(); batch; batch = await pull(250)) {
            assert.ok(sent.length < 100, 'Translation did not settle');
            sent.push(...batch.pieces.map(p => p.text));
            await apply(batch);
          }
          return sent.join('\n');
        }
        await start();
        await exercise({
          main: tab.evalMain, start, next, apply, drain, pull, worldEval,
          gc: () => tab.send('HeapProfiler.collectGarbage'),
          stop: () => call(`stop(${session})`),
          revert: () => call(`revert(${session})`),
        });
        assert.deepEqual(tab.errors, []);
      } finally {
        await tab.close();
      }
    });
  }

  try {
    await living('move_into_editor_restores_subtree',
        '<div id="wrap"><section><p id="p">Bonjour</p></section></div>' +
        '<p id="q">Salut</p><div contenteditable><div id="box"></div></div>',
        async ({main, drain, revert}) => {
          await drain();
          assert.equal(await main('[p,q].every(n => n.textContent.includes("EN:"))'), true);
          await main('box.append(wrap, q)');
          assert.equal(await main('box.textContent'), 'BonjourSalut');
          await main("p.firstChild.appendData(' Marie')");
          await revert();
          assert.equal(await main('box.textContent'), 'Bonjour MarieSalut');
        });

    await living('slow_engine_busy_chat', '<div id="chat">Discussion</div>',
        async ({main, next, apply, pull, revert}) => {
          let batch = await next();
          // Empty child blocks change the snapshot without adding engine work.
          await main(`window.ticker = setInterval(() => {
            chat.append(document.createElement('p'));
          }, 40)`);
          let attempts = 0;
          try {
            while (batch && attempts < 8) {
              assert.equal(batch.pieces[0].text, 'Discussion');
              attempts++;
              await sleep(120);
              await apply(batch);
              batch = await pull(1500);
            }
          } finally {
            await main('clearInterval(ticker)');
          }
          assert.ok(attempts > 1 && !batch, 'Unbounded retries: ' + attempts);
          assert.equal(await main('chat.firstChild.data'), 'Discussion');
          const settled = await pull(4500);
          assert.equal(settled?.pieces[0].text, 'Discussion');
          await apply(settled);
          assert.match(await main('chat.firstChild.data'), /EN:/);
          await revert();
          assert.equal(await main('chat.firstChild.data'), 'Discussion');
        });

    // An emptied text that normalize() drops looks the same as one that the
    // page removed. The page wins, so nothing comes back without a merge.
    await living('page_removes_an_emptied_text',
        ['a', 'b', 'c', 'd', 'e', 'f'].map(id =>
            `<p id="${id}">Bonjour <b>monde</b> entier</p>`).join(''),
        async ({main, next, apply, revert}) => {
          const batch = await next();
          assert.equal(batch.pieces.length, 6);
          await apply(batch, batch.pieces.map(() => 'Hello <b i="0">world</b>'));
          assert.equal(await main('[a, b, c, d, e, f].every(x => x.lastChild.data === "")'), true);
          await main(`a.lastChild.remove(); b.lastChild.remove(); b.append(' entier');
              c.lastChild.replaceWith(' final'); d.append(' nouveau'); d.normalize();
              e.replaceChildren('Nouveau'); f.innerHTML = ''`);
          await revert();
          assert.deepEqual(await main('[a, b, c, d, e, f].map(x => x.innerHTML)'), [
            'Bonjour <b>monde</b>', 'Bonjour <b>monde</b> entier',
            'Bonjour <b>monde</b> final', 'Bonjour <b>monde</b> nouveau',
            'Nouveau', '',
          ]);
        });

    await living('normalize_merged_run_with_emptied_texts',
        '<p id="p">A</p><script>p.append(" la", " grande maison blanche", " du vieux village")</script>',
        async ({main, next, apply, revert}) => {
          const batch = await next();
          await apply(batch, batch.pieces.map(() => 'OK'));
          assert.equal(await main("p.firstChild.data === '' && p.textContent === 'OK'"), true);
          await main('p.normalize()');
          await revert();
          assert.equal(await main('p.textContent'), 'A la grande maison blanche du vieux village');
        });

    await living('move_into_skipped_shadow_roots',
        '<p id="a">Bonjour</p><p id="b">Bonjour</p><p id="c">Bonjour</p>' +
        '<div contenteditable><div id="x"></div></div><div id="y" translate="no"></div>' +
        '<div id="z" contenteditable></div><script>window.moved = [a, b, c];' +
        'x.attachShadow({mode: "open"}); y.attachShadow({mode: "open"});' +
        'window.closedRoot = z.attachShadow({mode: "closed"})</script>',
        async ({main, drain}) => {
          await drain();
          assert.equal(await main('moved.every(p => /EN:/.test(p.textContent))'), true);
          await main('x.shadowRoot.append(moved[0]); y.shadowRoot.append(moved[1]); closedRoot.append(moved[2])');
          await sleep(100);
          assert.deepEqual(await main('moved.map(p => p.textContent)'), ['Bonjour', 'Bonjour', 'Bonjour']);
        });

    await living('live04_hover_keeps_translation', '<p id="p">Bonjour</p>',
        async ({main, drain, pull}) => {
          await drain();
          await main("p.classList.add('hover')");
          assert.equal(await pull(300), null, 'Hover caused a new batch');
          assert.match(await main('p.textContent'), /EN:/);
        });

    await living('live05_quiet_route_resets_budget', '<title>Accueil</title>',
        async ({main, drain}) => {
          await drain();
          for (let route = 1; route <= 5; ++route) {
            if (route === 4) await sleep(3200);
            await main(`document.title = 'Route ${route}'`);
            assert.equal(await drain(), 'Route ' + route);
            assert.match(await main('document.title'), /EN:/);
          }
        });

    await living('live05_child_blocks_do_not_exhaust_parent',
        '<div id="chat">Discussion</div>', async ({main, drain}) => {
          await drain();
          for (let i = 0; i < 6; i++) {
            await main(`chat.append(Object.assign(document.createElement("p"),
                        {textContent:"Message ${i}"}))`);
            assert.equal(await drain(), 'Message ' + i);
          }
          assert.equal(await main(`[chat.firstChild, ...chat.children].filter(
              n => n.textContent.includes("EN:")).length`), 7);
        });

    for (const [key, disable] of [
      ['editor', 'box.contentEditable = "true"'],
      ['hidden', 'box.hidden = true'],
      ['translate', 'box.translate = false'],
      ['design_mode', 'document.designMode = "on"'],
    ]) {
      await living('live06_ancestor_' + key,
          '<section id="box"><div><p>Bonjour</p><p>Paris</p></div></section>',
          async ({main, drain}) => {
            await drain();
            assert.match(await main('box.textContent'), /EN:/);
            await main(disable);
            await main('new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)))');
            assert.equal(await main('box.textContent'), 'BonjourParis');
          });
    }

    await living('live11_detached_budget_and_gc',
        '<p>Bonjour</p><p>Paris</p>', async ({main, drain, next, gc, revert}) => {
          await drain();
          await main(`window.held = document.querySelector('p'); held.remove();
            window.gone = new WeakRef(document.querySelector('p')); gone.deref().remove();
            document.body.append(Object.assign(document.createElement('p'),
                {textContent: 'Nouveau'}))`);
          const batch = await next();
          await gc();
          await gc();
          assert.deepEqual([batch.totalPieces, await main('!gone.deref()')], [1, true]);
          await revert();
          assert.equal(await main('held.textContent'), 'Bonjour');
        });

    await living('live13_custom_element_callback',
        `<x-label title="Bonjour"></x-label><p id="p">Accueil</p>
         <script>customElements.define('x-label', class extends HTMLElement {
           static observedAttributes = ['title'];
           attributeChangedCallback(name, old, value) {
             if (value.includes('EN:')) p.firstChild.data = 'Mise à jour';
           }
         })</script>`,
        async ({main, next, apply, drain, revert}) => {
          const batch = await next();
          batch.pieces.sort((a, b) => a.text === 'Accueil' ? -1 : 1);
          await apply(batch);
          assert.match(await drain(), /Mise à jour/);
          assert.match(await main('p.textContent'), /EN:/);
          await revert();
          assert.equal(await main('p.textContent'), 'Mise à jour');
        });

    await living('live16_form_named_parent',
        '<form><button name="parentNode">Envoyer</button><input placeholder="Nom"></form>',
        async ({drain}) => assert.match(await drain(), /Envoyer/));

    await living('live16_named_dom_properties',
        `<img name="body"><form><p>Bonjour</p><input name="firstChild"><input name="localName">
          <input name="childNodes"><input name="ownerDocument"></form>`,
        async ({drain}) => assert.equal(await drain(), 'Bonjour'));

    await living('live17_nested_serialization',
        '<p>' + '<span>'.repeat(300) + 'Bonjour' + '</span>'.repeat(300) + '</p>',
        async ({main, drain, revert}) => {
          const sent = await drain();
          assert.ok(Buffer.byteLength(sent) <= 4096);
          assert.match(await main('document.querySelector("p").textContent'), /EN:/);
          await revert();
          assert.equal(await main('document.querySelector("p").textContent'), 'Bonjour');
        });

    await living('live18_normalized_run',
        `<p id="p">Bonjour </p><script>p.append('Marie', ' et Paul')</script>`,
        async ({main, drain, revert}) => {
          await drain();
          await main('p.normalize()');
          await revert();
          assert.deepEqual(await main('[p.childNodes.length,p.textContent]'),
                           [1, 'Bonjour Marie et Paul']);
        });

    // Count actual sibling visits in the isolated world. A timing threshold
    // would depend on CPU load and could miss a redundant fast traversal.
    await living('live19_incremental_scan',
        `<div id="list">Liste<p>Bonjour</p></div><script>
          for (let i = 0; i < 1000; ++i) list.append(document.createElement('hr'));
        </script>`,
        async ({main, drain, worldEval}) => {
          await drain();
          assert.ok(await worldEval('globalThis.visits') >= 1000);
          await worldEval('globalThis.visits = 0');
          await main(`list.prepend(Object.assign(document.createElement("p"),
                      {textContent:"Nouveau"}))`);
          const sent = await drain();
          assert.equal(await worldEval('globalThis.visits'), 0);
          assert.equal(sent, 'Nouveau');
        }, 'text/html', `globalThis.visits = 0;
          const sibling = Object.getOwnPropertyDescriptor(Node.prototype, 'nextSibling').get;
          Object.defineProperty(Node.prototype, 'nextSibling', {get() {
            if (this instanceof HTMLHRElement) globalThis.visits++;
            return sibling.call(this);
          }}); void 0`);

    await living('04_stale_price', '<p id="p">Vieux prix</p>',
        async ({main, next, apply, drain, revert}) => {
          const stale = await next();
          await main("p.firstChild.data = 'Nouveau prix'");
          await apply(stale);
          assert.equal(await main('p.textContent'), 'Nouveau prix');
          assert.equal(await drain(), 'Nouveau prix');
          assert.match(await main('p.textContent'), /EN:/);
          await revert();
          assert.equal(await main('p.textContent'), 'Nouveau prix');
        });

    await living('04_bounded_clock', '<p id="p">Heure zéro</p>',
        async ({main, next, apply, pull}) => {
          let batch = await next();
          let changes = 0;
          while (batch && changes < 10) {
            await main(`p.firstChild.data = 'Heure ${++changes}'`);
            await apply(batch);
            batch = await pull(350);
          }
          assert.ok(changes > 1 && !batch, 'Expected bounded retries');
          assert.equal(await main('p.textContent'), 'Heure ' + changes);
        });

    await living('05_retranslate_siblings', '<p id="p">Bonjour <b id="b">un</b></p>',
        async ({main, drain, revert}) => {
          await drain();
          assert.match(await main('p.textContent'), /EN:/);
          await main("b.firstChild.data = 'deux'");
          assert.equal(await drain(), 'Bonjour <b i="0">deux</b>');
          assert.match(await main('b.textContent'), /EN:/);
          await revert();
          assert.equal(await main('p.textContent'), 'Bonjour deux');
        });

    await living('06_changed_links',
        '<p id="p">Va <a id="a">ici</a> et <a id="b">là</a></p>',
        async ({main, next, apply, revert}) => {
          const stale = await next();
          await main(`window.field = document.createElement('input');
            field.value = 'saisie'; a.append(field); b.remove()`);
          await apply(stale);
          const state = '[field.parentNode === a, field.value, p.querySelectorAll("a").length, p.textContent]';
          const expected = [true, 'saisie', 1, 'Va ici et '];
          assert.deepEqual(await main(state), expected);
          await revert();
          assert.deepEqual(await main(state), expected);
        });

    await living('07_adjacent_text_and_comments',
        `<p id="p">Bonjour <span id="s">cher <!--marker-->ami</span></p>
         <script>window.marker=s.childNodes[1]; window.nameNode=document.createTextNode('Marie');
         p.append(document.createTextNode(' ici '), nameNode)</script>`,
        async ({main, drain, revert}) => {
          await drain();
          assert.match(await main('p.textContent'), /EN:/);
          assert.equal(await main('marker.parentNode === s'), true);
          assert.equal(await main("nameNode.data='Paul'; p.textContent.endsWith('Paul')"), true);
          await main('p.removeChild(nameNode); void 0');
          await revert();
          assert.equal(await main('p.textContent'), 'Bonjour cher ami ici ');
        });

    await living('08_eligibility_changes',
        '<p id="p">Note</p><p id="q">Texte</p><input id="i" placeholder="Secret">',
        async ({main, next, apply, revert}) => {
          const batch = await next();
          assert.equal(batch.pieces.length, 3);
          await main(`p.contentEditable='true'; p.focus(); p.firstChild.data='Saisie';
            q.translate=false; i.type='password'`);
          await apply(batch);
          const state = '[p.textContent, q.textContent, i.placeholder]';
          assert.deepEqual(await main(state), ['Saisie', 'Texte', 'Secret']);
          await revert();
          assert.deepEqual(await main(state), ['Saisie', 'Texte', 'Secret']);
        });

    await living('09_svg', `<div>Bonjour<svg><style>.prive{fill:red}</style>
        <script>window.prive=1</script></svg></div>`,
        async ({drain}) => assert.equal(await drain(), 'Bonjour'));

    await living('09_xhtml', `<html xmlns="http://www.w3.org/1999/xhtml"><body>
        <div>Bonjour<form><textarea>Brouillon</textarea><input type="password"
        placeholder="Secret"/><select><option>Rouge</option></select></form></div>
        </body></html>`, async ({drain}) => assert.equal(await drain(), 'Bonjour'),
        'application/xhtml+xml');

    await living('10_long_inline_utf8',
        `<p><span>${'漢字 et chocolat. '.repeat(350)}</span></p><p>Suite</p>`,
        async ({next, pull, apply}) => {
          const sent = [];
          for (let batch = await next(); batch; batch = await pull(250)) {
            for (const {text} of batch.pieces) {
              assert.ok(Buffer.byteLength(text) <= 4096, 'Oversized UTF-8 piece');
              sent.push(text);
            }
            await apply(batch);
          }
          assert.ok(sent.includes('Suite'));
          assert.ok(sent.length > 2);
        });

    await living('batch_character_budget', `<p>${'Bonjour '.repeat(65)}</p>`.repeat(8),
        async ({next, pull, apply}) => {
          let count = 0;
          for (let batch = await next(); batch; batch = await pull(250)) {
            const chars = batch.pieces.reduce((sum, p) => sum + p.text.length, 0);
            assert.ok(chars <= 1500 || batch.pieces.length === 1, String(chars));
            count += batch.pieces.length;
            await apply(batch);
          }
          assert.equal(count, 8);
        });

    await living('11_retry_after_stop', '<p id="p">Bonjour</p>',
        async ({stop, start, drain, revert, main}) => {
          await drain();
          await stop();
          await start();
          assert.equal(await drain(), 'Bonjour');
          assert.match(await main('p.textContent'), /EN:/);
          await revert();
          assert.equal(await main('p.textContent'), 'Bonjour');
        });

    await living('12_detached_at_revert', '<p id="p" title="Note">Bonjour</p>',
        async ({main, drain, revert}) => {
          await drain();
          assert.match(await main('p.textContent'), /EN:/);
          await main('window.saved=p; saved.remove()');
          await revert();
          assert.deepEqual(await main('[saved.isConnected,saved.textContent,saved.title]'),
                           [false, 'Bonjour', 'Note']);
        });

    for (const [name, action] of [
      ['14_untrusted_pagehide', "dispatchEvent(new Event('pagehide'))"],
      ['14_cleared_timers', `setInterval(() => {
        const last = setTimeout(() => {});
        for (let i = 1; i <= last; i++) clearTimeout(i);
      }, 5)`],
    ]) {
      await living(name, '<p>Bonjour</p>', async ({main, drain}) => {
        await drain();
        await main(`${action}; const q=document.createElement('p');
          q.textContent='Encore'; document.body.append(q)`);
        assert.equal(await drain(), 'Encore');
      });
    }

    await living('17_form_named_methods', `<form><input name="getAttribute">
        <input name="hasAttribute"><p>Bonjour</p></form>`,
        async ({drain}) => assert.equal(await drain(), 'Bonjour'));

    await living('18_hidden_inline', '<p>Bonjour<span hidden>Secret</span></p>',
        async ({drain}) => assert.equal(await drain(), 'Bonjour'));

    await living('06_reorder_and_keep_page_edits',
        '<p id="p"><b id="b">un</b><!--m--><a id="a" href="#">deux</a></p>',
        async ({main, next, apply, revert}) => {
          await main('window.marker = p.childNodes[1]; a.focus()');
          await apply(await next(), ['<a i="1">two</a> then <b i="0">one</b>']);
          assert.equal(await main('p.textContent'), 'two then one');
          assert.equal(await main('p.firstChild === a && document.activeElement === a'), true);
          await main(`window.gap = [...p.childNodes].find(n => n.nodeType === 3);
            gap.data = ' page '; b.firstChild.data = 'trois'`);
          await revert();
          assert.equal(await main('marker.parentNode === p && gap.parentNode === p'), true);
          assert.equal(await main('p.textContent'), 'trois page deux');
        });

    await living('12_detached_reordered_nodes',
        '<p id="p"><b>un</b> puis <a>deux</a></p>',
        async ({main, next, apply, revert}) => {
          const original = await main('p.innerHTML');
          await apply(await next(), ['<a i="1">two</a> then <b i="0">one</b>']);
          assert.equal(await main('p.textContent'), 'two then one');
          await main('window.saved = p; saved.remove()');
          await revert();
          assert.equal(await main('saved.innerHTML'), original);
        });

    await living('05_title_and_attribute',
        '<title>Accueil</title><p id="p" title="Note">Bonjour</p>',
        async ({main, drain, revert}) => {
          await main('window.t = document.querySelector("title").firstChild; void 0');
          await drain();
          assert.equal(await main('t.isConnected && t.data === document.title'), true);
          await main("t.data = 'Page'; p.title = 'Autre'");
          const sent = await drain();
          assert.match(sent, /Page/);
          assert.match(sent, /Autre/);
          assert.doesNotMatch(sent, /EN:/);
          await revert();
          assert.deepEqual(await main('[document.title,p.title,p.textContent]'),
                           ['Page', 'Autre', 'Bonjour']);
        });

    // 1. Rich HTML, sensitive input exclusion, focus/listeners, exact revert &
    //    revert after page changed other parts.
    await runFlow('rich_html_and_exact_revert', async () => {
      const tab = await browser.newTab();
      try {
        await tab.navigate(`${server.baseUrl}/rich`);
        const origHtml = await tab.evalMain('document.documentElement.outerHTML');
        const origTitle = await tab.evalMain('document.title');

        const world = await tab.createIsolatedWorld();
        await tab.evalWorld(world, pageScriptCode);

        // Must not leak into the main world.
        assert.equal(await tab.evalMain('typeof window.__openTranslate'), 'undefined');

        const startRes = await tab.evalWorld(
            world,
            `globalThis.__openTranslate.start(${JSON.stringify({
              session: 1,
              sourceLang: 'fr',
              targetLang: 'en',
              htmlMode: true,
            })})`);
        assert.equal(startRes.ok, true);

        const seenTexts = [];
        const {batches, pendingNext} = await pullAllAvailable(tab, world, 1, async pieces => {
          for (const p of pieces) {
            assert.ok(p.text.length <= 650, `Piece exceeded ~600 char cap: ${p.text.length}`);
            seenTexts.push(p.text);
          }
          return fakeTranslate(pieces);
        });
        assert.ok(batches.length >= 1);

        // Sensitive / user-typed data must NEVER be read or sent.
        const joined = seenTexts.join('\n');
        assert.ok(!joined.includes('SuperSecret123'), 'Password value leaked!');
        assert.ok(!joined.includes('Mot de passe'), 'Password placeholder leaked!');
        assert.ok(!joined.includes('csrf_token_xyz'), 'Hidden value leaked!');
        assert.ok(!joined.includes('Jeton caché'), 'Hidden aria-label leaked!');
        assert.ok(!joined.includes('utilisateur a tapé'), 'Input user value leaked!');
        assert.ok(!joined.includes('Texte écrit dans textarea'), 'Textarea user text leaked!');
        assert.ok(!joined.includes('Texte saisi utilisateur'), 'contenteditable leaked!');
        assert.ok(!joined.includes('git status'), '<code> text leaked!');
        assert.ok(!joined.includes('Open Desktop'), '[translate=no] leaked!');
        assert.ok(!joined.includes('Ne pas traduire'), '.notranslate leaked!');

        // Visible text, attributes, and title ARE translated.
        const state = await tab.evalMain(`(() => {
          const l1 = document.getElementById('link1');
          l1.click();
          return {
            title: document.title,
            h1: document.getElementById('h1').textContent,
            p1: document.getElementById('p1').textContent,
            code: document.getElementById('p1').querySelector('code').textContent,
            nt1: document.getElementById('nt1').textContent,
            nt2: document.getElementById('nt2').textContent,
            pre1: document.getElementById('pre1').textContent,
            ce1: document.getElementById('ce1').textContent,
            pwVal: document.getElementById('pw').value,
            pwPh: document.getElementById('pw').getAttribute('placeholder'),
            txtVal: document.getElementById('txt').value,
            txtPh: document.getElementById('txt').getAttribute('placeholder'),
            txtAria: document.getElementById('txt').getAttribute('aria-label'),
            taVal: document.getElementById('ta').value,
            taPh: document.getElementById('ta').getAttribute('placeholder'),
            imgAlt: document.getElementById('img1').getAttribute('alt'),
            imgTitle: document.getElementById('img1').getAttribute('title'),
            link1Title: l1.getAttribute('title'),
            sameLink1: l1 === window.__link1,
            sameLink2: document.getElementById('link2') === window.__link2,
            sameMark1: document.getElementById('m1') === window.__mark1,
            sameBtn1: document.getElementById('b1') === window.__btn1,
            mark1Text: document.getElementById('m1').textContent,
            btn1Text: document.getElementById('b1').textContent,
            pLong: document.getElementById('p-long').textContent,
            clicks: window.__clicks,
            focusedLink1: document.activeElement === window.__link1,
            lang: document.documentElement.getAttribute('lang'),
          };
        })()`);

        assert.ok(state.title.includes('[EN:'), 'title not translated');
        assert.ok(state.h1.includes('[EN:'), 'h1 not translated');
        assert.ok(state.p1.includes('[EN:'), 'p1 not translated');
        assert.equal(state.code, 'git status');
        assert.equal(state.nt1, 'Open Desktop');
        assert.equal(state.nt2, 'Ne pas traduire');
        assert.equal(state.pre1, 'const x = "Bonjour";');
        assert.equal(state.ce1, 'Texte saisi utilisateur');
        assert.equal(state.pwVal, 'SuperSecret123');
        assert.equal(state.pwPh, 'Mot de passe');
        assert.equal(state.txtVal, "Ce que l'utilisateur a tapé");
        assert.ok(state.txtPh.includes('[EN:'), 'text input placeholder not translated');
        assert.ok(state.txtAria.includes('[EN:'), 'text input aria-label not translated');
        assert.equal(state.taVal, 'Texte écrit dans textarea');
        assert.ok(state.taPh.includes('[EN:'), 'textarea placeholder not translated');
        assert.ok(state.imgAlt.includes('[EN:'), 'img alt not translated');
        assert.ok(state.imgTitle.includes('[EN:'), 'img title not translated');
        assert.ok(state.link1Title.includes('[EN:'), 'link title not translated');
        assert.equal(state.sameLink1, true, 'link1 element replaced!');
        assert.equal(state.sameLink2, true, 'link2 element replaced!');
        assert.equal(state.sameMark1, true, 'mark element replaced!');
        assert.equal(state.sameBtn1, true, 'button element replaced!');
        assert.ok(state.mark1Text.includes('[EN:'), 'mark text not translated');
        assert.ok(state.btn1Text.includes('[EN:'), 'button text not translated');
        assert.ok(state.pLong.includes('[EN:'), 'long paragraph not translated');
        assert.equal(state.clicks, 1, 'link1 click listener lost!');
        assert.equal(state.focusedLink1, true, 'focus on link1 lost!');
        assert.equal(state.lang, 'en');

        // Verify stop() settles pending next() cleanly while keeping DOM
        // translated, and a subsequent revert() still restores exact DOM.
        const stopRes = await tab.evalWorld(world, 'globalThis.__openTranslate.stop(1)');
        assert.equal(stopRes.ok, true);
        if (pendingNext) {
          const stoppedNext = await Promise.race([pendingNext, sleep(500).then(() => null)]);
          assert.ok(stoppedNext && stoppedNext.done === true, 'stop() must resolve pending next() with done:true');
        }
        assert.ok((await tab.evalMain("document.getElementById('h1').textContent")).includes('[EN:'));

        // Exact byte-for-byte revert.
        const revRes = await tab.evalWorld(world, 'globalThis.__openTranslate.revert(1)');
        assert.equal(revRes.ok, true);
        const revertedHtml = await tab.evalMain('document.documentElement.outerHTML');
        const revertedTitle = await tab.evalMain('document.title');
        assert.equal(revertedHtml, origHtml, 'Exact DOM revert mismatch');
        assert.equal(revertedTitle, origTitle, 'Exact title revert mismatch');
        assert.equal(await tab.evalMain('document.activeElement === window.__link1'), true);

        // Now translate again, mutate OTHER parts of the page, and revert.
        await tab.evalWorld(
            world,
            `globalThis.__openTranslate.start(${JSON.stringify({
              session: 2,
              sourceLang: 'fr',
              targetLang: 'en',
              htmlMode: true,
            })})`);
        await pullAllAvailable(tab, world, 2, async pieces => fakeTranslate(pieces));
        await tab.evalMain(`(() => {
          const extra = document.createElement('div');
          extra.id = 'page-added';
          extra.textContent = 'App-owned widget';
          document.body.appendChild(extra);
          document.getElementById('link1').setAttribute('data-app', 'keep');
          const badge = document.createElement('span');
          badge.id = 'live-badge';
          badge.textContent = '42';
          document.getElementById('p1').appendChild(badge);
        })()`);
        await tab.evalWorld(world, 'globalThis.__openTranslate.revert(2)');
        const afterPartialRevert = await tab.evalMain(`({
          h1: document.getElementById('h1').textContent,
          link1Text: document.getElementById('link1').textContent,
          link1Data: document.getElementById('link1').getAttribute('data-app'),
          extra: document.getElementById('page-added')?.textContent,
          badge: document.getElementById('live-badge')?.textContent,
          lang: document.documentElement.getAttribute('lang'),
        })`);
        assert.equal(afterPartialRevert.h1, 'La Tour Eiffel');
        assert.equal(afterPartialRevert.link1Text, 'France');
        assert.equal(afterPartialRevert.link1Data, 'keep');
        assert.equal(afterPartialRevert.extra, 'App-owned widget');
        assert.equal(afterPartialRevert.badge, '42');
        assert.equal(afterPartialRevert.lang, 'fr');
        assert.deepEqual(tab.errors, []);
      } finally {
        await tab.close();
      }
    });

    // 2. Strict CSP with Trusted Types + unknown tags become plain text.
    await runFlow('strict_csp_trusted_types', async () => {
      const tab = await browser.newTab();
      try {
        await tab.navigate(`${server.baseUrl}/csp-tt`);
        const world = await tab.createIsolatedWorld();
        await tab.evalWorld(world, pageScriptCode);

        const startRes = await tab.evalWorld(
            world,
            `globalThis.__openTranslate.start(${JSON.stringify({
              session: 1,
              sourceLang: 'fr',
              targetLang: 'en',
              htmlMode: true,
            })})`);
        assert.equal(startRes.ok, true);

        await pullAllAvailable(tab, world, 1, async pieces => {
          return pieces.map(p => {
            if (p.text.includes('<a i="0">')) {
              return 'Visit <a i="0">our site</a> <script>window.__xss=1</script><img src=x onerror=alert(1)> now.';
            }
            return 'Strict page';
          });
        });

        const check = await tab.evalMain(`({
          pText: document.getElementById('p-tt').textContent,
          linkText: document.getElementById('tt-link').textContent,
          linkHref: document.getElementById('tt-link').getAttribute('href'),
          scriptCount: document.querySelectorAll('script').length,
          imgCount: document.querySelectorAll('img').length,
          xss: window.__xss ?? null,
        })`);
        assert.equal(check.linkText, 'our site');
        assert.equal(check.linkHref, 'https://example.test/safe');
        assert.equal(check.scriptCount, 0, 'Unknown <script> tag must become text');
        assert.equal(check.imgCount, 0, 'Unknown <img> tag must become text');
        assert.equal(check.xss, null);
        assert.ok(check.pText.includes('<script>window.__xss=1</script>'));

        await tab.evalWorld(world, 'globalThis.__openTranslate.revert(1)');
        assert.equal(
            await tab.evalMain("document.getElementById('p-tt').textContent"),
            'Visitez notre site maintenant.');
        assert.deepEqual(tab.errors, []);
      } finally {
        await tab.close();
      }
    });

    // 3. Dynamic SPA page that adds and changes text without MutationObserver loops.
    await runFlow('dynamic_spa_mutations_no_loops', async () => {
      const tab = await browser.newTab();
      try {
        await tab.navigate(`${server.baseUrl}/spa`);
        const world = await tab.createIsolatedWorld();
        await tab.evalWorld(world, pageScriptCode);
        await tab.evalWorld(
            world,
            `globalThis.__openTranslate.start(${JSON.stringify({
              session: 1,
              sourceLang: 'fr',
              targetLang: 'en',
              htmlMode: true,
            })})`);

        const first = await pullAllAvailable(
            tab, world, 1, async pieces => fakeTranslate(pieces), {idleMs: 300});
        assert.ok(first.batches.length >= 1);
        // Wait 300ms: pending next() must NOT resolve spuriously (no self-loop).
        let looped = false;
        await Promise.race([
          first.pendingNext.then(() => {
            looped = true;
          }),
          sleep(300),
        ]);
        assert.equal(looped, false, 'MutationObserver self-triggered loop!');

        // App adds a new paragraph, edits an existing paragraph, updates aria-label.
        await tab.evalMain(`(() => {
          const p = document.createElement('p');
          p.id = 'added';
          p.textContent = 'Nouveau contenu arrivé.';
          document.getElementById('app').appendChild(p);
          document.getElementById('status').textContent = 'Opération terminée.';
          document.getElementById('btn').setAttribute('aria-label', 'Relancer');
        })()`);

        const nextBatch = await Promise.race([
          first.pendingNext,
          sleep(1000).then(() => null),
        ]);
        assert.ok(nextBatch && !nextBatch.done && nextBatch.pieces.length >= 1,
                  'Expected mutation batch');
        const out = fakeTranslate(nextBatch.pieces);
        await tab.evalWorld(
            world,
            `globalThis.__openTranslate.apply(${JSON.stringify({
              session: 1,
              batchId: nextBatch.batchId,
              pieces: nextBatch.pieces.map((p, i) => ({id: p.id, text: out[i]})),
            })})`);

        // Drain any remaining mutation batch (if split) and assert no further loop.
        const afterMut = await pullAllAvailable(
            tab, world, 1, async pieces => fakeTranslate(pieces), {idleMs: 350});
        const spaState = await tab.evalMain(`({
          added: document.getElementById('added').textContent,
          status: document.getElementById('status').textContent,
          aria: document.getElementById('btn').getAttribute('aria-label'),
        })`);
        assert.ok(spaState.added.includes('[EN:'));
        assert.ok(spaState.status.includes('[EN:'));
        assert.ok(spaState.aria.includes('[EN:'));

        let looped2 = false;
        if (afterMut.pendingNext) {
          await Promise.race([
            afterMut.pendingNext.then(() => {
              looped2 = true;
            }),
            sleep(300),
          ]);
        }
        assert.equal(looped2, false, 'Looped after SPA mutation apply!');

        // Revert: untouched #static reverts to original; app-updated #status
        // reverts to latest app text ('Opération terminée.'), not stale text.
        await tab.evalWorld(world, 'globalThis.__openTranslate.revert(1)');
        assert.equal(
            await tab.evalMain("document.getElementById('static').textContent"),
            'Texte initial fixe.');
        assert.equal(
            await tab.evalMain("document.getElementById('status').textContent"),
            'Opération terminée.');
        assert.equal(
            await tab.evalMain("document.getElementById('added').textContent"),
            'Nouveau contenu arrivé.');
        assert.deepEqual(tab.errors, []);
      } finally {
        await tab.close();
      }
    });

    // 4. 20,000 text nodes: main thread never blocked > 50 ms, visible first,
    //    lazy on scroll.
    await runFlow('twenty_thousand_nodes_budget_and_scroll', async () => {
      const tab = await browser.newTab();
      try {
        await tab.navigate(`${server.baseUrl}/huge`);
        const world = await tab.createIsolatedWorld();
        await tab.evalWorld(world, pageScriptCode);

        // Clear any load-time longtasks from parsing 20,000 HTML elements before
        // measuring translation work.
        await tab.evalMain('window.__longTasks = []');

        const tStart = performance.now();
        const startRes = await tab.evalWorld(
            world,
            `globalThis.__openTranslate.start(${JSON.stringify({
              session: 1,
              sourceLang: 'fr',
              targetLang: 'en',
              htmlMode: true,
            })})`);
        const startCallMs = performance.now() - tStart;
        assert.equal(startRes.ok, true);

        const initial = await pullAllAvailable(
            tab, world, 1, async pieces => fakeTranslate(pieces), {idleMs: 250});
        assert.ok(initial.batches.length >= 1);

        // Visible top paragraphs are translated; bottom paragraph #p-19999 is NOT yet.
        const beforeScroll = await tab.evalMain(`({
          p0: document.getElementById('p-0').textContent,
          p10: document.getElementById('p-10').textContent,
          pLast: document.getElementById('p-19999').textContent,
        })`);
        assert.ok(beforeScroll.p0.includes('[EN:'), 'Top paragraph not translated');
        assert.ok(beforeScroll.p10.includes('[EN:'), 'Visible paragraph not translated');
        assert.ok(!beforeScroll.pLast.includes('[EN:'),
                  'Off-screen bottom paragraph should wait for scroll');

        // Let background time-sliced scan finish observing remaining nodes, then
        // scroll to bottom and verify lazy translation triggers.
        await tab.evalMain('window.scrollTo(0, document.body.scrollHeight)');
        let bottomTranslated = false;
        let pending = initial.pendingNext;
        for (let step = 0; step < 30; step++) {
          const b = await Promise.race([
            pending ?? tab.evalWorld(world, 'globalThis.__openTranslate.next(1)'),
            sleep(1500).then(() => null),
          ]);
          pending = null;
          if (!b || b.done) break;
          const out = fakeTranslate(b.pieces);
          await tab.evalWorld(
              world,
              `globalThis.__openTranslate.apply(${JSON.stringify({
                session: 1,
                batchId: b.batchId,
                pieces: b.pieces.map((p, i) => ({id: p.id, text: out[i]})),
              })})`);
          const lastTxt = await tab.evalMain(
              "document.getElementById('p-19999').textContent");
          if (lastTxt.includes('[EN:')) {
            bottomTranslated = true;
            break;
          }
        }
        assert.equal(bottomTranslated, true, 'Bottom node did not translate on scroll');

        await tab.evalWorld(world, 'globalThis.__openTranslate.revert(1)');
        const longTasks = await tab.evalMain('window.__longTasks.slice()');
        const maxLongTask = longTasks.length ? Math.max(...longTasks) : 0;
        assert.equal(
            longTasks.length,
            0,
            `Main thread blocked > 50 ms (longTasks=${JSON.stringify(longTasks)}, max=${maxLongTask}ms, startCallMs=${Math.round(startCallMs)}ms)`,
        );
        assert.deepEqual(tab.errors, []);
      } finally {
        await tab.close();
      }
    });

    // 5. Right-to-left (Arabic & Hebrew, plus RTL -> LTR) and restore on revert.
    await runFlow('right_to_left_lang_and_dir', async () => {
      const tab = await browser.newTab();
      try {
        for (const lang of ['ar', 'he']) {
          await tab.navigate(`${server.baseUrl}/rtl`);
          const world = await tab.createIsolatedWorld();
          await tab.evalWorld(world, pageScriptCode);
          await tab.evalWorld(
              world,
              `globalThis.__openTranslate.start(${JSON.stringify({
                session: 1,
                sourceLang: 'en',
                targetLang: lang,
                htmlMode: true,
              })})`);
          await pullAllAvailable(tab, world, 1, async pieces =>
              pieces.map(() => (lang === 'ar' ? 'مرحبا بالعالم' : 'שלום עולם')));

          const rtlState = await tab.evalMain(`({
            htmlLang: document.documentElement.getAttribute('lang'),
            htmlDir: document.documentElement.getAttribute('dir'),
            pExplicitDir: document.getElementById('p-explicit').getAttribute('dir'),
            pExplicitLang: document.getElementById('p-explicit').getAttribute('lang'),
          })`);
          assert.equal(rtlState.htmlLang, lang);
          assert.equal(rtlState.htmlDir, 'rtl');
          assert.equal(rtlState.pExplicitDir, 'rtl');
          assert.equal(rtlState.pExplicitLang, lang);

          await tab.evalWorld(world, 'globalThis.__openTranslate.revert(1)');
          const restored = await tab.evalMain(`({
            htmlLang: document.documentElement.getAttribute('lang'),
            htmlDir: document.documentElement.getAttribute('dir'),
            pExplicitDir: document.getElementById('p-explicit').getAttribute('dir'),
            pExplicitLang: document.getElementById('p-explicit').getAttribute('lang'),
          })`);
          assert.equal(restored.htmlLang, 'en');
          assert.equal(restored.htmlDir, null);
          assert.equal(restored.pExplicitDir, 'ltr');
          assert.equal(restored.pExplicitLang, 'en');
        }

        // RTL Arabic source -> LTR English target -> revert back to RTL Arabic.
        await tab.navigate(`${server.baseUrl}/rtl-source`);
        const world = await tab.createIsolatedWorld();
        await tab.evalWorld(world, pageScriptCode);
        await tab.evalWorld(
            world,
            `globalThis.__openTranslate.start(${JSON.stringify({
              session: 1,
              sourceLang: 'ar',
              targetLang: 'en',
              htmlMode: true,
            })})`);
        await pullAllAvailable(tab, world, 1, async pieces =>
            pieces.map(() => 'Hello browser'));
        assert.equal(await tab.evalMain("document.documentElement.getAttribute('dir')"), 'ltr');
        assert.equal(await tab.evalMain("document.documentElement.getAttribute('lang')"), 'en');
        await tab.evalWorld(world, 'globalThis.__openTranslate.revert(1)');
        assert.equal(await tab.evalMain("document.documentElement.getAttribute('dir')"), 'rtl');
        assert.equal(await tab.evalMain("document.documentElement.getAttribute('lang')"), 'ar');
        assert.deepEqual(tab.errors, []);
      } finally {
        await tab.close();
      }
    });

    // 6. Open shadow roots (including nested shadow roots and dynamic shadow mutations).
    await runFlow('open_shadow_roots', async () => {
      const tab = await browser.newTab();
      try {
        await tab.navigate(`${server.baseUrl}/shadow`);
        const world = await tab.createIsolatedWorld();
        await tab.evalWorld(world, pageScriptCode);
        await tab.evalWorld(
            world,
            `globalThis.__openTranslate.start(${JSON.stringify({
              session: 1,
              sourceLang: 'fr',
              targetLang: 'en',
              htmlMode: true,
            })})`);
        const res = await pullAllAvailable(
            tab, world, 1, async pieces => fakeTranslate(pieces));

        const sh = await tab.evalMain(`(() => {
          const sr = document.getElementById('open-host').shadowRoot;
          const nsr = sr.getElementById('nested-host').shadowRoot;
          return {
            h2: sr.getElementById('sh-h2').textContent,
            p: sr.getElementById('sh-p').textContent,
            aHref: sr.getElementById('sh-a').getAttribute('href'),
            imgAlt: sr.getElementById('sh-img').getAttribute('alt'),
            nested: nsr.getElementById('nested-p').textContent,
          };
        })()`);
        assert.ok(sh.h2.includes('[EN:'));
        assert.ok(sh.p.includes('[EN:'));
        assert.equal(sh.aHref, 'https://example.test/s');
        assert.ok(sh.imgAlt.includes('[EN:'));
        assert.ok(sh.nested.includes('[EN:'));

        // Dynamically add a paragraph inside the open shadow root.
        await tab.evalMain(`(() => {
          const sr = document.getElementById('open-host').shadowRoot;
          const p = document.createElement('p');
          p.id = 'sh-dyn';
          p.textContent = 'Ajouté dans le shadow.';
          sr.appendChild(p);
        })()`);
        const dynBatch = await Promise.race([
          res.pendingNext,
          sleep(1000).then(() => null),
        ]);
        assert.ok(dynBatch && !dynBatch.done && dynBatch.pieces.length >= 1);
        const dynOut = fakeTranslate(dynBatch.pieces);
        await tab.evalWorld(
            world,
            `globalThis.__openTranslate.apply(${JSON.stringify({
              session: 1,
              batchId: dynBatch.batchId,
              pieces: dynBatch.pieces.map((p, i) => ({id: p.id, text: dynOut[i]})),
            })})`);
        assert.ok(
            (await tab.evalMain(
                "document.getElementById('open-host').shadowRoot.getElementById('sh-dyn').textContent"))
                .includes('[EN:'));

        await tab.evalWorld(world, 'globalThis.__openTranslate.revert(1)');
        assert.equal(
            await tab.evalMain(
                "document.getElementById('open-host').shadowRoot.getElementById('sh-h2').textContent"),
            'Titre dans Shadow');
        assert.equal(
            await tab.evalMain(
                "document.getElementById('open-host').shadowRoot.getElementById('nested-host').shadowRoot.getElementById('nested-p').textContent"),
            'Texte imbriqué.');
        assert.deepEqual(tab.errors, []);
      } finally {
        await tab.close();
      }
    });

    // 7. Duplicate, empty, and completely lost links.
    await runFlow('duplicate_empty_and_lost_links', async () => {
      const tab = await browser.newTab();
      try {
        await tab.navigate(`${server.baseUrl}/links`);
        const origHtml = await tab.evalMain("document.getElementById('p-links').outerHTML");
        const world = await tab.createIsolatedWorld();
        await tab.evalWorld(world, pageScriptCode);
        await tab.evalWorld(
            world,
            `globalThis.__openTranslate.start(${JSON.stringify({
              session: 1,
              sourceLang: 'fr',
              targetLang: 'en',
              htmlMode: true,
            })})`);

        await pullAllAvailable(tab, world, 1, async pieces => {
          return pieces.map(p => {
            if (p.text.includes('<a i="0">')) {
              // l0 duplicated ("the" + "Napoleon Bonaparte"),
              // l1 returned empty (<a i="1"></a>),
              // l2 omitted completely!
              return 'End with <a i="0">the</a> <a i="0">Napoleon Bonaparte</a> at <a i="1"></a>park near the river.';
            }
            return 'Links';
          });
        });

        const check = await tab.evalMain(`(() => {
          const p = document.getElementById('p-links');
          const anchors = Array.from(p.querySelectorAll('a'));
          for (const a of anchors) a.click();
          return {
            count: anchors.length,
            sameAll: window.__links.every(orig => anchors.filter(a => a === orig).length === 1),
            l0Text: document.getElementById('l0').textContent,
            l1Text: document.getElementById('l1').textContent,
            l2Text: document.getElementById('l2').textContent,
            fullText: p.textContent,
            clicked: window.__clicked.slice().sort(),
          };
        })()`);

        assert.equal(check.count, 3, 'Must keep all 3 original links once');
        assert.equal(check.sameAll, true, 'Original link elements must be reused once each');
        assert.equal(check.l0Text, 'Napoleon Bonaparte', 'Should pick best duplicate occurrence');
        assert.ok(check.fullText.includes('End with the Napoleon Bonaparte'),
                  'Duplicate text "the" should stay as plain text');
        assert.ok(check.l1Text.trim().length > 0, 'Empty link must recover clickable text');
        assert.ok(check.l2Text.trim().length > 0, 'Omitted link must not be lost');
        assert.deepEqual(check.clicked, ['l0', 'l1', 'l2'], 'All link listeners must survive');

        await tab.evalWorld(world, 'globalThis.__openTranslate.revert(1)');
        assert.equal(
            await tab.evalMain("document.getElementById('p-links').outerHTML"),
            origHtml);
        assert.deepEqual(tab.errors, []);
      } finally {
        await tab.close();
      }
    });

    // 8. Navigation while next() is waiting ends cleanly.
    await runFlow('navigation_while_next_waits', async () => {
      const tab = await browser.newTab();
      try {
        await tab.navigate(`${server.baseUrl}/spa`);
        const world1 = await tab.createIsolatedWorld();
        await tab.evalWorld(world1, pageScriptCode);
        await tab.evalWorld(
            world1,
            `globalThis.__openTranslate.start(${JSON.stringify({
              session: 1,
              sourceLang: 'fr',
              targetLang: 'en',
              htmlMode: true,
            })})`);
        const first = await pullAllAvailable(
            tab, world1, 1, async pieces => fakeTranslate(pieces), {idleMs: 250});
        assert.ok(first.pendingNext, 'Expected a waiting next() promise');

        // Navigate away while next() is waiting.
        let settled = false;
        let outcome = null;
        const settledP = first.pendingNext.then(
            val => {
              settled = true;
              outcome = {resolved: val};
            },
            err => {
              settled = true;
              outcome = {rejected: String(err)};
            },
        );
        await tab.navigate(`${server.baseUrl}/nav-b`);
        await Promise.race([settledP, sleep(1000)]);
        assert.equal(settled, true, 'Waiting next() hung across navigation!');
        // Either resolved cleanly with {done: true} via pagehide or execution
        // context destroyed cleanly on cross-document navigation.
        if (outcome.resolved) {
          assert.equal(outcome.resolved.done, true);
        }

        // Fresh translation on Page B works cleanly.
        const world2 = await tab.createIsolatedWorld();
        await tab.evalWorld(world2, pageScriptCode);
        const startB = await tab.evalWorld(
            world2,
            `globalThis.__openTranslate.start(${JSON.stringify({
              session: 2,
              sourceLang: 'fr',
              targetLang: 'en',
              htmlMode: true,
            })})`);
        assert.equal(startB.ok, true);
        await pullAllAvailable(tab, world2, 2, async pieces => fakeTranslate(pieces));
        assert.ok((await tab.evalMain("document.getElementById('pb').textContent")).includes('[EN:'));
        assert.deepEqual(tab.errors, []);
      } finally {
        await tab.close();
      }
    });

    // 9. Real Bergamot WASM engine from the proof folder on PROOF.md HTML examples.
    await runFlow('real_bergamot_engine_html_and_revert', async () => {
      const engineFile = join(
          kProofDir, 'engine-browsermt-0.4.5-321be8a/bergamot-translator-worker.wasm');
      const modelFile = join(
          kProofDir, 'models-fren-base-memory/model.fren.intgemm.alphas.bin');
      assert.ok(existsSync(engineFile) && existsSync(modelFile),
                'Proof engine/models missing at ' + kProofDir);

      const engineTab = await browser.newTab();
      const pageTab = await browser.newTab();
      try {
        await engineTab.navigate(`${server.baseUrl}/engine-host`);
        await engineTab.evalMain("window.initBergamot('fren')");

        await pageTab.navigate(`${server.baseUrl}/proof-html`);
        const origHtml = await pageTab.evalMain('document.documentElement.outerHTML');
        const origTitle = await pageTab.evalMain('document.title');

        const world = await pageTab.createIsolatedWorld();
        await pageTab.evalWorld(world, pageScriptCode);
        const startRes = await pageTab.evalWorld(
            world,
            `globalThis.__openTranslate.start(${JSON.stringify({
              session: 1,
              sourceLang: 'fr',
              targetLang: 'en',
              htmlMode: true,
            })})`);
        assert.equal(startRes.ok, true);

        await pullAllAvailable(pageTab, world, 1, async (pieces, htmlMode) => {
          const texts = pieces.map(p => p.text);
          return await engineTab.evalMain(
              `window.translatePieces(${JSON.stringify(texts)}, ${JSON.stringify(htmlMode)})`);
        }, {idleMs: 350});

        const check = await pageTab.evalMain(`(() => {
          const allLinks = Array.from(document.querySelectorAll('a'));
          for (const a of allLinks) a.click();
          return {
            title: document.title,
            ex1: document.getElementById('ex1').textContent,
            ex3: document.getElementById('ex3').textContent,
            ex4: document.getElementById('ex4').textContent,
            ex5: document.getElementById('ex5').textContent,
            skipCode: document.querySelector('#ex-skip code').textContent,
            skipNt: document.querySelector('#ex-skip [translate="no"]').textContent,
            origLinkCount: window.__origLinks.length,
            curLinkCount: allLinks.length,
            everyOrigKeptOnce: window.__origLinks.every(
                orig => allLinks.filter(a => a === orig).length === 1),
            everyLinkNonEmpty: window.__origLinks.every(
                orig => orig.textContent.trim().length > 0),
            everyHrefIntact: window.__origLinks.every(
                (orig, idx) => orig.getAttribute('href') === window.__origHrefs[idx]),
            clickedCount: window.__clickedCount,
          };
        })()`);

        assert.ok(/Revolution/i.test(check.ex1), `ex1 not translated: ${check.ex1}`);
        assert.ok(/Eiffel Tower/i.test(check.ex3), `ex3 not translated: ${check.ex3}`);
        assert.ok(/Napoleon Bonaparte/i.test(check.ex4), `ex4 not translated: ${check.ex4}`);
        assert.ok(/Catholic Church/i.test(check.ex5), `ex5 not translated: ${check.ex5}`);
        assert.equal(check.skipCode, 'git diff');
        assert.equal(check.skipNt, 'Open Desktop');
        assert.equal(check.curLinkCount, check.origLinkCount, 'Link count changed!');
        assert.equal(check.everyOrigKeptOnce, true, 'Original link element lost or duplicated!');
        assert.equal(check.everyLinkNonEmpty, true, 'A link became empty after Bergamot drift!');
        assert.equal(check.everyHrefIntact, true, 'A link href changed!');
        assert.equal(check.clickedCount, check.origLinkCount, 'Link click listener lost!');

        await pageTab.evalWorld(world, 'globalThis.__openTranslate.revert(1)');
        assert.equal(
            await pageTab.evalMain('document.documentElement.outerHTML'),
            origHtml,
            'Exact revert after real Bergamot translation failed');
        assert.equal(await pageTab.evalMain('document.title'), origTitle);
        assert.deepEqual(pageTab.errors, []);
        assert.deepEqual(engineTab.errors, []);
      } finally {
        await pageTab.close();
        await engineTab.close();
      }
    });

    // Helper: navigate back to the previous history entry and wait for real
    // BFCache restoration (trusted pagehide/pageshow with persisted === true).
    async function navigateBackFromBFCache(tab, expectedUrl) {
      const {currentIndex, entries} = await tab.send('Page.getNavigationHistory');
      assert.ok(currentIndex >= 1, 'Expected at least 1 prior history entry');
      const prevEntry = entries[currentIndex - 1];
      assert.equal(prevEntry.url, expectedUrl);

      await tab.send('Page.navigateToHistoryEntry', {entryId: prevEntry.id});
      // Wait for pageshow(persisted: true) to fire on the restored document.
      const deadline = performance.now() + 5000;
      let events = [];
      while (performance.now() < deadline) {
        events = await tab.evalMain('window.__bfEvents ? window.__bfEvents.slice() : []')
            .catch(() => []);
        if (events.some(e => e.type === 'pageshow' && e.isTrusted && e.persisted)) {
          break;
        }
        await sleep(25);
      }
      const pagehide = events.find(e => e.type === 'pagehide' && e.isTrusted && e.persisted);
      const pageshow = events.find(e => e.type === 'pageshow' && e.isTrusted && e.persisted);
      assert.ok(pagehide, `Expected trusted persisted pagehide, got ${JSON.stringify(events)}`);
      assert.ok(pageshow, `Expected trusted persisted pageshow, got ${JSON.stringify(events)}`);
      const restoredWorld = await tab.createIsolatedWorld();
      assert.equal(
          await tab.evalWorld(restoredWorld, 'Boolean(globalThis.__openTranslate)'),
          true,
          'Isolated world script must survive BFCache restoration without re-injection');
      return restoredWorld;
    }

    // 10. (a) BFCache Back + resume: true never flashes original text on
    //     already-translated blocks and re-attaches observers.
    await runFlow('bfcache_resume_no_flash', async () => {
      const tab = await browser.newTab();
      try {
        const urlA = `${server.baseUrl}/bfcache-a`;
        await tab.navigate(urlA);
        const world1 = await tab.createIsolatedWorld();
        await tab.evalWorld(world1, pageScriptCode);
        const start1 = await tab.evalWorld(
            world1,
            `globalThis.__openTranslate.start(${JSON.stringify({
              session: 1,
              sourceLang: 'fr',
              targetLang: 'en',
              htmlMode: true,
            })})`);
        assert.equal(start1.ok, true);

        const initial = await pullAllAvailable(
            tab, world1, 1, async pieces => fakeTranslate(pieces), {idleMs: 250});
        assert.ok(initial.batches.length >= 1);
        assert.ok((await tab.evalMain("document.getElementById('h1').textContent")).includes('[EN:'));
        assert.ok((await tab.evalMain("document.getElementById('p1').textContent")).includes('[EN:'));
        assert.ok((await tab.evalMain("document.getElementById('p2').textContent")).includes('[EN:'));
        assert.ok(!(await tab.evalMain("document.getElementById('p-below').textContent")).includes('[EN:'));

        // Install both a MutationObserver and a per-frame rAF sampler on the
        // translated blocks BEFORE leaving the page for BFCache.
        await tab.evalMain(`(() => {
          const watched = ['h1', 'p1', 'p2'].map(id => document.getElementById(id));
          window.__flashMutations = [];
          window.__flashFrames = [];
          window.__watchActive = true;
          const origFragments = ['La Tour Eiffel', 'Révolution française', 'Deuxième paragraphe visible'];
          const checkOriginal = (text) => origFragments.some(f => text.includes(f) && !text.includes('[EN:'));
          window.__flashObs = new MutationObserver((records) => {
            for (const r of records) {
              const target = r.target.nodeType === 3 ? r.target.parentElement : r.target;
              const txt = target ? target.textContent : '';
              window.__flashMutations.push({type: r.type, text: txt, flashedOriginal: checkOriginal(txt)});
            }
          });
          for (const el of watched) {
            window.__flashObs.observe(el, {
              subtree: true,
              childList: true,
              characterData: true,
              characterDataOldValue: true,
            });
          }
          const sampleFrame = () => {
            if (!window.__watchActive) return;
            for (const el of watched) {
              if (checkOriginal(el.textContent)) {
                window.__flashFrames.push({id: el.id, text: el.textContent});
              }
            }
            requestAnimationFrame(sampleFrame);
          };
          requestAnimationFrame(sampleFrame);
        })()`);

        // Real navigation to Page B puts Page A in BFCache and fires trusted pagehide.
        const pendingBeforeNav = initial.pendingNext;
        await tab.navigate(`${server.baseUrl}/nav-b`);
        if (pendingBeforeNav) {
          const settled = await Promise.race([
            pendingBeforeNav.then(v => ({ok: true, v}), e => ({ok: false, e})),
            sleep(1000).then(() => null),
          ]);
          assert.ok(settled, 'Waiting next() must settle on BFCache pagehide');
          if (settled.ok) {
            assert.equal(settled.v.done, true);
          }
        }

        // Real Back restores Page A from BFCache (trusted pageshow, persisted: true).
        const world2 = await navigateBackFromBFCache(tab, urlA);

        // Resume translation without reverting translated blocks.
        const start2 = await tab.evalWorld(
            world2,
            `globalThis.__openTranslate.start(${JSON.stringify({
              session: 2,
              sourceLang: 'fr',
              targetLang: 'en',
              htmlMode: true,
              resume: true,
            })})`);
        assert.equal(start2.ok, true);

        const resumed = await pullAllAvailable(
            tab, world2, 2, async pieces => fakeTranslate(pieces), {idleMs: 250});
        // Wait several animation frames so rAF sampler and MutationObserver flush.
        await tab.evalMain('new Promise(r => requestAnimationFrame(() => requestAnimationFrame(() => requestAnimationFrame(r))))');

        const flashReport = await tab.evalMain(`(() => {
          window.__watchActive = false;
          window.__flashObs.disconnect();
          return {
            mutations: window.__flashMutations,
            frames: window.__flashFrames,
            h1: document.getElementById('h1').textContent,
            p1: document.getElementById('p1').textContent,
            p2: document.getElementById('p2').textContent,
            sameLink1: document.getElementById('link1') === window.__link1,
          };
        })()`);

        assert.deepEqual(
            flashReport.mutations,
            [],
            `Translated blocks mutated during resume: ${JSON.stringify(flashReport.mutations)}`);
        assert.deepEqual(
            flashReport.frames,
            [],
            `Original text flashed in a frame during resume: ${JSON.stringify(flashReport.frames)}`);
        assert.equal(resumed.batches.length, 0, 'Already-translated visible blocks must not re-translate');
        assert.ok(flashReport.h1.includes('[EN:'));
        assert.ok(flashReport.p1.includes('[EN:'));
        assert.ok(flashReport.p2.includes('[EN:'));
        assert.equal(flashReport.sameLink1, true, 'Original link node must survive BFCache resume');

        // Verify IntersectionObserver was re-attached: scrolling translates #p-below.
        await tab.evalMain('window.scrollTo(0, document.body.scrollHeight)');
        const scrollBatch = await Promise.race([
          resumed.pendingNext ?? tab.evalWorld(world2, 'globalThis.__openTranslate.next(2)'),
          sleep(1500).then(() => null),
        ]);
        assert.ok(scrollBatch && !scrollBatch.done && scrollBatch.pieces.length >= 1,
                  'Below-the-fold block must translate on scroll after resume');
        const scrollOut = fakeTranslate(scrollBatch.pieces);
        await tab.evalWorld(
            world2,
            `globalThis.__openTranslate.apply(${JSON.stringify({
              session: 2,
              batchId: scrollBatch.batchId,
              pieces: scrollBatch.pieces.map((p, i) => ({id: p.id, text: scrollOut[i]})),
            })})`);
        assert.ok((await tab.evalMain("document.getElementById('p-below').textContent")).includes('[EN:'));

        // Verify MutationObserver was re-attached: dynamically added block translates.
        const mutNext = tab.evalWorld(world2, 'globalThis.__openTranslate.next(2)');
        await tab.evalMain(`(() => {
          const p = document.createElement('p');
          p.id = 'p-dyn';
          p.textContent = 'Ajouté après retour.';
          document.body.appendChild(p);
        })()`);
        const dynBatch = await Promise.race([mutNext, sleep(1500).then(() => null)]);
        assert.ok(dynBatch && !dynBatch.done && dynBatch.pieces.length >= 1,
                  'Dynamic block must translate after resume');
        const dynOut = fakeTranslate(dynBatch.pieces);
        await tab.evalWorld(
            world2,
            `globalThis.__openTranslate.apply(${JSON.stringify({
              session: 2,
              batchId: dynBatch.batchId,
              pieces: dynBatch.pieces.map((p, i) => ({id: p.id, text: dynOut[i]})),
            })})`);
        assert.ok((await tab.evalMain("document.getElementById('p-dyn').textContent")).includes('[EN:'));
        assert.deepEqual(tab.errors, []);
      } finally {
        await tab.close();
      }
    });

    // 11. (b) A block that was in flight (and a queued block) when pagehide
    //     stopped the session gets translated after resume, while already-
    //     translated blocks stay untouched.
    await runFlow('bfcache_resume_in_flight_block', async () => {
      const tab = await browser.newTab();
      try {
        const urlInFlight = `${server.baseUrl}/bfcache-inflight`;
        await tab.navigate(urlInFlight);
        const world1 = await tab.createIsolatedWorld();
        await tab.evalWorld(world1, pageScriptCode);

        const start1 = await tab.evalWorld(
            world1,
            `globalThis.__openTranslate.start(${JSON.stringify({
              session: 1,
              sourceLang: 'fr',
              targetLang: 'en',
              htmlMode: true,
              maxBatch: 1,
            })})`);
        assert.equal(start1.ok, true);

        // Apply <title> and #p1, then pull #p2 and leave #p2 UNAPPLIED (in flight)
        // while #p3 stays queued in readyQueue.
        let p1Translated = false;
        let inFlightText = null;
        for (let i = 0; i < 6; i++) {
          const b = await tab.evalWorld(world1, 'globalThis.__openTranslate.next(1)');
          assert.equal(b.done, false);
          assert.equal(b.pieces.length, 1);
          const txt = b.pieces[0].text;
          if (txt.includes('Deuxième bloc en vol')) {
            inFlightText = txt;
            // Intentionally DO NOT apply this batch: it stays in flight across pagehide.
            break;
          }
          const out = fakeTranslate(b.pieces);
          await tab.evalWorld(
              world1,
              `globalThis.__openTranslate.apply(${JSON.stringify({
                session: 1,
                batchId: b.batchId,
                pieces: [{id: b.pieces[0].id, text: out[0]}],
              })})`);
          if (txt.includes('Premier bloc traduit')) {
            p1Translated = true;
          }
        }
        assert.equal(p1Translated, true, 'Expected #p1 to be translated before pagehide');
        assert.ok(inFlightText, 'Expected #p2 to be pulled and left in flight');
        assert.ok((await tab.evalMain("document.getElementById('p1').textContent")).includes('[EN:'));
        assert.equal(await tab.evalMain("document.getElementById('p2').textContent"), 'Deuxième bloc en vol.');
        assert.equal(await tab.evalMain("document.getElementById('p3').textContent"), 'Troisième bloc en attente.');

        // Watch #p1 so we verify it is untouched across Back + resume.
        await tab.evalMain(`(() => {
          window.__p1Mutations = 0;
          window.__p1Obs = new MutationObserver((recs) => { window.__p1Mutations += recs.length; });
          window.__p1Obs.observe(document.getElementById('p1'), {subtree: true, childList: true, characterData: true});
        })()`);

        // Navigate to Page B and Back via BFCache.
        await tab.navigate(`${server.baseUrl}/nav-b`);
        const world2 = await navigateBackFromBFCache(tab, urlInFlight);

        const start2 = await tab.evalWorld(
            world2,
            `globalThis.__openTranslate.start(${JSON.stringify({
              session: 2,
              sourceLang: 'fr',
              targetLang: 'en',
              htmlMode: true,
              maxBatch: 1,
              resume: true,
            })})`);
        assert.equal(start2.ok, true);

        const resumedTexts = [];
        await pullAllAvailable(tab, world2, 2, async pieces => {
          for (const p of pieces) resumedTexts.push(p.text);
          return fakeTranslate(pieces);
        }, {idleMs: 250});

        const state = await tab.evalMain(`(() => {
          window.__p1Obs.disconnect();
          return {
            p1Mutations: window.__p1Mutations,
            p1: document.getElementById('p1').textContent,
            p2: document.getElementById('p2').textContent,
            p3: document.getElementById('p3').textContent,
          };
        })()`);
        assert.equal(state.p1Mutations, 0, 'Already-translated #p1 must not mutate on resume');
        assert.ok(!resumedTexts.some(t => t.includes('Premier bloc traduit')),
                  'Already-translated #p1 must not be re-sent');
        assert.ok(resumedTexts.some(t => t.includes('Deuxième bloc en vol')),
                  'In-flight #p2 must be re-emitted after resume');
        assert.ok(resumedTexts.some(t => t.includes('Troisième bloc en attente')),
                  'Queued #p3 must be re-emitted after resume');
        assert.ok(state.p1.includes('[EN:'));
        assert.ok(state.p2.includes('[EN:'));
        assert.ok(state.p3.includes('[EN:'));
        assert.deepEqual(tab.errors, []);
      } finally {
        await tab.close();
      }
    });

    // 12. (c) "Show original" after resume restores the exact original DOM
    //     (both pre-Back and post-resume blocks), and page edits made while
    //     away win over stale translations.
    await runFlow('bfcache_resume_show_original_exact_revert', async () => {
      const tab = await browser.newTab();
      try {
        const urlA = `${server.baseUrl}/bfcache-a`;
        await tab.navigate(urlA);
        const origHtml = await tab.evalMain('document.documentElement.outerHTML');
        const origTitle = await tab.evalMain('document.title');

        const world1 = await tab.createIsolatedWorld();
        await tab.evalWorld(world1, pageScriptCode);
        await tab.evalWorld(
            world1,
            `globalThis.__openTranslate.start(${JSON.stringify({
              session: 1,
              sourceLang: 'fr',
              targetLang: 'en',
              htmlMode: true,
            })})`);
        await pullAllAvailable(tab, world1, 1, async pieces => fakeTranslate(pieces), {idleMs: 250});

        // Navigate away and Back through BFCache.
        await tab.navigate(`${server.baseUrl}/nav-b`);
        const world2 = await navigateBackFromBFCache(tab, urlA);

        await tab.evalWorld(
            world2,
            `globalThis.__openTranslate.start(${JSON.stringify({
              session: 2,
              sourceLang: 'fr',
              targetLang: 'en',
              htmlMode: true,
              resume: true,
            })})`);
        // Scroll so #p-below translates AFTER resume.
        await tab.evalMain('window.scrollTo(0, document.body.scrollHeight)');
        await pullAllAvailable(tab, world2, 2, async pieces => fakeTranslate(pieces), {idleMs: 300});
        assert.ok((await tab.evalMain("document.getElementById('h1').textContent")).includes('[EN:'));
        assert.ok((await tab.evalMain("document.getElementById('p-below').textContent")).includes('[EN:'));

        // Show original must restore EVERY block (pre-Back AND post-resume) byte-for-byte.
        const revRes = await tab.evalWorld(world2, 'globalThis.__openTranslate.revert(2)');
        assert.equal(revRes.ok, true);
        assert.equal(await tab.evalMain('document.documentElement.outerHTML'), origHtml,
                     'Exact DOM revert after BFCache resume failed');
        assert.equal(await tab.evalMain('document.title'), origTitle);

        // Also check: if the page modifies a translated block while away
        // (during pageshow before resume), the page's change wins.
        await tab.evalMain('window.scrollTo(0, 0); window.__bfEvents = [];');
        await tab.evalWorld(
            world2,
            `globalThis.__openTranslate.start(${JSON.stringify({
              session: 3,
              sourceLang: 'fr',
              targetLang: 'en',
              htmlMode: true,
            })})`);
        await pullAllAvailable(tab, world2, 3, async pieces => fakeTranslate(pieces), {idleMs: 250});
        await tab.evalMain(`window.__onBFCacheShow = () => {
          document.getElementById('p2').firstChild.data = 'Texte modifié au retour.';
        };`);

        await tab.navigate(`${server.baseUrl}/nav-b`);
        const world3 = await navigateBackFromBFCache(tab, urlA);
        await tab.evalWorld(
            world3,
            `globalThis.__openTranslate.start(${JSON.stringify({
              session: 4,
              sourceLang: 'fr',
              targetLang: 'en',
              htmlMode: true,
              resume: true,
            })})`);
        const sentAfterEdit = [];
        await pullAllAvailable(tab, world3, 4, async pieces => {
          for (const p of pieces) sentAfterEdit.push(p.text);
          return fakeTranslate(pieces);
        }, {idleMs: 250});
        assert.ok(sentAfterEdit.includes('Texte modifié au retour.'),
                  `Page edit while away must be re-translated, got ${JSON.stringify(sentAfterEdit)}`);
        assert.equal(
            await tab.evalMain("document.getElementById('p2').textContent"),
            fakeTranslate([{text: 'Texte modifié au retour.'}])[0]);

        // Reverting now restores #h1 to original, while #p2 keeps the page's edited text.
        await tab.evalWorld(world3, 'globalThis.__openTranslate.revert(4)');
        assert.equal(await tab.evalMain("document.getElementById('h1').textContent"), 'La Tour Eiffel');
        assert.equal(await tab.evalMain("document.getElementById('p2').textContent"), 'Texte modifié au retour.');
        assert.deepEqual(tab.errors, []);
      } finally {
        await tab.close();
      }
    });

    // 13. (d) Different targetLang on resume (and resume with no earlier session)
    //     falls back to normal start.
    await runFlow('bfcache_resume_different_target_lang_falls_back', async () => {
      const tab = await browser.newTab();
      try {
        const urlA = `${server.baseUrl}/bfcache-a`;
        await tab.navigate(urlA);
        const origHtml = await tab.evalMain('document.documentElement.outerHTML');

        // First: resume: true with NO earlier session falls back to normal start.
        const world1 = await tab.createIsolatedWorld();
        await tab.evalWorld(world1, pageScriptCode);
        const startFresh = await tab.evalWorld(
            world1,
            `globalThis.__openTranslate.start(${JSON.stringify({
              session: 1,
              sourceLang: 'fr',
              targetLang: 'en',
              htmlMode: true,
              resume: true,
            })})`);
        assert.equal(startFresh.ok, true);
        await pullAllAvailable(tab, world1, 1, async pieces => fakeTranslate(pieces), {idleMs: 250});
        assert.ok((await tab.evalMain("document.getElementById('h1').textContent")).includes('[EN:'));

        // Navigate away and Back through BFCache.
        await tab.navigate(`${server.baseUrl}/nav-b`);
        const world2 = await navigateBackFromBFCache(tab, urlA);

        // Resume with a DIFFERENT targetLang ('de') must revert first and translate fresh.
        const startDe = await tab.evalWorld(
            world2,
            `globalThis.__openTranslate.start(${JSON.stringify({
              session: 2,
              sourceLang: 'fr',
              targetLang: 'de',
              htmlMode: true,
              resume: true,
            })})`);
        assert.equal(startDe.ok, true);

        const deInputs = [];
        await pullAllAvailable(tab, world2, 2, async pieces => {
          for (const p of pieces) deInputs.push(p.text);
          return pieces.map(p => p.text.replace(/(^|>)([^<]+)/g, (m, pre, txt) => {
            if (!/\p{L}/u.test(txt)) return m;
            return pre + txt.replace(/(\S.*?\S|\S)/, '[DE:$1]');
          }));
        }, {idleMs: 250});

        assert.ok(deInputs.some(t => t.includes('La Tour Eiffel')),
                  `Expected clean original French input, got ${JSON.stringify(deInputs)}`);
        assert.ok(!deInputs.some(t => t.includes('[EN:')),
                  `Must revert before re-translating to new targetLang, got ${JSON.stringify(deInputs)}`);
        assert.ok((await tab.evalMain("document.getElementById('h1').textContent")).includes('[DE:'));
        assert.equal(await tab.evalMain("document.documentElement.getAttribute('lang')"), 'de');

        await tab.evalWorld(world2, 'globalThis.__openTranslate.revert(2)');
        assert.equal(await tab.evalMain('document.documentElement.outerHTML'), origHtml);
        assert.deepEqual(tab.errors, []);
      } finally {
        await tab.close();
      }
    });
  } finally {
    await browser.close();
    await server.close();
  }

  const passed = results.filter(r => r.ok).length;
  console.log(`${passed} of ${results.length} flows pass`);
  if (passed !== results.length) {
    process.exit(1);
  }
}

run().catch(err => {
  console.error(err);
  process.exit(1);
});
