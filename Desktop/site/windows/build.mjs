// Builds the temporary window page: node windows/build.mjs <out>
import {cpSync} from 'node:fs';
import {dirname, join} from 'node:path';
import {fileURLToPath} from 'node:url';
import {build} from 'esbuild';
import {shared} from '../tools/shared.mjs';

const HERE = dirname(fileURLToPath(import.meta.url)), out = process.argv[2];
await build({
  entryPoints: ['window.ts', 'window.css'].map(f => join(HERE, f)), bundle: true, format: 'esm', outdir: out, logLevel: 'warning',
  loader: {'.woff2': 'file', '.png': 'file'}, plugins: [shared],
});
cpSync(join(HERE, 'index.html'), join(out, 'index.html'));
cpSync(join(HERE, '../../webui/sidebar/mark.png'), join(out, 'mark.png'));
