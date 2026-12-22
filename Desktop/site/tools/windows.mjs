// Makes the temporary window pictures: CHROME=... node tools/windows.mjs <folder with the built window page> <out>
import {mkdirSync, writeFileSync} from 'node:fs';
import {join} from 'node:path';
import {launch, wait} from './browser.mjs';
import {serve} from './serve.mjs';

const [from, out] = process.argv.slice(2), server = await serve(from);
mkdirSync(out, {recursive: true});
const browser = await launch('about:blank');
await browser.page.send('Emulation.setDeviceMetricsOverride', {width: 1280, height: 800, deviceScaleFactor: 1.6, mobile: false});
for (const shot of ['tabs', 'split', 'peek', 'compact', 'land']) {
  await browser.page.send('Page.navigate', {url: `http://127.0.0.1:${server.port}/?shot=${shot}`});
  await wait(900);
  await browser.js('document.fonts.ready.then(() => 1)');
  writeFileSync(join(out, `${shot}.png`), await browser.picture());
}
console.log(browser.errors.join('\n') || 'ok');
await browser.quit();
server.close();
