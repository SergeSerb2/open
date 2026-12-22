// Mouse, keyboard and rows of the `drag` demo state, for the drag flows and
// frames in this folder.
import {openDemo, sleep} from './browser.mjs';

export async function openDrag(query = '', options = {}) {
  const page = await openDemo('state=drag' + (query && '&' + query), options);
  const mouse = (type, x, y, extra = {}) =>
    page.send('Input.dispatchMouseEvent', {type, x, y, button: 'left', buttons: type === 'mouseReleased' ? 0 : 1, clickCount: 1, ...extra});
  let at = [0, 0];
  await page.evaluate(`void Object.assign(window, {
    drag: demo.actions,
    row: name => [...document.querySelectorAll('[data-open=tab], [data-open=folder]')].find(row =>
      !row.closest('[data-open=drag-layer], [data-open=space-page][inert]') &&
      (row.dataset.id === name || (row.dataset.open === 'tab' ? row.getAttribute('aria-label') : row.querySelector('[data-open=folder-name]').textContent) === name)),
    boxOf: name => { const r = (row(name).dataset.open === 'folder' ? row(name).firstElementChild : row(name)).getBoundingClientRect(); return [r.x, r.y, r.width, r.height]; },
    // The visible order of a list, as the page shows it.
    order: list => [...document.querySelector('[data-open=space-page]:not([inert]) [data-open="' + list + '"]').querySelectorAll('[data-open=tab], [data-open=folder-label]')]
      .map(row => row.getAttribute('aria-label') ?? row.textContent),
    tiles: () => [...document.querySelectorAll('[data-open=essentials]:not([inert]) [data-open=tab]')].map(row => row.getAttribute('aria-label')),
    // The same lists in the model, to compare with what is on screen.
    space: () => demo.fixture.spaces.find(data => data.space.id === demo.fixture.activeSpaceId),
    lines: list => [...document.querySelectorAll('[data-open=space-page]:not([inert]) [data-open=space-scroll] :is([data-open=tab], [data-open=folder-label])')]
      .filter(row => getComputedStyle(row).visibility === 'visible').map(row => [row.getAttribute('aria-label') ?? row.textContent, row.getBoundingClientRect().top]),
    clean: () => ({dragged: document.querySelectorAll('[dragged]').length, cards: document.querySelectorAll('[data-open=drag-card]').length,
      holders: document.querySelectorAll('[data-open=drag-tile]').length, state: document.querySelector('aside, [data-demo=sidebar-view]').hasAttribute('dragging'),
      shifts: [...document.querySelectorAll('[data-open=tab], [data-open=folder], [data-open=separator], [data-open=new-tab]')].filter(row => row.style.translate).length}),
  })`);
  return Object.assign(page, {
    mouse,
    async point(name, dx = 0.4, dy = 0.5) {
      const [x, y, width, height] = await page.evaluate(`boxOf(${JSON.stringify(name)})`);
      return [x + width * dx, y + height * dy];
    },
    async press(x, y) {
      at = [x, y];
      await mouse('mouseMoved', x, y, {buttons: 0});
      await mouse('mousePressed', x, y);
    },
    // Moves in a straight line, one event per `step` ms.
    async move(x, y, {steps = 12, step = 8} = {}) {
      const [fromX, fromY] = at;
      for (let i = 1; i <= steps; i++) {
        await mouse('mouseMoved', fromX + (x - fromX) * i / steps, fromY + (y - fromY) * i / steps);
        await sleep(step);
      }
      at = [x, y];
    },
    release: () => mouse('mouseReleased', ...at),
    async key(key, modifiers = 0, code = key) {
      const windowsVirtualKeyCode = {Escape: 27, ArrowUp: 38, ArrowDown: 40, PageUp: 33, PageDown: 34}[key];
      await page.send('Input.dispatchKeyEvent', {type: 'rawKeyDown', key, code, modifiers, windowsVirtualKeyCode});
      await page.send('Input.dispatchKeyEvent', {type: 'keyUp', key, code, modifiers, windowsVirtualKeyCode});
    },
    // The end of a drop. A busy host draws late, so the wait is for the page; a
    // card that stays after 3 s is left for the check.
    rest: async () => {
      await sleep(420);
      for (let i = 0; i < 26 && await page.evaluate(`!!document.querySelector('[data-open=drag-card], [dragged]')`); i++) {
        await sleep(100);
      }
    },
  });
}
