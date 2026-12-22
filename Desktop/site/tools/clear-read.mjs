// Reads the pictures of tools/clear.mjs: node tools/clear-read.mjs <out>
import {readFileSync} from 'node:fs';
import {join} from 'node:path';
import sharp from 'sharp';
import {COLORS} from './shared.mjs';

const LEAST = {logo: 4.5, sound: 3, motion: 3};
const light = rgb => rgb.reduce((sum, c, i) => sum + [.2126, .7152, .0722][i] * ((c /= 255) <= .04045 ? c / 12.92 : ((c + .055) / 1.055) ** 2.4), 0);
const cream = light([1, 3, 5].map(i => parseInt(COLORS.cream.slice(i, i + 2), 16)));
const [out] = process.argv.slice(2), found = {};
let bad = 0;
await Promise.all(JSON.parse(readFileSync(join(out, 'all.json'), 'utf8')).map(async shot => {
  const {data, info} = await sharp(join(out, shot.file)).removeAlpha().raw().toBuffer({resolveWithObject: true});
  const pixels = function* ([x, y, w, h]) {
    for (let row = Math.max(0, Math.floor(y)); row < Math.min(info.height, y + h); row++) {
      for (let column = Math.floor(x); column < Math.min(info.width, x + w); column++) {
        const i = (row * info.width + column) * 3;
        yield [data[i], data[i + 1], data[i + 2]];
      }
    }
  };
  const result = found[`${shot.size} ${shot.how}`] ??= {pictures: 0, rope: 0, sail: [], words: [], text: []};
  result.pictures++;
  for (const part of Object.keys(LEAST).filter(name => shot[name])) {
    const least = Math.min(...Array.from(pixels(shot[part]), rgb => (cream + .05) / (light(rgb) + .05)));
    result[part] = Math.min(result[part] ?? 99, +least.toFixed(2));
  }
  // There is no sail inside the balloon, but there are dark violet folds.
  const sail = box => !shot.flying.includes('outside') ? 0 : Array.from(pixels(box)).filter(([r, g, b]) => r > 60 && r > 2.2 * g && b > 2.2 * g).length;
  const under = shot.words.reduce((sum, box) => sum + sail(box), 0);
  under && result.words.push(`${shot.at}: ${under} px`);
  if (shot.rope) {
    const [x, y, w, h] = shot.rope;
    result.rope++;
    const under = sail([x - 4, y - 14, w + 4, h + 28]);
    under && result.sail.push(`${shot.at}: ${under} px`);
    result.text.push(...shot.text);
  }
}));
for (const [name, result] of Object.entries(found)) {
  const ok = Object.entries(LEAST).every(([part, least]) => (result[part] ?? 99) >= least) && !result.sail.length && !result.words.length && !result.text.length;
  bad += !ok;
  console.log(ok ? 'ok  ' : 'FAIL', name, JSON.stringify(result));
}
process.exitCode = bad ? 1 : 0;
