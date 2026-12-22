// Drag flows of the sidebar demo (?state=drag) in a real Chromium, with real
// mouse and key events and a control for each kind of check. The browser side
// is the demo's stand-in with the checks of TabActions::MoveItems.
//
//   CHROME=<path to Chrome for Testing> xvfb-run -a node drag_flows.mjs [flow... | 1/8]
//
// One window at a time: a window that another one covers gets no frames. For
// speed run the parts 1/8 to 8/8 at once, each with its own xvfb-run.
import assert from 'node:assert/strict';
import {sleep} from './browser.mjs';
import {openDrag} from './drag_driver.mjs';

const kClean = {dragged: 0, cards: 0, holders: 0, state: false, shifts: 0};
const moves = page => page.evaluate('demo.native.moves');
const state = page => page.evaluate(`({pins: order('pinned-list'), tabs: order('tab-list'), tiles: tiles(), space: demo.fixture.activeSpaceId})`);

// Drags `name` to a point and holds there.
async function lift(page, name, [x, y], {hold = 260, dx, dy} = {}) {
  await page.press(...await page.point(name, dx, dy));
  await page.move(x, y);
  await sleep(hold);
}
async function drop(page) {
  await page.release();
  await page.rest();
  assert.deepEqual(await page.evaluate('clean()'), kClean, 'state left behind');
}
// The one move that the drop made.
async function only(page) {
  const all = await moves(page);
  assert.equal(all.length, 1, 'one call per drop');
  assert.equal(all[0].error, null);
  return all[0];
}
const select = (page, ...names) => page.evaluate(`(() => {
  for (const name of ${JSON.stringify(names)}) demo.updateTab(row(name).dataset.id, tab => ({...tab, multiselected: true}));
  demo.update();
})()`);

const flows = {
  async reorder(page) {
    await lift(page, 'Tab 3', await page.point('Tab 6'));
    const gap = await page.evaluate(`(() => { const slot = $('drag-slot').getBoundingClientRect(); return [slot.top, slot.height, Object.fromEntries(lines())]; })()`);
    assert.equal(gap[1], 40, 'a gap of one row');
    // The open place is free, and the rows after it start at its end.
    const near = Object.entries(gap[2]).filter(([, top]) => top > gap[0] - 39 && top < gap[0] + 39);
    assert.deepEqual(near, [], 'rows in the gap');
    await drop(page);
    assert.deepEqual((await state(page)).tabs.slice(0, 6), ['Tab 1', 'Tab 2', 'Tab 4', 'Tab 5', 'Tab 6', 'Tab 3']);
    await only(page);
  },
  // A drop at the old place asks for nothing.
  async home(page) {
    const [x, y] = await page.point('Tab 3');
    await lift(page, 'Tab 3', [x + 20, y + 8]);
    assert.equal(await page.evaluate('clean().cards'), 1);
    await drop(page);
    assert.deepEqual(await moves(page), []);
  },
  async pin(page) {
    await lift(page, 'Tab 3', await page.point('Pin 2'));
    await drop(page);
    const {target} = await only(page);
    assert.equal(target.section, 'pinned');
    assert((await state(page)).pins.includes('Tab 3'));
  },
  async unpin(page) {
    await lift(page, 'Pin 2', await page.point('Tab 2'));
    await drop(page);
    assert.equal((await only(page)).target.section, 'normal');
    assert((await state(page)).tabs.includes('Pin 2'));
  },
  async to_essentials(page) {
    await lift(page, 'Tab 3', await page.point('Essential 3', 0.5));
    assert.equal(await page.evaluate(`document.querySelectorAll('[data-open=drag-tile]').length`), 1);
    await drop(page);
    assert.deepEqual((await state(page)).tiles, ['Essential 1', 'Essential 2', 'Tab 3', 'Essential 3', 'Essential 4']);
  },
  async from_essentials(page) {
    await lift(page, 'Essential 2', await page.point('Tab 2'), {dx: 0.5});
    await drop(page);
    assert.deepEqual((await state(page)).tiles, ['Essential 1', 'Essential 3', 'Essential 4']);
    assert((await state(page)).tabs.includes('Essential 2'));
  },
  async essentials_order(page) {
    await lift(page, 'Essential 1', await page.point('Essential 3', 0.5), {dx: 0.5});
    await drop(page);
    assert.deepEqual((await state(page)).tiles, ['Essential 2', 'Essential 3', 'Essential 1', 'Essential 4']);
  },
  // Without any Essentials the empty group opens over the Space name.
  async first_essential(page) {
    await page.evaluate('demo.fixture.essentials = []; demo.update()');
    const before = await page.evaluate(`$('space-header', row('Tab 3').closest('[data-open=space]')).getBoundingClientRect().top`);
    await lift(page, 'Tab 3', [60, before + 10]);
    assert(await page.evaluate(`$('space-header', row('Tab 2').closest('[data-open=space]')).getBoundingClientRect().top`) > before + 40);
    await drop(page);
    assert.deepEqual((await state(page)).tiles, ['Tab 3']);
  },
  // A closed folder takes the tab at its end, and opens after a moment.
  async into_closed_folder(page) {
    await lift(page, 'Tab 3', await page.point('Reading'), {hold: 150});
    assert(await page.evaluate(`row('Reading').hasAttribute('drop-target')`));
    await drop(page);
    const {target} = await only(page);
    assert.deepEqual([target.folder, target.neighbor], ['folder-reading', null]);
    assert(await page.evaluate(`row('Reading').hasAttribute('collapsed')`));
  },
  async folder_opens(page) {
    await lift(page, 'Tab 3', await page.point('Reading'), {hold: 700});
    assert(!await page.evaluate(`row('Reading').hasAttribute('collapsed')`));
    await page.move(...await page.point('Article 2'));
    await sleep(250);
    await drop(page);
    assert.equal((await only(page)).target.folder, 'folder-reading');
    // A folder that got the tab stays open.
    assert(!await page.evaluate(`row('Reading').hasAttribute('collapsed')`));
  },
  // A folder that the drag opened and left closes again.
  async folder_closes(page) {
    await lift(page, 'Tab 3', await page.point('Reading'), {hold: 700});
    await page.move(...await page.point('Tab 6'));
    await sleep(250);
    await drop(page);
    assert.equal((await only(page)).target.folder, null);
    assert(await page.evaluate(`row('Reading').hasAttribute('collapsed')`));
  },
  async out_of_folder(page) {
    await lift(page, 'Work 1', await page.point('Pin 1', 0.4, 0.3));
    await drop(page);
    assert.equal((await only(page)).target.folder, null);
    assert.equal((await state(page)).pins[0], 'Work 1');
  },
  async folder_moves(page) {
    await lift(page, 'Work', await page.point('Pin 2', 0.4, 0.9));
    await drop(page);
    assert.deepEqual((await only(page)).ids, ['folder-work']);
    assert.deepEqual((await state(page)).pins, ['Pin 1', 'Reading', 'Pin 2', 'Work', 'Work 1', 'Work 2', 'Inner']);
  },
  // Folders stay pinned: over the tabs the place is the end of the pins.
  async folder_stays_pinned(page) {
    await lift(page, 'Reading', await page.point('Tab 7'));
    await drop(page);
    assert.equal((await only(page)).target.section, 'pinned');
  },
  async split_moves(page) {
    await lift(page, 'Right pane', await page.point('Tab 2', 0.7));
    await drop(page);
    const {tabs} = await state(page);
    assert.equal(tabs.indexOf('Right pane'), tabs.indexOf('Left pane') + 1);
    assert(tabs.indexOf('Left pane') < 3);
    // A split has no place in the Essentials.
    await lift(page, 'Left pane', await page.point('Essential 1', 0.5));
    assert.equal(await page.evaluate(`document.querySelectorAll('[data-open=drag-tile]').length`), 0);
    await page.key('Escape');
    await page.release();
  },
  async many(page) {
    await select(page, 'Tab 3', 'Tab 5', 'Tab 8');
    await lift(page, 'Tab 5', await page.point('Pin 2'));
    assert.equal(await page.evaluate(`$('drag-count').textContent`), '3');
    assert.equal(await page.evaluate(`$('drag-slot').getBoundingClientRect().height`), 120);
    await drop(page);
    assert.equal((await only(page)).ids.length, 3);
    const {pins} = await state(page);
    assert.deepEqual(pins.filter(name => /^Tab/.test(name)), ['Tab 3', 'Tab 5', 'Tab 8']);
  },
  // Escape puts back the rows, the folder, the Space and the scroll offset.
  async escape(page) {
    const before = await state(page);
    await lift(page, 'Tab 3', await page.point('Reading'), {hold: 700});
    await page.key('Escape');
    await page.rest();
    assert.deepEqual(await page.evaluate('clean()'), kClean);
    await page.release();
    await sleep(60);
    assert.deepEqual(await state(page), before);
    assert.deepEqual(await moves(page), []);
    // The release after Escape is no click.
    assert(await page.evaluate(`row('Tab 2').hasAttribute('selected')`));
  },
  async escape_space(page) {
    const before = await state(page);
    await lift(page, 'Tab 3', await page.point('Tab 4'));
    await page.move(183, 620);
    await sleep(800);
    assert.equal((await state(page)).space, 'long');
    await page.key('Escape');
    await sleep(700);
    await page.release();
    assert.deepEqual(await state(page), before);
    assert.deepEqual(await page.evaluate('clean()'), kClean);
  },
  // Three pixels are a click; seven are not.
  async click(page) {
    const [x, y] = await page.point('Tab 3');
    await page.press(x, y);
    await page.move(x + 2, y + 2, {steps: 3});
    assert.equal(await page.evaluate('clean().cards'), 0);
    await page.release();
    await sleep(60);
    assert(await page.evaluate(`row('Tab 3').hasAttribute('selected')`));
    const [x2, y2] = await page.point('Tab 4');
    await page.press(x2, y2);
    await page.move(x2 + 5, y2 + 5, {steps: 3});
    await page.release();
    await page.rest();
    assert(!await page.evaluate(`row('Tab 4').hasAttribute('selected')`));
  },
  async refused(page) {
    const before = await state(page);
    await page.evaluate(`demo.native.refuse = 'container-mismatch'`);
    await lift(page, 'Tab 3', await page.point('Tab 7'));
    await drop(page);
    assert.deepEqual(await state(page), before);
    assert.equal(await page.evaluate(`$('drag-status').textContent`), 'Tab 3 cannot move there');
  },
  // The reply can come before the model. The rows must not go back between.
  async reply_first(page) {
    await page.evaluate(`Object.assign(demo.native, {modelFirst: false, delay: 60})`);
    await noJump(page, 'Tab 3', 'Tab 7');
  },
  async model_first(page) {
    await page.evaluate(`Object.assign(demo.native, {modelFirst: true, delay: 60})`);
    await noJump(page, 'Tab 3', 'Tab 7');
  },
  // Control for noJump: a page that clears its gap at the reply.
  async jump_control(page) {
    await page.evaluate(`Object.assign(demo.native, {modelFirst: false, delay: 60});
      const move = demo.actions.moveItems;
      demo.actions.moveItems = async (...args) => {
        const error = await move(...args);
        for (const row of document.querySelectorAll('[data-open=tab]')) { row.style.transition = 'none'; row.style.translate = ''; }
        return error;
      }`);
    await assert.rejects(noJump(page, 'Tab 3', 'Tab 7'), /jumped/);
  },
  // Holding at the side edge goes to the next Space, and over a locked one.
  async edge(page) {
    await lift(page, 'Tab 3', await page.point('Tab 4'));
    await page.move(183, 500);
    await sleep(850);
    assert.equal((await state(page)).space, 'long');
    await page.move(80, 560);
    await sleep(300);
    await drop(page);
    const {target} = await only(page);
    assert.equal(target.space, 'long');
    assert.equal((await state(page)).space, 'long');
    assert((await state(page)).tabs.includes('Tab 3'));
  },
  async edge_skips_locked(page) {
    await lift(page, 'Tab 3', await page.point('Tab 4'));
    await page.move(183, 500);
    await sleep(1900);
    assert.equal((await state(page)).space, 'last');
    await page.move(80, 500);
    await sleep(250);
    await drop(page);
    assert.equal((await only(page)).target.space, 'last');
  },
  // A row that is moved up and down near the edge stays in its Space.
  async edge_needs_travel(page) {
    await page.press(...await page.point('Tab 3', 0.98));
    await page.move(158, 600);
    await sleep(800);
    assert.equal((await state(page)).space, 'home');
    await page.key('Escape');
    await page.release();
  },
  // The bar of an agent above the list moves the rows down. A drop after a
  // Space switch, and one while the bar appears, still go to the row that shows.
  async agent_bar(page) {
    await page.evaluate(`const agent = {name: 'Agent', paused: false};
      window.bar = id => { const data = demo.fixture.spaces.find(data => data.space.id === id); data.space = {...data.space, agent}; demo.update(); };
      bar('long')`);
    await lift(page, 'Tab 3', await page.point('Tab 4'));
    await page.move(183, 500);
    await sleep(850);
    assert.equal((await state(page)).space, 'long');
    assert.equal(await page.evaluate(`document.querySelector('[data-open=space-page]:not([inert]) [data-open=space-agent]')?.getBoundingClientRect().height > 0`), true, 'no agent bar');
    const names = (await state(page)).tabs.filter(name => name !== 'Tab 3');
    await page.move(...await page.point(names[4]));
    await sleep(300);
    await drop(page);
    const {tabs} = await state(page);
    assert(Math.abs(tabs.indexOf('Tab 3') - 4) <= 1, tabs.slice(0, 8).join());

    // The same pointer place, without and then with a bar that appears in the drag.
    await page.evaluate(`demo.actions.switchSpace('home')`);
    await sleep(500);
    // The bar moves the rows by almost one row, so here the nearest gap changes.
    const [x, y] = await page.point('Tab 6');
    const place = [x, y - 16];
    const target = async bar => {
      await page.evaluate('demo.native.moves.length = 0; demo.native.refuse = "container-mismatch"');
      await lift(page, 'Tab 1', place);
      if (bar) {
        await page.evaluate(`bar('home')`);
        await sleep(300);
      }
      await page.release();
      await page.rest();
      return (await moves(page))[0].target;
    };
    const without = await target(false);
    const withBar = await target(true);
    const index = ({neighbor, before}) => page.evaluate(`demo.fixture.spaces.find(data => data.space.id === 'home').tabs.findIndex(tab => tab.id === '${neighbor}') + ${before ? 0 : 1}`);
    const [a, b] = [await index(without), await index(withBar)];
    assert(b < a, `the gap must be higher in the list with the bar: ${a}, ${b}`);
  },
  async space_icon(page) {
    const icon = await page.evaluate(`(() => { const r = document.querySelector('[data-open=space-button][data-id=last]').getBoundingClientRect(); return [r.x + r.width / 2, r.y + r.height / 2]; })()`);
    await lift(page, 'Tab 3', icon, {hold: 120});
    await drop(page);
    const {target} = await only(page);
    assert.deepEqual([target.space, target.section, target.neighbor], ['last', 'normal', null]);
    assert.equal((await state(page)).space, 'home');
    await page.press(...await page.point('Tab 4'));
    await page.move(...icon);
    await sleep(700);
    assert.equal((await state(page)).space, 'last');
    await page.key('Escape');
    await page.release();
  },
  // A locked Space takes no drop and shows no name.
  async locked(page) {
    const before = await state(page);
    const icon = await page.evaluate(`(() => { const r = document.querySelector('[data-open=space-button][data-id=vault]').getBoundingClientRect(); return [r.x + r.width / 2, r.y + r.height / 2]; })()`);
    await lift(page, 'Tab 3', icon, {hold: 900});
    assert.equal((await state(page)).space, 'home');
    assert(!await page.evaluate(`document.body.textContent.includes('Secret')`));
    await drop(page);
    assert.deepEqual(await moves(page), []);
    assert.deepEqual(await state(page), before);
  },
  // The page scrolls near its edges and the target follows.
  async autoscroll(page) {
    await page.evaluate(`demo.actions.switchSpace('long')`);
    await sleep(600);
    await lift(page, 'Long tab 5', [70, 960], {hold: 700});
    const top = await page.evaluate(`row('Long tab 1').closest('[data-open=space-scroll]').scrollTop`);
    assert(top > 200, `scrolled ${top}`);
    await page.move(70, 500);
    await sleep(250);
    const rest = await page.evaluate(`row('Long tab 1').closest('[data-open=space-scroll]').scrollTop`);
    await sleep(200);
    assert.equal(await page.evaluate(`row('Long tab 1').closest('[data-open=space-scroll]').scrollTop`), rest);
    await drop(page);
    const {tabs} = await state(page);
    assert(tabs.indexOf('Long tab 5') > 10);
  },
  // A page that loads during a drag must not disturb it.
  async update_during_drag(page) {
    await lift(page, 'Tab 3', await page.point('Essential 3', 0.5));
    await page.evaluate(`demo.updateTab(row('Tab 6').dataset.id, tab => ({...tab, title: 'Tab 6 loaded'})); demo.update()`);
    assert.equal(await page.evaluate(`document.querySelectorAll('[data-open=drag-tile]').length`), 1);
    assert.equal(await page.evaluate(`tiles().length`), 4);
    // The dragged tab goes away: nothing is left to drop.
    await page.move(...await page.point('Tab 8'));
    await sleep(200);
    await page.evaluate(`demo.actions.close('tab-3')`);
    await sleep(100);
    await drop(page);
  },
  async keyboard(page) {
    await page.evaluate(`row('Tab 2').focus()`);
    await page.key('ArrowDown', 2);
    await page.key('ArrowDown', 2);
    await page.rest();
    assert.deepEqual((await state(page)).tabs.slice(0, 4), ['Tab 1', 'Tab 3', 'Tab 4', 'Tab 2']);
    assert.equal(await page.evaluate(`$('drag-status').textContent`), 'Tab 2, 4 of 10 in Tabs');
    assert.equal(await page.evaluate(`document.activeElement.getAttribute('aria-label')`), 'Tab 2');
    for (let i = 0; i < 4; i++) await page.key('PageUp', 10);
    await sleep(700);
    assert.equal((await state(page)).tabs[0], 'Tab 2');
    assert.equal(await page.evaluate(`$('drag-status').textContent`), 'Tab 2 is first in Tabs');
    assert.equal((await moves(page)).length, 5);
  },
  // The keyboard goes past a split in one step.
  async keyboard_split(page) {
    await page.evaluate(`row('Tab 6').focus()`);
    await page.key('ArrowDown', 2);
    await page.rest();
    const {tabs} = await state(page);
    assert.equal(tabs[tabs.indexOf('Right pane') + 1], 'Tab 6');
  },
  // Links from other applications open at the place that the gap shows.
  async external_link(page) {
    const data = {items: [{mimeType: 'text/uri-list', data: 'https://example.com/a'}], dragOperationsMask: 1};
    const [x, y] = await page.point('Tab 4', 0.4, 0.1);
    const drag = type => page.send('Input.dispatchDragEvent', {type, x, y, data});
    await drag('dragEnter');
    await drag('dragOver');
    await sleep(60);
    await drag('dragOver');
    await sleep(250);
    assert(await page.evaluate(`$('drag-slot').hasAttribute('shown')`));
    await drag('drop');
    await page.rest();
    const {tabs} = await state(page);
    assert.equal(tabs.filter(name => name === 'https://example.com/a').length, 1);
    assert(Math.abs(tabs.indexOf('https://example.com/a') - tabs.indexOf('Tab 4')) === 1);
    assert.deepEqual(await page.evaluate('clean()'), kClean);
  },
  async external_leaves(page) {
    const data = {items: [{mimeType: 'text/plain', data: 'words'}], dragOperationsMask: 1};
    const [x, y] = await page.point('Tab 4');
    for (const type of ['dragEnter', 'dragOver']) await page.send('Input.dispatchDragEvent', {type, x, y, data});
    await sleep(200);
    assert.equal(await page.evaluate('clean().state'), true);
    await page.send('Input.dispatchDragEvent', {type: 'dragOver', x: 500, y, data});
    await page.rest();
    assert.deepEqual(await page.evaluate('clean()'), kClean);
  },
  // A system drag from a window that this one cannot take from.
  async foreign_tabs(page) {
    await page.evaluate(`demo.actions.dragOffer = async () => null`);
    const data = {items: [{mimeType: 'application/x-open-tabs', data: ''}], dragOperationsMask: 16};
    const [x, y] = await page.point('Tab 4');
    for (const type of ['dragEnter', 'dragOver', 'dragOver', 'drop']) await page.send('Input.dispatchDragEvent', {type, x, y, data});
    await page.rest();
    assert.deepEqual(await moves(page), []);
    assert.deepEqual(await page.evaluate('clean()'), kClean);
    // Control: a window that may.
    await page.evaluate(`demo.actions.dragOffer = async () => ({ids: ['tab-9'], folder: false, split: false})`);
    for (const type of ['dragEnter', 'dragOver', 'dragOver']) { await page.send('Input.dispatchDragEvent', {type, x, y, data}); await sleep(50); }
    await page.send('Input.dispatchDragEvent', {type: 'drop', x, y, data});
    await page.rest();
    assert.deepEqual((await only(page)).ids, ['tab-9']);
  },
  // Past the side the browser gets the drag; it can come back.
  async hand_over(page) {
    await page.evaluate(`window.out = []; demo.actions.dragOut = (ids, picture) => { out.push({ids, picture}); return new Promise(resolve => window.endDrag = resolve); }`);
    await lift(page, 'Tab 3', [195, 600]);
    assert.deepEqual(await page.evaluate('out'), [], 'still in reach of the edge');
    await page.move(230, 600);
    await sleep(80);
    const [{ids, picture}] = await page.evaluate('out');
    assert.deepEqual(ids, ['tab-3']);
    assert.equal(picture.height, 40);
    assert.equal(await page.evaluate('clean().cards'), 0);
    const data = {items: [{mimeType: 'application/x-open-tabs', data: ''}], dragOperationsMask: 16};
    const [x, y] = await page.point('Tab 7');
    for (const type of ['dragEnter', 'dragOver']) await page.send('Input.dispatchDragEvent', {type, x, y, data});
    await sleep(250);
    assert(await page.evaluate(`$('drag-slot').hasAttribute('shown')`));
    await page.send('Input.dispatchDragEvent', {type: 'drop', x, y, data});
    await page.evaluate('endDrag("dropped")');
    await page.rest();
    assert.deepEqual((await only(page)).ids, ['tab-3']);
    assert.deepEqual(await page.evaluate('clean()'), kClean);
  },
  // The reply and the drop come on two pipes, so the reply can be first.
  async hand_over_reply_first(page) {
    await page.evaluate(`demo.actions.dragOut = () => new Promise(resolve => window.endDrag = resolve)`);
    await lift(page, 'Tab 3', [240, 600]);
    const data = {items: [{mimeType: 'application/x-open-tabs', data: ''}], dragOperationsMask: 16};
    const [x, y] = await page.point('Tab 7');
    for (const type of ['dragEnter', 'dragOver']) await page.send('Input.dispatchDragEvent', {type, x, y, data});
    await page.evaluate('endDrag("dropped")');
    await sleep(100);
    await page.send('Input.dispatchDragEvent', {type: 'drop', x, y, data});
    await page.rest();
    assert.deepEqual((await only(page)).ids, ['tab-3']);
    assert.deepEqual(await page.evaluate('clean()'), kClean);
  },
  async hand_over_canceled(page) {
    const before = await state(page);
    await page.evaluate(`demo.actions.dragOut = () => new Promise(resolve => window.endDrag = resolve)`);
    await lift(page, 'Tab 3', [240, 600]);
    await page.evaluate('endDrag("back")');
    await page.rest();
    await page.release();
    assert.deepEqual(await state(page), before);
    assert.deepEqual(await page.evaluate('clean()'), kClean);
  },
  // The column at the right side: the page is at its left.
  async right_side(page) {
    const {width} = await page.evaluate('({width: innerWidth})');
    await page.evaluate(`window.out = 0; demo.actions.dragOut = () => { out++; return new Promise(resolve => window.endDrag = resolve); }`);
    await lift(page, 'Tab 3', await page.point('Tab 7'));
    await page.move(width - 186 - 40, 600);
    await sleep(80);
    assert.equal(await page.evaluate('out'), 1);
    await page.evaluate('endDrag("back")');
    await page.rest();
    await page.release();
    await lift(page, 'Tab 3', await page.point('Pin 2'));
    await drop(page);
    assert.equal((await only(page)).target.section, 'pinned');
  },
  // Reduced motion: everything is in place in the next frame.
  async reduced_motion(page) {
    await page.press(...await page.point('Tab 3'));
    await page.move(...await page.point('Tab 7'), {steps: 6});
    await page.evaluate('frames(2)');
    const tops = await page.evaluate('lines()');
    await sleep(250);
    assert.deepEqual(await page.evaluate('lines()'), tops);
    await page.release();
    await page.rest();
    await only(page);
  },
  async motion_control(page) {
    await page.press(...await page.point('Tab 3'));
    await page.move(...await page.point('Tab 7'), {steps: 6});
    const tops = await page.evaluate('lines()');
    await sleep(250);
    assert.notDeepEqual(await page.evaluate('lines()'), tops);
    await page.key('Escape');
    await page.release();
  },
};

// Drops a row and follows every other row on every frame: none goes away from
// its new place by more than a pixel on the way.
async function noJump(page, name, over) {
  await lift(page, name, await page.point(over));
  await page.evaluate(`window.seen = []; (function look() { seen.push(Object.fromEntries(lines().filter(([title]) => title !== ${JSON.stringify(name)}))); window.looking = requestAnimationFrame(look); })()`);
  await drop(page);
  const seen = await page.evaluate('cancelAnimationFrame(looking); seen');
  assert(seen.length > 10);
  const last = seen.at(-1);
  for (const [title, end] of Object.entries(last)) {
    let from = Infinity;
    for (const frame of seen) {
      const distance = Math.abs(frame[title] - end);
      assert(distance <= from + 1, `${title} jumped from ${from} to ${distance}`);
      from = distance;
    }
  }
}

const optionsOf = name => ({
  query: name === 'right_side' ? 'side=right' : '',
  reducedMotion: name === 'reduced_motion',
});

const asked = process.argv.slice(2);
const [part, parts] = (asked[0]?.match(/^(\d+)\/(\d+)$/)?.slice(1) ?? [1, 1]).map(Number);
const names = asked.length && parts === 1 ? asked : Object.keys(flows).filter((_, index) => index % parts === part - 1);
let failed = 0;
for (const name of names) {
  const {query, reducedMotion} = optionsOf(name);
  const page = await openDrag(query, {width: 900, height: 1000, reducedMotion});
  try {
    const late = sleep(20000).then(() => Promise.reject(Error('no end after 20 s')));
    await Promise.race([flows[name](page), late]);
    late.catch(() => {});
    assert.deepEqual(page.errors, []);
    console.log(`PASS ${name}`);
  } catch (error) {
    failed++;
    console.log(`FAIL ${name}: ${error.stack.split('\n').slice(0, 7).join('\n  ')}`);
  }
  await page.close();
}
console.log(`${names.length - failed} of ${names.length} flows pass`);
process.exit(failed || !names.length ? 1 : 0);
