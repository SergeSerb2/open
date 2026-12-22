// The build plugin for "open:colors.css" and "open:dela-gothic-one.woff2".
import {readFileSync} from 'node:fs';
import {DYE, FLAME} from '../../webui/lift/tokens.ts';

const read = path => readFileSync(new URL(path, import.meta.url), 'utf8');

// One source for each color and for the display font: Desktop/webui. The page is
// always light, so it takes the light one of two values.
const tokens = read('../../webui/sidebar/tokens.css');
function role(name) {
  const color = tokens.match(new RegExp(`--open-${name}: (?:light-dark\\()?(#[0-9a-f]+)`))?.[1];
  if (!color) {
    throw new Error(`tokens.css has no color --open-${name}`);
  }
  return color;
}
export const COLORS = {...DYE, flame: FLAME, ink: role('ink'), sail: role('sail'), paper: role('window-bg'), link: role('sky'), alarm: role('flame')};
export const shared = {
  name: 'shared',
  setup({onResolve, onLoad}) {
    onResolve({filter: /^open:/}, ({path}) => ({path: path.slice(5), namespace: 'open'}));
    onLoad({filter: /\.css$/, namespace: 'open'}, () => ({loader: 'css', contents: `:root{${Object.entries(COLORS).map(([name, color]) => `--${name}:${color}`).join(';')}}`}));
    onLoad({filter: /\.woff2$/, namespace: 'open'}, () => ({loader: 'file', contents: Buffer.from(read('../../webui/welcome/face.ts').match(/FACE = '([^']+)'/)[1], 'base64')}));
  },
};
