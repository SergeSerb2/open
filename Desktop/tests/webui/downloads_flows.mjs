// Download progress flows of the sidebar demo in a real Chromium:
// states 1 to 6, light and dark, narrow rail, reduced motion, no work when
// idle, and still rendering into .re/downloads/.
//
//   CHROME=<Chrome for Testing> xvfb-run -a node Desktop/tests/webui/downloads_flows.mjs [flow ...]
import assert from 'node:assert/strict';
import {mkdirSync, writeFileSync} from 'node:fs';
import {resolve} from 'node:path';
import {openDemo, sleep} from './browser.mjs';

const kStillsDir = resolve(process.cwd(), '.re/downloads');

function dl(overrides = {}) {
  return {
    ring: 'none',
    badge: 'none',
    progress: -1,
    activeCount: 0,
    remainingSeconds: -1,
    filename: '',
    needsAnswer: false,
    completeSeq: 0,
    justCompleted: false,
    eventSeq: 0,
    eventKind: 'none',
    eventFilename: '',
    ...overrides,
  };
}

async function setDownloads(page, state) {
  await page.evaluate(`(() => {
    demo.fixture.downloads = ${JSON.stringify(state)};
    demo.update();
  })()`);
  await page.evaluate('frames(2)');
}

async function readButton(page) {
  return page.evaluate(`(() => {
    const btn = $('library');
    const icon = $('library-icon', btn);
    const check = $('library-check', btn);
    const ring = $('library-ring', btn);
    const arc = $('library-ring-arc', btn);
    const dot = $('library-dot', btn);
    const status = $('download-status');
    const cs = el => getComputedStyle(el);
    const rect = el => {
      const r = el.getBoundingClientRect();
      return {x: r.x, y: r.y, width: r.width, height: r.height, right: r.right, bottom: r.bottom};
    };
    const resolveVar = name => {
      const probe = document.createElement('span');
      probe.style.color = 'var(' + name + ')';
      btn.append(probe);
      const color = getComputedStyle(probe).color;
      probe.remove();
      return color;
    };
    return {
      ariaLabel: btn.getAttribute('aria-label'),
      title: btn.getAttribute('title'),
      dlRing: btn.getAttribute('data-dl-ring'),
      dlBadge: btn.getAttribute('data-dl-badge'),
      dlCheck: btn.hasAttribute('data-dl-check'),
      dlIndeterminate: btn.hasAttribute('data-dl-indeterminate'),
      btnRect: rect(btn),
      ringRect: rect(ring),
      dotRect: rect(dot),
      iconScale: cs(icon).scale,
      iconOpacity: Number(cs(icon).opacity),
      checkOpacity: Number(cs(check).opacity),
      ringOpacity: Number(cs(ring).opacity),
      ringAnim: cs(ring).animationName,
      ringAnimDur: cs(ring).animationDuration,
      arcStroke: cs(arc).stroke,
      arcStrokeWidth: cs(arc).strokeWidth,
      arcDashArray: cs(arc).strokeDasharray,
      arcDashOffset: parseFloat(cs(arc).strokeDashoffset),
      dotOpacity: Number(cs(dot).opacity),
      dotBg: cs(dot).backgroundColor,
      iconTransition: cs(icon).transitionDuration,
      ringTransition: cs(ring).transitionDuration,
      statusText: status.textContent,
      statusRole: status.getAttribute('role'),
      statusLive: status.getAttribute('aria-live'),
      inkColor: resolveVar('--open-ink'),
      accentColor: resolveVar('--open-accent'),
      flameColor: resolveVar('--open-flame'),
      animations: btn.getAnimations({subtree: true}).map(a => a.animationName ?? a.transitionProperty ?? 'anim'),
    };
  })()`);
}

async function captureStill(page, filename, {width}) {
  mkdirSync(kStillsDir, {recursive: true});
  await page.evaluate('frames(3)');
  const {data} = await page.send('Page.captureScreenshot', {
    format: 'png',
    clip: {x: 0, y: 420, width, height: 280, scale: 2},
  });
  writeFileSync(resolve(kStillsDir, filename), Buffer.from(data, 'base64'));
}

const flows = {
  // State 1 (running determinate & indeterminate), State 5 (labels + SR once, no ticks).
  async state_1_running(page) {
    await page.evaluate(`(() => {
      window.statusMutations = 0;
      new MutationObserver(() => { window.statusMutations++; }).observe(
        $('download-status'), {childList: true, characterData: true, subtree: true});
    })()`);

    await setDownloads(page, dl({
      ring: 'running',
      progress: 0.62,
      activeCount: 2,
      remainingSeconds: 180,
      eventSeq: 1,
      eventKind: 'started',
      eventFilename: 'report.pdf',
    }));
    await sleep(220);

    const s1 = await readButton(page);
    assert.equal(s1.dlRing, 'running');
    assert.equal(s1.dlIndeterminate, false);
    assert.equal(Math.round(s1.ringRect.width), 24, 'ring 24px wide');
    assert.equal(Math.round(s1.ringRect.height), 24, 'ring 24px tall');
    assert.equal(s1.arcStrokeWidth, '2px');
    assert.equal(s1.arcStroke, s1.inkColor, 'ring uses sidebar ink');
    assert.equal(s1.ringOpacity, 1);
    assert.equal(s1.iconScale, '0.8', 'icon shrinks to 80%');
    const expectedOffset = 69.115 * (1 - 0.62);
    assert(Math.abs(s1.arcDashOffset - expectedOffset) < 1.5,
        `expected offset ~${expectedOffset}, got ${s1.arcDashOffset}`);
    assert.equal(s1.ariaLabel, 'Library, 2 downloads, 3 minutes left');
    assert.equal(s1.title, 'Library, 2 downloads, 3 minutes left');
    assert.equal(s1.statusRole, 'status');
    assert.equal(s1.statusLive, 'polite');
    assert.equal(s1.statusText, 'Download started: report.pdf');
    assert.equal(await page.evaluate('window.statusMutations'), 1);

    // Progress ticks must NOT re-announce to screen readers.
    for (const [progress, remainingSeconds] of [[0.72, 120], [0.85, 60]]) {
      await setDownloads(page, dl({
        ring: 'running',
        progress,
        activeCount: 2,
        remainingSeconds,
        eventSeq: 1,
        eventKind: 'started',
        eventFilename: 'report.pdf',
      }));
    }
    assert.equal(await page.evaluate('window.statusMutations'), 1, 'no SR ticks on progress');
    assert.equal((await readButton(page)).ariaLabel, 'Library, 2 downloads, 1 minute left');

    // Indeterminate (unknown size): quarter arc turns once in 1.2s.
    await setDownloads(page, dl({
      ring: 'running',
      progress: -1,
      activeCount: 1,
      remainingSeconds: -1,
      eventSeq: 1,
      eventKind: 'started',
      eventFilename: 'stream.bin',
    }));
    const ind = await readButton(page);
    assert.equal(ind.dlIndeterminate, true);
    assert.equal(ind.ringAnim, 'open-dl-spin');
    assert.equal(ind.ringAnimDur, '1.2s');
    assert(ind.arcDashArray.startsWith('17.279'), `quarter arc dasharray: ${ind.arcDashArray}`);
    assert.equal(ind.ariaLabel, 'Library, 1 download');
  },

  // State 2: Paused ring stays at its place at 45% opacity, no spin.
  async state_2_paused(page) {
    await setDownloads(page, dl({
      ring: 'paused',
      progress: 0.55,
      activeCount: 1,
    }));
    await sleep(220);
    const s2 = await readButton(page);
    assert.equal(s2.dlRing, 'paused');
    assert(Math.abs(s2.ringOpacity - 0.45) < 0.02, `paused opacity ${s2.ringOpacity}`);
    assert.equal(s2.iconScale, '0.8');
    const expectedOffset = 69.115 * (1 - 0.55);
    assert(Math.abs(s2.arcDashOffset - expectedOffset) < 1.5);
    assert.equal(s2.ariaLabel, 'Library, 1 download paused');
    assert.equal(s2.title, 'Library, 1 download paused');
    assert.equal(s2.ringAnim, 'none');
    assert.deepEqual(s2.animations, []);

    // Paused indeterminate must also have no spin animation.
    await setDownloads(page, dl({
      ring: 'paused',
      progress: -1,
      activeCount: 1,
    }));
    await sleep(220);
    const pInd = await readButton(page);
    assert.equal(pInd.ringAnim, 'none');
    assert(Math.abs(pInd.ringOpacity - 0.45) < 0.02);
    assert.deepEqual(pInd.animations, []);
  },

  // State 3: Done closes ring, shows check mark for 900ms, then normal icon + 6px accent dot.
  async state_3_done(page) {
    await setDownloads(page, dl({
      ring: 'running',
      progress: 0.75,
      activeCount: 1,
      remainingSeconds: 10,
      eventSeq: 1,
      eventKind: 'started',
      eventFilename: 'report.pdf',
    }));
    await sleep(200);

    await setDownloads(page, dl({
      ring: 'none',
      badge: 'done',
      filename: 'report.pdf',
      completeSeq: 1,
      justCompleted: true,
      eventSeq: 2,
      eventKind: 'finished',
      eventFilename: 'report.pdf',
    }));
    await sleep(250);
    const check = await readButton(page);
    assert.equal(check.dlCheck, true);
    assert.equal(check.checkOpacity, 1);
    assert.equal(check.iconOpacity, 0);
    assert.equal(check.dlBadge, null, 'no dot during 900ms check mark');
    assert.equal(check.ariaLabel, 'Library, download finished: report.pdf');
    assert.equal(check.title, 'Library, download finished: report.pdf');
    assert.equal(check.statusText, 'Download finished: report.pdf');

    // After 900ms (+ transition): normal icon + 6px accent dot.
    await sleep(900);
    const done = await readButton(page);
    assert.equal(done.dlCheck, false);
    assert.equal(done.dlBadge, 'done');
    assert.equal(done.iconOpacity, 1);
    assert.equal(done.iconScale, 'none');
    assert.equal(done.checkOpacity, 0);
    assert.equal(done.dotOpacity, 1);
    assert.equal(Math.round(done.dotRect.width), 6);
    assert.equal(Math.round(done.dotRect.height), 6);
    assert.equal(done.dotBg, done.accentColor, 'done dot uses accent color');

    // Clicking opens Downloads and clears the dot.
    await page.evaluate(`$('library').click()`);
    await sleep(220);
    const cleared = await readButton(page);
    assert.equal(cleared.dlBadge, null);
    assert.equal(cleared.dotOpacity, 0);
    assert.equal(cleared.ariaLabel, 'Library');
    assert.equal(cleared.title, null);
    assert.deepEqual(await page.evaluate('demo.log.library'), [{target: 'downloads'}]);
  },

  // State 4: Failed dot clears on Downloads click; unresolved warning routes to
  // the warning bubble and stays until Keep/Discard removes it.
  async state_4_warning(page) {
    await setDownloads(page, dl({
      badge: 'warning',
      needsAnswer: false,
      filename: 'archive.zip',
      eventSeq: 1,
      eventKind: 'failed',
      eventFilename: 'archive.zip',
    }));
    await sleep(220);
    const failed = await readButton(page);
    assert.equal(failed.dlBadge, 'warning');
    assert.equal(failed.dotOpacity, 1);
    assert.equal(Math.round(failed.dotRect.width), 6);
    assert.equal(Math.round(failed.dotRect.height), 6);
    assert.equal(failed.dotBg, failed.flameColor, 'warning dot uses flame warning color');
    assert.equal(failed.ariaLabel, 'Library, download failed: archive.zip');
    assert.equal(failed.title, 'Library, download failed: archive.zip');
    assert.equal(failed.statusText, 'Download failed: archive.zip');

    // Stays until seen.
    await sleep(1000);
    assert.equal((await readButton(page)).dlBadge, 'warning');

    // Click sees failed dot (opens Downloads) and clears it.
    await page.evaluate(`$('library').click()`);
    await sleep(220);
    assert.equal((await readButton(page)).dlBadge, null);

    // Needs an answer (dangerous/insecure file): click opens warning bubble
    // (not Library) and warning dot stays until resolved.
    await setDownloads(page, dl({
      badge: 'warning',
      needsAnswer: true,
      filename: 'installer.dmg',
      eventSeq: 2,
      eventKind: 'needs-answer',
      eventFilename: 'installer.dmg',
    }));
    await sleep(220);
    const warn = await readButton(page);
    assert.equal(warn.dlBadge, 'warning');
    assert.equal(warn.dotBg, warn.flameColor);
    assert.equal(warn.ariaLabel, 'Library, download needs attention: installer.dmg');
    assert.equal(warn.statusText, 'Download needs attention: installer.dmg');

    await page.evaluate(`$('library').click()`);
    await sleep(220);
    assert.equal((await readButton(page)).dlBadge, 'warning', 'unresolved warning dot stays on click');
    assert.deepEqual(await page.evaluate('demo.log.library'), [
      {target: 'downloads'},
      {target: 'warning'},
    ]);

    // Keeping or discarding clears the warning to null (idle).
    await setDownloads(page, null);
    await sleep(220);
    const resolved = await readButton(page);
    assert.equal(resolved.dlBadge, null);
    assert.equal(resolved.ariaLabel, 'Library');
  },

  // State 6: Click routes to warning bubble for unresolved warnings, Downloads
  // while running/paused/seen dot, and default Library when idle.
  async state_6_click_routing(page) {
    await page.evaluate(`$('library').click()`);
    await setDownloads(page, dl({ring: 'running', progress: 0.4, activeCount: 1}));
    await page.evaluate(`$('library').click()`);
    await setDownloads(page, dl({ring: 'paused', progress: 0.4, activeCount: 1}));
    await page.evaluate(`$('library').click()`);
    await setDownloads(page, dl({badge: 'warning', needsAnswer: true, filename: 'bad.dmg'}));
    await page.evaluate(`$('library').click()`);
    await setDownloads(page, dl({badge: 'done', filename: 'a.pdf', completeSeq: 1, justCompleted: false}));
    await page.evaluate(`$('library').click()`);
    await page.evaluate(`$('library').click()`);
    assert.deepEqual(await page.evaluate('demo.log.library'), [
      {target: 'default'},
      {target: 'downloads'},
      {target: 'downloads'},
      {target: 'warning'},
      {target: 'downloads'},
      {target: 'default'},
    ]);
  },

  // Null idle updates and filename fallback when a newer notice is removed.
  async idle_null_and_notice_order(page) {
    await page.evaluate(`(() => {
      window.statusMutations = 0;
      const node = document.querySelector("[data-open='download-status']");
      new MutationObserver(() => { window.statusMutations += 1; })
          .observe(node, {childList: true, characterData: true, subtree: true});
    })()`);
    await setDownloads(page, dl({
      badge: 'done',
      filename: 'second.pdf',
      completeSeq: 2,
      justCompleted: false,
      eventSeq: 2,
      eventKind: 'finished',
      eventFilename: 'second.pdf',
    }));
    await sleep(60);
    assert.equal((await readButton(page)).ariaLabel, 'Library, download finished: second.pdf');
    // Removing second.pdf falls back to first.pdf without re-announcing.
    await setDownloads(page, dl({
      badge: 'done',
      filename: 'first.pdf',
      completeSeq: 2,
      justCompleted: false,
      eventSeq: 0,
      eventKind: 'none',
    }));
    await sleep(60);
    assert.equal((await readButton(page)).ariaLabel, 'Library, download finished: first.pdf');
    assert.equal(await page.evaluate('window.statusMutations'), 1);
    // Returning to null (idle) clears all indicator state and does not announce.
    await setDownloads(page, null);
    await setDownloads(page, null);
    await sleep(220);
    const idle = await readButton(page);
    assert.equal(idle.dlRing, null);
    assert.equal(idle.dlBadge, null);
    assert.equal(idle.dlCheck, false);
    assert.equal(idle.ariaLabel, 'Library');
    assert.deepEqual(idle.animations, []);
    assert.equal(await page.evaluate('window.statusMutations'), 1);
  },

  // Light and dark themes use the right tokens and render stills of states 1..4.
  async light_and_dark_stills() {
    for (const theme of ['light', 'dark']) {
      const page = await openDemo(`state=default&theme=${theme}`, {width: 186, height: 700, scale: 2});
      try {
        await setDownloads(page, dl({ring: 'running', progress: 0.65, activeCount: 2, remainingSeconds: 180}));
        await sleep(220);
        const r = await readButton(page);
        assert.equal(r.arcStroke, r.inkColor);
        await captureStill(page, `${theme}-1-running.png`, {width: 186});

        await setDownloads(page, dl({ring: 'running', progress: -1, activeCount: 1}));
        await sleep(80);
        await captureStill(page, `${theme}-1-indeterminate.png`, {width: 186});

        await setDownloads(page, dl({ring: 'paused', progress: 0.65, activeCount: 1}));
        await sleep(220);
        await captureStill(page, `${theme}-2-paused.png`, {width: 186});

        await setDownloads(page, dl({badge: 'done', filename: 'report.pdf', completeSeq: 1, justCompleted: true}));
        await sleep(360);
        await captureStill(page, `${theme}-3-check.png`, {width: 186});

        await sleep(760);
        const d = await readButton(page);
        assert.equal(d.dlBadge, 'done');
        assert.equal(d.dotBg, d.accentColor);
        await captureStill(page, `${theme}-3-done.png`, {width: 186});

        await setDownloads(page, dl({badge: 'warning', needsAnswer: true, filename: 'setup.dmg'}));
        await sleep(220);
        const w = await readButton(page);
        assert.equal(w.dotBg, w.flameColor);
        await captureStill(page, `${theme}-4-warning.png`, {width: 186});

        assert.deepEqual(page.errors, []);
      } finally {
        await page.close();
      }
    }
  },

  // Narrow rail (56px): Library stays visible at the bottom, unclipped, renders stills.
  async narrow_rail() {
    const page = await openDemo('state=default&theme=light&rail=1', {width: 56, height: 700, scale: 2});
    try {
      await setDownloads(page, dl({ring: 'running', progress: 0.65, activeCount: 2, remainingSeconds: 180}));
      await sleep(220);
      const r = await readButton(page);
      assert.equal(Math.round(r.btnRect.width), 28);
      assert.equal(Math.round(r.btnRect.height), 28);
      assert(r.btnRect.x >= 0 && r.btnRect.right <= 56, `rail button clipped: ${JSON.stringify(r.btnRect)}`);
      assert(Math.abs((r.btnRect.x + r.btnRect.width / 2) - 28) <= 1, 'rail button centered');
      assert(r.btnRect.bottom >= 690 && r.btnRect.bottom <= 700, 'rail button at bottom');
      assert.equal(Math.round(r.ringRect.width), 24);
      await captureStill(page, 'rail-1-running.png', {width: 56});

      await setDownloads(page, dl({ring: 'running', progress: -1, activeCount: 1}));
      await sleep(80);
      await captureStill(page, 'rail-1-indeterminate.png', {width: 56});

      await setDownloads(page, dl({ring: 'paused', progress: 0.65, activeCount: 1}));
      await sleep(220);
      await captureStill(page, 'rail-2-paused.png', {width: 56});

      await setDownloads(page, dl({badge: 'done', filename: 'report.pdf', completeSeq: 1, justCompleted: true}));
      await sleep(360);
      await captureStill(page, 'rail-3-check.png', {width: 56});

      await sleep(760);
      const d = await readButton(page);
      assert.equal(d.dlBadge, 'done');
      assert(d.dotRect.right <= 56 && d.dotRect.x >= 0, 'rail dot unclipped');
      await captureStill(page, 'rail-3-done.png', {width: 56});

      await setDownloads(page, dl({badge: 'warning', needsAnswer: false, filename: 'broken.zip'}));
      await sleep(220);
      await captureStill(page, 'rail-4-warning.png', {width: 56});

      assert.deepEqual(page.errors, []);
    } finally {
      await page.close();
    }
  },

  // Reduced motion: zero transition durations and no indeterminate spin.
  async reduced_motion() {
    const page = await openDemo('state=default', {width: 186, height: 700, reducedMotion: true});
    try {
      await setDownloads(page, dl({ring: 'running', progress: -1, activeCount: 1}));
      const s = await readButton(page);
      assert.equal(s.iconTransition, '0s, 0s');
      assert.equal(s.ringTransition, '0s');
      assert.equal(s.ringAnim, 'none');
      assert.deepEqual(s.animations, []);

      await setDownloads(page, dl({badge: 'done', filename: 'report.pdf', completeSeq: 1, justCompleted: true}));
      const c = await readButton(page);
      assert.equal(c.dlCheck, true);
      assert.equal(c.checkOpacity, 1);
      assert.deepEqual(c.animations, []);

      await sleep(980);
      const d = await readButton(page);
      assert.equal(d.dlBadge, 'done');
      assert.equal(d.dotOpacity, 1);
      assert.deepEqual(d.animations, []);

      assert.deepEqual(page.errors, []);
    } finally {
      await page.close();
    }
  },

  // No timer, frame request, animation, or DOM mutation when nothing runs.
  async no_work_when_idle(page) {
    // Run through a full download cycle and settle to idle.
    await setDownloads(page, dl({ring: 'running', progress: -1, activeCount: 1}));
    await setDownloads(page, dl({badge: 'done', filename: 'x.bin', completeSeq: 1, justCompleted: true}));
    await sleep(1100);
    await page.evaluate(`$('library').click()`);
    await sleep(250);

    const idle = await page.evaluate(`(async () => {
      let timers = 0;
      let rafs = 0;
      let mutations = 0;
      const origTimeout = window.setTimeout;
      const origInterval = window.setInterval;
      const origRaf = window.requestAnimationFrame;
      window.setTimeout = (...args) => { timers++; return origTimeout(...args); };
      window.setInterval = (...args) => { timers++; return origInterval(...args); };
      window.requestAnimationFrame = (...args) => { rafs++; return origRaf(...args); };
      const observer = new MutationObserver(list => { mutations += list.length; });
      observer.observe($('sidebar'), {subtree: true, childList: true, attributes: true, characterData: true});
      demo.update();
      demo.update();
      await new Promise(resolve => origTimeout(resolve, 400));
      observer.disconnect();
      window.setTimeout = origTimeout;
      window.setInterval = origInterval;
      window.requestAnimationFrame = origRaf;
      return {
        timers,
        rafs,
        mutations,
        animations: document.getAnimations().length,
      };
    })()`);

    assert.equal(idle.timers, 0, 'no timers scheduled when idle');
    assert.equal(idle.rafs, 0, 'no requestAnimationFrame when idle');
    assert.equal(idle.mutations, 0, 'no DOM mutations when idle');
    assert.equal(idle.animations, 0, 'no CSS animations when idle');
  },
};

const standalone = new Set(['light_and_dark_stills', 'narrow_rail', 'reduced_motion']);
const asked = process.argv.slice(2);
const names = asked.length ? asked : Object.keys(flows);
let failed = 0;

for (const name of names) {
  let page = null;
  try {
    if (standalone.has(name)) {
      await flows[name]();
    } else {
      page = await openDemo('state=default', {width: 186, height: 700});
      const late = sleep(20000).then(() => Promise.reject(Error('no end after 20 s')));
      await Promise.race([flows[name](page), late]);
      late.catch(() => {});
      assert.deepEqual(page.errors, []);
    }
    console.log(`PASS ${name}`);
  } catch (error) {
    failed++;
    console.log(`FAIL ${name}: ${error.stack.split('\n').slice(0, 8).join('\n  ')}`);
  } finally {
    if (page) {
      await page.close();
    }
  }
}

console.log(`${names.length - failed} of ${names.length} flows pass`);
process.exit(failed || !names.length ? 1 : 0);
