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
const clock = new Intl.DateTimeFormat(undefined, {hour: 'numeric', minute: '2-digit'});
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

function videoIcon(): SVGSVGElement {
  const ns = 'http://www.w3.org/2000/svg';
  const svg = document.createElementNS(ns, 'svg');
  svg.setAttribute('viewBox', '0 0 16 16');
  svg.setAttribute('width', '14');
  svg.setAttribute('height', '14');
  svg.setAttribute('fill', 'none');
  svg.setAttribute('stroke', 'currentColor');
  svg.setAttribute('stroke-width', '1.5');
  svg.setAttribute('stroke-linecap', 'round');
  svg.setAttribute('stroke-linejoin', 'round');
  svg.setAttribute('aria-hidden', 'true');
  const body = document.createElementNS(ns, 'rect');
  body.setAttribute('x', '1.75');
  body.setAttribute('y', '4');
  body.setAttribute('width', '8.5');
  body.setAttribute('height', '8');
  body.setAttribute('rx', '1.5');
  const lens = document.createElementNS(ns, 'path');
  lens.setAttribute('d', 'M10.25 7l4-2.25v6.5l-4-2.25z');
  svg.append(body, lens);
  return svg;
}

function dateKey(day: Date) {
  return String(day.getFullYear()) + String(day.getMonth() + 1).padStart(2, '0') +
      String(day.getDate()).padStart(2, '0');
}

function parseAgenda(html: string, day: Date): Appointment[] {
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
  const section = doc.querySelector('.date-section');
  const unique = new Map<string, Appointment>();
  for (const row of section?.querySelectorAll('tr.event') ?? []) {
    const title = row.querySelector('.event-link')?.textContent?.trim() ||
        row.querySelector('.event-summary')?.textContent?.trim();
    if (!title) {
      continue;
    }
    const href = row.querySelector('.event-link')?.getAttribute('href') ?? '';
    const eid = /[?&]eid=([A-Za-z0-9_=-]+)/.exec(href)?.[1] ?? '';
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

export class Calendar {
  private schedules = new Map<string, Schedule>();
  private reminded = new Set<string>();
  private contexts: Record<string, string> = {};
  private pills: string[] = [];
  private anchor = '';
  private reminderMinutes = 5;
  private timer = 0;

  constructor(private sidebar: SidebarRemote, private panel: HTMLElement,
              private findTab: (id: string) => HTMLElement|null) {}

  update(contexts: Record<string, string>, pills: string[], anchor: string,
         reminderMinutes = 5) {
    this.contexts = contexts;
    this.pills = pills;
    this.anchor = anchor;
    this.reminderMinutes = reminderMinutes;
    const active = new Set(Object.values(contexts));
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
    for (const [id, key] of Object.entries(this.contexts)) {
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
    if (this.reminderMinutes <= 0) {
      return;
    }
    const leadMs = this.reminderMinutes * minute;
    for (const [id, key] of Object.entries(this.contexts)) {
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
        const body = `Starts in ${mins} ${mins === 1 ? 'minute' : 'minutes'} (${clock.format(event.start)})`;
        this.sidebar.notifyCalendarEvent(
            id, eventKey, event.title, body, event.eid, event.meetingUrl);
      }
    }
  }

  private render() {
    for (const badge of document.querySelectorAll('.calendar-countdown')) {
      badge.parentElement!.removeAttribute('countdown');
      badge.remove();
    }
    const now = Date.now();
    this.checkReminders(now);
    for (const [id, key] of Object.entries(this.contexts)) {
      const tab = this.findTab(id);
      const events = this.schedules.get(key)?.events ?? [];
      const next = events.filter(e => !e.allDay && e.end > now)
          .sort((a, b) => Math.abs(a.start - now) - Math.abs(b.start - now))[0];
      if (!tab || !next || !this.pills.includes(id) || tab.hasAttribute('changed-url')) {
        continue;
      }
      const essential = tab.hasAttribute('essential');
      if (essential && Math.abs(next.start - now) > 15 * minute) {
        continue;
      }
      const delta = Math.round((next.start - now) / minute);
      const when = delta > 60 ? 'at ' + clock.format(next.start) :
          delta > 0 ? 'in ' + delta + 'm' : delta < 0 && essential ? -delta + 'm ago' : 'now';
      const badge = document.createElement('span');
      badge.className = 'calendar-countdown';
      badge.textContent = essential ? when : next.title + ' ' + when;
      tab.append(badge);
      tab.setAttribute('countdown', '');
    }
    const key = this.contexts[this.anchor];
    const anchor = this.findTab(this.anchor);
    if (!key || !anchor) {
      return;
    }
    const schedule = this.schedules.get(key)!;
    const panel = this.panel;
    panel.replaceChildren();
    const button = (label: string, click: () => void, parent = panel) => {
      const control = document.createElement('button');
      control.textContent = label;
      control.onclick = click;
      parent.append(control);
      return control;
    };
    const open = (eid: string) => this.sidebar.openEvent(this.anchor, eid);
    const joinButton = (event: Appointment, parent: HTMLElement) => {
      const join = document.createElement('button');
      join.type = 'button';
      join.className = 'calendar-join';
      join.setAttribute('aria-label', `Join ${event.title}`);
      join.title = `Join ${event.title}`;
      join.append(videoIcon(), 'Join');
      join.onclick = e => {
        e.stopPropagation();
        this.sidebar.openMeeting(this.anchor, event.meetingUrl);
      };
      parent.append(join);
      return join;
    };
    if (schedule.status === 'sign-in') {
      button('Sign in to Google Calendar', () => open('home'));
    } else if (schedule.status === 'failed') {
      panel.textContent = 'Could not refresh Calendar';
      button('Retry', () => this.fetch(this.anchor, key));
    } else if (schedule.status === 'loading') {
      panel.textContent = 'Loading calendar…';
    } else {
      panel.textContent = schedule.events.length ? 'Today' : 'No upcoming events';
      button('New event', () => open(''));
    }
    const start = new Date(now).setMinutes(0, 0, 0);
    const end = start + 360 * minute;
    const grid = document.createElement('div');
    grid.className = 'calendar-hours';
    for (let hour = 0; hour < 6; hour++) {
      const tick = document.createElement('div');
      tick.textContent = clock.format(start + hour * 60 * minute);
      grid.append(tick);
    }
    const columns: number[] = [];
    const blocks: HTMLElement[] = [];
    for (const event of schedule.events) {
      const click = () => open(event.eid || 'home');
      if (event.allDay || event.start >= end || event.end <= start) {
        if (event.meetingUrl) {
          const row = document.createElement('div');
          row.className = 'calendar-event-row';
          button((event.allDay ? '' : clock.format(event.start) + ' ') + event.title, click, row);
          joinButton(event, row);
          panel.append(row);
        } else {
          button((event.allDay ? '' : clock.format(event.start) + ' ') + event.title, click);
        }
        continue;
      }
      let column = columns.findIndex(until => until <= event.start);
      if (column === -1) {
        column = columns.length;
      }
      columns[column] = event.end;
      const block = document.createElement('div');
      block.className = 'calendar-block';
      const openBtn = button(event.title, click, block);
      openBtn.className = 'calendar-block-open';
      openBtn.title = clock.format(event.start) + ' – ' + clock.format(event.end);
      if (event.meetingUrl) {
        joinButton(event, block);
      }
      const top = Math.max(start, event.start);
      block.style.top = (top - start) / (end - start) * 100 + '%';
      block.style.height = (Math.min(end, event.end) - top) / (end - start) * 100 + '%';
      block.style.setProperty('--column', String(column));
      grid.append(block);
      blocks.push(block);
    }
    if (schedule.status === 'events' || blocks.length) {
      grid.style.setProperty('--columns', String(Math.max(1, columns.length)));
      const line = document.createElement('hr');
      line.style.top = (now - start) / (end - start) * 100 + '%';
      grid.append(line);
      panel.append(grid);
    }
    button('Close', () => this.sidebar.calendar(this.anchor, 'close'));
    panel.style.top = Math.max(0, Math.min(innerHeight - panel.offsetHeight,
        anchor.getBoundingClientRect().bottom)) + 'px';
  }
}
