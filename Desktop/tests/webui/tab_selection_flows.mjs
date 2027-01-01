// WebUI verification flow for sidebar Cmd/Ctrl-click and Shift-click tab selection.
//
//   CHROME=<Chrome for Testing> xvfb-run -a node Desktop/tests/webui/tab_selection_flows.mjs
import assert from 'node:assert/strict';
import {openDrag} from './drag_driver.mjs';

const kAlt = 1;
const kAccel = process.platform === 'darwin' ? 4 : 2;
const kShift = 8;

async function clickRow(page, name, modifiers = 0) {
  await page.evaluate(`row(${JSON.stringify(name)}).scrollIntoView({block: 'center', behavior: 'instant'})`);
  const [x, y] = await page.point(name);
  await page.mouse('mouseMoved', x, y, {buttons: 0, modifiers});
  await page.mouse('mousePressed', x, y, {modifiers});
  await page.mouse('mouseReleased', x, y, {modifiers});
  await page.evaluate('frames(2)');
}

async function selectedState(page) {
  return page.evaluate(`(() => {
    const active = [...document.querySelectorAll('[data-open=space-pager] [data-open=tab]')]
      .filter(el => !el.closest('[inert]') && el.getAttribute('aria-selected') === 'true')
      .map(el => el.getAttribute('aria-label'));
    const multi = [...document.querySelectorAll('[data-open=space-pager] [data-open=tab][multiselected]')]
      .filter(el => !el.closest('[inert]'))
      .map(el => el.getAttribute('aria-label'));
    const text = window.getSelection()?.toString() || '';
    return {active, multi, text};
  })()`);
}

async function run() {
  const page = await openDrag();
  try {
    // Record action calls and mark Tab 3 as sleeping (unloaded).
    await page.evaluate(`(() => {
      window.__calls = [];
      const origActivate = demo.actions.activate.bind(demo.actions);
      const origRange = demo.actions.selectRange.bind(demo.actions);
      demo.actions.activate = (id, split, toggle) => {
        window.__calls.push(['activate', id, Boolean(split), Boolean(toggle)]);
        return origActivate(id, split, toggle);
      };
      demo.actions.selectRange = (ids, additive) => {
        window.__calls.push(['selectRange', ids, Boolean(additive)]);
        return origRange(ids, additive);
      };
      demo.updateTab(row('Tab 3').dataset.id, t => ({...t, unloaded: true}));
      demo.update();
    })()`);

    // 1. Accel-click adds sleeping Tab 3 without activating or waking it.
    await clickRow(page, 'Tab 3', kAccel);
    let st = await selectedState(page);
    assert.deepEqual(st.active, ['Tab 2']);
    assert.deepEqual(st.multi, ['Tab 2', 'Tab 3']);
    assert.equal(await page.evaluate(`row('Tab 3').hasAttribute('unloaded')`), true);

    // Accel-click again removes Tab 3; Tab 2 stays active and Tab 3 stays asleep.
    await clickRow(page, 'Tab 3', kAccel);
    st = await selectedState(page);
    assert.deepEqual(st.active, ['Tab 2']);
    assert.deepEqual(st.multi, []);
    assert.equal(await page.evaluate(`row('Tab 3').hasAttribute('unloaded')`), true);

    // 2. Shift-click across the pinned/normal boundary skips collapsed folders
    // (Inner inside Work, and Reading) and selects no text.
    await clickRow(page, 'Pin 1');
    st = await selectedState(page);
    assert.deepEqual(st.active, ['Pin 1']);
    assert.deepEqual(st.multi, []);

    await clickRow(page, 'Tab 2', kShift);
    st = await selectedState(page);
    assert.deepEqual(st.active, ['Pin 1']);
    assert.deepEqual(st.multi, ['Pin 1', 'Work 1', 'Work 2', 'Pin 2', 'Tab 1', 'Tab 2']);
    assert.equal(st.text, '');
    // Verify no collapsed folder rows or Essentials or other Spaces were sent.
    const rangeCall = await page.evaluate(`window.__calls.findLast(c => c[0] === 'selectRange')`);
    assert.equal(rangeCall[2], false);
    assert.equal(rangeCall[1].length, 6);

    // 3. Plain Shift-click replaces earlier selection; Accel+Shift-click adds.
    await clickRow(page, 'Pin 2', kShift);
    st = await selectedState(page);
    assert.deepEqual(st.multi, ['Pin 1', 'Work 1', 'Work 2', 'Pin 2']);

    await clickRow(page, 'Tab 3', kAccel);
    await clickRow(page, 'Tab 5', kAccel | kShift);
    st = await selectedState(page);
    assert.deepEqual(st.active, ['Pin 1']);
    assert.deepEqual(st.multi, ['Pin 1', 'Work 1', 'Work 2', 'Pin 2', 'Tab 3', 'Tab 4', 'Tab 5']);
    assert.equal(await page.evaluate(`row('Tab 3').hasAttribute('unloaded')`), true);
    assert.equal(st.text, '');

    // 4. Essentials are included only when they lie in the range as shown.
    await clickRow(page, 'Essential 3');
    await clickRow(page, 'Pin 1', kShift);
    st = await selectedState(page);
    assert.deepEqual(st.active, ['Essential 3']);
    assert.deepEqual(st.multi, ['Essential 3', 'Essential 4', 'Pin 1']);

    // 5. Reverse Shift-click sends anchor first and clicked row last.
    await clickRow(page, 'Tab 5');
    await clickRow(page, 'Tab 3', kShift);
    st = await selectedState(page);
    assert.deepEqual(st.active, ['Tab 5']);
    assert.deepEqual(st.multi, ['Tab 3', 'Tab 4', 'Tab 5']);
    const revCall = await page.evaluate(`window.__calls.findLast(c => c[0] === 'selectRange')`);
    assert.deepEqual(
      revCall[1],
      await page.evaluate(`['Tab 5', 'Tab 4', 'Tab 3'].map(n => row(n).dataset.id)`),
    );

    // 6. Deselecting the active tab while others stay selected brings another into view.
    await clickRow(page, 'Tab 5', kAccel);
    st = await selectedState(page);
    assert.deepEqual(st.active, ['Tab 3']);
    assert.deepEqual(st.multi, ['Tab 3', 'Tab 4']);

    // 7. External active-tab change resets the stale anchor to the new active tab.
    await page.evaluate(`demo.actions.activate(row('Tab 1').dataset.id)`);
    await page.evaluate('frames(2)');
    await clickRow(page, 'Tab 3', kShift);
    st = await selectedState(page);
    assert.deepEqual(st.active, ['Tab 1']);
    assert.deepEqual(st.multi, ['Tab 1', 'Tab 2', 'Tab 3']);

    // 8. Alt-click keeps its split meaning (toggleSplit = true).
    await clickRow(page, 'Tab 4', kAlt);
    const altCall = await page.evaluate(`window.__calls.at(-1)`);
    assert.equal(altCall[0], 'activate');
    assert.equal(altCall[2], true);
    assert.equal(altCall[3], false);

    assert.deepEqual(page.errors, [], 'page errors');
    console.log('tab_selection PASS');
  } finally {
    await page.close();
  }
}

run().catch(err => {
  console.error(err);
  process.exit(1);
});
