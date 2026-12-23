// A sheet of frames: node tools/sheet.mjs <folder> <out.jpg> [columns] [width of one] [frames, with commas]
import {readdirSync} from 'node:fs';
import {join} from 'node:path';
import sharp from '../../site/node_modules/sharp/dist/index.mjs';

const [folder, out, columns = 4, width = 480, list] = process.argv.slice(2), across = Number(columns), wide = Number(width), GAP = 6, LINE = 20;
const files = readdirSync(folder).filter(f => /^\d+\.(jpg|png)$/.test(f)).filter(f => !list || list.split(',').map(Number).includes(parseInt(f, 10))).sort();
const {width: w, height: h} = await sharp(join(folder, files[0])).metadata(), high = Math.round(wide * h / w), rows = Math.ceil(files.length / across);
const label = f => {
  const n = parseInt(f, 10);
  return Buffer.from(`<svg xmlns="http://www.w3.org/2000/svg" width="${wide}" height="${LINE}"><text x="2" y="15" font-family="Liberation Sans, Arial, sans-serif" font-size="13" fill="#bbb">${n}  ·  ${(n / 24).toFixed(1)} s  ·  bar ${(n / 60).toFixed(2)}</text></svg>`);
};
await sharp({create: {width: across * (wide + GAP) + GAP, height: rows * (high + LINE + GAP) + GAP, channels: 3, background: '#141414'}}).composite((await Promise.all(files.map(async (f, i) => {
  const left = GAP + i % across * (wide + GAP), top = GAP + Math.floor(i / across) * (high + LINE + GAP);
  return [{input: await sharp(join(folder, f)).resize(wide, high).toBuffer(), left, top}, {input: label(f), left, top: top + high}];
}))).flat()).jpeg({quality: 90}).toFile(out);
