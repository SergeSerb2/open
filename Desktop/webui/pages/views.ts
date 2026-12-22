// The small live pictures of "Open basics": one browser window, printed on a
// sail, that does what the words say. As drawn here, each one shows the end of
// its film, so a page without motion says the same. basics.css has the films.

import {group, shape} from './draw.js';
import type {Move} from './model.js';

const WIDE = 320, TALL = 200;                       // the window, in units
const PAGE = {x: 82, y: 7, width: 231, height: 186};

const box = (name: string, x: number, y: number, width: number, height: number, rx = 0) => shape('rect', {class: name, x, y, width, height, rx});
const dot = (name: string, cx: number, cy: number, r: number) => shape('circle', {class: name, cx, cy, r});
const path = (name: string, d: string) => shape('path', {class: name, d});
const words = (name: string, x: number, y: number, text: string, caret = '') => {
  const end = shape('tspan', {class: 'caret', dx: .5});
  end.textContent = caret;
  const node = shape('text', {class: name, x, y});
  node.append(text, end);
  return node;
};

let cuts = 0;
function cut(x: number, y: number, width: number, height: number, rx: number, ...inside: Node[]): SVGGElement {
  const id = `cut${++cuts}`;
  return shape('g', {'clip-path': `url(#${id})`}, shape('clipPath', {id}, shape('rect', {x, y, width, height, rx})), ...inside);
}

type Place = 'coast'|'night'|'field'|'market';

// A page of a website: a picture over its full width, a headline and a text.
function site(place: Place, {x, y, width, height} = PAGE): SVGGElement {
  const low = y + height * .56, right = x + width, r = height * .13;
  const hill = (name: string, from: number, a: number, b: number, to: number) =>
      path(name, `M${x} ${low}V${from}C${x + width * .3} ${a} ${x + width * .55} ${b} ${right} ${to}V${low}Z`);
  const view = {
    coast: () => [dot('sun', x + width * .72, low - height * .27, r), hill('navy', low - 34, low - 60, low + 4, low - 26), hill('teal', low - 10, low - 34, low + 6, low - 13)],
    night: () => [dot('cream', x + width * .3, low - height * .33, r * .8), hill('violet', low - 20, low - 6, low - 58, low - 34), hill('navy', low - 8, low + 4, low - 30, low - 8)],
    field: () => [dot('cream', x + width * .24, low - height * .3, r * .9), hill('green', low - 26, low - 8, low - 52, low - 30), hill('sun', low - 6, low - 26, low + 2, low - 16)],
    market: () => [0, 1, 2, 3, 4, 5].map(i => path(i % 2 ? 'cream' : 'red', `M${x + width * i / 6} ${low - 58}H${x + width * (i + 1) / 6}V${low - 34}A${width / 12} 9 0 0 1 ${x + width * i / 6} ${low - 34}Z`)),
  }[place]();
  return shape('g', {class: `site ${place}`},
    cut(x, y, width, height, 5,
      box('paper', x, y, width, height), box('air', x, y, width, low - y), ...view,
      box('head', x + 14, low + 14, width * .52, 11, 2), box('line', x + 14, low + 36, width * .74, 4, 2),
      box('line', x + 14, low + 46, width * .66, 4, 2), box('line', x + 14, low + 56, width * .3, 4, 2)));
}

// The tabs of a Space. `active` is the row that lies on a piece of sail.
function tabs(colors: readonly string[], active: number): SVGGElement {
  return group('tabs',
    box('field', 8, 11, 66, 15, 5), box('line', 14, 17, 34, 3.5, 1.5),
    ...[8, 42.5].flatMap((x, i) => [box('field', x, 31, 31.5, 20, 5), box(colors[i]!, x + 11.75, 37, 8, 8, 2.5)]),
    ...colors.slice(2).flatMap((color, i) => {
      const y = 60 + 17 * i;
      return [...(i === active ? [box('chosen', 7, y - 3, 68, 16, 5)] : []), box(color, 13, y + 1, 8, 8, 2.5), box('line', 26, y + 3.2, [36, 28, 40, 24][i]!, 3.5, 1.5)];
    }));
}

const spaces = (active: number) => group('spaces',
  box('here', 28 + 11 * active, 181, 11, 11, 3.5), ...[0, 1, 2].map(i => dot(i === active ? 'ink' : 'line', 33.5 + 11 * i, 186.5, 2)));

const HOME = ['violet', 'navy', 'teal', 'red', 'sun', 'sky'], OTHER = ['red', 'green', 'sun', 'navy', 'orange'];
const pointer = (x: number, y: number) => shape('g', {class: 'pointer'}, shape('path', {class: 'arrow', transform: `translate(${x} ${y})`, d: 'M0 0V16L4 12.3 6.8 18.5 9.8 17.2 7 11.200H12.400Z'}));

const VIEWS: Record<Move, () => Node[]> = {
  bar: () => [
    tabs(HOME, 1), spaces(0), site('coast'), box('dim', PAGE.x, PAGE.y, PAGE.width, PAGE.height, 5),
    group('panel',
      box('sheet', 98, 44, 199, 112, 9),
      path('glass', 'M114.5 63.500a5 5 0 1 0-.01 0M118 67l4 4'),
      group('typed', words('ask', 129, 69, 'launch', '|')),
      group('found',
        box('first', 103, 80, 189, 21, 6), box('green', 111, 86, 9, 9, 3), words('answer', 129, 94.5, 'Launch field'), words('hint', 284, 94.5, 'Switch'),
        box('sky', 111, 109, 9, 9, 3), box('line', 129, 111.5, 78, 4, 2), box('orange', 111, 130, 9, 9, 3), box('line', 129, 132.5, 56, 4, 2)))],
  space: () => [
    group('old', tabs(HOME, 1), spaces(0), site('coast')),
    group('other', box('cloth', 0, 0, WIDE, TALL), group('slide', tabs(OTHER, 0)), spaces(1), site('market'))],
  peek: () => [
    tabs(HOME, 1), spaces(0), site('coast'), box('dim', PAGE.x, PAGE.y, PAGE.width, PAGE.height, 5),
    group('over', site('night', {x: 118, y: 14, width: 158, height: 172}),
      ...[0, 1, 2].map(i => dot('knob', 290, 24 + 21 * i, 7.5)),
      path('sign', 'M287.5 21.500l5 5m0-5l-5 5M287.5 47.500l5-5m-3.5 0h3.500v3.500M286.5 62.500h7v7h-7zM290 62.500v7')),
    pointer(150, 160)],
  split: () => [
    tabs(HOME, 1), spaces(0), site('coast', {...PAGE, width: 112.5}),
    group('second', box('cloth', 194.5, 0, 126, TALL), site('night', {...PAGE, x: 200.5, width: 112.5}), box('ring', 199.5, 6, 114.5, 188, 6))],
  compact: () => [
    group('away', tabs(HOME, 1), spaces(0)), group('grown', site('coast', {x: 7, y: 7, width: 306, height: 186})),
    group('gap', box('ghost', 7, 7, 72, 186, 5), path('ink-line', 'M54 100H32m7-7-7 7 7 7'))],
};

export function view(move: Move): SVGSVGElement {
  return shape('svg', {viewBox: `-9 -13 ${WIDE + 18} ${TALL + 22}`, 'aria-hidden': 'true', class: `view ${move}`},
    box('cloth', -9, -13, WIDE + 18, TALL + 22), cut(0, 0, WIDE, TALL, 6, ...VIEWS[move]()),
    ...[0, 1, 2, 3, 4].map(i => dot('eye', -9 + (WIDE + 18) * (.02 + .24 * i), -6.5, 2.6)));
}

// The stitches around a sail. They are sewn in the color of the Space when the
// person has done the thing.
export function seam(): SVGSVGElement {
  const at = {x: 3.5, y: 3.5, width: WIDE + 11, height: TALL + 15, rx: 4}, id = `cut${++cuts}`;
  return shape('svg', {viewBox: `0 0 ${WIDE + 18} ${TALL + 22}`, 'aria-hidden': 'true', class: 'seam'},
    shape('mask', {id}, shape('rect', {...at, class: 'needle', pathLength: 100})),
    shape('rect', {...at, class: 'basting'}), shape('rect', {...at, class: 'sewn', mask: `url(#${id})`}));
}
