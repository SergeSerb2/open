// Builds the site into dist/: node build.mjs [--content <folder>] [--out <folder>]
// Text, downloads and releases are plain HTML in the files. Scripts only add the scene.

import {createHash} from 'node:crypto';
import {cpSync, existsSync, mkdirSync, readFileSync, readdirSync, rmSync, statSync, writeFileSync} from 'node:fs';
import {basename, dirname, extname, join} from 'node:path';
import {fileURLToPath} from 'node:url';
import {parseArgs} from 'node:util';
import {brotliCompressSync, gzipSync} from 'node:zlib';
import {build} from 'esbuild';
import sharp from 'sharp';
import {COLORS, shared} from './tools/shared.mjs';

const HERE = dirname(fileURLToPath(import.meta.url));
const {values: options} = parseArgs({options: {content: {type: 'string', default: join(HERE, 'content')}, out: {type: 'string', default: join(HERE, 'dist')}}});
const read = path => readFileSync(join(HERE, path), 'utf8');
const content = name => JSON.parse(readFileSync(join(options.content, name), 'utf8'));
const escape = text => String(text).replace(/[&<>"']/g, c => `&#${c.charCodeAt(0)};`);

const site = content('site.json'), downloads = content('downloads.json'), {releases} = content('releases.json');
rmSync(options.out, {recursive: true, force: true});
mkdirSync(join(options.out, 'releases'), {recursive: true});

// ---------------------------------------------------------------- checks
const fail = message => {
  throw new Error(message);
};
for (const [name, file] of Object.entries(downloads)) {
  if (file.url && !(file.version && /^\d{4}-\d\d-\d\d$/.test(file.date) && file.bytes > 0 && /^[0-9a-f]{64}$/.test(file.sha256) && file.needs)) {
    fail(`downloads.json: "${name}" has a URL, so it also needs version, date, bytes, sha256 and needs`);
  }
}
const KINDS = {feature: 'New version', fix: 'Fixes', security: 'Security update'}, CHANGES = {new: 'New', better: 'Better', fixed: 'Fixed'};
for (const release of releases) {
  release.kind in KINDS || fail(`releases.json: ${release.version} has the unknown kind "${release.kind}"`);
  release.changes.every(c => c.kind in CHANGES) || fail(`releases.json: ${release.version} has a change with an unknown kind`);
}

// ---------------------------------------------------------------- files
const hash = body => createHash('sha256').update(body).digest('hex').slice(0, 10);
function asset(path, body = readFileSync(path.startsWith('icon-') ? join(HERE, '../tools/installers/branding/mac', path.slice(5)) : join(HERE, 'assets', path))) {
  const name = `${basename(path, extname(path))}-${hash(body)}${extname(path)}`;
  mkdirSync(join(options.out, 'assets'), {recursive: true});
  writeFileSync(join(options.out, 'assets', name), body);
  return `/assets/${name}`;
}

// The pictures of the window are slots: assets/windows/<name>.png, .jpg or .webp. A
// PNG or JPEG goes before the WebP of the same name, and the build compresses it.
const sail = {};
for (const name of ['tabs', 'split', 'peek', 'compact', 'land']) {
  const file = ['png', 'jpg', 'webp'].map(type => join(HERE, 'assets/windows', `${name}.${type}`)).find(existsSync) ?? fail(`assets/windows has no picture "${name}"`);
  const {width, height} = await sharp(file).metadata();
  width === 2048 && height === 1280 || fail(`${file} is ${width}x${height}, and a window picture is 2048x1280`);
  sail[name] = asset(`windows/${name}.webp`, file.endsWith('.webp') ? readFileSync(file) : await sharp(file).webp({quality: 88, effort: 6}).toBuffer());
}

const result = await build({
  entryPoints: ['main.ts', 'style.css'].map(f => join(HERE, 'src', f)), outdir: join(options.out, 'assets'), entryNames: '[name]-[hash]',
  chunkNames: '[name]-[hash]', assetNames: '[name]-[hash]', bundle: true, splitting: true, format: 'esm', target: ['chrome120', 'safari17', 'firefox125'],
  minify: true, metafile: true, logLevel: 'warning', loader: {'.woff2': 'file', '.webp': 'file'}, publicPath: '/assets',
  define: {SAIL: JSON.stringify(sail)}, plugins: [shared],
});
const boot = await build({entryPoints: [join(HERE, 'src/boot.ts')], minify: true, write: false});
const bootName = `/assets/boot-${hash(boot.outputFiles[0].contents)}.js`;
writeFileSync(join(options.out, bootName), boot.outputFiles[0].contents);
const built = name => `/assets/${basename(Object.entries(result.metafile.outputs).find(([, o]) => o.entryPoint?.endsWith(`src/${name}`))[0])}`;
const font = name => `/assets/${readdirSync(join(options.out, 'assets')).find(f => f.startsWith(name))}`;

// ---------------------------------------------------------------- parts
const day = date => new Date(`${date}T12:00:00Z`).toLocaleDateString('en-US', {day: 'numeric', month: 'long', year: 'numeric', timeZone: 'UTC'});
const size = bytes => `${Math.round(bytes / 1e6)} MB`;
const {mac} = downloads;
const LATER = {windows: 'Windows', linux: 'Linux'};

const get = (words, name) => `<a class="get${name}" href="${escape(mac.url)}" download>${words}</a>`;
const facts = file => `<dl>
<div><dt>Version</dt><dd>${escape(file.version)}</dd></div>
<div><dt>Date</dt><dd><time datetime="${file.date}">${day(file.date)}</time></dd></div>
<div><dt>Size</dt><dd>${size(file.bytes)}</dd></div>
<div class="sum"><dt>SHA-256</dt><dd><code>${file.sha256}</code></dd></div>
</dl>`;
const other = Object.entries(LATER).map(([key, name]) => downloads[key].url ?
  `<li><b>${name}</b><a href="${escape(downloads[key].url)}" download>Download ${escape(downloads[key].version)}</a><small>${escape(downloads[key].needs)}, ${size(downloads[key].bytes)}, SHA-256 <code>${downloads[key].sha256}</code></small></li>` :
  `<li><b>${name}</b><span>Comes later</span></li>`).join('');

const parts = {
  'download.header': mac.url ? get('Download', ' small') : '<a class="get small wait" href="/#download">Download</a>',
  'download.hero': mac.url ?
    `${get('Download for Mac', '')}<p class="fine">Version ${escape(mac.version)}, ${size(mac.bytes)}. Needs ${escape(mac.needs)}.</p>` :
    '<a class="get wait" href="#download">Download for Mac: not available yet</a><p class="fine">There is no public build so far. This button takes you to the place where it will be.</p>',
  'download.panel': mac.url ?
    `<div class="act">${get('Download for Mac', '')}<p class="fine">Needs ${escape(mac.needs)}.</p></div>${facts(mac)}<ul class="later">${other}</ul>` :
    `<div class="act"><p class="none" role="note">The Mac build is not available yet.</p></div>
<p>There is no public build of Open so far. The download will be in this window on the day of the first release. The <a href="/releases/">releases page</a> and its <a href="/releases/feed.xml">feed</a> will tell you too.</p>
<p class="fine">It will need ${escape(mac.needs)}.</p><ul class="later">${other}</ul>`,
  footer: '<footer><p>This site sets no cookies and loads nothing from other companies.</p><p><a href="/">Start</a> <a href="/releases/">Releases</a> <a href="/releases/feed.xml">Feed</a></p></footer>',
  head: [
    site.preview ? '<meta name="robots" content="noindex, nofollow">' : '',
    `<meta name="theme-color" content="${COLORS.ink}">`,
    `<link rel="icon" href="/favicon.ico" sizes="32x32"><link rel="apple-touch-icon" href="${asset('icon-256.png')}">`,
    site.address ? `<meta property="og:title" content="Open, the browser with headroom"><meta property="og:image" content="${site.address}${asset('stills/tabs-wide.webp')}">` : '',
    `<link rel="preload" href="${font('dela-gothic-one')}" as="font" type="font/woff2" crossorigin><link rel="preload" href="${font('instrument-sans')}" as="font" type="font/woff2" crossorigin>`,
    `<link rel="stylesheet" href="${built('style.css')}">`,
  ].filter(Boolean).join('\n'),
  scripts: `<script src="${bootName}"></script><script type="module" src="${built('main.ts')}"></script>`,
  releases: releases.length ? releases.map(release => `<article id="v${escape(release.version)}">
<header><h2>${escape(release.title)}</h2><p>${KINDS[release.kind]} ${escape(release.version)}, <time datetime="${release.date}">${day(release.date)}</time></p></header>
<p class="lead">${escape(release.summary)}</p>
<ul>${release.changes.map(c => `<li class="${c.kind}"><span>${CHANGES[c.kind]}</span><div><h3>${escape(c.title)}</h3>${c.text ? `<p>${escape(c.text)}</p>` : ''}</div></li>`).join('')}</ul>
</article>`).join('\n') : '<p class="lead">Nothing yet. Open has no public release so far. The first one will be at the top of this page, and in the <a href="/releases/feed.xml">feed</a>.</p>',
};

const still = name => {
  const wide = `stills/${name}-wide.webp`, tall = `stills/${name}-tall.webp`;
  return existsSync(join(HERE, 'assets', wide)) ?
    `<picture class="still"><source media="(max-aspect-ratio: 9/10)" srcset="${asset(tall)}" width="900" height="1500"><img src="${asset(wide)}" width="1920" height="1200" loading="lazy" decoding="async" alt=""></picture>` : '';
};
const fill = html => html.replace(/\{\{([\w.-]+)(?::([\w./-]+))?\}\}/g, (all, name, value) => (name === 'asset' ? asset(value) : name === 'window' ? sail[value] : name === 'still' ? still(value) : parts[name] ?? fail(`unknown part ${all}`)));

writeFileSync(join(options.out, 'index.html'), fill(read('src/index.html')));
writeFileSync(join(options.out, 'releases/index.html'), fill(read('src/releases.html')));
writeFileSync(join(options.out, '404.html'), fill(read('src/404.html')));
writeFileSync(join(options.out, 'releases/feed.xml'), `<?xml version="1.0" encoding="utf-8"?>
<feed xmlns="http://www.w3.org/2005/Atom"><title>Releases of Open</title><id>${escape(site.address || 'urn:open:releases')}</id>
<updated>${releases[0]?.date ?? '2026-12-21'}T12:00:00Z</updated><author><name>Open</name></author>
${releases.map(r => `<entry><title>${escape(`${r.version}: ${r.title}`)}</title><id>urn:open:release:${escape(r.version)}</id><updated>${r.date}T12:00:00Z</updated>
<link href="${escape(site.address)}/releases/#v${escape(r.version)}"/><summary>${escape(r.summary)}</summary></entry>`).join('\n')}
</feed>
`);
cpSync(join(options.content, 'releases.json'), join(options.out, 'releases/releases.json'));
cpSync(join(HERE, '../../brand/lift/mark/favicon.ico'), join(options.out, 'favicon.ico'));
writeFileSync(join(options.out, 'robots.txt'), site.preview ? 'User-agent: *\nDisallow:\n' : `User-agent: *\nAllow: /\n`);

// ---------------------------------------------------------------- headers, for Caddy and for tools/serve.mjs
const headers = {
  'Content-Security-Policy': "default-src 'none'; script-src 'self'; style-src 'self'; img-src 'self'; font-src 'self'; connect-src 'self'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'",
  'Cross-Origin-Opener-Policy': 'same-origin',
  'Cross-Origin-Resource-Policy': 'same-origin',
  'Permissions-Policy': 'camera=(), geolocation=(), microphone=()',
  'Referrer-Policy': 'no-referrer',
  'Strict-Transport-Security': 'max-age=31536000',
  'X-Content-Type-Options': 'nosniff',
  ...(site.preview ? {'X-Robots-Tag': 'noindex, nofollow'} : {}),
};
writeFileSync(join(options.out, '../headers.json'), JSON.stringify(headers, null, 2));
writeFileSync(join(options.out, '../headers.caddy'), `header {\n${Object.entries(headers).map(([k, v]) => `\t${k} "${v}"`).join('\n')}\n\t-Server\n}\n`);

for (const entry of readdirSync(options.out, {recursive: true, withFileTypes: true})) {
  const file = join(entry.parentPath, entry.name);
  if (entry.isFile() && /\.(html|js|css|json|xml|txt)$/.test(file)) {
    const body = readFileSync(file);
    writeFileSync(`${file}.br`, brotliCompressSync(body));
    writeFileSync(`${file}.gz`, gzipSync(body, {level: 9}));
  }
}
console.log(readdirSync(join(options.out, 'assets')).filter(f => !/\.(br|gz)$/.test(f)).map(f => `${String(statSync(join(options.out, 'assets', f)).size).padStart(8)} ${f}`).join('\n'));
