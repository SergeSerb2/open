/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 *
 * Open Desktop Library: the Archive section. The page keeps only the rows
 * around the scroll position, so 10,000 archived tabs cost the same as 50.
 */

import {el, hoursLabel, runCommand} from './common.js';
import {svgIcon} from './icons.js';
import type {ContextMenuItem, PanelHandlerRemote} from './overlays.mojom-webui.js';
import {ContextMenuHandler, MenuItemKind} from './overlays.mojom-webui.js';

export interface ArchivePayload {
  // Changes when the Archive changes.
  revision: number;
  // Hours without use before a tab moves here. 0 is never.
  hours: number;
  // The Spaces that can take a tab.
  spaces: Array<{id: string; name: string}>;
}

interface Row {
  id: string;
  time_ms: number;
  reason: number;
  space: string;
  space_name: string;
  deleted: boolean;
  url: string;
  address: string;
  host: string;
  title: string;
  icon: string;
}

interface Page {
  total: number;
  all: number;
  days: Array<{start_ms: number; count: number}>;
  spaces: Array<{id: string; name: string; deleted: boolean; count: number}>;
  rows: Row[];
}

const ROW = 46;
const HEADING = 32;
const PAGE = 100;
const REASONS: Array<[string, string]> = [
  ['-1', 'All reasons'],
  ['0', 'Not used'],
  ['1', 'Closed'],
  ['2', 'Cleared'],
];
const RANGES: Array<[string, string]> = [
  ['hour', 'Last hour'],
  ['12hours', 'Last 12 hours'],
  ['today', 'Today'],
  ['week', 'Last 7 days'],
  ['month', 'Last 30 days'],
  ['all', 'Everything'],
];

export function menuItem(
    id: string, label: string, enabled = true, children: ContextMenuItem[] = []): ContextMenuItem {
  return {
    id,
    label,
    enabled,
    checked: false,
    kind: children.length > 0 ? MenuItemKind.kSubmenu : MenuItemKind.kAction,
    children,
  };
}

export function menuSeparator(): ContextMenuItem {
  return {...menuItem('', ''), kind: MenuItemKind.kSeparator};
}

export const menus = ContextMenuHandler.getRemote();

function dayLabel(startMs: number): string {
  const now = new Date();
  const today = new Date(now.getFullYear(), now.getMonth(), now.getDate());
  const yesterday = new Date(now.getFullYear(), now.getMonth(), now.getDate() - 1);
  if (startMs >= today.getTime())
    return 'Today';
  if (startMs >= yesterday.getTime())
    return 'Yesterday';
  const day = new Date(startMs);
  return day.toLocaleDateString(undefined, {
    weekday: 'long',
    month: 'long',
    day: 'numeric',
    year: day.getFullYear() === now.getFullYear() ? undefined : 'numeric',
  });
}

function timeLabel(timeMs: number): string {
  return new Date(timeMs).toLocaleTimeString(undefined, {hour: 'numeric', minute: '2-digit'});
}

function words(text: string): string[] {
  return text.toLowerCase().split(/\s+/).filter(word => word);
}

// Marks every place where a word of the search occurs.
function highlighted(className: string, text: string, search: string[]): HTMLElement {
  const node = el('span', className);
  const lower = text.toLowerCase();
  const ranges: Array<[number, number]> = [];
  // Some letters change length in lower case. Their positions would be wrong.
  if (lower.length === text.length) {
    for (const word of search) {
      for (let at = lower.indexOf(word); at >= 0; at = lower.indexOf(word, at + word.length))
        ranges.push([at, at + word.length]);
    }
  }
  ranges.sort((a, b) => a[0] - b[0]);
  let done = 0;
  for (const [from, to] of ranges) {
    if (to <= done)
      continue;
    node.append(text.slice(done, Math.max(from, done)), el('mark', '', text.slice(Math.max(from, done), to)));
    done = to;
  }
  node.append(text.slice(done));
  return node;
}

export class ArchiveView {
  readonly element = el('div', 'section-view');
  private readonly search = document.createElement('input');
  private readonly space = el('select', 'pill-select');
  private readonly reason = el('select', 'pill-select');
  private readonly clearMenu = el('div', 'clear-menu');
  private readonly clearButton = el('button', 'pill-btn', 'Clear Archive');
  private readonly count = el('span', 'archive-count muted');
  private readonly controls = el('div', 'controls-row');
  private readonly searchRow = el('div', 'search-row');
  private readonly list = el('div', 'section-body archive-list');
  private readonly canvas = el('div', 'archive-canvas');
  private readonly empty = el('div', 'empty-state');
  private readonly bar = el('div', 'section-footer');

  private payload: ArchivePayload = {revision: -1, hours: 12, spaces: []};
  private page: Page = {total: 0, all: 0, days: [], spaces: [], rows: []};
  private rows = new Map<number, Row>();
  // The days with the position of their first row.
  private blocks: Array<{label: string; top: number; first: number; count: number}> = [];
  private readonly loading = new Set<number>();
  // Drops the replies to an older question.
  private question = 0;
  private readonly selected = new Set<string>();
  private anchor = -1;
  private focused = -1;

  constructor(
      private readonly handler: PanelHandlerRemote,
      private readonly confirm:
          (title: string, message: string, ok: string, run: () => void) => void) {
    this.element.dataset['sectionView'] = 'archive';
    this.search.id = 'archive-search';
    this.search.type = 'search';
    this.search.placeholder = 'Search the Archive';
    this.search.setAttribute('aria-label', 'Search the Archive');
    this.search.addEventListener('input', () => this.ask(true));
    this.search.addEventListener('keydown', event => {
      if (event.key === 'ArrowDown' && this.page.total > 0) {
        event.preventDefault();
        this.focusRow(0);
      }
    });

    this.space.id = 'archive-space';
    this.space.setAttribute('aria-label', 'Filter by Space');
    this.space.addEventListener('change', () => this.ask(true));
    this.reason.id = 'archive-reason';
    this.reason.setAttribute('aria-label', 'Filter by reason');
    this.reason.append(...REASONS.map(([value, label]) => new Option(label, value)));
    this.reason.addEventListener('change', () => this.ask(true));

    this.clearButton.id = 'archive-clear';
    this.clearButton.type = 'button';
    this.clearButton.setAttribute('aria-haspopup', 'true');
    this.clearButton.addEventListener('click', event => {
      event.stopPropagation();
      this.clearMenu.hidden = !this.clearMenu.hidden;
    });
    this.clearMenu.hidden = true;
    for (const [range, label] of RANGES) {
      const item = el('button', '', label);
      item.type = 'button';
      item.dataset['clearRange'] = range;
      item.addEventListener('click', () => {
        this.clearMenu.hidden = true;
        this.confirm(
            'Clear Archive',
            range === 'all' ?
                'Delete every tab in the Archive? You cannot undo this.' :
                `Delete the tabs that moved to the Archive in this time: ${label.toLowerCase()}? You cannot undo this.`,
            'Delete', () => void this.run('archive.clear', {range}));
      });
      this.clearMenu.append(item);
    }

    const header = el('div', 'section-header');
    const titleRow = el('div', 'section-title-row');
    const title = el('div', 'archive-title');
    title.append(el('h2', 'section-title', 'Archive'), this.count);
    const clearWrap = el('div', 'clear-menu-wrap');
    clearWrap.append(this.clearButton, this.clearMenu);
    titleRow.append(title, clearWrap);
    const box = el('div', 'search-box');
    box.append(svgIcon('search', 14), this.search);
    this.searchRow.append(box);
    this.controls.append(this.space, this.reason);
    header.append(titleRow, this.searchRow, this.controls);

    this.list.id = 'archive-list';
    this.list.addEventListener('scroll', () => this.draw(), {passive: true});
    this.list.addEventListener('keydown', event => this.key(event));
    new ResizeObserver(() => this.draw()).observe(this.list);
    this.list.append(this.canvas, this.empty);
    this.canvas.setAttribute('role', 'list');
    this.canvas.setAttribute('aria-label', 'Archived tabs');
    this.bar.id = 'archive-bar';
    this.element.append(header, this.list, this.bar);
  }

  update(payload: ArchivePayload): void {
    const changed = payload.revision !== this.payload.revision;
    this.payload = payload;
    if (changed)
      this.ask(false);
    else
      this.drawBar();
  }

  // Closes what is open inside the section. False if there is nothing.
  escape(): boolean {
    if (!this.clearMenu.hidden) {
      this.clearMenu.hidden = true;
    } else if (this.selected.size > 0) {
      this.select([]);
    } else if (this.search.value) {
      this.search.value = '';
      this.ask(true);
      this.search.focus();
    } else {
      return false;
    }
    return true;
  }

  closeMenu(): void {
    this.clearMenu.hidden = true;
  }

  deleteSelected(): boolean {
    if (this.selected.size === 0)
      return false;
    void this.run('archive.delete', {ids: [...this.selected]});
    return true;
  }

  private async fetch(offset: number): Promise<Page> {
    const reply = await runCommand(this.handler, 'archive.query', {
      text: this.search.value,
      space: this.space.value,
      reason: Number(this.reason.value || '-1'),
      offset,
      limit: PAGE,
    });
    return reply as unknown as Page;
  }

  // Asks again for the rows on screen. A new filter starts at the top.
  private async ask(fromTop: boolean): Promise<void> {
    const question = ++this.question;
    this.loading.clear();
    const first = fromTop ? 0 : Math.floor(this.indexAt(this.list.scrollTop) / PAGE) * PAGE;
    const page = await this.fetch(first);
    if (question !== this.question)
      return;
    this.page = page;
    this.layOut();
    this.rows.clear();
    page.rows.forEach((row, i) => this.rows.set(first + i, row));
    if (fromTop) {
      this.select([]);
      this.list.scrollTop = 0;
      this.focused = -1;
    }
    this.drawFilters();
    this.draw(true);
  }

  private async load(offset: number): Promise<void> {
    if (this.loading.has(offset))
      return;
    this.loading.add(offset);
    const question = this.question;
    const page = await this.fetch(offset);
    if (question !== this.question)
      return;
    page.rows.forEach((row, i) => this.rows.set(offset + i, row));
    this.drawn = '';
    this.draw();
  }

  private drawFilters(): void {
    const chosen = this.space.value;
    const options = [new Option('All Spaces', '')];
    for (const space of this.page.spaces)
      options.push(new Option(space.deleted ? `${space.name} (deleted)` : space.name, space.id));
    this.space.replaceChildren(...options);
    this.space.value = this.page.spaces.some(space => space.id === chosen) ? chosen : '';
    // The last tab of the chosen Space left. Show the others.
    if (this.space.value !== chosen)
      void this.ask(true);

    const filtered = this.filtered();
    const shown = this.page.total.toLocaleString();
    this.count.textContent =
        this.page.all === 0 ? '' : filtered ? `${shown} of ${this.page.all.toLocaleString()}` : shown;
    const nothing = this.page.all === 0;
    this.searchRow.hidden = nothing && !filtered;
    this.controls.hidden = nothing && !filtered;
    this.clearButton.hidden = nothing;

    this.canvas.hidden = this.page.total === 0;
    this.empty.hidden = this.page.total > 0;
    this.list.dataset['empty'] = String(this.page.total === 0);
    this.empty.replaceChildren();
    if (nothing) {
      const mark = el('div', 'archive-empty-icon');
      mark.append(svgIcon('archive', 30));
      this.empty.append(
          mark, el('h3', '', 'No archived tabs'),
          el('p', 'muted', 'Tabs that you close move here. Search for a tab and open it again.'));
    } else {
      const reset = el('button', 'pill-btn', 'Show All');
      reset.type = 'button';
      reset.addEventListener('click', () => {
        this.search.value = '';
        this.space.value = '';
        this.reason.value = '-1';
        void this.ask(true);
      });
      this.empty.append(
          el('h3', '', 'No matching tabs'),
          el('p', 'muted', 'Try another word, Space or reason.'), reset);
    }
    this.drawBar();
  }

  private filtered(): boolean {
    return Boolean(this.search.value.trim() || this.space.value || this.reason.value !== '-1');
  }

  private layOut(): void {
    let top = 0;
    let first = 0;
    this.blocks = this.page.days.map(day => {
      const block = {label: dayLabel(day.start_ms), top, first, count: day.count};
      top += HEADING + day.count * ROW;
      first += day.count;
      return block;
    });
  }

  private indexAt(y: number): number {
    const block = this.blocks.filter(candidate => candidate.top <= y).at(-1);
    if (!block)
      return 0;
    const inside = Math.floor((y - block.top - HEADING) / ROW);
    return block.first + Math.min(Math.max(inside, 0), block.count - 1);
  }

  private topOf(index: number): number {
    const block = this.blocks.filter(candidate => candidate.first <= index).at(-1);
    return block ? block.top + HEADING + (index - block.first) * ROW : 0;
  }

  private drawn = '';
  // The rows and days in the page. A scroll keeps those that stay in view.
  private readonly lines = new Map<number, HTMLElement>();
  private readonly days = new Map<number, HTMLElement>();

  private draw(force = false): void {
    const last = this.blocks.at(-1);
    this.canvas.style.height = `${last ? last.top + HEADING + last.count * ROW : 0}px`;
    if (!last) {
      this.lines.clear();
      this.days.clear();
      return this.canvas.replaceChildren();
    }
    const from = Math.max(0, this.indexAt(this.list.scrollTop) - 8);
    const to = Math.min(
        this.page.total - 1, this.indexAt(this.list.scrollTop + this.list.clientHeight) + 8);
    const key = `${from}-${to}`;
    if (!force && key === this.drawn)
      return;
    this.drawn = key;
    const focused = this.canvas.contains(document.activeElement);
    if (force) {
      this.lines.clear();
      this.days.clear();
      this.canvas.replaceChildren();
    }
    for (const [index, line] of this.lines) {
      if (index < from || index > to || line.dataset['id'] === undefined) {
        line.remove();
        this.lines.delete(index);
      }
    }

    const search = words(this.search.value);
    for (const block of this.blocks) {
      const end = Math.min(to, block.first + block.count - 1);
      const start = Math.max(from, block.first);
      let day = this.days.get(block.first);
      if (start > end) {
        day?.remove();
        this.days.delete(block.first);
        continue;
      }
      if (!day) {
        day = this.drawDay(block);
        const next = Math.min(...[...this.days.keys()].filter(first => first > block.first));
        this.canvas.insertBefore(day, this.days.get(next) ?? null);
        this.days.set(block.first, day);
      }
      // Backwards, so each row can go before the one that follows it.
      for (let i = end; i >= start; --i) {
        if (this.lines.has(i))
          continue;
        const row = this.rows.get(i);
        if (!row)
          void this.load(Math.floor(i / PAGE) * PAGE);
        const line = row ? this.drawRow(row, i, search) :
                           el('div', 'list-row archive-row archive-row-loading');
        line.style.top = `${HEADING + (i - block.first) * ROW}px`;
        this.lines.set(i, line);
        day.insertBefore(line, i < end ? this.lines.get(i + 1)! : null);
      }
    }
    this.canvas.dataset['selecting'] = String(this.selected.size > 0);
    if (focused)
      this.rowElement(this.focused)?.querySelector<HTMLElement>('.row-main')?.focus({preventScroll: true});
  }

  private drawDay(block: {label: string; top: number; count: number}): HTMLElement {
    const node = el('div', 'archive-day');
    node.style.top = `${block.top}px`;
    node.style.height = `${HEADING + block.count * ROW}px`;
    const heading = el('div', 'group-heading archive-heading', block.label);
    heading.setAttribute('role', 'heading');
    heading.setAttribute('aria-level', '3');
    node.append(heading);
    return node;
  }

  private drawRow(row: Row, index: number, search: string[]): HTMLElement {
    const line = el('div', 'list-row archive-row');
    line.setAttribute('role', 'listitem');
    line.dataset['id'] = row.id;
    line.dataset['index'] = String(index);
    const picked = this.selected.has(row.id);
    line.dataset['selected'] = String(picked);

    const check = el('button', 'archive-check');
    check.type = 'button';
    check.setAttribute('role', 'checkbox');
    check.setAttribute('aria-checked', String(picked));
    check.setAttribute('aria-label', `Select ${row.title}`);
    check.tabIndex = -1;
    const icon = document.createElement('img');
    icon.className = 'archive-icon';
    icon.alt = '';
    icon.src = row.icon ||
        `chrome://favicon2/?size=16&scale_factor=2x&page_url=${encodeURIComponent(row.url)}`;
    const box = el('span', 'archive-box');
    box.append(svgIcon('check', 12));
    check.append(icon, box);
    check.addEventListener('click', event => void this.pick(index, event.shiftKey));

    const main = el('button', 'row-main');
    main.type = 'button';
    main.tabIndex = index === Math.max(this.focused, 0) ? 0 : -1;
    const title = row.title || row.address;
    const reason = REASONS.find(([value]) => value === String(row.reason))![1];
    main.title = `${title}\n${row.url}\n${reason}, ${new Date(row.time_ms).toLocaleString()}`;
    main.append(highlighted('row-title', title, search));
    // Show the whole address when only that part explains the match.
    const seen = `${title}\n${row.host}`.toLowerCase();
    const where = search.every(word => seen.includes(word)) ? row.host || row.address : row.address;
    const sub = el('span', 'row-sub archive-sub');
    const space = row.deleted ? `${row.space_name} (deleted)` : row.space_name;
    sub.append(
        highlighted('archive-where', where, search),
        el('span', 'archive-meta', space),
        el('span', 'archive-time', timeLabel(row.time_ms)));
    main.append(sub);
    main.addEventListener('focus', () => {
      this.focused = index;
    });
    main.addEventListener('click', event => {
      if (event.shiftKey || event.metaKey || event.ctrlKey)
        void this.pick(index, event.shiftKey);
      else
        void this.restore([row.id], true, event.clientX, event.clientY);
    });
    main.addEventListener('auxclick', event => {
      if (event.button === 1)
        void this.restore([row.id], false, event.clientX, event.clientY);
    });

    const actions = el('div', 'row-actions');
    const remove = el('button', 'icon-btn');
    remove.type = 'button';
    remove.tabIndex = -1;
    remove.title = 'Delete from the Archive';
    remove.setAttribute('aria-label', `Delete ${title} from the Archive`);
    remove.append(svgIcon('close', 13));
    remove.addEventListener('click', () => void this.run('archive.delete', {ids: [row.id]}));
    actions.append(remove);
    line.append(check, main, actions);
    line.addEventListener('contextmenu', event => {
      event.preventDefault();
      void this.openMenu(row, event.clientX, event.clientY);
    });
    return line;
  }

  private drawBar(): void {
    this.bar.replaceChildren();
    const count = this.selected.size;
    if (count === 0) {
      this.bar.append(el('span', 'muted archive-hint',
          this.payload.hours === 0 ?
              'Unused tabs stay in the sidebar. You can change this in Settings, Tabs.' :
              `Tabs move here after ${hoursLabel(this.payload.hours)} without use. You can change this in Settings, Tabs.`));
      return;
    }
    const button = (label: string, className: string, run: (event: MouseEvent) => void) => {
      const node = el('button', `pill-btn ${className}`, label);
      node.type = 'button';
      node.addEventListener('click', run);
      return node;
    };
    const ids = [...this.selected];
    const cancel = el('button', 'icon-btn');
    cancel.type = 'button';
    cancel.title = 'Clear the selection';
    cancel.setAttribute('aria-label', 'Clear the selection');
    cancel.append(svgIcon('close', 13));
    cancel.addEventListener('click', () => this.select([]));
    const summary = el('span', 'selection-summary archive-selected');
    const del = button('Delete', 'danger-btn selection-delete-btn', () => {
      void this.run('archive.delete', {ids});
    });
    summary.append(
        el('span', 'selection-count', `${count.toLocaleString()} selected`),
        el('span', 'selection-sep', ' · '),
        del);
    const actions = el('div', 'archive-bar-actions');
    actions.append(
        button('Restore', 'primary-btn',
            event => void this.restore(ids, false, event.clientX, event.clientY)));
    this.bar.append(cancel, summary, actions);
  }

  private select(ids: string[]): void {
    this.selected.clear();
    ids.forEach(id => this.selected.add(id));
    if (ids.length === 0)
      this.anchor = -1;
    this.draw(true);
    this.drawBar();
  }

  private async pick(index: number, range: boolean): Promise<void> {
    const question = this.question;
    const from = range && this.anchor >= 0 ? Math.min(this.anchor, index) : index;
    const to = range && this.anchor >= 0 ? Math.max(this.anchor, index) : index;
    // A range can cross rows that were never on screen.
    for (let at = Math.floor(from / PAGE) * PAGE; at <= to; at += PAGE) {
      if (!this.rows.has(Math.max(at, from))) {
        const page = await this.fetch(at);
        if (question !== this.question)
          return;
        page.rows.forEach((row, i) => this.rows.set(at + i, row));
      }
    }
    const ids = [];
    for (let i = from; i <= to; ++i)
      ids.push(this.rows.get(i)!.id);
    const add = range || !this.selected.has(ids[0]!);
    for (const id of ids) {
      if (add)
        this.selected.add(id);
      else
        this.selected.delete(id);
    }
    this.anchor = index;
    this.draw(true);
    this.drawBar();
  }

  private rowElement(index: number): HTMLElement | null {
    return this.canvas.querySelector<HTMLElement>(`[data-index="${index}"]`);
  }

  private focusRow(index: number): void {
    this.focused = Math.min(Math.max(index, 0), this.page.total - 1);
    const top = this.topOf(this.focused);
    // The day heading covers the top of the list.
    if (top - HEADING < this.list.scrollTop)
      this.list.scrollTop = top - HEADING;
    else if (top + ROW > this.list.scrollTop + this.list.clientHeight)
      this.list.scrollTop = top + ROW - this.list.clientHeight + 8;
    this.draw(true);
    this.rowElement(this.focused)?.querySelector<HTMLElement>('.row-main')?.focus({preventScroll: true});
  }

  private key(event: KeyboardEvent): void {
    const row = this.rows.get(this.focused);
    if (!row || !(event.target as HTMLElement).classList.contains('row-main'))
      return;
    const jump = Math.max(1, Math.floor(this.list.clientHeight / ROW) - 1);
    const steps: Record<string, number> = {
      ArrowDown: 1,
      ArrowUp: -1,
      PageDown: jump,
      PageUp: -jump,
      Home: -this.page.total,
      End: this.page.total,
    };
    const step = steps[event.key];
    if (step !== undefined) {
      event.preventDefault();
      if (step === -1 && this.focused === 0)
        this.search.focus();
      else
        this.focusRow(this.focused + step);
    } else if (event.key === ' ') {
      event.preventDefault();
      void this.pick(this.focused, event.shiftKey);
    } else if (event.key === 'Delete' || event.key === 'Backspace') {
      event.preventDefault();
      if (this.selected.size > 0)
        void this.run('archive.delete', {ids: [...this.selected]});
      else
        this.remove([row.id]);
    }
  }

  private async run(action: string, data: Record<string, unknown>): Promise<void> {
    await runCommand(this.handler, action, data);
    this.select([]);
  }

  private remove(ids: string[]): void {
    if (ids.length === 1)
      return void this.run('archive.delete', {ids});
    this.confirm(
        `Delete ${ids.length.toLocaleString()} Tabs`,
        'Delete these tabs from the Archive? You cannot undo this.', 'Delete',
        () => void this.run('archive.delete', {ids}));
  }

  private async restore(ids: string[], select: boolean, x: number, y: number, space = ''): Promise<void> {
    const reply = await runCommand(this.handler, 'archive.restore', {ids, select, space});
    this.select([]);
    const damaged = (reply['damaged'] ?? 0) as number;
    if (damaged > 0) {
      const text = damaged === 1 ? 'This tab is damaged and cannot be opened.' :
                                   `${damaged} tabs are damaged and cannot be opened.`;
      await menus.showMenu([menuItem('', text, false)], Math.round(x), Math.round(y));
    }
    const homeless = (reply['homeless'] ?? []) as string[];
    if (homeless.length === 0)
      return;
    // Their Space is gone. Only the person knows where they belong now.
    const {id} = await menus.showMenu(
        [
          menuItem('', 'The Space was deleted. Restore to:', false),
          ...this.payload.spaces.map(target => menuItem(target.id, target.name)),
        ],
        Math.round(x), Math.round(y));
    if (id)
      await this.restore(homeless, select, x, y, id);
  }

  private async openMenu(row: Row, x: number, y: number): Promise<void> {
    const many = this.selected.has(row.id) && this.selected.size > 1;
    const ids = many ? [...this.selected] : [row.id];
    const places = this.payload.spaces.map(space => menuItem(`space:${space.id}`, space.name));
    const items = many ?
        [
          menuItem('restore', `Restore ${ids.length} Tabs`),
          menuItem('to', 'Restore to Space', true, places),
          menuSeparator(),
          menuItem('delete', `Delete ${ids.length} Tabs…`),
        ] :
        [
          menuItem('open', 'Open'),
          menuItem('restore', 'Restore in Background'),
          menuItem('to', 'Restore to Space', true, places),
          menuItem('copy', 'Copy Address'),
          menuSeparator(),
          menuItem('delete', 'Delete'),
        ];
    const {id} = await menus.showMenu(items, Math.round(x), Math.round(y));
    if (id === 'open' || id === 'restore')
      await this.restore(ids, id === 'open', x, y);
    else if (id.startsWith('space:'))
      await this.restore(ids, false, x, y, id.slice('space:'.length));
    else if (id === 'copy')
      await runCommand(this.handler, 'archive.copy', {url: row.url});
    else if (id === 'delete')
      this.remove(ids);
  }
}
