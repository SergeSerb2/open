// WebUI verification flows for the Integrations & Live Folders lane.
//
//   CHROME=<Chrome for Testing> CHROME_ARGS=--headless=new node Desktop/tests/webui/integration_flows.mjs [flow ...]
import assert from 'node:assert/strict';
import {cpSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join, resolve} from 'node:path';
import {fileURLToPath} from 'node:url';
import {openPage, sleep} from './browser.mjs';
import {build} from './build.mjs';

const here = path => fileURLToPath(new URL(path, import.meta.url));
const kStillsDir = resolve(process.cwd(), '.re/integrations');
const kPolicy = "default-src 'self'; child-src 'none'; object-src 'none'; img-src 'self' blob: data:; style-src 'self' 'unsafe-inline'; " +
    "require-trusted-types-for 'script'; trusted-types";

function buildSettingsRoot(root) {
  build(here('../../webui'), root);
  cpSync(here('settings_options_browser.js'), join(root, 'overlays.mojom-webui.js'));
  const page = join(root, 'settings.html');
  writeFileSync(
      page,
      readFileSync(page, 'utf8').replace(
          '<title>', `<meta http-equiv="Content-Security-Policy" content="${kPolicy}">\n<title>`));
}

function buildSidebarRoot(root) {
  build(here('../../webui'), root);
  writeFileSync(join(root, 'pipe.js'), `
const on = {};
window.__calls = [];
window.send = (name, ...values) => (on[name] ?? []).forEach(cb => cb(...values));
window.replies = {};
export const listen = new Proxy({}, {get: (_, name) => name === '$' ? {bindNewPipeAndPassRemote: () => ({})}
    : {addListener: cb => (on[name] ??= []).push(cb)}});
export const remote = new Proxy({}, {get: (_, name) => async (...values) => {
  window.__calls.push([name, ...values]);
  const reply = typeof window.replies[name] === 'function'
    ? window.replies[name](...values)
    : window.replies[name];
  return reply ?? {accepted: true, dataUrl: null, id: '', folderId: 'lf-new', status: 'events', html: ''};
}});
`);
}

function baseSidebarModel(overrides = {}) {
  return {
    urlbarNewtab: false,
    revealFolder: null,
    revision: 1,
    serial: 1,
    essentials: [],
    spaces: [{id: 's1', name: 'Personal', icon: 'P', lockEnabled: false, locked: false, agent: null}],
    activeSpaceId: 's1',
    lockSupported: false,
    canLock: false,
    authPending: false,
    authError: false,
    pinned: [],
    tabs: [{
      id: 't1', name: 'Open Desktop', active: true, faviconUrl: null, changedUrl: null,
      unloaded: false, multiselected: false, audible: false, muted: false,
      splitId: null, sublabel: null, agent: false, unread: false, peek: null,
    }],
    foldersAvailable: true,
    canRename: true,
    calendarTabs: [],
    calendarPills: [],
    calendarAnchor: '',
    calendarPrompt: false,
    calendarReminderMinutes: 5,
    calendarContexts: {},
    calendarReminders: {},
    mediaBarVisible: false,
    mediaCards: [],
    showNewTab: true,
    newTabTop: true,
    loading: false,
    notice: '',
    integrationOffer: '',
    updateReady: false,
    updateOverdue: false,
    downloads: null,
    ...overrides,
  };
}

async function waitFor(page, expr, what, ms = 5000) {
  for (const end = Date.now() + ms; Date.now() < end; await sleep(20)) {
    if (await page.evaluate(`!!(${expr})`)) return;
  }
  assert.fail(`timed out waiting for ${what}`);
}

async function clickCenter(page, selector) {
  await page.evaluate(`document.querySelector(${JSON.stringify(selector)}).scrollIntoView({block: 'center', behavior: 'instant'})`);
  const [x, y] = await page.evaluate(`(() => {
    const el = document.querySelector(${JSON.stringify(selector)});
    if (!el) throw Error('missing ' + ${JSON.stringify(selector)});
    const r = el.getBoundingClientRect();
    return [r.x + r.width / 2, r.y + r.height / 2];
  })()`);
  for (const type of ['mousePressed', 'mouseReleased']) {
    await page.send('Input.dispatchMouseEvent', {type, x, y, button: 'left', clickCount: 1});
  }
}

async function capture(page, filename) {
  mkdirSync(kStillsDir, {recursive: true});
  const {data} = await page.send('Page.captureScreenshot', {format: 'png'});
  writeFileSync(resolve(kStillsDir, filename), Buffer.from(data, 'base64'));
}

// Stops the page's clock at this time of today.
async function setClock(page, hours, minutes) {
  await page.evaluate(`(() => {
    const Real = globalThis.RealDate ??= Date;
    const now = new Real().setHours(${hours}, ${minutes}, 0, 0);
    globalThis.Date = class extends Real {
      constructor(...args) { if (args.length) super(...args); else super(now); }
      static now() { return now; }
    };
  })()`);
}

function agendaSection(day, index, events) {
  const label = day.toLocaleDateString('en-US', {weekday: 'short', month: 'short', day: 'numeric', year: 'numeric'});
  return `<div class="date-section date-section-${index}"><div class="date">${label}</div><table class="events">` +
      events.map(({time, title, eid, link}) => `<tr class="event"><td class="event-time">${time}</td><td>
        <a class="event-link" href="event?eid=${eid}"><span class="event-summary">${title}</span></a>
        ${link ? `<a href="${link}">Join</a>` : ''}</td></tr>`).join('') + '</table></div>';
}

const calendarRow = {
  id: 'cal1', name: 'Google Calendar', active: false, faviconUrl: null, changedUrl: null,
  unloaded: false, multiselected: false, audible: false, muted: false,
  splitId: null, sublabel: null, agent: false, unread: false, peek: null,
};
const notified = page => page.evaluate('window.__calls.filter(c => c[0] === "notifyCalendarEvent")');

const flows = {
  async settings_integrations() {
    const root = mkdtempSync(join(tmpdir(), 'open-int-webui-'));
    let page;
    try {
      buildSettingsRoot(root);
      page = await openPage('settings.html?pane=integrations&mac=1', {
        root, width: 920, height: 820, scale: 2, reducedMotion: true,
        media: {'prefers-color-scheme': 'light'},
      });
      await waitFor(page, 'document.querySelector("#pane-integrations:not([hidden])")', 'integrations pane visible');

      const info = await page.evaluate(`(() => {
        const navIds = [...document.querySelectorAll('#settings-categories .cat-btn')].map(b => b.dataset.pane);
        const tabsInt = document.querySelector('#pane-tabs #pref-integrations, #pane-tabs #pref-integrations-calendar');
        const calCard = document.querySelector('#card-integrations-calendar');
        const ghCard = document.querySelector('#card-integrations-github');
        const remSel = document.querySelector('#pref-calendar-reminder');
        return {
          navIds,
          tabsHasIntegrations: Boolean(tabsInt),
          calTitle: calCard.querySelector('.card-title').textContent.trim(),
          calDesc: calCard.querySelector('#row-integrations-calendar .row-desc').textContent.trim(),
          calChecked: document.querySelector('#pref-integrations-calendar').getAttribute('aria-checked'),
          remDisabled: remSel.disabled,
          remValue: remSel.value,
          remOptions: [...remSel.options].map(o => [o.value, o.textContent.trim()]),
          ghTitle: ghCard.querySelector('.card-title').textContent.trim(),
          ghDesc: ghCard.querySelector('#row-integrations-github .row-desc').textContent.trim(),
          ghChecked: document.querySelector('#pref-integrations-github').getAttribute('aria-checked'),
        };
      })()`);

      assert.equal(info.navIds.indexOf('integrations'), info.navIds.indexOf('search') + 1,
          `Integrations must follow Search: ${info.navIds}`);
      assert.equal(info.navIds.indexOf('language'), info.navIds.indexOf('integrations') + 1,
          `Language must follow Integrations: ${info.navIds}`);
      assert.equal(info.tabsHasIntegrations, false, 'Tabs pane must not contain integration rows');
      assert.equal(info.calTitle, 'Google Calendar');
      assert.ok(info.calDesc.includes('on this computer'), info.calDesc);
      assert.equal(info.calChecked, 'false');
      assert.equal(info.remDisabled, true, 'reminder select disabled when Calendar is off');
      assert.equal(info.remValue, '5');
      assert.deepEqual(info.remOptions, [
        ['0', 'Off'], ['1', '1 minute before'], ['5', '5 minutes before'], ['10', '10 minutes before'],
      ]);
      assert.equal(info.ghTitle, 'GitHub');
      assert.ok(info.ghDesc.includes('on this computer'), info.ghDesc);
      assert.equal(info.ghChecked, 'false');

      // Turn Google Calendar on -> reminder select becomes enabled and selectable.
      await clickCenter(page, '#pref-integrations-calendar');
      await waitFor(page, '!document.querySelector("#pref-calendar-reminder").disabled', 'reminder enabled');
      await page.evaluate(`(() => {
        const sel = document.querySelector('#pref-calendar-reminder');
        sel.value = '10';
        sel.dispatchEvent(new Event('change', {bubbles: true}));
      })()`);
      await waitFor(page, 'state.prefs.calendar_reminder_minutes === 10', 'reminder updated to 10');
      await clickCenter(page, '#pref-integrations-github');
      await waitFor(page, 'state.prefs.github_enabled === true', 'github enabled');
      await capture(page, 'item1-settings-integrations.png');

      // Find in Settings finds both services and meeting reminder.
      await page.evaluate(`(() => {
        const input = document.querySelector('#settings-filter');
        input.value = 'GitHub';
        input.dispatchEvent(new Event('input', {bubbles: true}));
      })()`);
      await waitFor(
          page,
          'document.documentElement.dataset.filtering === "true" && !document.querySelector("#pane-integrations").hidden && !document.querySelector("#row-integrations-github").hasAttribute("data-filter-hidden")',
          'Find in Settings matched GitHub');
      await capture(page, 'item1-settings-find.png');

      await page.evaluate(`(() => {
        const input = document.querySelector('#settings-filter');
        input.value = 'Calendar';
        input.dispatchEvent(new Event('input', {bubbles: true}));
      })()`);
      await waitFor(
          page,
          '!document.querySelector("#row-integrations-calendar").hasAttribute("data-filter-hidden") && !document.querySelector("#row-calendar-reminder").hasAttribute("data-filter-hidden")',
          'Find in Settings matched Google Calendar and reminder');
    } finally {
      await page?.close();
      rmSync(root, {recursive: true, force: true});
    }
  },

  async sidebar_offer() {
    const root = mkdtempSync(join(tmpdir(), 'open-int-webui-'));
    let page;
    try {
      buildSidebarRoot(root);
      page = await openPage('sidebar.html', {
        root, width: 250, height: 640, scale: 2, reducedMotion: true,
        media: {'prefers-color-scheme': 'light'},
      });
      await waitFor(page, 'typeof window.send === "function"', 'sidebar loaded');
      await page.evaluate(`window.send('showSidebar', ${JSON.stringify(
          baseSidebarModel({integrationOffer: 'google_calendar'}))})`);
      await waitFor(page, 'document.querySelector("[data-open=integration-offer][shown]")', 'calendar offer shown');

      const offer = await page.evaluate(`(() => ({
        text: document.querySelector('[data-open=integration-offer-text]').textContent.trim(),
        accept: document.querySelector('[data-open=integration-offer-accept]').textContent.trim(),
        dismiss: document.querySelector('[data-open=integration-offer-dismiss]').textContent.trim(),
      }))()`);
      assert.deepEqual(offer, {
        text: 'Show your next meeting here?',
        accept: 'Turn On',
        dismiss: 'Not Now',
      });
      await capture(page, 'item2-sidebar-offer.png');

      await clickCenter(page, '[data-open=integration-offer-accept]');
      await waitFor(
          page,
          'window.__calls.some(c => c[0] === "respondIntegrationOffer" && c[1] === "google_calendar" && c[2] === true)',
          'Turn On sent');

      await page.evaluate(`window.send('showSidebar', ${JSON.stringify(
          baseSidebarModel({serial: 2, integrationOffer: 'github'}))})`);
      await waitFor(page, 'document.querySelector("[data-open=integration-offer]").dataset.service === "github"', 'github offer');
      await clickCenter(page, '[data-open=integration-offer-dismiss]');
      await waitFor(
          page,
          'window.__calls.some(c => c[0] === "respondIntegrationOffer" && c[1] === "github" && c[2] === false)',
          'Not Now sent');

      await page.evaluate(`window.send('showSidebar', ${JSON.stringify(
          baseSidebarModel({serial: 3, integrationOffer: ''}))})`);
      await waitFor(page, '!document.querySelector("[data-open=integration-offer]").hasAttribute("shown")', 'offer hidden');
    } finally {
      await page?.close();
      rmSync(root, {recursive: true, force: true});
    }
  },

  async calendar_reminder_and_join() {
    const root = mkdtempSync(join(tmpdir(), 'open-int-webui-'));
    let page;
    try {
      buildSidebarRoot(root);
      page = await openPage('sidebar.html', {
        root, width: 280, height: 640, scale: 2, reducedMotion: true,
        media: {'prefers-color-scheme': 'light'},
      });
      await waitFor(page, 'typeof window.send === "function"', 'sidebar loaded');

      // It is always 10:12, so that no event falls on tomorrow.
      await page.evaluate(`(() => {
        const Real = Date, shift = new Real().setHours(10, 12, 0, 0) - Real.now();
        globalThis.Date = class extends Real {
          constructor(...args) { if (args.length) super(...args); else super(Real.now() + shift); }
          static now() { return Real.now() + shift; }
        };
      })()`);
      const now = new Date(new Date().setHours(10, 12, 0, 0));
      const fmt = d => {
        const h = d.getHours();
        const m = String(d.getMinutes()).padStart(2, '0');
        const period = h >= 12 ? 'pm' : 'am';
        const h12 = h % 12 || 12;
        return `${h12}:${m}${period}`;
      };
      const soonStart = new Date(now.getTime() + 4 * 60000);
      const soonEnd = new Date(now.getTime() + 34 * 60000);
      const laterStart = new Date(now.getTime() + 90 * 60000);
      const laterEnd = new Date(now.getTime() + 120 * 60000);
      const agendaHtml = `
        <div class="date-section">
          <table>
            <tr class="event">
              <td class="event-time">${fmt(soonStart)} - ${fmt(soonEnd)}</td>
              <td class="event-summary">
                <a class="event-link" href="/calendar/event?eid=ev-standup">Design Standup</a>
                <a href="https://meet.google.com/abc-defg-hij">Join with Google Meet</a>
              </td>
            </tr>
            <tr class="event">
              <td class="event-time">${fmt(laterStart)} - ${fmt(laterEnd)}</td>
              <td class="event-summary">
                <a class="event-link" href="/calendar/event?eid=ev-lunch">Team Lunch</a>
              </td>
            </tr>
            <tr class="event">
              <td class="event-time">11:30am - 1pm</td>
              <td class="event-summary">
                <a class="event-link" href="/calendar/event?eid=ev-review">Platform review</a>
                <a href="https://zoom.us/j/123456">Zoom</a>
              </td>
            </tr>
            <tr class="event">
              <td class="event-time">8am - 9am</td>
              <td class="event-summary"><a class="event-link" href="/calendar/event?eid=ev-past">Early call</a></td>
            </tr>
            <tr class="event">
              <td class="event-time">All day</td>
              <td class="event-summary"><a class="event-link" href="/calendar/event?eid=ev-day">Dana is away</a></td>
            </tr>
            <tr class="event">
              <td class="event-time">7pm - 9pm</td>
              <td class="event-summary"><a class="event-link" href="/calendar/event?eid=ev-dinner">Dinner with the climbing group</a></td>
            </tr>
          </table>
        </div>`;

      await page.evaluate(`window.replies.fetchAgenda = () => ({status: 'events', html: ${JSON.stringify(agendaHtml)}});`);
      const calTab = {
        id: 'cal1', name: 'Google Calendar', active: false, faviconUrl: null, changedUrl: null,
        unloaded: false, multiselected: false, audible: false, muted: false,
        splitId: null, sublabel: null, agent: false, unread: false, peek: null,
      };
      await page.evaluate(`window.send('showSidebar', ${JSON.stringify(baseSidebarModel({
        pinned: [{row: calTab}],
        calendarTabs: ['cal1'],
        calendarPills: ['cal1'],
        calendarAnchor: 'cal1',
        calendarPrompt: false,
        calendarReminderMinutes: 5,
        calendarContexts: {cal1: ':0'},
        calendarReminders: {cal1: ':0'},
      }))})`);

      await waitFor(
          page,
          'window.__calls.filter(c => c[0] === "notifyCalendarEvent").length === 1',
          'calendar reminder notification fired once');

      // Re-sending model must NOT fire a second reminder for the same event.
      await page.evaluate(`window.send('showSidebar', ${JSON.stringify(baseSidebarModel({
        serial: 2,
        pinned: [{row: calTab}],
        calendarTabs: ['cal1'],
        calendarPills: ['cal1'],
        calendarAnchor: 'cal1',
        calendarPrompt: false,
        calendarReminderMinutes: 5,
        calendarContexts: {cal1: ':0'},
        calendarReminders: {cal1: ':0'},
      }))})`);
      await sleep(100);
      const notifyCalls = await page.evaluate('window.__calls.filter(c => c[0] === "notifyCalendarEvent")');
      assert.equal(notifyCalls.length, 1, 'exactly one reminder per event');
      assert.equal(notifyCalls[0][3], 'Design Standup');
      assert.equal(notifyCalls[0][6], 'https://meet.google.com/abc-defg-hij');

      // Join button with video SVG icon appears only for the meeting with a link.
      await waitFor(page, 'document.querySelectorAll("#calendar-preview button.calendar-join").length === 1', 'join button rendered');
      const joinInfo = await page.evaluate(`(() => {
        const btn = document.querySelector('#calendar-preview button.calendar-join');
        return {
          text: btn.textContent.trim(),
          aria: btn.getAttribute('aria-label'),
          hasSvg: Boolean(btn.querySelector('svg')),
        };
      })()`);
      assert.equal(joinInfo.text, 'Join');
      assert.equal(joinInfo.aria, 'Join Design Standup');
      assert.equal(joinInfo.hasSvg, true);
      const card = await page.evaluate(`(() => {
        const text = document.querySelector('#calendar-preview').textContent;
        return {
          past: text.includes('Early call'),
          smallJoin: [...document.querySelectorAll('.calendar-block-join')].map(b => b.getAttribute('aria-label')),
          clipped: [...document.querySelectorAll('#calendar-preview button.calendar-join, .calendar-block-join')].some(b => {
            const r = b.getBoundingClientRect(), p = b.parentElement.getBoundingClientRect();
            return r.bottom > p.bottom + 0.5 || r.right > p.right + 0.5;
          }),
        };
      })()`);
      assert.deepEqual(card, {past: false, smallJoin: ['Join Platform review'], clipped: false});
      await capture(page, 'item3-calendar-join.png');

      // Drawing the open card again keeps the keyboard's place.
      await page.evaluate(`document.querySelector('.calendar-block-join').focus()`);
      await page.evaluate(`window.send('showSidebar', ${JSON.stringify(baseSidebarModel({
        serial: 3,
        pinned: [{row: calTab}],
        calendarTabs: ['cal1'],
        calendarPills: ['cal1'],
        calendarAnchor: 'cal1',
        calendarPrompt: false,
        calendarReminderMinutes: 5,
        calendarContexts: {cal1: ':0'},
        calendarReminders: {cal1: ':0'},
      }))})`);
      await sleep(100);
      assert.equal(await page.evaluate('document.activeElement.getAttribute("aria-label")'), 'Join Platform review');
      await page.evaluate('document.activeElement.blur()');
      await page.send('Emulation.setEmulatedMedia', {features: [{name: 'prefers-color-scheme', value: 'dark'}]});
      await capture(page, 'item3-calendar-join-dark.png');

      await clickCenter(page, '#calendar-preview button.calendar-join');
      await waitFor(
          page,
          'window.__calls.some(c => c[0] === "openMeeting" && c[1] === "cal1" && c[2] === "https://meet.google.com/abc-defg-hij")',
          'openMeeting called');
    } finally {
      await page?.close();
      rmSync(root, {recursive: true, force: true});
    }
  },

  // Midnight is near. The answer holds two days, and the card shows only today.
  async calendar_past_midnight() {
    const root = mkdtempSync(join(tmpdir(), 'open-int-webui-'));
    let page;
    try {
      buildSidebarRoot(root);
      page = await openPage('sidebar.html', {root, width: 280, height: 640, scale: 2, reducedMotion: true});
      await waitFor(page, 'typeof window.send === "function"', 'sidebar loaded');
      await setClock(page, 23, 58);
      const today = new Date();
      const tomorrow = new Date(today.getFullYear(), today.getMonth(), today.getDate() + 1);
      const night = {time: '12:01am - 1am', title: 'Night shift', eid: 'ev-night'};
      const late = {time: '11pm - 1am', title: 'Release watch', eid: 'ev-late'};
      const answers = {
        both: agendaSection(today, 0, [late]) +
            agendaSection(tomorrow, 1, [late, night, {time: '9am - 10am', title: 'Standup', eid: 'ev-morning'}]),
        // Google leaves out a day without events.
        tomorrowOnly: agendaSection(tomorrow, 0, [night]),
      };
      const model = (serial, reminders) => baseSidebarModel({
        serial, pinned: [{row: calendarRow}], calendarTabs: ['cal1'], calendarPills: ['cal1'], calendarAnchor: 'cal1',
        calendarContexts: {cal1: ':' + serial}, calendarReminders: reminders,
      });
      let serial = 0;
      for (const [name, html] of Object.entries(answers)) {
        await page.evaluate(`window.__calls.length = 0;
            window.replies.fetchAgenda = () => ({status: 'events', html: ${JSON.stringify(html)}});`);
        ++serial;
        await page.evaluate(`window.send('showSidebar', ${JSON.stringify(model(serial, {cal1: ':' + serial}))})`);
        await waitFor(page, 'window.__calls.some(c => c[0] === "notifyCalendarEvent")', name + ' reminder');
        const calls = await notified(page);
        assert.equal(calls.length, 1, name);
        assert.equal(calls[0][3], 'Night shift', name);
        assert.equal(calls[0][7], tomorrow.getTime() + 60000, name + ' start');
        const drawn = await page.evaluate(`(() => ({
          card: document.querySelector('#calendar-preview').textContent,
          badge: document.querySelector('.calendar-countdown')?.textContent,
        }))()`);
        assert.ok(!drawn.card.includes('Night shift') && !drawn.card.includes('Standup'), drawn.card);
        assert.equal(drawn.card.includes('Release watch'), name === 'both', drawn.card);
        assert.equal(drawn.badge, 'Night shift in 3m', name);
      }
      const dates = await page.evaluate('window.__calls.find(c => c[0] === "fetchAgenda")[2]');
      assert.match(dates, /^\d{8}\/\d{8}$/);

      // In the evening, tomorrow's first meeting is no countdown yet.
      await setClock(page, 20, 0);
      await page.evaluate(`window.replies.fetchAgenda = () => ({status: 'events', html: ${JSON.stringify(answers.both)}});`);
      await page.evaluate(`window.send('showSidebar', ${JSON.stringify(model(9, {}))})`);
      await waitFor(page, 'document.querySelector(".calendar-countdown")', 'evening countdown');
      assert.match(await page.evaluate('document.querySelector(".calendar-countdown").textContent'), /^Release watch at /);
    } finally {
      await page?.close();
      rmSync(root, {recursive: true, force: true});
    }
  },

  // The Calendar tabs are in other Spaces, so the sidebar has no row for them.
  async calendar_reminders_of_other_spaces() {
    const root = mkdtempSync(join(tmpdir(), 'open-int-webui-'));
    let page;
    try {
      buildSidebarRoot(root);
      const open = async () => {
        page = await openPage('sidebar.html', {root, width: 280, height: 640, scale: 2, reducedMotion: true});
        await waitFor(page, 'typeof window.send === "function"', 'sidebar loaded');
        await setClock(page, 10, 0);
        const html = agendaSection(new Date(), 0, [
          {time: '10:04am - 11am', title: 'Budget', eid: 'ev-budget', link: 'https://meet.google.com/abc-defg-hij'},
        ]);
        await page.evaluate(`window.replies.fetchAgenda = () => ({status: 'events', html: ${JSON.stringify(html)}});`);
      };
      const show = (overrides) => page.evaluate(`window.send('showSidebar', ${JSON.stringify(baseSidebarModel(overrides))})`);
      await open();
      // Two tabs of one account, and a second account.
      const reminders = {far1: ':0', far2: ':0', work: 'c1:0'};
      await show({calendarReminders: reminders});
      await waitFor(page, 'window.__calls.filter(c => c[0] === "notifyCalendarEvent").length === 2', 'both accounts remind');
      await show({serial: 2, calendarReminders: reminders});
      await sleep(100);
      const first = await notified(page);
      assert.deepEqual(first.map(c => [c[1], c[2].split('|')[0], c[6]]), [
        ['far1', ':0', 'https://meet.google.com/abc-defg-hij'], ['work', 'c1:0', 'https://meet.google.com/abc-defg-hij'],
      ]);
      assert.equal(await page.evaluate('window.__calls.filter(c => c[0] === "fetchAgenda").length'), 2, 'one request per account');
      const drawn = await page.evaluate(`[document.querySelectorAll('.calendar-countdown').length,
          document.querySelector('#calendar-preview').hidden]`);
      assert.deepEqual(drawn, [0, true], 'no badge or card for a tab of another Space');

      // The page is new after a restart and names the event the same way, so the
      // browser can drop the second reminder.
      await page.close();
      await open();
      await show({calendarReminders: {far1: ':0'}});
      await waitFor(page, 'window.__calls.some(c => c[0] === "notifyCalendarEvent")', 'reminder of the new page');
      assert.deepEqual((await notified(page))[0], first[0]);

      // Off reads nothing.
      await page.evaluate('window.__calls.length = 0');
      await show({serial: 3, calendarReminderMinutes: 0, calendarReminders: {other: 'c2:0'}});
      await sleep(100);
      assert.equal(await page.evaluate('window.__calls.filter(c => c[0] === "fetchAgenda").length'), 0);
    } finally {
      await page?.close();
      rmSync(root, {recursive: true, force: true});
    }
  },

  // A concealed sidebar draws the offer, but nobody sees it.
  async offer_counts_when_seen() {
    const root = mkdtempSync(join(tmpdir(), 'open-int-webui-'));
    let page;
    try {
      buildSidebarRoot(root);
      page = await openPage('sidebar.html', {root, width: 250, height: 640, scale: 2, reducedMotion: true});
      await waitFor(page, 'typeof window.send === "function"', 'sidebar loaded');
      const shown = () => page.evaluate('window.__calls.filter(c => c[0] === "integrationOfferShown").map(c => c[1])');
      const show = (serial, integrationOffer) => page.evaluate(
          `window.send('showSidebar', ${JSON.stringify(baseSidebarModel({serial, integrationOffer}))})`);
      await page.evaluate('window.send("setPresentation", true, true)');
      await show(1, 'github');
      await sleep(100);
      assert.deepEqual(await shown(), []);
      await page.evaluate('window.send("setPresentation", true, false)');
      await show(2, 'github');
      assert.deepEqual(await shown(), ['github']);
      await show(3, '');
      assert.deepEqual(await shown(), ['github']);
    } finally {
      await page?.close();
      rmSync(root, {recursive: true, force: true});
    }
  },

  async live_folder_menu_and_states() {
    const root = mkdtempSync(join(tmpdir(), 'open-int-webui-'));
    let page;
    try {
      buildSidebarRoot(root);
      page = await openPage('sidebar.html', {
        root, width: 260, height: 640, scale: 2, reducedMotion: true,
        media: {'prefers-color-scheme': 'light'},
      });
      await waitFor(page, 'typeof window.send === "function"', 'sidebar loaded');

      const mkFolder = (id, name, liveType, liveError, liveLastFetchedMs) => ({
        folder: {
          id, name, collapsed: false, revealed: [], items: [],
          isLiveFolder: true, liveType, liveUrl: 'https://github.com/pulls',
          liveIcon: null, liveError, liveLoading: false,
          liveLastFetchedMs, liveIntervalMs: 1800000, liveMaxItems: 10, liveTimeRangeMs: 0,
        },
      });
      await page.evaluate(`window.send('showSidebar', ${JSON.stringify(baseSidebarModel({
        pinned: [
          mkFolder('lf-empty', 'GitHub Pull Requests', 'github:pull-requests', null, Date.now() - 1000),
          mkFolder('lf-auth', 'GitHub Issues', 'github:issues', 'github-no-auth', 0),
          mkFolder('lf-offline', 'Team Feed', 'rss', 'offline', 0),
        ],
      }))})`);
      await waitFor(page, 'document.querySelectorAll("[data-open=live-folder-state]").length === 3', '3 live folder states');

      const states = await page.evaluate(`(() => [...document.querySelectorAll('[data-open=live-folder-state]')].map(el => ({
        state: el.dataset.state,
        text: el.textContent.trim(),
        action: el.querySelector('[data-open=live-folder-state-action]')?.textContent?.trim() ?? null,
      })))()`);
      assert.deepEqual(states, [
        {state: 'empty', text: 'No open pull requests', action: null},
        {state: 'signed-out', text: 'Sign in to GitHub', action: 'Sign in to GitHub'},
        {state: 'offline', text: 'OfflineRetry', action: 'Retry'},
      ]);
      await capture(page, 'item4-live-folder-states.png');

      // Clicking "Sign in to GitHub" calls retryLiveFolder('lf-auth').
      await clickCenter(page, '[data-open=folder][data-id=lf-auth] [data-open=live-folder-state-action]');
      await waitFor(
          page,
          'window.__calls.some(c => c[0] === "retryLiveFolder" && c[1] === "lf-auth")',
          'Sign in to GitHub triggers retryLiveFolder');

      // Space context menu shows "New Live Folder" > "GitHub Pull Requests", "GitHub Issues", "RSS Feed…".
      await page.evaluate(`window.replies.showMenu = (items) => {
        window.__menu = items;
        return {id: 'menu-new-github-prs-live-folder'};
      };`);
      await page.evaluate(`document.querySelector('[data-open=space-header]').dispatchEvent(new MouseEvent('contextmenu', {bubbles: true, clientX: 20, clientY: 20}));`);
      await waitFor(
          page,
          'window.__calls.some(c => c[0] === "createLiveFolder" && c[1] === "github:pull-requests")',
          'createLiveFolder called for github:pull-requests');
      const liveSubmenu = await page.evaluate(`(() => {
        const sub = window.__menu.find(i => i.id === 'menu-live-folder');
        return {label: sub.label, children: sub.children.map(c => c.label)};
      })()`);
      assert.deepEqual(liveSubmenu, {
        label: 'New Live Folder',
        children: ['GitHub Pull Requests', 'GitHub Issues', 'RSS Feed…'],
      });
    } finally {
      await page?.close();
      rmSync(root, {recursive: true, force: true});
    }
  },

  async dev_mode_sublabel() {
    const root = mkdtempSync(join(tmpdir(), 'open-int-webui-'));
    let page;
    try {
      buildSidebarRoot(root);
      page = await openPage('sidebar.html', {
        root, width: 250, height: 500, scale: 2, reducedMotion: true,
        media: {'prefers-color-scheme': 'light'},
      });
      await waitFor(page, 'typeof window.send === "function"', 'sidebar loaded');
      await page.evaluate(`window.send('showSidebar', ${JSON.stringify(baseSidebarModel({
        tabs: [
          {
            id: 'dev1', name: 'Local App', active: true, faviconUrl: null, changedUrl: null,
            unloaded: false, multiselected: false, audible: false, muted: false,
            splitId: null, sublabel: 'localhost', agent: false, unread: false, peek: null,
          },
          {
            id: 'norm1', name: 'Docs', active: false, faviconUrl: null, changedUrl: null,
            unloaded: false, multiselected: false, audible: false, muted: false,
            splitId: null, sublabel: null, agent: false, unread: false, peek: null,
          },
        ],
      }))})`);
      await waitFor(page, 'document.querySelector("[data-open=tab][data-id=dev1][show-sublabel]")', 'dev tab sublabel');
      const res = await page.evaluate(`(() => ({
        devSub: document.querySelector('[data-open=tab][data-id=dev1] [data-open=tab-sublabel]').textContent.trim(),
        devShown: document.querySelector('[data-open=tab][data-id=dev1]').hasAttribute('show-sublabel'),
        normShown: document.querySelector('[data-open=tab][data-id=norm1]').hasAttribute('show-sublabel'),
      }))()`);
      assert.deepEqual(res, {devSub: 'localhost', devShown: true, normShown: false});
      await capture(page, 'item7-dev-sublabel.png');
    } finally {
      await page?.close();
      rmSync(root, {recursive: true, force: true});
    }
  },
};

const selected = process.argv.slice(2);
const names = selected.length ? selected : Object.keys(flows);
let failed = false;
for (const name of names) {
  if (!flows[name]) {
    console.error(`unknown flow: ${name}`);
    process.exit(2);
  }
  try {
    await flows[name]();
    console.log(name, 'PASS');
  } catch (err) {
    failed = true;
    console.error(name, 'FAIL', err);
  }
}
process.exit(failed ? 1 : 0);
