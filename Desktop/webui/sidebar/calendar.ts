// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
// Adapted from Zen src/zen/integrations/providers/ZenGoogleCalendarAgenda.sys.mjs
// and src/zen/integrations/ZenIntegrationsUI.sys.mjs, a9b6d24f.
import type {SidebarRemote} from '../sidebar.mojom-webui.js';

interface Appointment {
  title: string;
  eid: string;
  start: number;
  end: number;
  allDay: boolean;
  meetingUrl: string;
}
interface Schedule {
  status: string;
  fetched: number;
  events: Appointment[];
}

const minute = 60000;
const hour = 60 * minute;
let clockFormat: Intl.DateTimeFormat|null = null;
let hourLabelFormat: Intl.DateTimeFormat|null = null;
let dayLabelFormat: Intl.DateTimeFormat|null = null;

function formatClock(time: number): string {
  clockFormat ??= new Intl.DateTimeFormat(undefined, {hour: 'numeric', minute: '2-digit'});
  return clockFormat.format(time);
}

function formatHourLabel(time: number): string {
  hourLabelFormat ??= new Intl.DateTimeFormat(undefined, {hour: 'numeric'});
  return hourLabelFormat.format(time);
}

function formatDayLabel(time: number): string {
  dayLabelFormat ??= new Intl.DateTimeFormat(undefined, {weekday: 'short', month: 'short', day: 'numeric'});
  return dayLabelFormat.format(time);
}
const meetingHost =
    /^(?:meet\.google\.com|(?:[a-z0-9-]+\.)?zoom\.us|teams\.microsoft\.com|teams\.live\.com|(?:[a-z0-9-]+\.)?webex\.com|meet\.jit\.si|whereby\.com|hangouts\.google\.com)$/i;

function safeMeetingUrl(raw: string): string {
  try {
    const url = new URL(raw.trim());
    if (url.protocol !== 'https:' || url.username || url.password) {
      return '';
    }
    return meetingHost.test(url.hostname) ? url.href : '';
  } catch {
    return '';
  }
}

function findMeetingUrl(row: Element): string {
  const roots: Element[] = [row];
  const next = row.nextElementSibling;
  if (next && !next.matches('tr.event')) {
    roots.push(next);
  }
  for (const root of roots) {
    for (const link of root.querySelectorAll('a[href]')) {
      if (link.classList.contains('event-link')) {
        continue;
      }
      const matched = safeMeetingUrl(link.getAttribute('href') ?? '');
      if (matched) {
        return matched;
      }
    }
    const text = root.textContent ?? '';
    for (const match of text.matchAll(/https:\/\/[^\s<>"')]+/g)) {
      const matched = safeMeetingUrl(match[0]);
      if (matched) {
        return matched;
      }
    }
  }
  return '';
}

const videoPath = 'M3.25 4h5.5a1.5 1.5 0 0 1 1.5 1.5v5a1.5 1.5 0 0 1-1.5 1.5h-5.5a1.5 1.5 0 0 1-1.5-1.5v-5' +
    'a1.5 1.5 0 0 1 1.5-1.5zM10.25 7l4-2.25v6.5l-4-2.25z';
const plusPath = 'M8 3.25v9.5M3.25 8h9.5';
const closePath = 'M4.25 4.25l7.5 7.5M11.75 4.25l-7.5 7.5';

function icon(shape: string): SVGSVGElement {
  const ns = 'http://www.w3.org/2000/svg';
  const svg = document.createElementNS(ns, 'svg');
  svg.setAttribute('viewBox', '0 0 16 16');
  svg.setAttribute('aria-hidden', 'true');
  const path = document.createElementNS(ns, 'path');
  path.setAttribute('d', shape);
  svg.append(path);
  return svg;
}

function dateKey(day: Date) {
  return String(day.getFullYear()) + String(day.getMonth() + 1).padStart(2, '0') +
      String(day.getDate()).padStart(2, '0');
}

const months = ['jan', 'feb', 'mar', 'apr', 'may', 'jun', 'jul', 'aug', 'sep', 'oct', 'nov', 'dec'];

// The day of a section, from its English label such as "Tue Dec 22, 2026".
// Google can leave out a day without events, so its place says too little.
function sectionDay(section: Element, index: number, today: Date): Date|undefined {
  const days = [0, 1].map(ahead => new Date(today.getFullYear(), today.getMonth(), today.getDate() + ahead));
  const label = /\b(jan|feb|mar|apr|may|jun|jul|aug|sep|oct|nov|dec)[a-z]*\.?\s+(\d{1,2})\b/i
                    .exec(section.querySelector('.date')?.textContent ?? '');
  return label ? days.find(day => months[day.getMonth()] === label[1]!.toLowerCase() &&
                         day.getDate() === Number(label[2])) :
                 days[index];
}

// The events of today and tomorrow.
function parseAgenda(html: string, today: Date): Appointment[] {
  // Use the Sanitizer API's inert document with a minimal allowlist. Only
  // plain text, opaque event IDs, and validated HTTPS meeting URLs cross into
  // the live sidebar. Never attach a remote node.
  const doc = (Document as typeof Document & {
    parseHTML(html: string, options?: {sanitizer: {elements: string[], attributes: string[]}}): Document;
  }).parseHTML(html, {
    sanitizer: {
      elements: ['html', 'body', 'div', 'table', 'tbody', 'tr', 'td', 'th', 'span', 'a', 'p', 'br'],
      attributes: ['class', 'href'],
    },
  });
  const unique = new Map<string, Appointment>();
  const seen = new Set<string>();
  const rows = [...doc.querySelectorAll('.date-section')].flatMap((section, index) => {
    const day = sectionDay(section, index, today);
    return day ? [...section.querySelectorAll('tr.event')].map(row => ({row, day})) : [];
  });
  for (const {row, day} of rows) {
    const title = row.querySelector('.event-link')?.textContent?.trim() ||
        row.querySelector('.event-summary')?.textContent?.trim();
    if (!title) {
      continue;
    }
    const href = row.querySelector('.event-link')?.getAttribute('href') ?? '';
    const eid = /[?&]eid=([A-Za-z0-9_=-]+)/.exec(href)?.[1] ?? '';
    // An event that runs past midnight is in the sections of both days.
    if (eid && seen.has(eid)) {
      continue;
    }
    seen.add(eid);
    const time = row.querySelector('.event-time')?.textContent ?? '';
    const times = [...time.matchAll(/\b(\d{1,2})(?:[:h](\d\d))?\s*(am|pm)?\b/gi)];
    const at = (index: number) => {
      const match = times[index]!;
      const period = (match[3] || times[1 - index]?.[3])?.toLowerCase();
      let hour = Number(match[1]);
      if (period) {
        hour = hour % 12 + (period === 'pm' ? 12 : 0);
      }
      return new Date(day).setHours(hour, Number(match[2] || 0), 0, 0);
    };
    const start = times.length ? at(0) : new Date(day).setHours(0, 0, 0, 0);
    let end = times.length > 1 ? at(1) : start + 60 * minute;
    if (!times.length || end <= start) {
      const next = new Date(times.length ? end : start);
      end = next.setDate(next.getDate() + 1);
    }
    unique.set((eid || title) + '|' + start, {
      title,
      eid,
      start,
      end,
      allDay: !times.length,
      meetingUrl: findMeetingUrl(row),
    });
  }
  return [...unique.values()].sort((a, b) => a.start - b.start);
}

// The timed event that runs now or starts next.
function nearest(events: Appointment[], now: number): Appointment|undefined {
  return events.filter(e => !e.allDay && e.end > now)
      .sort((a, b) => Math.abs(a.start - now) - Math.abs(b.start - now))[0];
}

export class Calendar {
  private schedules = new Map<string, Schedule>();
  private reminded = new Set<string>();
  private contexts: Record<string, string> = {};
  private reminders: Record<string, string> = {};
  private pills: string[] = [];
  private anchor = '';
  private reminderMinutes = 5;
  private timer = 0;
  private hasBadges = false;

  constructor(private sidebar: SidebarRemote, private panel: HTMLElement,
              private findTab: (id: string) => HTMLElement|null) {}

  update(contexts: Record<string, string>, pills: string[], anchor: string,
         reminderMinutes: number, reminders: Record<string, string>) {
    this.contexts = contexts;
    this.reminders = reminderMinutes > 0 ? reminders : {};
    this.pills = pills;
    this.anchor = anchor;
    this.reminderMinutes = reminderMinutes;
    const active = new Set([...Object.values(contexts), ...Object.values(this.reminders)]);
    for (const key of this.schedules.keys()) {
      if (!active.has(key)) {
        this.schedules.delete(key);
      }
    }
    if (active.size && !this.timer) {
      this.timer = window.setInterval(() => this.refresh(), 30000);
    } else if (!active.size && this.timer) {
      window.clearInterval(this.timer);
      this.timer = 0;
    }
    this.refresh();
  }

  private refresh() {
    for (const [id, key] of [...Object.entries(this.contexts), ...Object.entries(this.reminders)]) {
      const previous = this.schedules.get(key);
      if (!previous || (previous.status !== 'loading' && Date.now() - previous.fetched >= minute)) {
        void this.fetch(id, key);
      }
    }
    this.render();
  }

  private async fetch(id: string, key: string) {
    const day = new Date();
    const tomorrow = new Date(day);
    tomorrow.setDate(day.getDate() + 1);
    const job: Schedule = {status: 'loading', fetched: Date.now(), events: this.schedules.get(key)?.events ?? []};
    this.schedules.set(key, job);
    const {status, html} = await this.sidebar.fetchAgenda(id, dateKey(day) + '/' + dateKey(tomorrow),
        Intl.DateTimeFormat().resolvedOptions().timeZone);
    if (this.schedules.get(key) !== job) {
      return;
    }
    job.status = status;
    if (status === 'events') {
      job.events = parseAgenda(html, day);
    } else if (status === 'sign-in') {
      job.events = [];
    }
    this.render();
  }

  private checkReminders(now: number) {
    const leadMs = this.reminderMinutes * minute;
    for (const [id, key] of Object.entries(this.reminders)) {
      const events = this.schedules.get(key)?.events ?? [];
      for (const event of events) {
        if (event.allDay) {
          continue;
        }
        const remaining = event.start - now;
        if (remaining <= 0 || remaining > leadMs) {
          continue;
        }
        const eventKey = `${key}|${event.eid || event.title}|${event.start}`;
        if (this.reminded.has(eventKey)) {
          continue;
        }
        this.reminded.add(eventKey);
        const mins = Math.max(1, Math.round(remaining / minute));
        const body = `Starts in ${mins} ${mins === 1 ? 'minute' : 'minutes'} (${formatClock(event.start)})`;
        this.sidebar.notifyCalendarEvent(
            id, eventKey, event.title, body, event.eid, event.meetingUrl, event.start);
      }
    }
  }

  private render() {
    if (this.hasBadges) {
      for (const badge of document.querySelectorAll('.calendar-countdown')) {
        badge.closest('[role=tab]')?.removeAttribute('countdown');
        badge.remove();
      }
      this.hasBadges = false;
    }
    const now = Date.now();
    this.checkReminders(now);
    const midnight = new Date(now).setHours(24, 0, 0, 0);
    for (const [id, key] of Object.entries(this.contexts)) {
      const tab = this.findTab(id);
      // An event of tomorrow counts down in its last hour.
      const events = (this.schedules.get(key)?.events ?? [])
          .filter(event => event.start < midnight || event.start - now <= hour);
      const next = nearest(events, now);
      if (!tab || !next || !this.pills.includes(id) || tab.hasAttribute('changed-url')) {
        continue;
      }
      const essential = tab.hasAttribute('essential');
      if (essential && Math.abs(next.start - now) > 15 * minute) {
        continue;
      }
      const delta = Math.round((next.start - now) / minute);
      const when = delta > 60 ? 'at ' + formatClock(next.start) :
          delta > 0 ? 'in ' + delta + 'm' : delta < 0 && essential ? -delta + 'm ago' : 'now';
      const badge = document.createElement('span');
      badge.className = 'calendar-countdown';
      badge.textContent = essential ? when : next.title + ' ' + when;
      const label = essential ? tab : tab.querySelector('[data-open=tab-label-container]') ?? tab;
      label.append(badge);
      tab.setAttribute('countdown', '');
      this.hasBadges = true;
    }
    const key = this.anchor ? this.contexts[this.anchor] : undefined;
    const anchor = key ? this.findTab(this.anchor) : null;
    if (!key || !anchor) {
      return;
    }
    this.renderCard(key, anchor, now);
  }

  private renderCard(key: string, anchor: HTMLElement, now: number) {
    const schedule = this.schedules.get(key)!;
    const panel = this.panel;
    // The card is drawn again while it is open. Keep the keyboard's place.
    const focused = panel.contains(document.activeElement) ?
        (document.activeElement as HTMLElement).dataset['key'] : undefined;
    const scrolled = panel.scrollTop;
    panel.replaceChildren();

    const add = (parent: HTMLElement, tag: string, name: string, text = '') => {
      const element = document.createElement(tag);
      element.className = name;
      element.textContent = text;
      parent.append(element);
      return element;
    };
    const button = (parent: HTMLElement, name: string, id: string, label: string, click: () => void) => {
      const control = add(parent, 'button', name, label) as HTMLButtonElement;
      control.type = 'button';
      control.dataset['key'] = id;
      control.onclick = click;
      return control;
    };
    const iconButton = (parent: HTMLElement, name: string, id: string, label: string, shape: string,
                        click: () => void) => {
      const control = button(parent, name, id, '', click);
      control.append(icon(shape));
      control.setAttribute('aria-label', label);
      control.title = label;
      return control;
    };
    const open = (eid: string) => this.sidebar.openEvent(this.anchor, eid);
    const idOf = (event: Appointment) => (event.eid || event.title) + '|' + event.start;
    const span = (event: Appointment) => formatClock(event.start) + ' – ' + formatClock(event.end);

    const head = add(panel, 'header', 'calendar-head');
    add(head, 'span', 'calendar-today', 'Today');
    add(head, 'span', 'calendar-date', formatDayLabel(now));
    if (schedule.status !== 'sign-in') {
      iconButton(head, 'calendar-tool', 'new', 'New event', plusPath, () => open(''));
    }
    iconButton(head, 'calendar-tool', 'close', 'Close', closePath,
        () => this.sidebar.calendar(this.anchor, 'close'));

    const midnight = new Date(now).setHours(24, 0, 0, 0);
    const events = schedule.events.filter(event => event.end > now && event.start < midnight);
    const next = nearest(events, now);
    if (schedule.status === 'sign-in') {
      add(panel, 'p', 'calendar-note', 'Sign in to see your events here.');
      button(panel, 'calendar-main', 'sign-in', 'Sign in to Google Calendar', () => open('home'));
    } else if (schedule.status === 'failed') {
      const row = add(panel, 'div', 'calendar-failed');
      add(row, 'span', 'calendar-note', 'Could not refresh');
      button(row, 'calendar-retry', 'retry', 'Try Again', () => void this.fetch(this.anchor, key));
    } else if (!events.length) {
      add(panel, 'p', 'calendar-note',
          schedule.status === 'loading' ? 'Loading your events…' : 'Nothing else today');
    }

    for (const event of events.filter(event => event.allDay)) {
      const row = button(panel, 'calendar-row', idOf(event), '', () => open(event.eid || 'home'));
      add(row, 'span', 'calendar-row-title', event.title);
      add(row, 'span', 'calendar-row-time', 'All day');
    }

    if (next) {
      const card = add(panel, 'section', 'calendar-next');
      const delta = Math.ceil((next.start - now) / minute);
      const when = delta <= 0 ? 'Now, until ' + formatClock(next.end) :
          delta <= 60 ? 'In ' + delta + ' min, ' + formatClock(next.start) : span(next);
      add(card, 'span', 'calendar-when', when);
      button(card, 'calendar-next-title', 'next', next.title, () => open(next.eid || 'home')).title = span(next);
      if (next.meetingUrl) {
        const join = iconButton(card, 'calendar-main calendar-join', 'join', 'Join ' + next.title, videoPath,
            () => this.sidebar.openMeeting(this.anchor, next.meetingUrl));
        join.append('Join');
      }
    }

    // The timeline is as long as the next six hours need.
    const start = new Date(now).setMinutes(0, 0, 0);
    const timed = events.filter(event => !event.allDay);
    const shown = timed.filter(event => event.start < start + 6 * hour);
    const last = Math.max(...shown.map(event => event.end), start + 3 * hour);
    const hours = Math.min(6, Math.ceil((last - start) / hour));
    const end = start + hours * hour;
    if (shown.length) {
      const grid = add(panel, 'div', 'calendar-hours');
      for (let index = 0; index < hours; index++) {
        add(add(grid, 'div', 'calendar-hour'), 'span', 'calendar-hour-label',
            formatHourLabel(start + index * hour));
      }
      const line = add(grid, 'div', 'calendar-now');
      const place = (time: number) => (time - start) / (end - start) * 100 + '%';
      line.style.top = place(now);
      // Events that overlap share the width. All others have it for themselves.
      let columns: number[] = [];
      let group: HTMLElement[] = [];
      const share = () => group.forEach(
          block => block.style.setProperty('--columns', String(columns.length)));
      for (const event of shown) {
        if (columns.every(until => until <= event.start)) {
          share();
          columns = [];
          group = [];
        }
        let column = columns.findIndex(until => until <= event.start);
        if (column === -1) {
          column = columns.length;
        }
        columns[column] = event.end;
        const block = add(grid, 'div', 'calendar-block');
        group.push(block);
        block.toggleAttribute('tall', Math.min(end, event.end) - Math.max(start, event.start) >= 50 * minute);
        const top = Math.max(start, event.start);
        block.style.top = place(top);
        block.style.height = (Math.min(end, event.end) - top) / (end - start) * 100 + '%';
        block.style.setProperty('--column', String(column));
        button(block, 'calendar-block-open', 'block ' + idOf(event), event.title,
            () => open(event.eid || 'home')).title = event.title + ', ' + span(event);
        if (event.meetingUrl && event !== next) {
          iconButton(block, 'calendar-block-join', 'join ' + idOf(event), 'Join ' + event.title, videoPath,
              () => this.sidebar.openMeeting(this.anchor, event.meetingUrl));
        }
      }
      share();
    }
    for (const event of timed.filter(event => !shown.includes(event) && event !== next)) {
      const row = button(panel, 'calendar-row', idOf(event), '', () => open(event.eid || 'home'));
      add(row, 'span', 'calendar-row-title', event.title);
      add(row, 'span', 'calendar-row-time', formatClock(event.start));
    }

    panel.style.top = Math.max(8, Math.min(innerHeight - panel.offsetHeight - 8,
        anchor.getBoundingClientRect().bottom + 4)) + 'px';
    panel.scrollTop = scrolled;
    if (focused) {
      panel.querySelector<HTMLElement>(`[data-key="${CSS.escape(focused)}"]`)?.focus();
    }
  }
}
