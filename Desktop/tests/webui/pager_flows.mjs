// End-to-end flows of the Space pager on the demo page (?state=pager: 12
// Spaces, 200 tabs in "Research"). Each flow drives a real Chromium with
// precise wheel gestures and has a control that must show the opposite.
//
//   CHROME=<Chrome for Testing> xvfb-run -a node Desktop/tests/webui/pager_flows.mjs [flow ...]
import assert from 'node:assert/strict';
import {openDemo, sleep} from './browser.mjs';

const kWidth = 186;

// Helpers bound to one page.
async function open(options = {}) {
  const page = await openDemo(options.query ?? 'state=pager', options);
  const {evaluate} = page;
  await evaluate(`
    window.index = () => pager.scrollLeft / pager.clientWidth - 1;
    window.space = id => document.querySelector('[data-open="space"][data-id="' + id + '"]');
    window.list = id => $('space-scroll', space(id));
    window.trace = [];
    pager.addEventListener('scroll', () => trace.push([performance.now(), index()]));
    window.rest = async () => {
      let last;
      do { last = pager.scrollLeft; await frames(8); } while (last !== pager.scrollLeft || pager.hasAttribute('moving'));
    };
    // Goes to a Space without a slide.
    window.enter = async id => {
      demo.actions.switchSpace(id);
      await rest();
      Object.assign(demo.log, {settled: [], blends: [], locked: []});
      trace.length = 0;
    };
    0`);
  return {
    ...page,
    enter: id => evaluate(`enter(${JSON.stringify(id)})`),
    rest: () => evaluate('rest()'),
    // Moves the fingers; positive x goes to the next Space, positive y down.
    swipe: (x, y = 0, {speed = 700, at = 450} = {}) => page.send('Input.synthesizeScrollGesture', {
      x: 90, y: at, xDistance: -x, yDistance: -y, speed, gestureSourceType: 'mouse', preventFling: true}),
    active: () => evaluate('demo.fixture.activeSpaceId'),
    settled: () => evaluate('demo.log.settled'),
    index: () => evaluate('index()'),
  };
}

const flows = {
  // The list moves with the fingers and the Space changes once, at the end.
  async swipe_follows(page) {
    await page.enter('travel');
    const swipe = page.swipe(150, 0, {speed: 300});
    await sleep(350);
    assert.deepEqual(await page.settled(), [], 'no switch while the fingers move');
    assert.equal(await page.active(), 'travel');
    await swipe;
    await page.rest();
    const trace = await page.evaluate('trace');
    const moving = trace.filter(([, at]) => at > 2.1 && at < 2.75);
    assert(moving.length >= 10, `positions during the swipe: ${moving.length}`);
    const [first, last] = [moving[0], moving.at(-1)];
    const speed = (last[1] - first[1]) * kWidth / (last[0] - first[0]) * 1000;
    assert(Math.abs(speed - 300) < 30, `the list moves at ${speed} px/s for fingers at 300 px/s`);
    assert.deepEqual(await page.settled(), ['reading']);
    assert.equal(await page.active(), 'reading');
    assert.equal(await page.index(), 3);
    return `list ${speed.toFixed(0)} px/s for fingers at 300 px/s`;
  },

  // Control: a swipe that is too short returns and switches nothing.
  async short_swipe_returns(page) {
    await page.enter('travel');
    await page.swipe(60);
    await page.rest();
    assert(await page.evaluate('Math.max(...trace.map(([, at]) => at)) > 2.2'), 'the list moved');
    assert.equal(await page.index(), 2);
    assert.deepEqual(await page.settled(), []);
  },

  async diagonal(page) {
    await page.enter('research');
    const top = () => page.evaluate("list('research').scrollTop");
    const start = await top();
    await page.swipe(150, 55);
    await page.rest();
    assert.equal(await page.index(), 6, 'a 20 degree swipe changes the Space');
    assert.equal(await top(), start, 'and leaves the list');

    // Controls: a vertical scroll and a steep diagonal move only the list.
    for (const [x, y] of [[0, 150], [55, 150]]) {
      await page.enter('research');
      const before = await top();
      await page.swipe(x, y);
      await page.rest();
      assert.equal(await page.index(), 5);
      assert(await top() > before + 100, `(${x}, ${y}) scrolls the list`);
    }

    // Control: without the direction lock the list takes the same swipe.
    await page.enter('research');
    await page.evaluate("document.addEventListener('wheel', e => e.stopPropagation(), {capture: true, passive: true})");
    const before = await top();
    await page.swipe(150, 55);
    await page.rest();
    const lost = await page.index() === 5 && await top() > before;
    return `without the lock the list ${lost ? 'takes' : 'does not take'} the swipe`;
  },

  async end_resistance(page) {
    // The row's distance from its place while the fingers pull past the end.
    const pull = async (id, x) => {
      await page.enter(id);
      await page.evaluate(`window.moved = []; window.watching = true;
        (function watch() {
          moved.push(space('${id}').getBoundingClientRect().x);
          if (watching) requestAnimationFrame(watch);
        })()`);
      await page.swipe(x, 0, {speed: 500});
      await page.rest();
      const moved = await page.evaluate('watching = false, moved');
      return {most: moved.reduce((a, b) => Math.abs(b) > Math.abs(a) ? b : a), last: moved.at(-1)};
    };
    const first = await pull('home', -150);
    const end = await pull('archive', 150);
    assert(first.most > 35 && first.most < 75, `first Space moves ${first.most} px`);
    assert(end.most < -35 && end.most > -75, `last Space moves ${end.most} px`);
    assert(Math.abs(first.last) < 0.5 && Math.abs(end.last) < 0.5, 'both return');
    assert.deepEqual(await page.settled(), []);
    // Control: between two Spaces the same pull moves the list all the way.
    const middle = await pull('travel', 150);
    assert(middle.most < -140, `a middle Space moves ${middle.most} px`);
    return `150 px pull: first ${first.most.toFixed(0)} px, last ${end.most.toFixed(0)} px, middle ${middle.most.toFixed(0)} px`;
  },

  // A click slides, and a new input takes over from the current position.
  async takeover(page) {
    await page.enter('home');
    const click = id => page.evaluate(`document.querySelector('[data-open="space-button"][data-id="${id}"]').click()`);
    await page.evaluate(`window.passing = async at => { while (index() < at) await frames(1); return index(); }`);
    const turn = await page.evaluate(`(async () => {
      document.querySelector('[data-open="space-button"][data-id="music"]').click();
      const at = await passing(1.5);
      document.querySelector('[data-open="space-button"][data-id="work"]').click();
      return at;
    })()`);
    assert(turn >= 1.5 && turn < 3.95, `mid-slide at ${turn}`);
    await page.rest();
    assert.equal(await page.index(), 1);
    assert.equal(await page.active(), 'work');
    assert.deepEqual(await page.settled(), [], 'a click is not a swipe');
    const steps = await page.evaluate('trace.slice(1).map(([, at], i) => Math.abs(at - trace[i][1]))');
    assert(Math.max(...steps) < 0.9, `largest step ${Math.max(...steps)} pages`);

    // A swipe during the slide of a click.
    await page.enter('home');
    await click('archive');
    await page.evaluate('passing(1)');
    await page.swipe(-100, 0, {speed: 900});
    await page.rest();
    const at = await page.index();
    assert.equal(at, Math.round(at));
    assert.equal(await page.evaluate('demo.fixture.spaces[index()].space.id'), await page.active(), 'the Space on screen is active');
    assert(at < 11, `the swipe stopped the slide at ${at}`);

    // A click while a swipe snaps to its page.
    await page.enter('travel');
    await page.swipe(130, 0, {speed: 900});
    await click('home');
    await page.rest();
    assert.equal(await page.index(), 0);
    assert.equal(await page.active(), 'home');
    // Control: the same click without the swipe arrives.
    await page.enter('home');
    await click('archive');
    await page.rest();
    assert.equal(await page.index(), 11);
    return `turned at ${turn.toFixed(2)}, largest step ${Math.max(...steps).toFixed(2)} pages; swipe stopped at ${at}`;
  },

  // Browser updates during a swipe change rows, not the pager.
  async update_during_swipe(page) {
    await page.enter('travel');
    const swipe = page.swipe(150, 0, {speed: 300});
    for (let turn = 0; turn < 5; turn++) {
      await sleep(70);
      await page.evaluate(`demo.updateTab(demo.fixture.spaces[2].tabs[0].id, tab => ({...tab, title: 'Loading ${turn}'})), demo.update()`);
    }
    await swipe;
    await page.rest();
    assert.deepEqual(await page.settled(), ['reading']);
    assert.equal(await page.evaluate("$('tab-label', $('tab-list', space('travel'))).textContent"), 'Loading 4');
    assert(await page.evaluate('trace.every(([, at], i) => !i || at >= trace[i - 1][1] - 0.01)'), 'the list never jumps back');
    // Control: a Space change from the browser does move the pager.
    await page.evaluate("demo.actions.switchSpace('home')");
    await page.rest();
    assert.equal(await page.index(), 0);
  },

  // The Space list can change under the pager.
  async spaces_change(page) {
    await page.enter('reading');
    await page.evaluate("demo.fixture.spaces.splice(0, 1), demo.update(), frames(3)");
    assert.equal(await page.index(), 2, 'the same Space stays in view');
    await page.evaluate("demo.fixture.spaces.reverse(), demo.update(), frames(3)");
    assert.equal(await page.index(), 8);
    await page.send('Emulation.setDeviceMetricsOverride', {width: 300, height: 700, deviceScaleFactor: 1, mobile: false});
    await page.evaluate("document.querySelector('[data-demo=sidebar-view]').style.width = '260px', frames(4)");
    assert.equal(await page.evaluate('pager.clientWidth'), 260);
    assert.equal(await page.index(), 8, 'and after a resize');
    assert.deepEqual(await page.settled(), []);
  },

  async locked_space(page) {
    await page.enter('garden');
    // Half of the locked Space comes into view and goes away: no prompt.
    await page.swipe(80);
    await page.rest();
    assert.deepEqual(await page.evaluate('demo.log.locked'), []);
    const swipe = page.swipe(150, 0, {speed: 300});
    await sleep(350);
    assert.deepEqual(await page.evaluate('demo.log.locked'), [], 'no prompt during the swipe');
    await swipe;
    await page.rest();
    assert.deepEqual(await page.evaluate('demo.log.locked'), ['vault'], 'one prompt at rest');
    assert.equal(await page.evaluate("space('vault').hasAttribute('locked') && list('vault').inert"), true);
    assert(!await page.evaluate("space('vault').textContent.includes('Vault tab')"), 'titles stay out of the page');
    // Control: an unlocked Space asks for nothing and shows its titles.
    await page.swipe(150);
    await page.rest();
    assert.equal(await page.active(), 'studio');
    assert.equal((await page.evaluate('demo.log.locked')).length, 1);
    assert(await page.evaluate("space('studio').textContent.includes('Studio tab')"));
  },

  async essentials(page) {
    // Position of the first tile of the visible group during a swipe.
    const travel = async (from, x) => {
      await page.enter(from);
      await page.evaluate(`window.tile = document.querySelector('[data-open="essentials"]:not([inert]) > *');
        window.moved = []; window.start = tile.getBoundingClientRect().x;
        pager.addEventListener('scroll', () => moved.push(tile.getBoundingClientRect().x - start))`);
      await page.swipe(x);
      await page.rest();
      return page.evaluate('Math.max(...moved.map(Math.abs))');
    };
    const fixed = await travel('travel', 150);
    assert(fixed < 0.5, `shared Essentials move ${fixed} px`);
    // Control: "Client" has its own.
    const own = await travel('studio', 150);
    assert(own > 100, `separate Essentials move ${own} px`);
    assert.equal(await page.active(), 'client');
    const shown = await page.evaluate(`[...document.querySelectorAll('[data-open="essentials"] [data-open="tab"]')]
      .filter(tab => tab.contains(document.elementFromPoint(tab.getBoundingClientRect().x + 10, tab.getBoundingClientRect().y + 10)))
      .map(tab => tab.getAttribute('aria-label'))`);
    assert.deepEqual(shown, ['Client mail', 'Client chat']);
    const again = await travel('client', 150);
    assert(again < 0.5, `two Spaces with the same container: ${again} px`);
    return `shared ${fixed} px, separate ${own.toFixed(0)} px`;
  },

  async scroll_offsets(page) {
    const visible = id => page.evaluate(`(() => {
      const box = list('${id}').getBoundingClientRect();
      const row = list('${id}').querySelector('[aria-selected=true], [resumes]').getBoundingClientRect();
      return row.top >= box.top - 1 && row.bottom <= box.bottom + 1;
    })()`);
    // Tab 151 of "Research" is in view before the Space ever was active.
    assert(await page.evaluate("list('research').scrollTop") > 1000);
    assert(await visible('research'), 'the tab to resume is in view');
    await page.enter('research');
    assert(await visible('research'));
    await page.evaluate("list('research').scrollTop = 400, frames(2)");
    await page.swipe(150);
    await page.rest();
    await page.swipe(-150);
    await page.rest();
    assert.equal(await page.active(), 'research');
    assert.equal(await page.evaluate("list('research').scrollTop"), 400, 'the offset stays');
    // Control: a new active tab does scroll into view.
    await page.evaluate('demo.actions.activate(demo.fixture.spaces[5].tabs[190].id)');
    await sleep(700);
    assert(await visible('research'), 'the new active tab is in view');
    assert(await page.evaluate("list('research').scrollTop") > 1000);
  },

  // A tab event writes only the rows it concerns.
  async row_updates(page) {
    await page.enter('research');
    const touched = change => page.evaluate(`(async () => {
      const rows = new Set(); let records = 0;
      const observer = new MutationObserver(list => {
        for (const {target} of list) {
          records++;
          rows.add((target.closest ?? target.parentElement.closest).call(target.closest ? target : target.parentElement, '[data-open="tab"]') ?? target);
        }
      });
      observer.observe($('sidebar'), {subtree: true, childList: true, characterData: true, attributes: true});
      ${change};
      await frames(3);
      observer.disconnect();
      return {records, rows: [...rows].map(row => row.getAttribute('aria-label') ?? row.dataset.open)};
    })()`);
    const tabs = 'demo.fixture.spaces[5].tabs';
    const title = await touched(`demo.updateTab(${tabs}[149].id, tab => ({...tab, title: 'New title'})), demo.update()`);
    assert.deepEqual(title.rows, ['New title']);
    // Control: the count is real. Three changed tabs are three rows.
    const three = await touched(`for (const i of [3, 4, 5]) demo.updateTab(${tabs}[i].id, tab => ({...tab, audible: true})); demo.update()`);
    assert.equal(three.rows.length, 3);
    const none = await touched('demo.update()');
    assert.equal(none.records, 0, JSON.stringify(none));
    const other = await touched(`demo.updateTab(demo.fixture.spaces[1].tabs[0].id, tab => ({...tab, title: 'Mail (1)'})), demo.update()`);
    assert.deepEqual(other.rows, ['Mail (1)'], 'a row in another Space');
    const close = await touched(`demo.actions.close(${tabs}[10].id)`);
    assert.deepEqual(close.rows, ['Tabs'], JSON.stringify(close));
    const move = await touched(`${tabs}.push(${tabs}.shift()), demo.update()`);
    assert.equal(move.records, 2, 'a moved row is one removal and one insertion');
    return `title change: ${title.records} records in 1 of 200 rows`;
  },

  async switcher(page) {
    const seen = () => page.evaluate(`[...document.querySelectorAll('[data-open="space-button"]')].filter(button => {
      const {x, y, width, height} = button.getBoundingClientRect();
      return button.contains(document.elementFromPoint(x + width / 2, y + height / 2));
    }).map(button => button.dataset.id)`);
    const all = await page.evaluate('demo.fixture.spaces.map(data => data.space.id)');
    const reached = new Set();
    for (const id of all) {
      await page.enter(id);
      const now = await seen();
      assert(now.includes(id), `the active icon ${id} is in view`);
    }
    // A plain mouse wheel reaches every icon.
    await page.enter('travel');
    const {x, y} = await page.evaluate("(({x, y}) => ({x, y}))($('space-switcher').getBoundingClientRect())");
    for (let turn = 0; turn < 12; turn++) {
      (await seen()).forEach(id => reached.add(id));
      await page.send('Input.dispatchMouseEvent', {type: 'mouseWheel', x: x + 20, y: y + 10, deltaX: 0, deltaY: turn < 4 ? -60 : 30});
      await sleep(120);
    }
    assert.deepEqual([...reached].sort(), [...all].sort());
    // Control: not all icons fit at once, so the scroll is needed.
    const once = (await seen()).length;
    assert(once < all.length);
    return `${once} of ${all.length} icons fit at once`;
  },

  // Only the active page takes focus and the pointer.
  async inactive_pages(page) {
    await page.enter('travel');
    const state = await page.evaluate(`({
      live: [...document.querySelectorAll('[data-open="space-page"]:not([inert]) > *')].map(node => node.dataset.id),
      active: [...document.querySelectorAll('[data-open="space"][active]')].map(node => node.dataset.id),
      mounted: document.querySelectorAll('[data-open="space"]').length,
      tabs: document.querySelectorAll('[data-open="tab"]').length,
    })`);
    assert.deepEqual(state.live, ['travel']);
    assert.deepEqual(state.active, ['travel']);
    assert.equal(state.mounted, 12);
    assert(state.tabs > 300);
    return `${state.tabs} rows mounted`;
  },

  async reduced_motion(page) {
    await page.enter('home');
    await page.evaluate(`window.fades = 0;
      const start = document.startViewTransition.bind(document);
      document.startViewTransition = change => { fades++; return start(change); };
      document.querySelector('[data-open="space-button"][data-id="music"]').click()`);
    await page.rest();
    assert.equal(await page.index(), 4);
    assert.equal(await page.evaluate('fades'), 1);
    assert.deepEqual(await page.evaluate('trace.filter(([, at]) => at % 1).length'), 0, 'no position between two Spaces');
    assert(await page.evaluate('demo.log.blends.filter(([, , t]) => t > 0 && t < 1).length') >= 3, 'the frame fades too');
    assert.deepEqual(await page.evaluate('demo.log.blends.at(-1)'), ['music', 'music', 0]);
    // A swipe cross-fades in place.
    await page.evaluate(`window.seen = [];
      (function watch() {
        seen.push(['music', 'research'].map(id => {
          const body = space(id);
          return [body.getBoundingClientRect().x, +getComputedStyle(body).opacity];
        }));
        requestAnimationFrame(watch);
      })()`);
    await page.swipe(150);
    await page.rest();
    assert.equal(await page.active(), 'research');
    const seen = await page.evaluate('seen');
    const middle = seen.filter(([, [, opacity]]) => opacity > 0.1 && opacity < 0.9);
    assert(middle.length >= 3, `${middle.length} blend steps`);
    for (const [[x1, o1], [x2, o2]] of middle) {
      assert(Math.abs(x1) < 0.6 && Math.abs(x2) < 0.6, `pages stay in place: ${x1}, ${x2}`);
      assert(Math.abs(o1 + o2 - 1) < 0.02);
    }
  },
  // Control: without the preference the same click slides.
  async motion_control(page) {
    await page.enter('home');
    await page.evaluate(`document.querySelector('[data-open="space-button"][data-id="music"]').click()`);
    await page.rest();
    assert(await page.evaluate('trace.filter(([, at]) => at % 1).length') >= 5);
  },
};
const kOptions = {reduced_motion: {reducedMotion: true}};

const names = process.argv.length > 2 ? process.argv.slice(2) : Object.keys(flows);
let failed = 0;
async function worker() {
  for (let name; (name = names.shift());) {
    const page = await open(kOptions[name]);
    try {
      const note = await flows[name](page);
      assert.deepEqual(page.errors, []);
      console.log(`PASS ${name}${note ? ': ' + note : ''}`);
    } catch (error) {
      failed++;
      console.log(`FAIL ${name}: ${error.stack.split('\n').slice(0, 6).join('\n  ')}`);
    }
    await page.close();
  }
}
const total = names.length;
await Promise.all([worker(), worker(), worker(), worker()]);
console.log(`${total - failed} of ${total} flows pass`);
process.exitCode = failed || !total ? 1 : 0;
