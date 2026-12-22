// Pictures of the moving and the keyboard states of the Lift look, one PNG each.
//   CHROME=<Chrome> CHROME_ARGS=--headless=new node brand/lift/tools/shoot-states.mjs <out dir>
import {writeFileSync, mkdirSync} from 'node:fs';
import {openDemo, sleep} from '../../../Desktop/tests/webui/browser.mjs';
const out = process.argv[2];
mkdirSync(out, {recursive: true});
const kPause = ms => `document.getAnimations().forEach(a => { if (a instanceof CSSTransition || a.animationName === 'lift-rise') { a.pause(); a.currentTime = ${ms}; } }), 0`;

async function theme(t) {
  const page = await openDemo(`state=lift&theme=${t}&brand=lift`, {scale: 2, height: 620});
  const save = async name => writeFileSync(`${out}/${t}-${name}.png`, await page.screenshot());
  await sleep(700);
  // Focus ring on the active tab, and one more tab chosen.
  await page.evaluate(`(() => { const rows = document.querySelectorAll('[data-open=space][active] [data-open=tabs] [data-open=tab]');
    rows[1].setAttribute('multiselected', ''); })(), 0`);
  await page.send('Input.dispatchKeyEvent', {type: 'keyDown', key: 'Tab', code: 'Tab', windowsVirtualKeyCode: 9});
  await page.evaluate(`document.querySelector('[data-open=space][active] [data-open=tabs] [data-open=tab][selected]').focus({focusVisible: true}), 0`);
  await sleep(200);
  await save('focus');
  await page.evaluate(`document.activeElement.blur(), document.querySelector('[data-open=library]').setAttribute('finished', ''), 0`);
  for (const ms of [0, 90, 162, 260, 359]) {
    await page.evaluate(kPause(ms));
    await sleep(60);
    await save('lift-' + ms);
  }
  await page.evaluate(`document.querySelector('[data-open=library]').removeAttribute('finished'), 0`);
  // The light: jump to the next Space, then hold the 300 ms transition at four times.
  await page.evaluate(`demo.actions.switchSpace('work'), new Promise(done => setTimeout(done, 700))`);
  await page.evaluate(`(() => { const s = document.querySelector('[data-open=space][active]'); s.removeAttribute('active'); s.offsetWidth; s.setAttribute('active', ''); s.offsetWidth; })(), 0`);
  for (const ms of [0, 100, 200, 300]) {
    await page.evaluate(kPause(ms));
    await sleep(60);
    await save('light-' + ms);
  }
  await page.close();
}
await Promise.all(['light', 'dark'].map(theme));
