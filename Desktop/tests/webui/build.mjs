// Builds Desktop/webui into a folder that a test can serve.
import {execFileSync} from 'node:child_process';
import {cpSync, readFileSync, readdirSync, writeFileSync} from 'node:fs';
import {join} from 'node:path';
import {fileURLToPath} from 'node:url';

// The layout of the packaged pages, with a pipe that only records calls.
export function build(web, root) {
  cpSync(web, join(root, 'src'), {recursive: true});
  execFileSync('npx', ['-y', 'tsrs', '-p', join(root, 'src/tsconfig.json'), '--noEmit', 'false', '--outDir', join(root, 'js')],
               {stdio: 'inherit'});
  for (const from of ['js/panels', 'js/sidebar', 'src/panels', 'src/sidebar']) {
    for (const file of readdirSync(join(root, from)).filter(name => /\.(js|css|html|png)$/.test(name))) {
      cpSync(join(root, from, file), join(root, file));
      if (from.endsWith('sidebar')) cpSync(join(root, from, file), join(root, 'sidebar', file));
    }
  }
  for (const part of ['overlays', 'lift', 'welcome', 'pages']) {
    cpSync(join(root, 'src', part), join(root, part), {recursive: true});
    cpSync(join(root, 'js', part), join(root, part), {recursive: true});
  }
  for (const name of ['overlays', 'sidebar', 'translate']) {
    const types = readFileSync(join(root, `src/types/${name}.mojom-webui.d.ts`), 'utf8');
    const lines = ["const {listen, remote} = await import('/pipe.js');"];
    for (const [, id, body] of types.matchAll(/export enum (\w+) \{([^}]*)\}/g)) {
      lines.push(`export const ${id} = {${body.replaceAll('=', ':')}};`);
    }
    for (const [, id] of types.matchAll(/export class (\w+)/g)) {
      lines.push(/Router$/.test(id) ? `export class ${id} { constructor() { return listen; } }`
                                    : `export class ${id} { static getRemote() { return remote; } }`);
    }
    writeFileSync(join(root, name + '.mojom-webui.js'), lines.join('\n'));
  }
  // The two pages of the app have a browser of their own.
  cpSync(fileURLToPath(new URL('pages_browser.js', import.meta.url)), join(root, 'pages.mojom-webui.js'));
  cpSync(fileURLToPath(new URL('pages_releases.js', import.meta.url)), join(root, 'pages_releases.js'));
  writeFileSync(join(root, 'pipe.js'), `
const on = {};
window.send = (name, ...values) => on[name].forEach(cb => cb(...values));
window.replies = {};
export const listen = new Proxy({}, {get: (_, name) => name === '$' ? {bindNewPipeAndPassRemote: () => ({})}
    : {addListener: cb => (on[name] ??= []).push(cb)}});
export const remote = new Proxy({}, {get: (_, name) => async (...values) =>
    name === 'command' ? {result: JSON.stringify(window.replies[values[0]] ?? {})}
    : window.replies[name] ?? {accepted: true, dataUrl: null, id: ''}});
`);
}
