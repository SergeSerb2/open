// CHROME=<Chrome for Testing> xvfb-run -a node Desktop/tests/webui/narrow_flow.mjs
// Check the demo toolbar. sidebar_reveal_flows.py narrow_history covers Views.
import assert from 'node:assert/strict';
import {openDemo} from './browser.mjs';

const page = await openDemo('frame=mac', {width: 169});
try {
  const row = () => page.evaluate(`(() => {
    const controls = [...document.querySelectorAll('[data-demo=top-buttons] button')];
    return controls.map(button => {
      const {x, width} = button.getBoundingClientRect();
      return {x, width, visible: button.checkVisibility({visibilityProperty: true}), enabled: !button.disabled};
    });
  })()`);
  const animation = () => page.evaluate(
      "getComputedStyle(document.querySelector('[action=back]')).animationName");
  const initial = await row();
  assert.deepEqual(initial.map(c => c.visible), [false, true, false, false, true]);
  await page.evaluate("history.pushState(null, '', '#second')");
  const next = await row();
  assert.notEqual(await animation(), 'none');
  assert.deepEqual(next.slice(1).map(c => c.visible), [true, true, true, true]);
  assert.deepEqual(next.slice(2, 4).map(c => c.enabled), [true, false]);
  assert.deepEqual([next[1], next[4]], [initial[1], initial[4]]);
  await page.evaluate(`new Promise(resolve => {
    window.addEventListener('popstate', () => resolve(true), {once: true});
    document.querySelector('[action=back]').click();
  })`);
  const previous = await row();
  assert.deepEqual(previous.slice(2, 4).map(c => [c.visible, c.enabled]), [[true, false], [true, true]]);
  // Start again without history. Check both sides of the four-target boundary.
  await page.send('Page.resetNavigationHistory');
  const loaded = new Promise(resolve => page.onEvent(({method}) => {
    if (method === 'Page.loadEventFired') resolve();
  }));
  await page.send('Page.reload');
  await loaded;
  const resize = width => page.send('Emulation.setDeviceMetricsOverride',
      {width, height: 700, deviceScaleFactor: 1, mobile: false});
  const threshold = initial[1].x + 4 * 28 + (169 - initial[4].x - initial[4].width);
  await resize(threshold - 1);
  assert.deepEqual((await row()).slice(2, 4).map(c => c.visible), [false, false]);
  await page.send('Emulation.setEmulatedMedia',
      {features: [{name: 'prefers-reduced-motion', value: 'reduce'}]});
  await resize(threshold);
  assert.equal(await animation(), 'none');
  const wide = await row();
  assert.deepEqual(wide.slice(2, 4).map(c => [c.visible, c.enabled, c.width]), [[true, false, 28], [true, false, 28]]);
  assert.deepEqual(page.errors, []);
  console.log('PASS narrow_history');
} finally {
  await page.close();
}
