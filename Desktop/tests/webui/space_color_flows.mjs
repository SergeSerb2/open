// End-to-end WebUI flows for the Space color picker in real Chrome 160.
//
// Exercises drag, add, remove, cloth, exact outside color preservation,
// sliders, No color, Done, Enter, Escape, keyboard (1%/10% arrows + Delete +
// slider semantics), reduced motion, and no save storm; and writes light and
// dark visual comparison sheets next to mock.png into .re/space-color/.
//
//   CHROME=<Chrome for Testing> xvfb-run -a node Desktop/tests/webui/space_color_flows.mjs
import assert from 'node:assert/strict';
import {mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join, resolve} from 'node:path';
import {fileURLToPath} from 'node:url';
import {openDemo, openPage, sleep} from './browser.mjs';
import {build} from './build.mjs';

const kWeb = fileURLToPath(new URL('../../webui', import.meta.url));
const kOutDir = resolve(process.cwd(), '.re/space-color');
const kMockPng = '/home/serge/.t3/worktrees/open/t3-a2e3a31d-56ec16b3dde32041/.re/climb/space-color/mock.png';
const kForbidden = /\b(zen|arc)\b/i;

let builtRoot = null;
function ensureBuilt() {
  if (builtRoot) return builtRoot;
  builtRoot = mkdtempSync(join(tmpdir(), 'open-space-color-'));
  process.on('exit', () => rmSync(builtRoot, {recursive: true, force: true}));
  build(kWeb, builtRoot);
  writeFileSync(join(builtRoot, 'pipe.js'), `
const on = {};
window.calls = [];
window.send = (name, ...values) => (on[name] ?? []).forEach(cb => cb(...values));
export const listen = new Proxy({}, {
  get: (_, name) => name === '$'
      ? {bindNewPipeAndPassRemote: () => ({})}
      : {addListener: cb => (on[name] ??= []).push(cb)},
});
export const remote = new Proxy({}, {
  get: (_, name) => (...values) => {
    window.calls.push({name, time: performance.now(), values: structuredClone(values)});
    return Promise.resolve({});
  },
});
`);
  return builtRoot;
}

function makeModel(overrides = {}) {
  return {
    spaceId: 'space-1',
    spaceName: 'Morning',
    anchorX: 150,
    anchorY: 92,
    right: false,
    hasTheme: true,
    colors: [{r: 255, g: 94, b: 10}],
    opacity: 0.55,
    minOpacity: 0.3,
    texture: 0.35,
    ...overrides,
  };
}

async function openPicker(model = makeModel(), options = {}) {
  const page = await openPage('overlays/space-color/space-color.html', {
    root: ensureBuilt(),
    width: options.width ?? 640,
    height: options.height ?? 520,
    scale: options.scale ?? 1,
    reducedMotion: options.reducedMotion ?? false,
    media: {'prefers-color-scheme': options.scheme ?? 'light'},
  });
  await page.evaluate(`new Promise(done => (function wait() {
    window.send ? done() : setTimeout(wait, 10);
  })())`);
  await page.evaluate(`window.send('update', ${JSON.stringify(model)}); 0`);
  await page.evaluate(`new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)))`);
  return page;
}

async function flowDrag() {
  const page = await openPicker(makeModel({colors: [{r: 255, g: 94, b: 10}]}));
  try {
    const before = await page.evaluate(`(() => {
      const pick = document.querySelector('.pick');
      const dot = document.querySelector('.dot.a');
      return {
        width: Math.round(pick.getBoundingClientRect().width),
        left: parseFloat(dot.style.left),
        top: parseFloat(dot.style.top),
      };
    })()`);
    assert.equal(before.width, 316, `expected 316 px popover, got ${before.width}`);

    // Drag primary dot smoothly to (70%, 50%) on the field.
    await page.evaluate(`(() => {
      window.calls.length = 0;
      const field = document.querySelector('.field');
      const dot = document.querySelector('.dot.a');
      const r = field.getBoundingClientRect();
      const at = (fx, fy) => ({
        pointerId: 1, button: 0, buttons: 1, bubbles: true, cancelable: true,
        clientX: r.left + r.width * fx, clientY: r.top + r.height * fy,
      });
      dot.dispatchEvent(new PointerEvent('pointerdown', at(0.2, 0.7)));
      field.dispatchEvent(new PointerEvent('pointermove', at(0.45, 0.6)));
      field.dispatchEvent(new PointerEvent('pointermove', at(0.7, 0.5)));
      field.dispatchEvent(new PointerEvent('pointerup', at(0.7, 0.5)));
    })()`);

    const after = await page.evaluate(`(() => {
      const dot = document.querySelector('.dot.a');
      return {
        left: parseFloat(dot.style.left),
        top: parseFloat(dot.style.top),
        previews: window.calls.filter(c => c.name === 'preview'),
        saves: window.calls.filter(c => c.name === 'save'),
      };
    })()`);
    assert(Math.abs(after.left - 70) < 0.5, `dot did not follow pointer X: ${after.left}`);
    assert(Math.abs(after.top - 50) < 0.5, `dot did not follow pointer Y: ${after.top}`);
    assert.equal(after.previews.length, 2, `expected live preview per move, got ${after.previews.length}`);
    assert.equal(after.saves.length, 0, 'drag should not immediately storm save');
    // Second preview should be cool blue/violet around x=0.7.
    const c = after.previews[1].values[0][0];
    assert(c.b > c.r, `expected blue-ish stop at x=0.7, got ${JSON.stringify(c)}`);
    assert.equal(page.errors.length, 0, page.errors.join('\n'));
  } finally {
    await page.close();
  }
}

async function flowAddRemoveAndMotion() {
  const page = await openPicker(makeModel({colors: [{r: 235, g: 110, b: 60}]}));
  try {
    // Initially 1 dot: remove disabled, add enabled.
    const init = await page.evaluate(`({
      dots: document.querySelectorAll('.dot').length,
      remOff: document.querySelector('[data-action=remove]').disabled,
      addOff: document.querySelector('[data-action=add]').disabled,
      path: document.querySelector('.thread path').getAttribute('d'),
    })`);
    assert.equal(init.dots, 1);
    assert.equal(init.remOff, true);
    assert.equal(init.addOff, false);
    assert.equal(init.path, null);

    // Click +: second dot emerges from main dot over 220 ms.
    await page.evaluate(`document.querySelector('[data-action=add]').click()`);
    const mid = await page.evaluate(`new Promise(resolve => requestAnimationFrame(() => {
      const a = document.querySelectorAll('.dot')[0];
      const b = document.querySelectorAll('.dot')[1];
      resolve({
        ax: parseFloat(a.style.left), ay: parseFloat(a.style.top),
        bx: parseFloat(b.style.left), by: parseFloat(b.style.top),
        path: document.querySelector('.thread path').getAttribute('d'),
      });
    }))`);
    assert(mid.path && mid.path.startsWith('M'), 'dashed thread should appear');
    await sleep(280);
    const settled = await page.evaluate(`(() => {
      const a = document.querySelectorAll('.dot')[0];
      const b = document.querySelectorAll('.dot')[1];
      return {
        ax: parseFloat(a.style.left), ay: parseFloat(a.style.top),
        bx: parseFloat(b.style.left), by: parseFloat(b.style.top),
      };
    })()`);
    // 40 degrees of hue out of 345 deg = 11.59% width.
    const dx = Math.abs(settled.bx - settled.ax);
    assert(dx >= 10.5 && dx <= 12.6, `expected ~11.6% hue offset (~40 deg), got ${dx}`);
    assert(Math.abs(mid.bx - settled.ax) < Math.abs(settled.bx - settled.ax) + 0.1,
           'emerge animation should travel from main dot');

    // Add third dot -> + disables.
    await page.evaluate(`document.querySelector('[data-action=add]').click()`);
    await sleep(280);
    const three = await page.evaluate(`({
      dots: document.querySelectorAll('.dot').length,
      addOff: document.querySelector('[data-action=add]').disabled,
      remOff: document.querySelector('[data-action=remove]').disabled,
    })`);
    assert.equal(three.dots, 3);
    assert.equal(three.addOff, true);
    assert.equal(three.remOff, false);

    // Remove twice -> back to 1 dot, - disables.
    await page.evaluate(`document.querySelector('[data-action=remove]').click();
                         document.querySelector('[data-action=remove]').click();`);
    const one = await page.evaluate(`({
      dots: document.querySelectorAll('.dot').length,
      remOff: document.querySelector('[data-action=remove]').disabled,
      addOff: document.querySelector('[data-action=add]').disabled,
    })`);
    assert.equal(one.dots, 1);
    assert.equal(one.remOff, true);
    assert.equal(one.addOff, false);
    assert.equal(page.errors.length, 0, page.errors.join('\n'));
  } finally {
    await page.close();
  }
}

async function flowReducedMotion() {
  const page = await openPicker(makeModel({colors: [{r: 235, g: 110, b: 60}]}), {reducedMotion: true});
  try {
    const immediate = await page.evaluate(`(() => {
      document.querySelector('[data-action=add]').click();
      const a = document.querySelectorAll('.dot')[0];
      const b = document.querySelectorAll('.dot')[1];
      return {ax: parseFloat(a.style.left), bx: parseFloat(b.style.left)};
    })()`);
    const dx = Math.abs(immediate.bx - immediate.ax);
    assert(dx >= 10.5 && dx <= 12.6, `reduced motion dot should appear immediately at target, got dx=${dx}`);
    assert.equal(page.errors.length, 0, page.errors.join('\n'));
  } finally {
    await page.close();
  }
}

async function flowClothAndOutsideExactColor() {
  // Open with an outside/imported exact color that is not on the field curve.
  const exact = {r: 51, g: 119, b: 170};
  const page = await openPicker(makeModel({colors: [exact]}));
  try {
    // Changing Strength slider must keep the exact outside color untouched!
    await page.evaluate(`(() => {
      window.calls.length = 0;
      const slider = document.querySelector('[data-control=strength]');
      slider.value = '0.7';
      slider.dispatchEvent(new Event('input', {bubbles: true}));
    })()`);
    const preserved = await page.evaluate(`window.calls.find(c => c.name === 'preview').values[0][0]`);
    assert.deepEqual(preserved, exact, 'outside color must stay exact until dot moves');

    // Click Lagoon cloth (#10d6c6 = 16, 214, 198): sets active primary dot exactly.
    await page.evaluate(`(() => {
      window.calls.length = 0;
      document.querySelector('[data-cloth=Lagoon]').click();
    })()`);
    const cloth1 = await page.evaluate(`({
      pressed: document.querySelector('[data-cloth=Lagoon]').getAttribute('aria-pressed'),
      color: window.calls.find(c => c.name === 'preview').values[0][0],
    })`);
    assert.equal(cloth1.pressed, 'true');
    assert.deepEqual(cloth1.color, {r: 16, g: 214, b: 198});

    // Add a second dot (becomes active), then click Dawn cloth (#ec6a9c = 236, 106, 156).
    await page.evaluate(`document.querySelector('[data-action=add]').click()`);
    await sleep(260);
    await page.evaluate(`(() => {
      window.calls.length = 0;
      document.querySelector('[data-cloth=Dawn]').click();
    })()`);
    const cloth2 = await page.evaluate(`window.calls.find(c => c.name === 'preview').values[0]`);
    assert.deepEqual(cloth2[0], {r: 16, g: 214, b: 198}, 'primary dot must stay Lagoon');
    assert.deepEqual(cloth2[1], {r: 236, g: 106, b: 156}, 'active second dot must become Dawn');
    assert.equal(page.errors.length, 0, page.errors.join('\n'));
  } finally {
    await page.close();
  }
}

async function flowSlidersNoColorDoneEscape() {
  const page = await openPicker(makeModel({minOpacity: 0.25, opacity: 0.5, texture: 0.4}));
  try {
    const controls = await page.evaluate(`(() => {
      const s = document.querySelector('[data-control=strength]');
      const w = document.querySelector('[data-control=weave]');
      return {
        sTag: s.tagName, sType: s.type, sMin: s.min, sMax: s.max,
        wTag: w.tagName, wType: w.type, wMin: w.min, wMax: w.max,
      };
    })()`);
    assert.equal(controls.sTag, 'INPUT');
    assert.equal(controls.sType, 'range');
    assert.equal(controls.sMin, '0.25');
    assert.equal(controls.sMax, '0.8');
    assert.equal(controls.wTag, 'INPUT');
    assert.equal(controls.wType, 'range');
    assert.equal(controls.wMin, '0');
    assert.equal(controls.wMax, '1');

    // Move sliders.
    await page.evaluate(`(() => {
      window.calls.length = 0;
      const s = document.querySelector('[data-control=strength]');
      s.value = '0.75';
      s.dispatchEvent(new Event('input', {bubbles: true}));
      const w = document.querySelector('[data-control=weave]');
      w.value = '0.8';
      w.dispatchEvent(new Event('input', {bubbles: true}));
    })()`);
    const lastSlider = await page.evaluate(`window.calls.filter(c => c.name === 'preview').at(-1).values`);
    assert(Math.abs(lastSlider[1] - 0.75) < 0.001);
    assert(Math.abs(lastSlider[2] - 0.8) < 0.001);

    // No color removes dots.
    await page.evaluate(`(() => {
      window.calls.length = 0;
      document.querySelector('[data-action=clear]').click();
    })()`);
    const cleared = await page.evaluate(`({
      dots: document.querySelectorAll('.dot').length,
      previewColors: window.calls.find(c => c.name === 'preview').values[0],
    })`);
    assert.equal(cleared.dots, 0);
    assert.equal(cleared.previewColors.length, 0);

    // Escape cancels without saving.
    await page.evaluate(`(() => {
      window.calls.length = 0;
      document.dispatchEvent(new KeyboardEvent('keydown', {key: 'Escape', bubbles: true}));
    })()`);
    await sleep(1100);
    const escCalls = await page.evaluate(`window.calls.map(c => c.name)`);
    assert(escCalls.includes('cancel'), 'Escape must call cancel');
    assert(!escCalls.includes('save'), 'Escape must cancel pending save timer');

    // Pick a cloth, then press Done -> flushes save once + done.
    await page.evaluate(`(() => {
      window.calls.length = 0;
      document.querySelector('[data-cloth=Sky]').click();
      document.querySelector('[data-action=done]').click();
    })()`);
    const doneCalls = await page.evaluate(`window.calls.map(c => c.name)`);
    assert.equal(doneCalls.filter(n => n === 'save').length, 1);
    assert.equal(doneCalls.filter(n => n === 'done').length, 1);

    // Pick a cloth, focus dot, press Enter -> flushes save + done.
    await page.evaluate(`(() => {
      window.calls.length = 0;
      document.querySelector('[data-cloth=Sun]').click();
      const dot = document.querySelector('.dot.a');
      dot.focus();
      dot.dispatchEvent(new KeyboardEvent('keydown', {key: 'Enter', bubbles: true}));
    })()`);
    const enterCalls = await page.evaluate(`window.calls.map(c => c.name)`);
    assert.equal(enterCalls.filter(n => n === 'save').length, 1);
    assert.equal(enterCalls.filter(n => n === 'done').length, 1);
    assert.equal(page.errors.length, 0, page.errors.join('\n'));
  } finally {
    await page.close();
  }
}

async function flowKeyboardAndA11y() {
  const page = await openPicker(makeModel({
    colors: [{r: 255, g: 94, b: 10}, {r: 92, g: 164, b: 224}],
  }));
  try {
    // Check no forbidden brand words anywhere in text or aria labels.
    const strings = await page.evaluate(`(() => {
      const out = [document.body.innerText];
      for (const el of document.querySelectorAll('[aria-label], [aria-valuetext]')) {
        out.push(el.getAttribute('aria-label') || '', el.getAttribute('aria-valuetext') || '');
      }
      return out.join(' ');
    })()`);
    assert(!kForbidden.test(strings), `Forbidden brand word found: ${strings}`);

    // Check slider semantics and arrow movement (1% and Shift 10%).
    const res = await page.evaluate(`(() => {
      const a = document.querySelectorAll('.dot')[0];
      const b = document.querySelectorAll('.dot')[1];
      a.focus();
      const role = a.getAttribute('role');
      const spokenBefore = a.getAttribute('aria-valuetext');
      const x0 = parseFloat(a.style.left);
      const y0 = parseFloat(a.style.top);
      a.dispatchEvent(new KeyboardEvent('keydown', {key: 'ArrowRight', bubbles: true}));
      const x1 = parseFloat(a.style.left);
      a.dispatchEvent(new KeyboardEvent('keydown', {key: 'ArrowUp', shiftKey: true, bubbles: true}));
      const y1 = parseFloat(a.style.top);
      const spokenAfter = a.getAttribute('aria-valuetext');

      // Delete on primary dot does nothing.
      a.dispatchEvent(new KeyboardEvent('keydown', {key: 'Delete', bubbles: true}));
      const countAfterPrimaryDelete = document.querySelectorAll('.dot').length;

      // Delete on second dot removes it.
      b.focus();
      b.dispatchEvent(new KeyboardEvent('keydown', {key: 'Delete', bubbles: true}));
      const countAfterSecondDelete = document.querySelectorAll('.dot').length;
      return {
        role, spokenBefore, spokenAfter,
        dx: x1 - x0, dy: y1 - y0,
        countAfterPrimaryDelete, countAfterSecondDelete,
        focusedPrimary: document.activeElement === a,
      };
    })()`);
    assert.equal(res.role, 'slider');
    assert(res.spokenBefore && res.spokenBefore.includes('hue'), `expected spoken value, got ${res.spokenBefore}`);
    assert(Math.abs(res.dx - 1) < 0.05, `ArrowRight should move 1%, got ${res.dx}`);
    assert(Math.abs(res.dy + 10) < 0.05, `Shift+ArrowUp should move -10%, got ${res.dy}`);
    assert.notEqual(res.spokenBefore, res.spokenAfter);
    assert.equal(res.countAfterPrimaryDelete, 2, 'Delete must not remove primary dot');
    assert.equal(res.countAfterSecondDelete, 1, 'Delete must remove small dot');
    assert.equal(res.focusedPrimary, true, 'Focus should move back to primary dot');
    assert.equal(page.errors.length, 0, page.errors.join('\n'));
  } finally {
    await page.close();
  }
}

async function flowNoSaveStorm() {
  const page = await openPicker(makeModel());
  try {
    // 60 rapid pointer moves over ~350 ms.
    await page.evaluate(`(async () => {
      window.calls.length = 0;
      const field = document.querySelector('.field');
      const dot = document.querySelector('.dot.a');
      const r = field.getBoundingClientRect();
      dot.dispatchEvent(new PointerEvent('pointerdown', {
        pointerId: 1, button: 0, buttons: 1, bubbles: true,
        clientX: r.left + r.width * 0.2, clientY: r.top + r.height * 0.5,
      }));
      for (let i = 0; i < 60; i++) {
        field.dispatchEvent(new PointerEvent('pointermove', {
          pointerId: 1, button: 0, buttons: 1, bubbles: true,
          clientX: r.left + r.width * (0.2 + (i / 60) * 0.6),
          clientY: r.top + r.height * 0.5,
        }));
        await new Promise(res => setTimeout(res, 5));
      }
      field.dispatchEvent(new PointerEvent('pointerup', {
        pointerId: 1, button: 0, buttons: 0, bubbles: true,
        clientX: r.left + r.width * 0.8, clientY: r.top + r.height * 0.5,
      }));
    })()`);
    const duringBurst = await page.evaluate(`({
      previews: window.calls.filter(c => c.name === 'preview').length,
      saves: window.calls.filter(c => c.name === 'save').length,
    })`);
    assert.equal(duringBurst.previews, 60, `expected 60 live previews, got ${duringBurst.previews}`);
    assert(duringBurst.saves <= 1, `save storm during burst: ${duringBurst.saves} saves`);

    await sleep(1100);
    const afterWait = await page.evaluate(`window.calls.filter(c => c.name === 'save').length`);
    assert.equal(afterWait, 1, `expected exactly 1 throttled save after 1s, got ${afterWait}`);

    // Now drag continuously for 2.2 seconds -> at most 3 saves total (<= 1/sec).
    await page.evaluate(`(async () => {
      window.calls.length = 0;
      const field = document.querySelector('.field');
      const dot = document.querySelector('.dot.a');
      const r = field.getBoundingClientRect();
      dot.dispatchEvent(new PointerEvent('pointerdown', {
        pointerId: 2, button: 0, buttons: 1, bubbles: true,
        clientX: r.left + r.width * 0.2, clientY: r.top + r.height * 0.5,
      }));
      const start = performance.now();
      let step = 0;
      while (performance.now() - start < 2200) {
        step++;
        field.dispatchEvent(new PointerEvent('pointermove', {
          pointerId: 2, button: 0, buttons: 1, bubbles: true,
          clientX: r.left + r.width * (0.2 + ((step % 50) / 50) * 0.6),
          clientY: r.top + r.height * 0.5,
        }));
        await new Promise(res => setTimeout(res, 30));
      }
      field.dispatchEvent(new PointerEvent('pointerup', {
        pointerId: 2, button: 0, buttons: 0, bubbles: true,
        clientX: r.left + r.width * 0.5, clientY: r.top + r.height * 0.5,
      }));
    })()`);
    const longDrag = await page.evaluate(`({
      previews: window.calls.filter(c => c.name === 'preview').length,
      saves: window.calls.filter(c => c.name === 'save').map(c => c.time),
    })`);
    assert(longDrag.previews >= 40, `expected >= 40 previews, got ${longDrag.previews}`);
    assert(longDrag.saves.length <= 3, `expected <= 3 saves over 2.2s, got ${longDrag.saves.length}`);
    for (let i = 1; i < longDrag.saves.length; i++) {
      assert(longDrag.saves[i] - longDrag.saves[i - 1] >= 950,
             `saves closer than 1s: ${longDrag.saves[i] - longDrag.saves[i - 1]}ms`);
    }
    assert.equal(page.errors.length, 0, page.errors.join('\n'));
  } finally {
    await page.close();
  }
}

async function captureMockComparisons() {
  mkdirSync(kOutDir, {recursive: true});

  // 3-color (Morning) and 2-color (Lagoon) match mock.html exactly; 1-color
  // (Solstice) proves single-stop rendering with one dot and no dashed thread.
  const presets = [
    {
      name: '3-color',
      label: 'Morning',
      pts: [[0.12, 0.72], [0.24, 0.42], [0.7, 0.5]],
      opacity: 0.3 + 0.86 * (0.8 - 0.3),
      texture: 0.35,
    },
    {
      name: '2-color',
      label: 'Lagoon',
      pts: [[0.5, 0.7], [0.66, 0.86]],
      opacity: 0.3 + 0.7 * (0.8 - 0.3),
      texture: 0.6,
    },
    {
      name: '1-color',
      label: 'Solstice',
      pts: [[0.06, 0.78]],
      opacity: 0.3 + 0.8 * (0.8 - 0.3),
      texture: 0.5,
    },
  ];

  // Resolve exact field RGB + 3-stop theme colors using overlays/space-color/field.js.
  const helper = await openPage('overlays/space-color/space-color.html', {
    root: ensureBuilt(), width: 1200, height: 920, scale: 1,
  });
  const resolved = {};
  try {
    for (const preset of presets) {
      resolved[preset.name] = await helper.evaluate(`(async () => {
        const {atRgb, resolvePreview, rgbCss} = await import('/overlays/space-color/field.js');
        const pts = ${JSON.stringify(preset.pts)};
        const colors = pts.map(([x, y]) => {
          const [r, g, b] = atRgb(x, y);
          return {r, g, b};
        });
        const norm = (${preset.opacity} - 0.3) / (0.8 - 0.3);
        const makeStops = dark => {
          const raw = colors.map(c => resolvePreview([c.r, c.g, c.b], norm, dark));
          const toNums = s => s.match(/\\d+/g).map(Number);
          if (raw.length === 1) return [raw[0], raw[0], raw[0]];
          if (raw.length === 2) {
            const a = toNums(raw[0]), b = toNums(raw[1]);
            const mid = a.map((v, i) => Math.round((v + b[i]) / 2));
            return [raw[0], 'rgb(' + mid.join(' ') + ')', raw[1]];
          }
          return [raw[0], raw[1], raw[2]];
        };
        const accent = rgbCss([colors[0].r, colors[0].g, colors[0].b]);
        return {
          colors,
          light: makeStops(false),
          dark: makeStops(true),
          accentLight: accent,
          accentDark: accent,
        };
      })()`);
    }

    const shots = {};
    for (const scheme of ['light', 'dark']) {
      for (const preset of presets) {
        const theme = resolved[preset.name];
        const stops = scheme === 'dark' ? theme.dark : theme.light;
        // 1. Capture the real sidebar WebUI + frame with this 1/2/3-stop gradient.
        const sidebar = await openDemo(`state=default&theme=${scheme}`, {
          width: 560, height: 520, scale: 2, reducedMotion: true,
        });
        let sidebarB64;
        try {
          await sidebar.evaluate(`(async () => {
            const data = demo.fixture.spaces[0];
            data.space = {...data.space, name: ${JSON.stringify(preset.label)}};
            data.theme = {
              light: ${JSON.stringify(theme.light)},
              dark: ${JSON.stringify(theme.dark)},
              accentLight: ${JSON.stringify(theme.accentLight)},
              accentDark: ${JSON.stringify(theme.accentDark)},
              texture: ${preset.texture},
            };
            const stops = ${JSON.stringify(stops)};
            document.body.style.background = stops[0] === stops[1] && stops[1] === stops[2]
              ? stops[0]
              : 'linear-gradient(180deg, ' + stops[0] + ' 0%, ' + stops[1] + ' 50%, ' + stops[2] + ' 100%)';
            const host = document.querySelector('[data-demo="sidebar-view"]');
            host.style.setProperty('--open-frame-top', '78px');
            host.style.setProperty('--open-frame-height', '520px');
            demo.update();
            await frames(3);
          })()`);
          sidebarB64 = (await sidebar.screenshot()).toString('base64');
        } finally {
          await sidebar.close();
        }

        // 2. Capture the real Space color picker overlay transparently over the same 560x520 window.
        const picker = await openPicker(makeModel({
          spaceId: `${scheme}-${preset.name}`,
          spaceName: preset.label,
          anchorX: 150,
          anchorY: 92,
          colors: theme.colors,
          opacity: preset.opacity,
          texture: preset.texture,
        }), {width: 560, height: 520, scale: 2, scheme, reducedMotion: true});
        let pickerB64;
        try {
          await picker.send('Emulation.setDefaultBackgroundColorOverride', {
            color: {r: 0, g: 0, b: 0, a: 0},
          });
          await picker.evaluate(`new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)))`);
          pickerB64 = (await picker.send('Page.captureScreenshot', {
            format: 'png', omitBackground: true,
          })).data;
        } finally {
          await picker.close();
        }

        // 3. Verify transparent overlay and frame-to-sidebar seam continuity, then composite at 2x.
        const {combinedUrl, pickerCornerAlpha, seamDiff} = await helper.evaluate(`(async () => {
          const load = b64 => new Promise((res, rej) => {
            const im = new Image();
            im.onload = () => res(im);
            im.onerror = rej;
            im.src = 'data:image/png;base64,' + b64;
          });
          const [bg, fg] = await Promise.all([
            load(${JSON.stringify(sidebarB64)}),
            load(${JSON.stringify(pickerB64)}),
          ]);
          const fgC = document.createElement('canvas');
          fgC.width = fg.width;
          fgC.height = fg.height;
          const fgG = fgC.getContext('2d');
          fgG.drawImage(fg, 0, 0);
          const pickerCornerAlpha = fgG.getImageData(4, 4, 1, 1).data[3];

          const c = document.createElement('canvas');
          c.width = bg.width;
          c.height = bg.height;
          const g = c.getContext('2d');
          g.drawImage(bg, 0, 0);
          // Sample at x=16 (away from toolbar icons & urlbar) above (y=77*2) and below (y=79*2) seam.
          const above = g.getImageData(12, 152, 1, 1).data;
          const below = g.getImageData(12, 160, 1, 1).data;
          const seamDiff = Math.max(
            Math.abs(above[0] - below[0]),
            Math.abs(above[1] - below[1]),
            Math.abs(above[2] - below[2]),
          );
          g.drawImage(fg, 0, 0);
          return {combinedUrl: c.toDataURL('image/png'), pickerCornerAlpha, seamDiff};
        })()`);
        assert.equal(pickerCornerAlpha, 0, `picker overlay must be transparent at corner, got alpha=${pickerCornerAlpha}`);
        assert(seamDiff <= 4, `frame/sidebar seam mismatch for ${scheme}-${preset.name}: diff=${seamDiff}`);
        const combinedB64 = combinedUrl.split(',')[1];
        writeFileSync(join(kOutDir, `${scheme}-${preset.name}.png`),
                      Buffer.from(combinedB64, 'base64'));
        shots[`${scheme}-${preset.name}`] = combinedB64;
      }
    }

    // 4. Composite side-by-side sheets (mock.png vs actual sidebar+picker for 3, 2, 1 colors).
    const mockB64 = readFileSync(kMockPng).toString('base64');
    for (const scheme of ['light', 'dark']) {
      const dataUrl = await helper.evaluate(`(async () => {
        const load = b64 => new Promise((res, rej) => {
          const im = new Image();
          im.onload = () => res(im);
          im.onerror = rej;
          im.src = 'data:image/png;base64,' + b64;
        });
        const [mock, s3, s2, s1] = await Promise.all([
          load(${JSON.stringify(mockB64)}),
          load(${JSON.stringify(shots[`${scheme}-3-color`])}),
          load(${JSON.stringify(shots[`${scheme}-2-color`])}),
          load(${JSON.stringify(shots[`${scheme}-1-color`])}),
        ]);
        const halfW = Math.floor(mock.width / 2);
        const halfH = mock.height;
        const shotW = halfW - 40;
        const shotH = Math.round(shotW * (s3.height / s3.width));
        const gap = 20;
        const c = document.createElement('canvas');
        c.width = halfW + shotW + 40;
        c.height = Math.max(halfH, shotH * 3 + gap * 2) + 64;
        const g = c.getContext('2d');
        g.fillStyle = ${scheme === 'dark' ? "'#0b1020'" : "'#a9bfdb'"};
        g.fillRect(0, 0, c.width, c.height);
        g.fillStyle = ${scheme === 'dark' ? "'#fbf3e4'" : "'#231a12'"};
        g.font = '600 18px system-ui';
        g.fillText('mock.png (${scheme})', 16, 30);
        g.fillText('Actual picker over sidebar (${scheme}: 3, 2, 1 colors)', halfW + 20, 30);
        g.drawImage(mock, ${scheme === 'dark' ? 'halfW' : '0'}, 0, halfW, halfH, 0, 44, halfW, halfH);
        g.drawImage(s3, halfW + 20, 44, shotW, shotH);
        g.drawImage(s2, halfW + 20, 44 + shotH + gap, shotW, shotH);
        g.drawImage(s1, halfW + 20, 44 + (shotH + gap) * 2, shotW, shotH);
        return c.toDataURL('image/png');
      })()`);
      writeFileSync(join(kOutDir, `${scheme}-vs-mock.png`),
                    Buffer.from(dataUrl.split(',')[1], 'base64'));
    }
  } finally {
    await helper.close();
  }
}

const flows = [
  ['drag', flowDrag],
  ['add_remove_motion', flowAddRemoveAndMotion],
  ['reduced_motion', flowReducedMotion],
  ['cloth_and_outside', flowClothAndOutsideExactColor],
  ['sliders_no_color_done_escape', flowSlidersNoColorDoneEscape],
  ['keyboard_and_a11y', flowKeyboardAndA11y],
  ['no_save_storm', flowNoSaveStorm],
  ['capture_comparisons', captureMockComparisons],
];

let passed = 0;
for (const [name, fn] of flows) {
  await fn();
  console.log(`PASS ${name}`);
  passed++;
}
console.log(`${passed} of ${flows.length} flows pass`);
