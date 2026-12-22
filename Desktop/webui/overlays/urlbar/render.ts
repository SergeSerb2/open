// Command bar: DOM renderer and pointer input.
//
// The native address field owns the text, the keyboard and every decision about
// results. This page draws the latest browser model and sends back pointer
// input. Rows are reused by id, and the panel's height comes from the number of
// rows, so an update never measures the list.

import {ResultKind} from '../../overlays.mojom-webui.js';
import type {UrlbarHandlerRemote, UrlbarModel, UrlbarResult} from '../../overlays.mojom-webui.js';
import {glyphFor, kKindNames, modeText, statusText} from './model.js';

// Own 16x16 stroke glyphs.
const kGlyphs = {
  search: 'M7 11.75a4.75 4.75 0 1 0 0-9.5 4.75 4.75 0 0 0 0 9.5ZM10.5 10.5l3.25 3.25',
  globe: 'M8 14A6 6 0 1 0 8 2a6 6 0 0 0 0 12ZM2.25 8h11.5M8 2c1.7 1.6 2.5 3.6 2.5 6S9.7 12.4 8 14C6.3 12.4 5.5 10.4 5.5 8S6.3 3.6 8 2Z',
  command: 'M3 5l3.25 3L3 11M8.25 11.5H13',
  sidebar: 'M3.75 3h8.5c.7 0 1.25.55 1.25 1.25v7.5c0 .7-.55 1.25-1.25 1.25h-8.5c-.7 0-1.25-.55-1.25-1.25v-7.5C2.5 3.55 3.05 3 3.75 3ZM6.5 3v10',
  split: 'M3.75 3h8.5c.7 0 1.25.55 1.25 1.25v7.5c0 .7-.55 1.25-1.25 1.25h-8.5c-.7 0-1.25-.55-1.25-1.25v-7.5C2.5 3.55 3.05 3 3.75 3ZM8 3v10',
  window: 'M3.75 3h8.5c.7 0 1.25.55 1.25 1.25v7.5c0 .7-.55 1.25-1.25 1.25h-8.5c-.7 0-1.25-.55-1.25-1.25v-7.5C2.5 3.55 3.05 3 3.75 3ZM2.5 6h11',
  tab: 'M4 6h8c.7 0 1.25.55 1.25 1.25v4.5c0 .7-.55 1.25-1.25 1.25H4c-.7 0-1.25-.55-1.25-1.25v-4.5C2.75 6.55 3.3 6 4 6ZM4.75 3h6.5',
  drop: 'M8 2.25c2.3 2.5 3.9 4.7 3.9 7a3.9 3.9 0 0 1-7.8 0c0-2.3 1.6-4.5 3.9-7Z',
  library: 'M3.25 3v10M6.25 3v10M9 3.4l3.5 9.3',
  expand: 'M9.5 3H13v3.5M13 3L9 7M6.5 13H3V9.5M3 13l4-4',
  collapse: 'M12.5 7H9V3.5M9 7l4-4M3.5 9H7v3.5M7 9l-4 4',
  plus: 'M8 3v10M3 8h10',
  folder: 'M2.25 5c0-.8.6-1.5 1.5-1.5h2.5L7.75 5h4.5c.9 0 1.5.7 1.5 1.5v4.75c0 .8-.6 1.5-1.5 1.5h-8.5c-.9 0-1.5-.7-1.5-1.5V5Z',
  link: 'M6.75 9.25a2.5 2.5 0 0 0 3.6 0l2.15-2.15a2.55 2.55 0 0 0-3.6-3.6l-.9.9M9.25 6.75a2.5 2.5 0 0 0-3.6 0L3.5 8.9a2.55 2.55 0 0 0 3.6 3.6l.9-.9',
  sliders: 'M2.5 5h5M11.5 5h2M9.5 6.9a1.9 1.9 0 1 0 0-3.8 1.9 1.9 0 0 0 0 3.8ZM2.5 11h2M8.5 11h5M6.5 12.9a1.9 1.9 0 1 0 0-3.8 1.9 1.9 0 0 0 0 3.8Z',
  glasses: 'M4.5 11.5a2.25 2.25 0 1 0 0-4.5 2.25 2.25 0 0 0 0 4.5ZM11.5 11.5a2.25 2.25 0 1 0 0-4.5 2.25 2.25 0 0 0 0 4.5ZM6.7 8.75c.8-.5 1.8-.5 2.6 0M2.4 8.5L3.6 4.5M13.6 8.5l-1.2-4',
  pin: 'M5.5 2.75h5M6.25 2.75v3.5L4.25 9h7.5l-2-2.75v-3.5M8 9v4.5',
  route: 'M3 12.5h2.5c1.4 0 2.5-1.1 2.5-2.5V6c0-1.4 1.1-2.5 2.5-2.5H13M11 1.5l2 2-2 2',
  brush: 'M13.25 2.75L7.5 8.5M6 13.25c1.5 0 2.6-1 2.6-2.4S7.5 8.5 6.2 8.5 4 9.6 4 10.9c0 1-.5 1.6-1.25 2 .9.3 2 .35 3.25.35Z',
  right: 'M3 8h10M9.25 4.25L13 8l-3.75 3.75',
  left: 'M13 8H3M6.75 4.25L3 8l3.75 3.75',
  close: 'M4 4l8 8M12 4l-8 8',
  undo: 'M3 6.5h6.5a3.5 3.5 0 0 1 0 7H6M5.75 3.5l-3 3 3 3',
  copy: 'M6.75 5.5h5c.7 0 1.25.55 1.25 1.25v5c0 .7-.55 1.25-1.25 1.25h-5c-.7 0-1.25-.55-1.25-1.25v-5c0-.7.55-1.25 1.25-1.25ZM3.25 10.25V4.5c0-.7.55-1.25 1.25-1.25h5.75',
  reload: 'M13 8a5 5 0 1 1-1.5-3.55M13 2.5v2.75h-2.75',
  camera: 'M3.5 4.75h1.75l1-1.5h3.5l1 1.5h1.75c.7 0 1.25.55 1.25 1.25v5.5c0 .7-.55 1.25-1.25 1.25h-9c-.7 0-1.25-.55-1.25-1.25V6c0-.7.55-1.25 1.25-1.25ZM8 10.75a2.25 2.25 0 1 0 0-4.5 2.25 2.25 0 0 0 0 4.5Z',
  star: 'M8 2.25l1.75 3.6 3.95.55-2.85 2.8.65 3.95L8 11.3l-3.5 1.85.65-3.95L2.3 6.4l3.95-.55L8 2.25Z',
  puzzle: 'M6.25 4.25a1.5 1.5 0 0 1 3 0V5H11.5c.55 0 1 .45 1 1v2h-.75a1.5 1.5 0 0 0 0 3h.75v1.5c0 .55-.45 1-1 1h-7c-.55 0-1-.45-1-1V6c0-.55.45-1 1-1h1.75v-.75Z',
  contrast: 'M8 13.5a5.5 5.5 0 1 0 0-11 5.5 5.5 0 0 0 0 11ZM8 2.5v11M8 5l4.5 0M8 8h5.5M8 11h4.5',
  sun: 'M8 10.75a2.75 2.75 0 1 0 0-5.5 2.75 2.75 0 0 0 0 5.5ZM8 1.75v1M8 13.25v1M1.75 8h1M13.25 8h1M3.6 3.6l.7.7M11.7 11.7l.7.7M12.4 3.6l-.7.7M4.3 11.7l-.7.7',
  moon: 'M13 9.6A5.5 5.5 0 0 1 6.4 3a5.5 5.5 0 1 0 6.6 6.6Z',
  printer: 'M4.75 6V2.75h6.5V6M4.75 11.25H3.5c-.7 0-1.25-.55-1.25-1.25V7.25C2.25 6.55 2.8 6 3.5 6h9c.7 0 1.25.55 1.25 1.25V10c0 .7-.55 1.25-1.25 1.25h-1.25M4.75 9.25h6.5v4h-6.5v-4Z',
  speaker: 'M2.75 6.25v3.5h2.25L8.25 12.5v-9L5 6.25H2.75ZM10.5 6a2.9 2.9 0 0 1 0 4M12.25 4.25a5.3 5.3 0 0 1 0 7.5',
  key: 'M5.25 13a2.75 2.75 0 1 0 0-5.5 2.75 2.75 0 0 0 0 5.5ZM7.2 8.3l5.3-5.3M10.25 5.25l1.75 1.75',
  trash: 'M3 4.5h10M6.25 4.5V3h3.5v1.5M4.25 4.5l.5 8.5h6.5l.5-8.5M6.75 7v3.5M9.25 7v3.5',
  code: 'M5.25 4.5L1.75 8l3.5 3.5M10.75 4.5L14.25 8l-3.5 3.5',
  clock: 'M8 13.75a5.75 5.75 0 1 0 0-11.5 5.75 5.75 0 0 0 0 11.5ZM8 4.75V8l2.25 1.5',
  offline: 'M2.5 6.5A8 8 0 0 1 5 4.95M13.5 6.5a8 8 0 0 0-5-2.25M4.75 9a4.8 4.8 0 0 1 2-1.15M8 12h.01M2.75 2.25l10.5 11.5',
  enter: 'M12.75 3.75v3c0 1.1-.9 2-2 2h-7M6.5 5.75l-3 3 3 3',
} as const;
export type Glyph = keyof typeof kGlyphs;

function glyph(name: Glyph): SVGSVGElement {
  const ns = 'http://www.w3.org/2000/svg';
  const svg = document.createElementNS(ns, 'svg');
  svg.setAttribute('viewBox', '0 0 16 16');
  svg.setAttribute('aria-hidden', 'true');
  const path = document.createElementNS(ns, 'path');
  path.setAttribute('d', kGlyphs[name]);
  svg.append(path);
  return svg;
}

function el<K extends keyof HTMLElementTagNameMap>(
    tag: K, name: string, ...children: Array<Node|string>): HTMLElementTagNameMap[K] {
  const node = document.createElement(tag);
  node.dataset['open'] = name;
  node.append(...children);
  return node;
}

function image(src: string): HTMLImageElement {
  const img = document.createElement('img');
  img.src = src;
  img.alt = '';
  return img;
}

function rowIcon(item: UrlbarResult): Node[] {
  if (item.accent) {
    const dot = document.createElement('i');
    dot.style.background = item.accent;
    return [dot];
  }
  return item.favicons.length ? item.favicons.map(image) : [glyphFor(item)].map(glyph);
}

class Row {
  readonly title = el('span', 'urlbar-title');
  readonly detail = el('span', 'urlbar-detail');
  readonly action = el('span', 'urlbar-action');
  readonly icon = el('span', 'urlbar-favicon');
  readonly node = el('div', 'urlbar-row', this.icon, this.title, this.detail, this.action);
  private item: UrlbarResult|null = null;

  constructor(id: string) {
    this.node.id = `result-${id}`;
    this.node.dataset['id'] = id;
    this.node.setAttribute('role', 'option');
  }

  update(item: UrlbarResult) {
    const old = this.item;
    this.item = item;
    this.node.toggleAttribute('selected', item.selected);
    this.node.setAttribute('aria-selected', String(item.selected));
    this.node.setAttribute('kind', kKindNames[item.kind]);
    if (old?.title !== item.title) {
      this.title.textContent = item.title;
    }
    if (old?.detail !== item.detail) {
      this.detail.textContent = item.detail;
    }
    if (!old || old.hint !== item.hint || old.shortcut !== item.shortcut) {
      const text = item.shortcut || item.hint;
      this.action.toggleAttribute('shortcut', !!item.shortcut);
      this.action.toggleAttribute('enter', !text);
      this.action.replaceChildren(text || glyph('enter'));
    }
    if (!old || old.kind !== item.kind || old.accent !== item.accent ||
        old.favicons.join() !== item.favicons.join()) {
      this.icon.replaceChildren(...rowIcon(item));
    }
  }
}

// These match the sizes in urlbar.css.
const kRowHeight = 44;
const kStatusHeight = 40;
const kListPadding = 16;
const kMaxRows = 8;

export function mountUrlbar(host: HTMLElement, handler: UrlbarHandlerRemote):
    (model: UrlbarModel) => void {
  const lead = el('button', 'urlbar-lead');
  const input = el('input', 'urlbar-input');
  input.readOnly = true;
  input.tabIndex = -1;
  input.spellcheck = false;
  input.setAttribute('aria-label', 'Search or address');
  // The native field keeps the keyboard focus, so Blink paints neither a caret
  // nor a selection here. This copy of the text does.
  const before = document.createTextNode('');
  const selection = document.createElement('span');
  const mirror = document.createElement('span');
  mirror.setAttribute('aria-hidden', 'true');
  mirror.append(before, selection);
  const field = el('div', 'urlbar-field', input, mirror);
  const siteName = document.createElement('span');
  const site = el('button', 'urlbar-site-hint', siteName, el('kbd', 'urlbar-key', 'Tab'));

  const fill = el('div', 'urlbar-selection');
  const list = el('div', 'urlbar-results', fill);
  list.setAttribute('role', 'listbox');
  const status = el('p', 'urlbar-status');
  const view = el('div', 'urlbar-view', list, status);

  const noteTitle = el('p', 'urlbar-notification-title');
  const noteText = el('p', 'urlbar-notification-description');
  const noteButtons = el('div', 'urlbar-notification-buttons');
  const note = el('div', 'urlbar-notification',
      el('div', 'urlbar-notification-text', noteTitle, noteText), noteButtons);
  note.setAttribute('role', 'status');

  const bar = el('section', 'urlbar',
      el('div', 'urlbar-input-container', lead, field, site), view, note);
  for (const button of [lead, site]) {
    button.type = 'button';
    button.tabIndex = -1;
  }

  const rows = new Map<string, Row>();
  let model: UrlbarModel;
  let leadKey = '';
  let height = -1;

  lead.addEventListener('click', () => {
    if (lead.hasAttribute('mode')) {
      handler.clearSearchMode();
    }
  });
  site.addEventListener('click', () => handler.searchSite());
  // Mouse capture can end outside the input, so listen on the document. This
  // also gives the keyboard back to the native field after any click.
  document.addEventListener('mouseup', () =>
    handler.focusField(input.selectionStart!, input.selectionEnd!));
  // The press took the keyboard here as well, and the page's own menu could
  // swallow the mouseup. Only the text has a menu.
  document.addEventListener('contextmenu', event => {
    event.preventDefault();
    handler.focusField(input.selectionStart!, input.selectionEnd!);
    if (event.target === input) {
      handler.showEditMenu(Math.round(event.clientX), Math.round(event.clientY));
    }
  });

  const idAt = (event: Event) =>
    (event.target as Element).closest<HTMLElement>('[data-open=urlbar-row]')?.dataset['id'];
  // Rows can move under a still pointer. Only a pointer that moves selects.
  let pointer = '';
  document.addEventListener('mousemove', event => {
    const at = `${event.screenX},${event.screenY}`;
    const moved = pointer && at !== pointer;
    pointer = at;
    const id = idAt(event);
    if (moved && id && !model.results.find(row => row.id === id)?.selected) {
      handler.selectResult(id);
    }
  });
  list.addEventListener('click', event => {
    const id = idAt(event);
    if (id) {
      handler.pickResult(id, event.metaKey || event.ctrlKey);
    }
  });
  noteButtons.addEventListener('click', event => {
    const index = Array.from(noteButtons.children).indexOf(event.target as Element);
    if (index >= 0 && model.notification) {
      handler.clickNotification(model.notification.revision, index);
    }
  });

  function renderInput() {
    const mode = modeText(model);
    const key = mode ? mode.label + model.siteFavicon : '';
    if (key !== leadKey || !lead.firstChild) {
      leadKey = key;
      lead.toggleAttribute('mode', !!mode);
      if (mode) {
        lead.replaceChildren(
            model.siteFavicon ? image(model.siteFavicon) : glyph(mode.glyph), mode.label,
            glyph('close'));
        lead.setAttribute('aria-label', `Stop searching ${mode.label}`);
      } else {
        lead.replaceChildren(glyph('search'));
        lead.removeAttribute('aria-label');
      }
    }
    input.placeholder = mode?.placeholder ?? 'Search or enter address';
    if (input.value !== model.value) {
      input.value = model.value;
    }
    input.setSelectionRange(model.start, model.end);
    before.data = model.value.slice(0, model.start);
    selection.textContent = model.value.slice(model.start, model.end);
    selection.toggleAttribute('caret', model.start === model.end);
    site.hidden = !model.tabSite;
    siteName.textContent = `Search ${model.tabSite}`;
    // Follow the caret through a long address. A fully selected address shows
    // its start, where the site name is.
    const all = model.start === 0 && model.end === model.value.length;
    const end = selection.offsetLeft + selection.offsetWidth;
    input.scrollLeft = all ? 0 : Math.max(0, end - input.clientWidth + 3);
    mirror.scrollLeft = input.scrollLeft;
    field.toggleAttribute('cut-start', input.scrollLeft > 0);
    field.toggleAttribute(
        'cut-end', input.scrollWidth - input.clientWidth - input.scrollLeft > 1);
  }

  function renderResults() {
    const live = new Set(model.results.map(row => row.id));
    for (const [id, row] of rows) {
      if (!live.has(id)) {
        row.node.remove();
        rows.delete(id);
      }
    }
    let previous: Element = fill;
    for (const item of model.results) {
      let row = rows.get(item.id);
      if (!row) {
        row = new Row(item.id);
        rows.set(item.id, row);
      }
      row.update(item);
      if (previous.nextElementSibling !== row.node) {
        previous.after(row.node);
      }
      previous = row.node;
    }

    // A list of open tabs says once what Enter does.
    list.toggleAttribute('tabs', model.results.length > 2 &&
        model.results.slice(1).every(row => row.kind === ResultKind.kSwitchTab));
    const text = statusText(model, navigator.onLine);
    status.hidden = !text;
    if (text && status.textContent !== text.text) {
      status.replaceChildren(glyph(text.glyph), text.text);
    }
    const shown = Math.min(model.results.length, kMaxRows) * kRowHeight;
    const next = (shown ? shown + kListPadding : 0) + (text ? kStatusHeight : 0);
    if (next !== height) {
      view.toggleAttribute('shrink', next < height);
      height = next;
      view.style.height = `${next}px`;
      list.hidden = !shown;
      list.style.height = `${shown + kListPadding}px`;
    }

    const index = model.results.findIndex(row => row.selected);
    fill.hidden = index < 0;
    if (index >= 0) {
      fill.style.translate = `0 ${index * kRowHeight}px`;
      rows.get(model.results[index]!.id)!.node.scrollIntoView({block: 'nearest'});
    }
  }

  function renderNote() {
    const {notification} = model;
    const revision = String(notification?.revision ?? '');
    if (note.dataset['revision'] === revision) {
      return;
    }
    note.dataset['revision'] = revision;
    note.hidden = !notification;
    if (notification) {
      noteTitle.textContent = notification.title;
      noteText.textContent = notification.description;
      noteButtons.replaceChildren(...notification.buttons.map(label => {
        const button = document.createElement('button');
        button.type = 'button';
        button.tabIndex = -1;
        button.textContent = label;
        return button;
      }));
    }
    // In a short window the list gives its space to the message.
    bar.style.setProperty('--note', `${note.offsetHeight}px`);
  }

  function render(next: UrlbarModel) {
    model = next;
    host.style.setProperty('--accent', model.accent || 'var(--open-accent)');
    if (!bar.isConnected) {
      host.append(bar);
    }
    renderInput();
    renderNote();
    renderResults();
  }
  for (const type of ['online', 'offline']) {
    window.addEventListener(type, () => render(model));
  }
  return render;
}
