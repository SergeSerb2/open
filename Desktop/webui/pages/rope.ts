// The rope that the sails of a page hang on. It goes from one side of the page
// to the other, through all sails of a row, and is slack between two of them.

import {shape} from './draw.js';

const ABOVE = .95;   // from the rope down to a sail, in em

export function rope(place: HTMLElement, sails: readonly HTMLElement[]) {
  const picture = shape('svg', {class: 'rope', 'aria-hidden': 'true'});
  place.prepend(picture);
  const draw = () => {
    const box = place.getBoundingClientRect(), em = parseFloat(getComputedStyle(place).fontSize), rows = new Map<number, HTMLElement[]>();
    for (const sail of sails) {
      let row = 0;
      for (let at: Element|null = sail; at instanceof HTMLElement && at !== place; at = at.offsetParent) {
        row += at.offsetTop;
      }
      rows.set(row, [...rows.get(row) ?? [], sail]);
    }
    const ways: string[] = [], ties: string[] = [];
    for (const [top, row] of rows) {
      const y = top - ABOVE * em;
      let x = -box.left - 20, way = `M${x} ${y - 1.5 * em}`;
      const to = (next: number, drop: number, end = y) => {
        way += `Q${(x + next) / 2} ${y + drop} ${next} ${end}`;
        x = next;
      };
      for (const sail of row) {
        const {left, width} = sail.getBoundingClientRect();
        to(left - box.left + .02 * width, 1.1 * em);
        to(left - box.left + .98 * width, .5 * em);
        for (const i of [.02, .26, .5, .74, .98]) {
          const over = y + .5 * em * 2 * ((i - .02) / .96) * (1 - (i - .02) / .96), at = left - box.left + i * width;
          ties.push(`M${at - .12 * em} ${over}L${at} ${y + (ABOVE + .3) * em}L${at + .12 * em} ${over}`);
        }
      }
      to(innerWidth - box.left + 20, 1.1 * em, y - 1.5 * em);
      ways.push(way);
    }
    picture.replaceChildren(
        ...ties.map(d => shape('path', {class: 'tie', d})), ...ways.map(d => shape('path', {class: 'strand', d})),
        ...ways.map(d => shape('path', {class: 'twist', d})));
  };
  new ResizeObserver(draw).observe(place);
  draw();
}
