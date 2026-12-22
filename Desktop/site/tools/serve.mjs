// Serves a built folder with the headers of server/headers.json, for local work and checks.
import {createServer} from 'node:http';
import {existsSync, readFileSync} from 'node:fs';
import {readFile} from 'node:fs/promises';
import {extname, join, normalize} from 'node:path';
import {pathToFileURL} from 'node:url';

const TYPES = {'.html': 'text/html; charset=utf-8', '.js': 'text/javascript', '.css': 'text/css', '.webp': 'image/webp', '.avif': 'image/avif', '.png': 'image/png',
  '.svg': 'image/svg+xml', '.ico': 'image/x-icon', '.woff2': 'font/woff2', '.json': 'application/json', '.xml': 'application/atom+xml', '.txt': 'text/plain', '.ttf': 'font/ttf'};

export function serve(root, port = 0) {
  const file = join(root, '..', 'headers.json'), headers = existsSync(file) ? JSON.parse(readFileSync(file, 'utf8')) : {};
  const server = createServer(async (request, response) => {
    const path = normalize(decodeURIComponent(new URL(request.url, 'http://site').pathname));
    try {
      const name = path.endsWith('/') ? `${path}index.html` : path, body = await readFile(join(root, name));
      response.writeHead(200, {'content-type': TYPES[extname(name)] ?? 'application/octet-stream', ...headers, 'cache-control': 'no-store'});
      response.end(body);
    } catch {
      response.writeHead(404, {'content-type': 'text/html; charset=utf-8', ...headers});
      response.end(await readFile(join(root, '404.html')).catch(() => 'Not found'));
    }
  });
  return new Promise(done => server.listen(port, '127.0.0.1', () => done({port: server.address().port, close: () => server.close()})));
}

if (import.meta.url === pathToFileURL(process.argv[1]).href) {
  const {port} = await serve(process.argv[2], +(process.argv[3] ?? 0));
  console.log(`http://127.0.0.1:${port}/`);
}
