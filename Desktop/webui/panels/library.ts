/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 *
 * Open Desktop Library drawer controller.
 * Adapted from Zen 1.26b (a9b6d24f):
 *   src/zen/library/ZenLibrary.mjs
 *   src/zen/library/sections/ZenLibraryHistorySection.mjs
 *   src/zen/library/sections/ZenLibraryDownloadsSection.mjs
 *   src/zen/library/sections/ZenLibraryMediaSection.mjs
 *   src/zen/library/sections/ZenLibraryBoostsSection.mjs
 *   src/zen/library/sections/ZenLibrarySpacesSection.mjs
 *   src/zen/library/sections/ZenLibrarySpaceRoutingSection.mjs
 */

import {
  el,
  formatBytes,
  formatRelativeDate,
  formatSpeed,
  formatTime,
  runCommand,
  watchSurface,
} from './common.js';
import {ArchiveView, menuItem, menus} from './archive.js';
import type {ArchivePayload} from './archive.js';
import {svgIcon} from './icons.js';
import type {PanelModel} from './overlays.mojom-webui.js';
import {PanelHandler, PanelPageCallbackRouter} from './overlays.mojom-webui.js';

interface HistoryEntry {
  id: string;
  url: string;
  title: string;
  host: string;
  site_domain: string;
  timestamp_ms: number;
  visit_count: number;
  is_closed: boolean;
  closed_id?: number;
}

interface DownloadEntry {
  guid: string;
  id: number;
  filename: string;
  url: string;
  host: string;
  state: 'in_progress' | 'paused' | 'complete' | 'cancelled' | 'interrupted';
  paused: boolean;
  received_bytes: number;
  total_bytes: number;
  percent: number;
  speed: number;
  start_time_ms: number;
  end_time_ms: number;
  file_exists: boolean;
  open_when_complete: boolean;
  can_resume: boolean;
  needs_answer?: boolean;
  file_group: string;
  icon_url?: string;
}

interface MediaItem {
  path: string;
  root: string;
  name: string;
  extension: string;
  kind: 'image' | 'video' | 'other';
  modified_ms: number;
  size: number;
  cloud_placeholder: boolean;
}

interface BoostEntry {
  id: string;
  domain: string;
  name: string;
  active: boolean;
}

interface SpaceTabNode {
  type?: 'tab';
  id: string;
  title: string;
  url: string;
  active: boolean;
  unloaded?: boolean;
}

interface SpaceFolderNode {
  type: 'folder';
  id: string;
  name: string;
  collapsed: boolean;
  children: Array<SpaceTabNode | SpaceFolderNode>;
}

type SpaceCard = {
  id: string;
  name: string;
  icon: string;
  container: string;
  active: boolean;
} & ({locked: true} | {
  locked: false;
  pinned: Array<SpaceTabNode | SpaceFolderNode>;
  tabs: SpaceTabNode[];
});

interface ContainerSummary {
  id: string;
  name: string;
  color: string;
  icon: string;
}

interface RoutingRule {
  id: string;
  reference: string;
  open_in: string;
  match_type: 'contains' | 'equal-to' | 'regex';
  container: string;
}

interface RoutingDraft extends Omit<RoutingRule, 'id'> {
  original: RoutingRule | null;
  saving: boolean;
  error: string;
}

interface LibraryPayload {
  mac: boolean;
  otr: boolean;
  section: string;
  history: {
    sort: string;
    when: number;
    closed_tabs: boolean;
    has_more?: boolean;
    entries: HistoryEntry[];
  };
  // Missing in private windows.
  archive?: ArchivePayload;
  downloads: {
    items: DownloadEntry[];
  };
  media: {
    enabled: boolean;
    folders_pref: string;
    loading: boolean;
    configured_roots?: string[];
    roots: string[];
    items: MediaItem[];
  };
  boosts: {
    enabled: boolean;
    items: BoostEntry[];
  };
  spaces?: {
    active_space: string;
    spaces: SpaceCard[];
    containers: ContainerSummary[];
  };
  space_routing: {
    default_external: string;
    rules: RoutingRule[];
    spaces: Array<{id: string; name: string; icon: string; container: string}>;
    containers: ContainerSummary[];
  };
}

const handler = PanelHandler.getRemote();
const page = new PanelPageCallbackRouter();

const rootEl = document.getElementById('library-root') as HTMLElement;
const tabsEl = document.getElementById('library-tabs') as HTMLElement;
const sectionHost = document.getElementById('library-section-host') as HTMLElement;
const lockedStatus = document.getElementById('space-locked-status') as HTMLTemplateElement;
const closeBtn = document.getElementById('library-close-btn') as HTMLButtonElement;
const customizeBtn = document.getElementById('library-customize-btn') as HTMLButtonElement;
const lightboxEl = document.getElementById('media-preview') as HTMLElement;
const lightboxTitle = document.getElementById('lightbox-title') as HTMLElement;
const lightboxStage = document.getElementById('lightbox-stage') as HTMLElement;
const lightboxCounter = document.getElementById('lightbox-counter') as HTMLElement;
const lightboxOpenBtn = document.getElementById('lightbox-open-btn') as HTMLButtonElement;
const lightboxShowBtn = document.getElementById('lightbox-show-btn') as HTMLButtonElement;
const lightboxCloseBtn = document.getElementById('lightbox-close-btn') as HTMLButtonElement;
const lightboxPrevBtn = document.getElementById('lightbox-prev-btn') as HTMLButtonElement;
const lightboxNextBtn = document.getElementById('lightbox-next-btn') as HTMLButtonElement;
const confirmDialog = document.getElementById('library-confirm-dialog') as HTMLDialogElement;
const confirmTitle = document.getElementById('confirm-title') as HTMLElement;
const confirmMessage = document.getElementById('confirm-message') as HTMLElement;
const confirmCancelBtn = document.getElementById('confirm-cancel') as HTMLButtonElement;
const confirmOkBtn = document.getElementById('confirm-ok') as HTMLButtonElement;

closeBtn.appendChild(svgIcon('chevron-left', 16));
customizeBtn.appendChild(svgIcon('customize', 16));
lightboxCloseBtn.appendChild(svgIcon('close', 16));

watchSurface('#library-root, dialog[open], #media-preview:not([hidden])', handler, page.update);

let currentModel: PanelModel | null = null;
let currentPayload: LibraryPayload | null = null;
let historyLoadingMore = false;
let activeRenderedSection = '';

// Local section UI state preserved across model updates.
let clearMenuOpen = false;
const historySelected = new Set<string>();
let historyAnchor = '';
let historyVisibleKeys: string[] = [];
const historyEntryByKey = new Map<string, HistoryEntry>();
const downloadsSelected = new Set<string>();
let downloadsAnchor = '';
let downloadsVisibleGuids: string[] = [];
let downloadsQuery = '';
let downloadsType = 'all';
let downloadsWhen = 'all';
let mediaQuery = '';
let mediaFolder = 'all';
let mediaLightboxIndex = -1;
let mediaVisibleList: MediaItem[] = [];
const MAX_MEDIA_THUMB_CACHE = 60;
const MAX_MEDIA_FULL_CACHE = 8;
const MAX_CONCURRENT_THUMB_READS = 4;
const mediaThumbCache = new Map<string, string | null>();
const mediaFullCache = new Map<string, string | null>();
const mediaInFlight = new Map<string, Promise<string | null>>();
let activeThumbReads = 0;
const thumbQueue: Array<() => void> = [];
let mediaObserver: IntersectionObserver | null = null;
let downloadsErrorText = '';
let boostsQuery = '';
const localCollapsedFolders = new Map<string, boolean>();
let routingQuery = '';
let routingDraft: RoutingDraft | null = null;
let confirmAction: (() => void) | null = null;
let renamingSpaceId = '';
let draggingTabId = '';
let draggingSpaceId = '';

function showConfirm(
    title: string,
    message: string,
    onConfirm: () => void,
    spaceId = '',
    confirmLabel = 'Confirm'): void {
  confirmTitle.textContent = title;
  confirmOkBtn.textContent = confirmLabel;
  confirmMessage.textContent = message;
  confirmDialog.dataset['spaceId'] = spaceId;
  confirmAction = onConfirm;
  if (!confirmDialog.open)
    confirmDialog.showModal();
}

confirmCancelBtn.addEventListener('click', () => {
  confirmAction = null;
  confirmDialog.close();
});

confirmOkBtn.addEventListener('click', () => {
  const fn = confirmAction;
  confirmAction = null;
  confirmDialog.close();
  fn?.();
});

closeBtn.addEventListener('click', () => handler.dismiss());
customizeBtn.addEventListener('click', () => {
  if (currentModel)
    handler.customize(!currentModel.customizing);
});

const archive = new ArchiveView(
    handler, (title, message, ok, run) => showConfirm(title, message, run, '', ok));
document.addEventListener('click', () => archive.closeMenu());

function isTextInput(target: EventTarget | null): boolean {
  return target instanceof HTMLElement &&
      (target.tagName === 'INPUT' || target.tagName === 'TEXTAREA' ||
       target.tagName === 'SELECT' || target.isContentEditable);
}

function toggleMultiSelect(
    selected: Set<string>, keys: string[], index: number, anchorKey: string,
    range: boolean): string {
  // The list can change between two clicks, so the range starts at a row.
  const anchor = keys.indexOf(anchorKey);
  const from = range && anchor >= 0 ? Math.min(anchor, index) : index;
  const to = range && anchor >= 0 ? Math.max(anchor, index) : index;
  const key = keys[index];
  if (key === undefined)
    return anchorKey;
  const add = range || !selected.has(key);
  for (let i = from; i <= to; ++i) {
    const k = keys[i];
    if (k === undefined)
      continue;
    if (add)
      selected.add(k);
    else
      selected.delete(k);
  }
  return key;
}

function renderSelectionBar(
    bar: HTMLElement, count: number, deleteLabel: string, onClear: () => void,
    onDelete: () => void): void {
  const cancel = el('button', 'icon-btn');
  cancel.type = 'button';
  cancel.title = 'Clear selection';
  cancel.setAttribute('aria-label', 'Clear selection');
  cancel.appendChild(svgIcon('close', 13));
  cancel.addEventListener('click', onClear);

  const summary = el('span', 'selection-summary');
  const del = el('button', 'pill-btn danger-btn selection-delete-btn', deleteLabel);
  del.type = 'button';
  del.addEventListener('click', onDelete);
  summary.append(
      el('span', 'selection-count', `${count.toLocaleString()} selected`),
      del);
  bar.replaceChildren(cancel, summary);
}

function clearHistorySelection(): void {
  historySelected.clear();
  historyAnchor = '';
}

function deleteSelectedHistory(): void {
  if (historySelected.size === 0)
    return;
  const items = [...historySelected]
      .map(key => historyEntryByKey.get(key))
      .filter((entry): entry is HistoryEntry => entry !== undefined)
      .map(entry => ({
        url: entry.url,
        closed: entry.is_closed,
        closed_id: entry.closed_id ?? 0,
      }));
  clearHistorySelection();
  updateHistoryView();
  if (items.length > 0)
    void runCommand(handler, 'history.forget_many', {items});
}

function clearDownloadsSelection(): void {
  downloadsSelected.clear();
  downloadsAnchor = '';
}

function deleteSelectedDownloads(): void {
  if (downloadsSelected.size === 0)
    return;
  const guids = [...downloadsSelected];
  clearDownloadsSelection();
  updateDownloadsView();
  void runCommand(handler, 'downloads.remove_many', {guids});
}

document.addEventListener('keydown', (ev) => {
  if (ev.key === 'Delete' || ev.key === 'Backspace') {
    if (confirmDialog.open || !lightboxEl.hidden || isTextInput(ev.target))
      return;
    if (currentModel?.section === 'history' && historySelected.size > 0) {
      ev.preventDefault();
      deleteSelectedHistory();
      return;
    }
    if (currentModel?.section === 'downloads' && downloadsSelected.size > 0) {
      ev.preventDefault();
      deleteSelectedDownloads();
      return;
    }
    if (currentModel?.section === 'archive' && archive.deleteSelected()) {
      ev.preventDefault();
      return;
    }
    return;
  }
  if (ev.key !== 'Escape')
    return;
  if (confirmDialog.open) {
    ev.preventDefault();
    confirmDialog.close();
    return;
  }
  if (!lightboxEl.hidden) {
    ev.preventDefault();
    closeLightbox();
    return;
  }
  if (currentModel?.section === 'archive' && archive.escape()) {
    ev.preventDefault();
    return;
  }
  if (currentModel?.section === 'history' && historySelected.size > 0) {
    ev.preventDefault();
    clearHistorySelection();
    updateHistoryView();
    return;
  }
  if (currentModel?.section === 'downloads' && downloadsSelected.size > 0) {
    ev.preventDefault();
    clearDownloadsSelection();
    updateDownloadsView();
    return;
  }
  if (clearMenuOpen) {
    ev.preventDefault();
    clearMenuOpen = false;
    renderSectionBody();
    return;
  }
  if (routingDraft) {
    ev.preventDefault();
    routingDraft = null;
    renderSection(true);
    return;
  }
  if (renamingSpaceId) {
    ev.preventDefault();
    renamingSpaceId = '';
    renderSection(true);
    return;
  }
  if (currentModel?.query) {
    ev.preventDefault();
    handler.filter('');
    return;
  }
  if (currentModel?.customizing) {
    ev.preventDefault();
    handler.customize(false);
    return;
  }
  ev.preventDefault();
  handler.dismiss();
});

function closeLightbox(): void {
  mediaLightboxIndex = -1;
  lightboxEl.hidden = true;
  lightboxStage.replaceChildren();
}

function cachePut(cache: Map<string, string | null>, key: string, value: string | null, limit: number): void {
  if (cache.has(key))
    cache.delete(key);
  cache.set(key, value);
  while (cache.size > limit) {
    const oldest = cache.keys().next().value;
    if (oldest !== undefined)
      cache.delete(oldest);
    else
      break;
  }
}

function drainThumbQueue(): void {
  while (activeThumbReads < MAX_CONCURRENT_THUMB_READS && thumbQueue.length > 0) {
    const next = thumbQueue.shift()!;
    next();
  }
}

function loadMediaData(item: MediaItem, thumbnail: boolean): Promise<string | null> {
  const maxDim = thumbnail ? 320 : 0;
  const cache = thumbnail ? mediaThumbCache : mediaFullCache;
  const limit = thumbnail ? MAX_MEDIA_THUMB_CACHE : MAX_MEDIA_FULL_CACHE;
  const versionKey = `${item.path}@${item.modified_ms}:${item.size}`;
  const key = `${maxDim}:${versionKey}`;
  if (cache.has(versionKey)) {
    const hit = cache.get(versionKey) ?? null;
    cachePut(cache, versionKey, hit, limit);
    return Promise.resolve(hit);
  }
  const pending = mediaInFlight.get(key);
  if (pending)
    return pending;

  const promise = new Promise<string | null>((resolve) => {
    const run = () => {
      if (thumbnail)
        activeThumbReads++;
      handler.readMediaData(item.path, maxDim).then(({dataUrl}) => {
        cachePut(cache, versionKey, dataUrl, limit);
        resolve(dataUrl);
      }).catch(() => {
        cachePut(cache, versionKey, null, limit);
        resolve(null);
      }).finally(() => {
        mediaInFlight.delete(key);
        if (thumbnail) {
          activeThumbReads--;
          drainThumbQueue();
        }
      });
    };
    if (thumbnail && activeThumbReads >= MAX_CONCURRENT_THUMB_READS) {
      thumbQueue.push(run);
    } else {
      run();
    }
  });
  mediaInFlight.set(key, promise);
  return promise;
}

function showLightbox(index: number): void {
  if (index < 0 || index >= mediaVisibleList.length)
    return;
  const item = mediaVisibleList[index];
  if (!item)
    return;
  mediaLightboxIndex = index;
  lightboxTitle.textContent = item.name;
  lightboxCounter.textContent = `${index + 1} / ${mediaVisibleList.length}`;
  lightboxPrevBtn.disabled = index === 0;
  lightboxNextBtn.disabled = index === mediaVisibleList.length - 1;
  lightboxStage.replaceChildren(el('span', 'muted', 'Loading...'));
  lightboxEl.hidden = false;

  const expectedKey = `${item.path}@${item.modified_ms}:${item.size}`;
  void loadMediaData(item, false).then((url) => {
    const current = mediaVisibleList[mediaLightboxIndex];
    if (mediaLightboxIndex !== index || !current ||
        `${current.path}@${current.modified_ms}:${current.size}` !== expectedKey)
      return;
    lightboxStage.replaceChildren();
    if (!url) {
      lightboxStage.appendChild(el('span', 'muted', item.name));
      return;
    }
    if (item.kind === 'video') {
      const video = document.createElement('video');
      video.src = url;
      video.controls = true;
      lightboxStage.appendChild(video);
    } else {
      const img = document.createElement('img');
      img.src = url;
      img.alt = item.name;
      lightboxStage.appendChild(img);
    }
  });
}

lightboxCloseBtn.addEventListener('click', closeLightbox);
lightboxEl.querySelector('.lightbox-backdrop')?.addEventListener('click', closeLightbox);
lightboxPrevBtn.addEventListener('click', () => showLightbox(mediaLightboxIndex - 1));
lightboxNextBtn.addEventListener('click', () => showLightbox(mediaLightboxIndex + 1));
lightboxOpenBtn.addEventListener('click', () => {
  const item = mediaVisibleList[mediaLightboxIndex];
  if (item)
    void runCommand(handler, 'media.open', {path: item.path});
});
lightboxShowBtn.addEventListener('click', () => {
  const item = mediaVisibleList[mediaLightboxIndex];
  if (item)
    void runCommand(handler, 'media.show', {path: item.path});
});

function renderRail(): void {
  if (!currentModel || !currentPayload)
    return;
  rootEl.dataset['right'] = String(currentModel.right);
  rootEl.dataset['section'] = currentModel.section;
  rootEl.dataset['mac'] = String(currentPayload.mac);
  rootEl.dataset['customizing'] = String(currentModel.customizing);
  const hasActiveDl = currentPayload.downloads.items.some(
      d => d.state === 'in_progress' || d.state === 'paused');
  rootEl.dataset['downloading'] = String(hasActiveDl);
  customizeBtn.setAttribute('aria-pressed', String(currentModel.customizing));

  const visibleCount = currentModel.navigation.filter(n => n.selected).length;
  tabsEl.replaceChildren();
  for (const nav of currentModel.navigation) {
    const isHidden = !nav.selected;
    if (isHidden && !currentModel.customizing)
      continue;
    const isActive = nav.id === currentModel.section;
    const btn = el('button', 'rail-tab');
    btn.type = 'button';
    btn.setAttribute('role', 'tab');
    btn.dataset['section'] = nav.id;
    btn.setAttribute('aria-selected', String(isActive));
    btn.dataset['hiddenTab'] = String(isHidden);

    const iconWrap = el('span', 'rail-tab-icon');
    iconWrap.appendChild(svgIcon(nav.id, 22));
    btn.appendChild(iconWrap);
    btn.appendChild(el('span', 'rail-tab-label', nav.label));

    if (currentModel.customizing) {
      const toggle = el('button', 'rail-tab-toggle');
      toggle.type = 'button';
      toggle.title = isHidden ? `Show ${nav.label}` : `Hide ${nav.label}`;
      toggle.setAttribute('aria-label', toggle.title);
      toggle.disabled = !isHidden && visibleCount <= 1;
      toggle.appendChild(svgIcon(isHidden ? 'plus' : 'minus', 10));
      toggle.addEventListener('click', (ev) => {
        ev.stopPropagation();
        handler.setHidden(nav.id, !isHidden);
      });
      btn.appendChild(toggle);
    }

    btn.addEventListener('click', () => {
      if (currentModel?.customizing) {
        if (isHidden || visibleCount > 1)
          handler.setHidden(nav.id, !isHidden);
      } else {
        handler.selectSection(nav.id);
      }
    });

    btn.addEventListener('contextmenu', (ev) => {
      ev.preventDefault();
      void openRailMenu(ev.clientX, ev.clientY, nav.id, nav.label, isHidden, visibleCount);
    });

    tabsEl.appendChild(btn);
  }
}

async function openRailMenu(
    x: number,
    y: number,
    sectionId: string,
    label: string,
    isHidden: boolean,
    visibleCount: number): Promise<void> {
  const customizing = Boolean(currentModel?.customizing);
  const items = [menuItem('customize', customizing ? 'Done Customizing' : 'Customize Library')];
  if (customizing && (isHidden || visibleCount > 1))
    items.push(menuItem('toggle', isHidden ? `Show ${label}` : `Hide ${label}`));
  const {id} = await menus.showMenu(items, Math.round(x), Math.round(y));
  if (id === 'customize')
    handler.customize(!customizing);
  else if (id === 'toggle')
    handler.setHidden(sectionId, !isHidden);
}

// --- History section ---------------------------------------------------------

function buildHistoryShell(): void {
  const view = el('div', 'section-view');
  view.dataset['sectionView'] = 'history';

  const header = el('div', 'section-header');
  const titleRow = el('div', 'section-title-row');
  titleRow.appendChild(el('h2', 'section-title', 'History'));

  const clearWrap = el('div', 'clear-menu-wrap');
  const clearBtn = el('button', 'pill-btn', 'Clear History');
  clearBtn.id = 'history-clear-btn';
  clearBtn.type = 'button';
  clearBtn.addEventListener('click', () => {
    clearMenuOpen = !clearMenuOpen;
    updateHistoryView();
  });
  const clearMenu = el('div', 'clear-menu');
  clearMenu.id = 'history-clear-menu';
  clearMenu.hidden = true;
  const ranges: Array<{id: string; label: string}> = [
    {id: 'hour', label: 'Last hour'},
    {id: '12hours', label: 'Last 12 hours'},
    {id: 'today', label: 'Today'},
    {id: 'week', label: 'Last 7 days'},
    {id: 'month', label: 'Last 30 days'},
    {id: 'all', label: 'Everything'},
  ];
  for (const r of ranges) {
    const item = el('button', '', r.label);
    item.type = 'button';
    item.dataset['clearRange'] = r.id;
    item.addEventListener('click', () => {
      clearMenuOpen = false;
      updateHistoryView();
      showConfirm(
          'Clear History',
          `Remove browsing history for "${r.label}"? This also deletes matching tabs from the Archive.`,
          () => {
            void runCommand(handler, 'history.clear', {range: r.id});
          });
    });
    clearMenu.appendChild(item);
  }
  clearWrap.append(clearBtn, clearMenu);
  titleRow.appendChild(clearWrap);

  const searchRow = el('div', 'search-row');
  const searchBox = el('div', 'search-box');
  searchBox.appendChild(svgIcon('search', 14));
  const searchInput = document.createElement('input');
  searchInput.id = 'history-search';
  searchInput.type = 'search';
  searchInput.placeholder = 'Search history';
  searchInput.addEventListener('input', () => {
    handler.filter(searchInput.value);
  });
  searchBox.appendChild(searchInput);
  searchRow.appendChild(searchBox);

  const controls = el('div', 'controls-row');
  const seg = el('div', 'segmented');
  const modeAll = el('button', 'seg-btn', 'All History');
  modeAll.id = 'history-mode-all';
  modeAll.type = 'button';
  modeAll.addEventListener('click', () => {
    void runCommand(handler, 'history.set_query', {closed_tabs: false});
  });
  const modeClosed = el('button', 'seg-btn', 'Recently Closed');
  modeClosed.id = 'history-mode-closed';
  modeClosed.type = 'button';
  modeClosed.addEventListener('click', () => {
    void runCommand(handler, 'history.set_query', {closed_tabs: true});
  });
  seg.append(modeAll, modeClosed);

  const whenSelect = el('select', 'pill-select');
  whenSelect.id = 'history-when';
  whenSelect.setAttribute('aria-label', 'Filter history by date');
  for (const [val, label] of [['0', 'All dates'], ['1', 'Today'], ['7', 'Last 7 days'], ['30', 'Last 30 days']]) {
    const opt = document.createElement('option');
    opt.value = val ?? '0';
    opt.textContent = label ?? '';
    whenSelect.appendChild(opt);
  }
  whenSelect.addEventListener('change', () => {
    void runCommand(handler, 'history.set_query', {when: Number(whenSelect.value)});
  });

  const sortGroup = el('div', 'segmented');
  sortGroup.id = 'history-sort';
  sortGroup.setAttribute('role', 'group');
  sortGroup.setAttribute('aria-label', 'Sort history');
  for (const [val, label] of [
    ['date', 'Date'],
    ['site', 'Site'],
    ['mostvisited', 'Most Visited'],
    ['lastvisited', 'Last Visited'],
  ] as const) {
    const btn = el('button', 'seg-btn', label);
    btn.type = 'button';
    btn.dataset['historySort'] = val;
    btn.addEventListener('click', () => {
      void runCommand(handler, 'history.set_query', {sort: val});
    });
    sortGroup.appendChild(btn);
  }

  controls.append(seg, whenSelect, sortGroup);
  header.append(titleRow, searchRow, controls);

  const body = el('div', 'section-body');
  body.id = 'history-list';
  body.addEventListener('scroll', () => {
    if (!currentPayload?.history.has_more || historyLoadingMore)
      return;
    if (body.scrollTop + body.clientHeight >= body.scrollHeight - 120) {
      historyLoadingMore = true;
      void runCommand(handler, 'history.load_more');
    }
  });

  const footer = el('div', 'section-footer');
  footer.id = 'history-footer';
  const openAllBtn = el('button', 'pill-btn', 'Open All History');
  openAllBtn.id = 'history-open-all';
  openAllBtn.type = 'button';
  openAllBtn.addEventListener('click', () => {
    void runCommand(handler, 'history.open_legacy');
  });
  footer.appendChild(openAllBtn);

  view.append(header, body, footer);
  sectionHost.replaceChildren(view);
}

function updateHistoryView(): void {
  if (!currentModel || !currentPayload)
    return;
  historyLoadingMore = false;
  const hist = currentPayload.history;
  const searchInput = document.getElementById('history-search') as HTMLInputElement | null;
  if (searchInput && document.activeElement !== searchInput)
    searchInput.value = currentModel.query;
  const modeAll = document.getElementById('history-mode-all');
  const modeClosed = document.getElementById('history-mode-closed');
  modeAll?.setAttribute('aria-pressed', String(!hist.closed_tabs));
  modeClosed?.setAttribute('aria-pressed', String(hist.closed_tabs));

  const whenSelect = document.getElementById('history-when') as HTMLSelectElement | null;
  if (whenSelect) {
    whenSelect.value = String(hist.when);
    whenSelect.hidden = hist.closed_tabs;
  }
  const sortGroup = document.getElementById('history-sort');
  if (sortGroup) {
    for (const btn of sortGroup.querySelectorAll<HTMLButtonElement>('[data-history-sort]')) {
      const val = btn.dataset['historySort'];
      if (val === 'mostvisited')
        btn.hidden = hist.closed_tabs;
      btn.setAttribute('aria-pressed', String(val === hist.sort));
    }
  }
  const clearMenu = document.getElementById('history-clear-menu');
  if (clearMenu)
    clearMenu.hidden = !clearMenuOpen;

  const list = document.getElementById('history-list');
  if (!list)
    return;
  const entryKey = (e: HistoryEntry): string =>
      e.is_closed && e.closed_id !== undefined ? `closed:${e.closed_id}` : e.url;
  historyVisibleKeys = hist.entries.map(entryKey);
  historyEntryByKey.clear();
  for (const e of hist.entries)
    historyEntryByKey.set(entryKey(e), e);
  for (const key of [...historySelected]) {
    if (!historyEntryByKey.has(key))
      historySelected.delete(key);
  }
  if (historySelected.size === 0)
    historyAnchor = '';

  const updateHistoryFooter = (): void => {
    const footer = document.getElementById('history-footer');
    if (!footer)
      return;
    if (historySelected.size > 0) {
      renderSelectionBar(
          footer, historySelected.size, 'Delete',
          () => {
            clearHistorySelection();
            updateHistoryView();
          },
          deleteSelectedHistory);
    } else {
      const openAllBtn = el('button', 'pill-btn', 'Open All History');
      openAllBtn.id = 'history-open-all';
      openAllBtn.type = 'button';
      openAllBtn.addEventListener('click', () => {
        void runCommand(handler, 'history.open_legacy');
      });
      footer.replaceChildren(openAllBtn);
    }
  };
  updateHistoryFooter();

  list.replaceChildren();
  if (hist.entries.length === 0) {
    const empty = el('div', 'empty-state');
    empty.appendChild(el('h3', '', hist.closed_tabs ? 'No recently closed tabs' : 'No history entries'));
    empty.appendChild(el('p', 'muted', currentModel.query ? 'Try a different search query.' : 'Pages you visit will appear here.'));
    list.appendChild(empty);
    return;
  }

  let lastGroup = '';
  for (let idx = 0; idx < hist.entries.length; ++idx) {
    const entry = hist.entries[idx]!;
    const key = historyVisibleKeys[idx]!;
    let group = '';
    if (hist.sort === 'date')
      group = entry.is_closed ? 'Recently Closed' : formatRelativeDate(entry.timestamp_ms);
    else if (hist.sort === 'site')
      group = entry.host || 'Other';

    if (group && group !== lastGroup) {
      lastGroup = group;
      list.appendChild(el('div', 'group-heading', group));
    }

    const row = el('div', 'list-row history-row');
    row.dataset['url'] = entry.url;
    row.dataset['host'] = entry.host;
    row.dataset['selected'] = String(historySelected.has(key));
    if (entry.is_closed && entry.closed_id !== undefined)
      row.dataset['closedId'] = String(entry.closed_id);

    const main = el('button', 'row-main');
    main.type = 'button';
    main.appendChild(el('span', 'row-title', entry.title));
    const subParts: string[] = [];
    if (entry.host)
      subParts.push(entry.host);
    if (!entry.is_closed && entry.visit_count > 1 && hist.sort === 'mostvisited')
      subParts.push(`${entry.visit_count} visits`);
    if (entry.timestamp_ms)
      subParts.push(formatTime(entry.timestamp_ms));
    main.appendChild(el('span', 'row-sub', subParts.join(' · ')));

    main.addEventListener('click', (ev) => {
      if (ev.shiftKey || ev.metaKey || ev.ctrlKey) {
        ev.preventDefault();
        historyAnchor = toggleMultiSelect(
            historySelected, historyVisibleKeys, idx, historyAnchor, ev.shiftKey);
        updateHistoryView();
        return;
      }
      void runCommand(handler, 'history.open', {
        url: entry.url,
        background: false,
        closed: entry.is_closed,
        closed_id: entry.closed_id ?? 0,
      });
    });
    main.addEventListener('auxclick', (ev) => {
      if (ev.button === 1) {
        void runCommand(handler, 'history.open', {
          url: entry.url,
          background: true,
          closed: entry.is_closed,
          closed_id: entry.closed_id ?? 0,
        });
      }
    });

    const actions = el('div', 'row-actions');
    const forgetBtn = el('button', 'icon-btn history-forget-btn');
    forgetBtn.type = 'button';
    forgetBtn.title = 'Forget this entry';
    forgetBtn.setAttribute('aria-label', `Forget ${entry.title}`);
    forgetBtn.appendChild(svgIcon('close', 13));
    forgetBtn.addEventListener('click', (ev) => {
      ev.stopPropagation();
      void runCommand(handler, 'history.forget', {
        url: entry.url,
        closed: entry.is_closed,
        closed_id: entry.closed_id ?? 0,
      });
    });
    actions.appendChild(forgetBtn);

    if (!entry.is_closed && entry.host) {
      const scope = entry.site_domain || entry.host;
      const forgetSiteBtn = el('button', 'pill-btn history-forget-site-btn', 'Forget site');
      forgetSiteBtn.type = 'button';
      forgetSiteBtn.title = `Forget all history and data for ${scope}`;
      forgetSiteBtn.addEventListener('click', (ev) => {
        ev.stopPropagation();
        showConfirm(
            `Forget ${scope}`,
            `Remove all history, archived tabs, cookies, and site data for ${scope}?`,
            () => {
              document.getElementById('history-error')?.remove();
              void runCommand(handler, 'history.forget_site', {host: scope}).then(result => {
                if (!result.ok && list.isConnected) {
                  const error = el('p', 'form-error', `Could not remove all data for ${scope}.`);
                  error.id = 'history-error';
                  error.setAttribute('role', 'alert');
                  list.before(error);
                }
              });
            });
      });
      actions.appendChild(forgetSiteBtn);
    }

    row.append(main, actions);
    list.appendChild(row);
  }
}

// --- Downloads section -------------------------------------------------------

function buildDownloadsShell(): void {
  const view = el('div', 'section-view');
  view.dataset['sectionView'] = 'downloads';

  const header = el('div', 'section-header');
  const titleRow = el('div', 'section-title-row');
  titleRow.appendChild(el('h2', 'section-title', 'Downloads'));
  const clearBtn = el('button', 'pill-btn', 'Clear Completed');
  clearBtn.id = 'downloads-clear-all';
  clearBtn.type = 'button';
  clearBtn.addEventListener('click', () => {
    void runCommand(handler, 'downloads.clear_all');
  });
  titleRow.appendChild(clearBtn);

  const searchRow = el('div', 'search-row');
  const searchBox = el('div', 'search-box');
  searchBox.appendChild(svgIcon('search', 14));
  const searchInput = document.createElement('input');
  searchInput.id = 'downloads-search';
  searchInput.type = 'search';
  searchInput.placeholder = 'Search downloads';
  searchInput.value = downloadsQuery;
  searchInput.addEventListener('input', () => {
    downloadsQuery = searchInput.value;
    updateDownloadsView();
  });
  searchBox.appendChild(searchInput);
  searchRow.appendChild(searchBox);

  const controls = el('div', 'controls-row');
  const typeSelect = el('select', 'pill-select');
  typeSelect.id = 'downloads-type';
  typeSelect.setAttribute('aria-label', 'Filter downloads by type');
  for (const [val, label] of [
    ['all', 'All types'],
    ['images', 'Images'],
    ['videos', 'Videos'],
    ['audio', 'Audio'],
    ['documents', 'Documents'],
    ['archives', 'Archives'],
    ['other', 'Other'],
  ]) {
    const opt = document.createElement('option');
    opt.value = val ?? 'all';
    opt.textContent = label ?? '';
    typeSelect.appendChild(opt);
  }
  typeSelect.value = downloadsType;
  typeSelect.addEventListener('change', () => {
    downloadsType = typeSelect.value;
    updateDownloadsView();
  });

  const whenSelect = el('select', 'pill-select');
  whenSelect.id = 'downloads-when';
  whenSelect.setAttribute('aria-label', 'Filter downloads by date');
  for (const [val, label] of [['all', 'All dates'], ['1', 'Today'], ['7', 'Last 7 days'], ['30', 'Last 30 days']]) {
    const opt = document.createElement('option');
    opt.value = val ?? 'all';
    opt.textContent = label ?? '';
    whenSelect.appendChild(opt);
  }
  whenSelect.value = downloadsWhen;
  whenSelect.addEventListener('change', () => {
    downloadsWhen = whenSelect.value;
    updateDownloadsView();
  });

  controls.append(typeSelect, whenSelect);
  header.append(titleRow, searchRow, controls);

  const body = el('div', 'section-body');
  body.id = 'downloads-list';

  const footer = el('div', 'section-footer');
  footer.id = 'downloads-footer';
  const openLegacyBtn = el('button', 'pill-btn', 'All Downloads');
  openLegacyBtn.id = 'downloads-open-legacy';
  openLegacyBtn.type = 'button';
  openLegacyBtn.addEventListener('click', () => {
    void runCommand(handler, 'downloads.open_legacy');
  });
  footer.appendChild(openLegacyBtn);

  view.append(header, body, footer);
  sectionHost.replaceChildren(view);
}

function makeProgressRing(percent: number): HTMLElement {
  const wrap = el('div', 'dl-ring');
  const ns = 'http://www.w3.org/2000/svg';
  const svg = document.createElementNS(ns, 'svg');
  svg.setAttribute('width', '28');
  svg.setAttribute('height', '28');
  svg.setAttribute('viewBox', '0 0 28 28');
  const r = 11;
  const c = 2 * Math.PI * r;
  const clamped = Math.max(0, Math.min(100, percent >= 0 ? percent : 25));

  const track = document.createElementNS(ns, 'circle');
  track.setAttribute('cx', '14');
  track.setAttribute('cy', '14');
  track.setAttribute('r', String(r));
  track.setAttribute('class', 'dl-ring-track');
  svg.appendChild(track);

  const fill = document.createElementNS(ns, 'circle');
  fill.setAttribute('cx', '14');
  fill.setAttribute('cy', '14');
  fill.setAttribute('r', String(r));
  fill.setAttribute('class', 'dl-ring-fill');
  fill.setAttribute('stroke-dasharray', String(c));
  fill.setAttribute('stroke-dashoffset', String(c * (1 - clamped / 100)));
  svg.appendChild(fill);

  wrap.appendChild(svg);
  return wrap;
}

function updateDownloadsView(): void {
  if (!currentPayload)
    return;
  const list = document.getElementById('downloads-list');
  if (!list)
    return;
  const q = downloadsQuery.trim().toLowerCase();
  const cutoff = downloadsWhen === 'all' ? 0 : Date.now() - Number(downloadsWhen) * 86400000;
  const items = currentPayload.downloads.items.filter((d) => {
    if (downloadsType !== 'all' && d.file_group !== downloadsType)
      return false;
    if (cutoff > 0 && d.start_time_ms < cutoff)
      return false;
    if (q && !`${d.filename} ${d.url}`.toLowerCase().includes(q))
      return false;
    return true;
  });

  downloadsVisibleGuids = items.map(d => d.guid);
  const visibleSet = new Set(downloadsVisibleGuids);
  for (const guid of [...downloadsSelected]) {
    if (!visibleSet.has(guid))
      downloadsSelected.delete(guid);
  }
  if (downloadsSelected.size === 0)
    downloadsAnchor = '';

  const footer = document.getElementById('downloads-footer');
  if (footer) {
    if (downloadsSelected.size > 0) {
      renderSelectionBar(
          footer, downloadsSelected.size, 'Remove from list',
          () => {
            clearDownloadsSelection();
            updateDownloadsView();
          },
          deleteSelectedDownloads);
    } else {
      const openLegacyBtn = el('button', 'pill-btn', 'All Downloads');
      openLegacyBtn.id = 'downloads-open-legacy';
      openLegacyBtn.type = 'button';
      openLegacyBtn.addEventListener('click', () => {
        void runCommand(handler, 'downloads.open_legacy');
      });
      footer.replaceChildren(openLegacyBtn);
    }
  }

  list.replaceChildren();
  if (downloadsErrorText) {
    const errBanner = el('div', 'form-error', downloadsErrorText);
    errBanner.id = 'downloads-error';
    list.appendChild(errBanner);
  }
  if (items.length === 0) {
    const empty = el('div', 'empty-state');
    empty.appendChild(el('h3', '', 'No downloads'));
    empty.appendChild(el('p', 'muted', 'Files you download will appear here with live progress.'));
    list.appendChild(empty);
    return;
  }

  for (let idx = 0; idx < items.length; ++idx) {
    const item = items[idx]!;
    const row = el('div', 'list-row download-row');
    row.dataset['guid'] = item.guid;
    row.dataset['state'] = item.state;
    row.dataset['selected'] = String(downloadsSelected.has(item.guid));
    const deleted = item.state === 'complete' && !item.file_exists;
    if (item.needs_answer)
      row.dataset['needsAnswer'] = 'true';
    if (deleted)
      row.dataset['deleted'] = 'true';

    if ((item.state === 'in_progress' || item.state === 'paused') &&
        !item.needs_answer) {
      row.appendChild(makeProgressRing(item.percent));
    } else {
      const iconWrap = el('div', 'dl-file');
      const glyph = svgIcon('downloads', 18);
      if (item.icon_url) {
        const fileIcon = el('img', '');
        fileIcon.alt = '';
        fileIcon.draggable = false;
        fileIcon.addEventListener('error', () => fileIcon.replaceWith(glyph));
        fileIcon.src = item.icon_url;
        iconWrap.appendChild(fileIcon);
      } else {
        iconWrap.appendChild(glyph);
      }
      row.appendChild(iconWrap);
    }

    const main = el('button', 'row-main');
    main.type = 'button';
    main.appendChild(el('span', 'row-title', item.filename));

    const sub = el('span', 'row-sub');
    const badge = el(
        'span', 'dl-badge',
        item.needs_answer ? 'needs review' :
        deleted ? 'Deleted' :
        item.state.replace('_', ' '));
    badge.dataset['state'] = item.needs_answer ? 'warning' :
                             deleted ? 'deleted' :
                             item.state;
    sub.appendChild(badge);
    const metaParts: string[] = [];
    if (item.total_bytes > 0)
      metaParts.push(`${formatBytes(item.received_bytes)} / ${formatBytes(item.total_bytes)}`);
    else if (item.received_bytes > 0)
      metaParts.push(formatBytes(item.received_bytes));
    if (item.state === 'in_progress' && !item.paused && item.speed > 0)
      metaParts.push(formatSpeed(item.speed));
    if (item.host)
      metaParts.push(item.host);
    sub.appendChild(document.createTextNode(metaParts.join(' · ')));
    main.appendChild(sub);

    main.addEventListener('click', (ev) => {
      if (ev.shiftKey || ev.metaKey || ev.ctrlKey) {
        ev.preventDefault();
        downloadsAnchor = toggleMultiSelect(
            downloadsSelected, downloadsVisibleGuids, idx, downloadsAnchor, ev.shiftKey);
        updateDownloadsView();
        return;
      }
      if (!deleted)
        void runCommand(handler, 'downloads.open', {guid: item.guid});
    });

    const actions = el('div', 'row-actions');
    if (item.needs_answer) {
      const reviewBtn = el('button', 'pill-btn dl-review', 'Review');
      reviewBtn.type = 'button';
      reviewBtn.title = 'Review in Downloads';
      reviewBtn.setAttribute('aria-label', `Review ${item.filename}`);
      reviewBtn.addEventListener('click', () => {
        void runCommand(handler, 'downloads.open_legacy', {});
      });
      actions.appendChild(reviewBtn);

      const discardBtn = el('button', 'pill-btn danger-btn dl-discard', 'Delete');
      discardBtn.type = 'button';
      discardBtn.title = 'Delete';
      discardBtn.setAttribute('aria-label', `Delete ${item.filename}`);
      discardBtn.addEventListener('click', () => {
        void runCommand(handler, 'downloads.discard', {guid: item.guid});
      });
      actions.appendChild(discardBtn);
    }
    if (item.state === 'in_progress' && !item.needs_answer) {
      const pauseBtn = el('button', 'icon-btn dl-pause');
      pauseBtn.type = 'button';
      pauseBtn.title = 'Pause';
      pauseBtn.setAttribute('aria-label', `Pause ${item.filename}`);
      pauseBtn.appendChild(svgIcon('pause', 14));
      pauseBtn.addEventListener('click', () => {
        void runCommand(handler, 'downloads.pause', {guid: item.guid});
      });
      actions.appendChild(pauseBtn);
    }
    if (item.state === 'paused' ||
        (item.state === 'interrupted' && item.can_resume && !item.needs_answer)) {
      const resumeBtn = el('button', 'icon-btn dl-resume');
      resumeBtn.type = 'button';
      resumeBtn.title = 'Resume';
      resumeBtn.setAttribute('aria-label', `Resume ${item.filename}`);
      resumeBtn.appendChild(svgIcon('play', 14));
      resumeBtn.addEventListener('click', () => {
        void runCommand(handler, 'downloads.resume', {guid: item.guid});
      });
      actions.appendChild(resumeBtn);
    }
    if ((item.state === 'in_progress' || item.state === 'paused') &&
        !item.needs_answer) {
      const cancelBtn = el('button', 'icon-btn dl-cancel');
      cancelBtn.type = 'button';
      cancelBtn.title = 'Cancel';
      cancelBtn.setAttribute('aria-label', `Cancel ${item.filename}`);
      cancelBtn.appendChild(svgIcon('close', 14));
      cancelBtn.addEventListener('click', () => {
        void runCommand(handler, 'downloads.cancel', {guid: item.guid});
      });
      actions.appendChild(cancelBtn);
    }
    if ((item.state === 'cancelled' ||
         (item.state === 'interrupted' && !item.can_resume)) &&
        !item.needs_answer) {
      const retryBtn = el('button', 'icon-btn dl-retry');
      retryBtn.type = 'button';
      retryBtn.title = 'Retry';
      retryBtn.setAttribute('aria-label', `Retry ${item.filename}`);
      retryBtn.appendChild(svgIcon('retry', 14));
      retryBtn.addEventListener('click', () => {
        void runCommand(handler, 'downloads.retry', {guid: item.guid});
      });
      actions.appendChild(retryBtn);
    }
    if (item.url && !item.needs_answer) {
      const copyBtn = el('button', 'icon-btn dl-copy-link');
      copyBtn.type = 'button';
      copyBtn.title = 'Copy Download Link';
      copyBtn.setAttribute('aria-label', `Copy link for ${item.filename}`);
      copyBtn.appendChild(svgIcon('links', 14));
      copyBtn.addEventListener('click', () => {
        void runCommand(handler, 'downloads.copy_link', {guid: item.guid});
      });
      actions.appendChild(copyBtn);
    }
    if (item.state === 'complete' && item.file_exists) {
      const showBtn = el('button', 'icon-btn dl-show');
      showBtn.type = 'button';
      showBtn.title = 'Show in Folder';
      showBtn.setAttribute('aria-label', `Show ${item.filename} in folder`);
      showBtn.appendChild(svgIcon('folder', 14));
      showBtn.addEventListener('click', () => {
        void runCommand(handler, 'downloads.show', {guid: item.guid});
      });
      actions.appendChild(showBtn);

      const delFileBtn = el('button', 'icon-btn dl-delete-file');
      delFileBtn.type = 'button';
      delFileBtn.title = 'Delete File';
      delFileBtn.setAttribute('aria-label', `Delete ${item.filename} from disk`);
      delFileBtn.appendChild(svgIcon('trash', 14));
      delFileBtn.addEventListener('click', () => {
        downloadsErrorText = '';
        void runCommand(handler, 'downloads.delete_file', {guid: item.guid}).then((res) => {
          if (!res.ok) {
            downloadsErrorText = `Could not delete "${item.filename}" from disk.`;
            updateDownloadsView();
          }
        });
      });
      actions.appendChild(delFileBtn);
    }
    if (item.state !== 'in_progress' && item.state !== 'paused') {
      const removeBtn = el('button', 'icon-btn dl-remove');
      removeBtn.type = 'button';
      removeBtn.title = 'Remove from list';
      removeBtn.setAttribute('aria-label', `Remove ${item.filename}`);
      removeBtn.appendChild(svgIcon('close', 14));
      removeBtn.addEventListener('click', () => {
        downloadsErrorText = '';
        void runCommand(handler, 'downloads.remove', {guid: item.guid});
      });
      actions.appendChild(removeBtn);
    }

    row.append(main, actions);
    list.appendChild(row);
  }
}

// --- Media section -----------------------------------------------------------

function buildMediaShell(): void {
  const view = el('div', 'section-view');
  view.dataset['sectionView'] = 'media';

  const header = el('div', 'section-header');
  const titleRow = el('div', 'section-title-row');
  titleRow.appendChild(el('h2', 'section-title', 'Media'));
  const refreshBtn = el('button', 'pill-btn', 'Refresh');
  refreshBtn.id = 'media-refresh-btn';
  refreshBtn.type = 'button';
  refreshBtn.addEventListener('click', () => {
    void runCommand(handler, 'media.rescan');
  });
  titleRow.appendChild(refreshBtn);

  const searchRow = el('div', 'search-row');
  searchRow.id = 'media-search-row';
  const searchBox = el('div', 'search-box');
  searchBox.appendChild(svgIcon('search', 14));
  const searchInput = document.createElement('input');
  searchInput.id = 'media-search';
  searchInput.type = 'search';
  searchInput.placeholder = 'Search media files';
  searchInput.value = mediaQuery;
  searchInput.addEventListener('input', () => {
    mediaQuery = searchInput.value;
    updateMediaView();
  });
  searchBox.appendChild(searchInput);
  searchRow.appendChild(searchBox);

  const chips = el('div', 'media-chips');
  chips.id = 'media-folders';

  header.append(titleRow, searchRow, chips);

  const body = el('div', 'section-body');
  body.id = 'media-body';

  view.append(header, body);
  sectionHost.replaceChildren(view);
}

function baseName(path: string): string {
  const parts = path.replace(/\\/g, '/').split('/').filter(Boolean);
  return parts[parts.length - 1] ?? path;
}

function updateMediaView(): void {
  if (!currentPayload)
    return;
  const media = currentPayload.media;
  const refreshBtn = document.getElementById('media-refresh-btn') as HTMLButtonElement | null;
  const searchRow = document.getElementById('media-search-row');
  const chipsEl = document.getElementById('media-folders');
  const body = document.getElementById('media-body');
  if (!body || !chipsEl)
    return;

  if (mediaObserver) {
    mediaObserver.disconnect();
    mediaObserver = null;
  }

  if (!media.enabled) {
    closeLightbox();
    mediaVisibleList = [];
    if (refreshBtn)
      refreshBtn.hidden = true;
    if (searchRow)
      searchRow.hidden = true;
    chipsEl.hidden = true;
    const optin = el('div', 'empty-state');
    optin.id = 'media-optin';
    optin.appendChild(svgIcon('media', 36));
    optin.appendChild(el('h3', '', 'Browse local images and videos'));
    const rootNames = (media.configured_roots ?? []).map(baseName).filter(Boolean);
    const folderList = rootNames.length === 0
        ? 'configured folders'
        : rootNames.length === 1
            ? `${rootNames[0]} folder`
            : rootNames.length === 2
                ? `${rootNames[0]} and ${rootNames[1]} folders`
                : `${rootNames.slice(0, -1).join(', ')}, and ${rootNames[rootNames.length - 1]} folders`;
    optin.appendChild(el('p', 'muted', `Media scans your ${folderList} locally.`));
    const enableBtn = el('button', 'pill-btn primary-btn', 'Enable Media Library');
    enableBtn.id = 'media-enable-btn';
    enableBtn.type = 'button';
    enableBtn.addEventListener('click', () => {
      void runCommand(handler, 'media.set_enabled', {enabled: true});
    });
    optin.appendChild(enableBtn);
    body.replaceChildren(optin);
    return;
  }

  if (refreshBtn)
    refreshBtn.hidden = false;
  if (searchRow)
    searchRow.hidden = false;
  chipsEl.hidden = false;

  chipsEl.replaceChildren();
  const folderOptions = ['all', ...media.roots];
  for (const folder of folderOptions) {
    const chip = el('button', 'pill-btn', folder === 'all' ? 'All Folders' : baseName(folder));
    chip.type = 'button';
    chip.dataset['folder'] = folder;
    chip.setAttribute('aria-pressed', String(mediaFolder === folder));
    chip.addEventListener('click', () => {
      mediaFolder = folder;
      updateMediaView();
    });
    chipsEl.appendChild(chip);
  }

  const q = mediaQuery.trim().toLowerCase();
  const visible = media.items.filter((item) => {
    if (mediaFolder !== 'all' && item.root !== mediaFolder)
      return false;
    if (q && !item.name.toLowerCase().includes(q))
      return false;
    return true;
  });
  const preview = mediaVisibleList[mediaLightboxIndex];
  mediaVisibleList = visible;
  if (preview) {
    const index = visible.findIndex(item => item.path === preview.path);
    const item = visible[index];
    if (!item) {
      closeLightbox();
    } else if (index !== mediaLightboxIndex || preview.modified_ms !== item.modified_ms ||
               preview.size !== item.size) {
      showLightbox(index);
    }
  }

  body.replaceChildren();
  if (media.loading && visible.length === 0) {
    const loading = el('div', 'empty-state');
    loading.appendChild(el('p', 'muted', 'Scanning media folders...'));
    body.appendChild(loading);
    return;
  }
  if (visible.length === 0) {
    const empty = el('div', 'empty-state');
    empty.appendChild(el('h3', '', 'No media files found'));
    empty.appendChild(el('p', 'muted', 'Images and videos from your configured folders will appear here.'));
    body.appendChild(empty);
    return;
  }

  const grid = el('div', 'media-grid');
  const pendingCards: Array<{card: HTMLButtonElement; thumb: HTMLElement; item: MediaItem}> = [];
  visible.forEach((item, index) => {
    const card = el('button', 'media-card');
    card.type = 'button';
    card.dataset['path'] = item.path;
    card.dataset['name'] = item.name;
    card.dataset['kind'] = item.kind;

    const thumb = el('div', 'media-thumb');
    thumb.appendChild(svgIcon('media', 22));
    if (item.kind === 'image' && !item.cloud_placeholder)
      pendingCards.push({card, thumb, item});

    const meta = el('div', 'media-meta');
    meta.appendChild(el('span', 'media-name', item.name));
    meta.appendChild(el('span', 'muted', formatBytes(item.size)));

    card.append(thumb, meta);
    card.addEventListener('click', () => showLightbox(index));
    grid.appendChild(card);
  });
  body.appendChild(grid);

  const loadCardThumb = (card: HTMLButtonElement, thumb: HTMLElement, item: MediaItem) => {
    void loadMediaData(item, true).then((url) => {
      if (!url || !card.isConnected)
        return;
      const img = document.createElement('img');
      img.src = url;
      img.alt = item.name;
      thumb.replaceChildren(img);
    });
  };
  if (pendingCards.length > 0) {
    const byEl = new Map<Element, {card: HTMLButtonElement; thumb: HTMLElement; item: MediaItem}>();
    mediaObserver = new IntersectionObserver((entries, obs) => {
      for (const entry of entries) {
        if (!entry.isIntersecting)
          continue;
        const info = byEl.get(entry.target);
        if (!info)
          continue;
        obs.unobserve(entry.target);
        byEl.delete(entry.target);
        loadCardThumb(info.card, info.thumb, info.item);
      }
    }, {root: body, rootMargin: '200px'});
    for (const info of pendingCards) {
      byEl.set(info.card, info);
      mediaObserver.observe(info.card);
    }
  }
}

// --- Boosts section ----------------------------------------------------------

function buildBoostsShell(): void {
  const view = el('div', 'section-view');
  view.dataset['sectionView'] = 'boosts';

  const header = el('div', 'section-header');
  const titleRow = el('div', 'section-title-row');
  titleRow.appendChild(el('h2', 'section-title', 'Boosts'));

  const searchRow = el('div', 'search-row');
  const searchBox = el('div', 'search-box');
  searchBox.appendChild(svgIcon('search', 14));
  const searchInput = document.createElement('input');
  searchInput.id = 'boosts-search';
  searchInput.type = 'search';
  searchInput.placeholder = 'Search boosts';
  searchInput.value = boostsQuery;
  searchInput.addEventListener('input', () => {
    boostsQuery = searchInput.value;
    updateBoostsView();
  });
  searchBox.appendChild(searchInput);
  searchRow.appendChild(searchBox);

  header.append(titleRow, searchRow);

  const body = el('div', 'section-body');
  body.id = 'boosts-list';

  view.append(header, body);
  sectionHost.replaceChildren(view);
}

function updateBoostsView(): void {
  if (!currentPayload)
    return;
  const list = document.getElementById('boosts-list');
  if (!list)
    return;
  const q = boostsQuery.trim().toLowerCase();
  const items = currentPayload.boosts.items.filter(
      b => !q || `${b.domain} ${b.name}`.toLowerCase().includes(q));

  list.replaceChildren();
  if (items.length === 0) {
    const empty = el('div', 'empty-state');
    empty.appendChild(svgIcon('boosts', 32));
    empty.appendChild(el('h3', '', 'No Boosts yet'));
    empty.appendChild(el('p', 'muted', 'Create a Boost from Site Control to customize any website.'));
    list.appendChild(empty);
    return;
  }

  for (const boost of items) {
    const row = el('div', 'list-row boost-row');
    row.dataset['id'] = boost.id;
    row.dataset['domain'] = boost.domain;

    const main = el('button', 'row-main');
    main.type = 'button';
    main.appendChild(el('span', 'row-title', boost.name || boost.domain));
    main.appendChild(el('span', 'row-sub', boost.domain));
    main.addEventListener('click', () => {
      void runCommand(handler, 'boosts.edit', {domain: boost.domain, id: boost.id});
    });

    const actions = el('div', 'row-actions');
    const toggle = el('button', 'switch boost-toggle');
    toggle.type = 'button';
    toggle.setAttribute('role', 'switch');
    toggle.setAttribute('aria-checked', String(boost.active));
    toggle.setAttribute('aria-label', `Toggle Boost ${boost.name || boost.domain}`);
    toggle.addEventListener('click', (ev) => {
      ev.stopPropagation();
      void runCommand(handler, 'boosts.toggle', {domain: boost.domain, id: boost.id});
    });

    const editBtn = el('button', 'pill-btn boost-edit', 'Edit');
    editBtn.type = 'button';
    editBtn.addEventListener('click', (ev) => {
      ev.stopPropagation();
      void runCommand(handler, 'boosts.edit', {domain: boost.domain, id: boost.id});
    });

    const deleteBtn = el('button', 'icon-btn boost-delete');
    deleteBtn.type = 'button';
    deleteBtn.title = 'Delete Boost';
    deleteBtn.setAttribute('aria-label', `Delete Boost ${boost.name || boost.domain}`);
    deleteBtn.appendChild(svgIcon('trash', 14));
    deleteBtn.addEventListener('click', (ev) => {
      ev.stopPropagation();
      void runCommand(handler, 'boosts.delete', {domain: boost.domain, id: boost.id});
    });

    actions.append(toggle, editBtn, deleteBtn);
    row.append(main, actions);
    list.appendChild(row);
  }
}

// --- Spaces section ----------------------------------------------------------

function buildSpacesShell(): void {
  const view = el('div', 'section-view');
  view.dataset['sectionView'] = 'spaces';

  const header = el('div', 'section-header');
  const titleRow = el('div', 'section-title-row');
  titleRow.appendChild(el('h2', 'section-title', 'Spaces'));
  const newBtn = el('button', 'pill-btn primary-btn', '+ New Space');
  newBtn.id = 'spaces-new-btn';
  newBtn.type = 'button';
  newBtn.addEventListener('click', () => void runCommand(handler, 'spaces.new', {}));
  titleRow.appendChild(newBtn);

  header.append(titleRow);

  const board = el('div', 'spaces-board');
  board.id = 'spaces-board';
  board.addEventListener('dragover', (ev) => {
    const rect = board.getBoundingClientRect();
    if (ev.clientX - rect.left < 48)
      board.scrollLeft -= 12;
    else if (rect.right - ev.clientX < 48)
      board.scrollLeft += 12;
  });

  view.append(header, board);
  sectionHost.replaceChildren(view);
}

function renderSpaceTabRow(
    tab: SpaceTabNode,
    spaceId: string,
    folderId = ''): HTMLElement {
  const row = el('div', 'space-tab-row');
  row.dataset['tabId'] = tab.id;
  row.dataset['spaceId'] = spaceId;
  if (folderId)
    row.dataset['folderId'] = folderId;
  row.dataset['active'] = String(tab.active);
  row.dataset['unloaded'] = String(Boolean(tab.unloaded));
  row.draggable = true;

  row.addEventListener('dragstart', (ev) => {
    ev.stopPropagation();
    draggingTabId = tab.id;
    draggingSpaceId = '';
    ev.dataTransfer?.setData('application/x-open-tab', tab.id);
    ev.dataTransfer?.setData('text/plain', tab.id);
    if (ev.dataTransfer)
      ev.dataTransfer.effectAllowed = 'move';
  });
  row.addEventListener('dragend', () => {
    draggingTabId = '';
  });
  row.addEventListener('dragover', (ev) => {
    if (draggingSpaceId || ev.dataTransfer?.types.includes('application/x-open-space'))
      return;
    ev.preventDefault();
    ev.stopPropagation();
    const rect = row.getBoundingClientRect();
    const before = ev.clientY < rect.top + rect.height / 2;
    row.classList.toggle('drop-before', before);
    row.classList.toggle('drop-after', !before);
  });
  row.addEventListener('dragleave', () => {
    row.classList.remove('drop-before', 'drop-after');
  });
  row.addEventListener('drop', (ev) => {
    if (draggingSpaceId || ev.dataTransfer?.types.includes('application/x-open-space'))
      return;
    ev.preventDefault();
    ev.stopPropagation();
    const rect = row.getBoundingClientRect();
    const before = ev.clientY < rect.top + rect.height / 2;
    row.classList.remove('drop-before', 'drop-after');
    const tabId = draggingTabId ||
        ev.dataTransfer?.getData('application/x-open-tab') ||
        ev.dataTransfer?.getData('text/plain') || '';
    draggingTabId = '';
    if (!tabId || tabId === tab.id)
      return;
    void runCommand(handler, 'spaces.move_tab', {
      tab_id: tabId,
      space_id: spaceId,
      anchor_tab_id: tab.id,
      before,
      folder_id: folderId,
    });
  });

  const label = el('span', 'space-tab-label', tab.title || tab.url);
  row.appendChild(label);
  row.addEventListener('click', () => {
    void runCommand(handler, 'spaces.activate_tab', {tab_id: tab.id});
  });

  const close = el('button', 'icon-btn space-tab-close');
  close.type = 'button';
  close.title = 'Close tab';
  close.setAttribute('aria-label', `Close ${tab.title}`);
  close.appendChild(svgIcon('close', 12));
  close.addEventListener('click', (ev) => {
    ev.stopPropagation();
    void runCommand(handler, 'spaces.close_tab', {tab_id: tab.id});
  });
  row.appendChild(close);
  return row;
}

function renderSpacePinnedNode(
    node: SpaceTabNode | SpaceFolderNode,
    spaceId: string,
    parentFolderId = ''): HTMLElement {
  if (node.type === 'folder') {
    const wrap = el('div', 'space-folder');
    wrap.dataset['folderId'] = node.id;
    const collapsed = localCollapsedFolders.has(node.id)
        ? Boolean(localCollapsedFolders.get(node.id))
        : node.collapsed;
    const head = el('button', 'space-folder-head');
    head.type = 'button';
    head.appendChild(svgIcon(collapsed ? 'chevron-right' : 'chevron-down', 12));
    head.appendChild(svgIcon('folder', 13));
    head.appendChild(el('span', '', node.name));
    head.addEventListener('click', () => {
      localCollapsedFolders.set(node.id, !collapsed);
      updateSpacesView();
    });
    head.addEventListener('dragover', (ev) => {
      if (draggingSpaceId || ev.dataTransfer?.types.includes('application/x-open-space'))
        return;
      ev.preventDefault();
      ev.stopPropagation();
      head.classList.add('drag-over');
    });
    head.addEventListener('dragleave', () => {
      head.classList.remove('drag-over');
    });
    head.addEventListener('drop', (ev) => {
      if (draggingSpaceId || ev.dataTransfer?.types.includes('application/x-open-space'))
        return;
      ev.preventDefault();
      ev.stopPropagation();
      head.classList.remove('drag-over');
      const tabId = draggingTabId ||
          ev.dataTransfer?.getData('application/x-open-tab') ||
          ev.dataTransfer?.getData('text/plain') || '';
      draggingTabId = '';
      if (!tabId)
        return;
      void runCommand(handler, 'spaces.move_tab', {
        tab_id: tabId,
        space_id: spaceId,
        folder_id: node.id,
      });
    });
    wrap.appendChild(head);
    if (!collapsed) {
      const children = el('div', 'space-folder-children');
      for (const child of node.children)
        children.appendChild(renderSpacePinnedNode(child, spaceId, node.id));
      wrap.appendChild(children);
    }
    return wrap;
  }
  return renderSpaceTabRow(node, spaceId, parentFolderId);
}

function updateSpacesView(): void {
  if (!currentPayload?.spaces)
    return;
  const board = document.getElementById('spaces-board');
  if (!board)
    return;
  const spacesData = currentPayload.spaces.spaces;
  board.replaceChildren();

  for (const space of spacesData) {
    const card = el('div', 'space-card');
    card.dataset['spaceId'] = space.id;
    card.dataset['active'] = String(space.active);
    const head = el('div', 'space-card-header');
    const title = `${space.icon ? `${space.icon} ` : ''}${space.name}`;
    if (space.locked) {
      if (renamingSpaceId === space.id)
        renamingSpaceId = '';
      if (confirmDialog.dataset['spaceId'] === space.id) {
        confirmAction = null;
        confirmDialog.close();
      }
      card.inert = true;
      head.appendChild(el('span', 'space-card-title', title));
      card.append(head, lockedStatus.content.cloneNode(true));
      board.appendChild(card);
      continue;
    }
    card.draggable = true;

    card.addEventListener('dragstart', (ev) => {
      if ((ev.target as HTMLElement | null)?.closest('.space-tab-row'))
        return;
      draggingSpaceId = space.id;
      draggingTabId = '';
      ev.dataTransfer?.setData('application/x-open-space', space.id);
      if (ev.dataTransfer)
        ev.dataTransfer.effectAllowed = 'move';
    });
    card.addEventListener('dragend', () => {
      draggingSpaceId = '';
    });
    card.addEventListener('dragover', (ev) => {
      ev.preventDefault();
      if (draggingSpaceId || ev.dataTransfer?.types.includes('application/x-open-space')) {
        const rect = card.getBoundingClientRect();
        const before = ev.clientX < rect.left + rect.width / 2;
        card.classList.toggle('drop-before', before);
        card.classList.toggle('drop-after', !before);
      } else {
        card.classList.add('drag-over');
      }
    });
    card.addEventListener('dragleave', () => {
      card.classList.remove('drag-over', 'drop-before', 'drop-after');
    });
    card.addEventListener('drop', (ev) => {
      ev.preventDefault();
      const rect = card.getBoundingClientRect();
      const before = ev.clientX < rect.left + rect.width / 2;
      card.classList.remove('drag-over', 'drop-before', 'drop-after');
      const srcSpace = draggingSpaceId ||
          ev.dataTransfer?.getData('application/x-open-space') || '';
      if (srcSpace) {
        draggingSpaceId = '';
        if (srcSpace === space.id)
          return;
        void runCommand(handler, 'spaces.reorder', {id: srcSpace, target: space.id, before});
        return;
      }
      const tabId = draggingTabId ||
          ev.dataTransfer?.getData('application/x-open-tab') ||
          ev.dataTransfer?.getData('text/plain') || '';
      draggingTabId = '';
      if (tabId)
        void runCommand(handler, 'spaces.move_tab', {tab_id: tabId, space_id: space.id});
    });

    if (renamingSpaceId === space.id) {
      const form = document.createElement('form');
      form.style.display = 'flex';
      form.style.flex = '1';
      form.style.gap = '4px';
      const input = document.createElement('input');
      input.className = 'form-input space-rename-input';
      input.value = space.name;
      form.appendChild(input);
      form.addEventListener('submit', (ev) => {
        ev.preventDefault();
        const next = input.value.trim();
        renamingSpaceId = '';
        if (next && next !== space.name)
          void runCommand(handler, 'spaces.rename', {id: space.id, name: next});
        else
          updateSpacesView();
      });
      head.appendChild(form);
      queueMicrotask(() => input.focus());
    } else {
      const titleBtn = el('button', 'space-card-title', title);
      titleBtn.type = 'button';
      titleBtn.addEventListener('click', () => {
        void runCommand(handler, 'spaces.activate', {id: space.id});
      });
      head.appendChild(titleBtn);

      const renameBtn = el('button', 'icon-btn space-rename');
      renameBtn.type = 'button';
      renameBtn.title = 'Rename Space';
      renameBtn.setAttribute('aria-label', `Rename ${space.name}`);
      renameBtn.appendChild(svgIcon('edit', 13));
      renameBtn.addEventListener('click', () => {
        renamingSpaceId = space.id;
        updateSpacesView();
      });
      head.appendChild(renameBtn);

      if (spacesData.length > 1) {
        const delBtn = el('button', 'icon-btn space-delete');
        delBtn.type = 'button';
        delBtn.title = 'Delete Space';
        delBtn.setAttribute('aria-label', `Delete ${space.name}`);
        delBtn.appendChild(svgIcon('trash', 13));
        delBtn.addEventListener('click', () => {
          showConfirm(
              `Delete "${space.name}"`,
              'Close all tabs in this Space and remove it?',
              () => {
                void runCommand(handler, 'spaces.remove', {id: space.id});
              }, space.id);
        });
        head.appendChild(delBtn);
      }
    }

    const body = el('div', 'space-card-body');
    if (space.pinned.length > 0) {
      for (const node of space.pinned)
        body.appendChild(renderSpacePinnedNode(node, space.id));
      if (space.tabs.length > 0)
        body.appendChild(el('div', 'space-divider'));
    }
    for (const tab of space.tabs)
      body.appendChild(renderSpaceTabRow(tab, space.id));

    if (space.pinned.length === 0 && space.tabs.length === 0)
      body.appendChild(el('span', 'muted', 'No open tabs'));

    card.append(head, body);
    board.appendChild(card);
  }
}

// --- Space Routing section ---------------------------------------------------

function editRoutingRule(original: RoutingRule | null): void {
  routingDraft = {
    original,
    match_type: original?.match_type ?? 'contains',
    reference: original?.reference ?? '',
    open_in: original?.open_in ?? currentPayload?.space_routing.spaces[0]?.id ?? 'little-window',
    container: original?.container ?? '',
    saving: false,
    error: '',
  };
  updateRoutingView(true);
}

function validateRoutingPattern(draft: RoutingDraft): string {
  const val = draft.reference.trim();
  if (!val)
    return 'Enter a URL or pattern.';
  if (draft.match_type === 'regex') {
    try {
      new RegExp(val);
    } catch (err) {
      return `Invalid regular expression: ${(err as Error).message}`;
    }
  }
  return '';
}

function buildRoutingShell(): void {
  const view = el('div', 'section-view');
  view.dataset['sectionView'] = 'space-routing';

  const header = el('div', 'section-header');
  const titleRow = el('div', 'section-title-row');
  titleRow.appendChild(el('h2', 'section-title', 'Space Routing'));
  const addBtn = el('button', 'pill-btn primary-btn', '+ New Rule');
  addBtn.id = 'routing-add-btn';
  addBtn.type = 'button';
  addBtn.addEventListener('click', () => editRoutingRule(null));
  titleRow.appendChild(addBtn);

  const searchRow = el('div', 'search-row');
  const searchBox = el('div', 'search-box');
  searchBox.appendChild(svgIcon('search', 14));
  const searchInput = document.createElement('input');
  searchInput.id = 'routing-search';
  searchInput.type = 'search';
  searchInput.placeholder = 'Search routing rules';
  searchInput.value = routingQuery;
  searchInput.addEventListener('input', () => {
    routingQuery = searchInput.value;
    updateRoutingView(false);
  });
  searchBox.appendChild(searchInput);
  searchRow.appendChild(searchBox);

  header.append(titleRow, searchRow);

  const body = el('div', 'section-body');
  body.id = 'routing-body';

  // Form (kept in DOM and shown/hidden without destroying focused input)
  const form = el('form', 'routing-form');
  form.id = 'routing-form';
  form.hidden = true;

  const matchField = el('div', 'form-field');
  matchField.appendChild(el('label', '', 'Match type'));
  const matchRow = el('div', 'controls-row');
  matchRow.id = 'routing-match-chips';
  for (const [mt, label] of [
    ['contains', 'Contains'],
    ['equal-to', 'Equal to'],
    ['regex', 'Regex'],
  ] as const) {
    const chip = el('button', 'pill-btn routing-match-chip', label);
    chip.type = 'button';
    chip.dataset['matchType'] = mt;
    chip.addEventListener('click', () => {
      if (!routingDraft)
        return;
      routingDraft.match_type = mt;
      syncRoutingForm();
    });
    matchRow.appendChild(chip);
  }
  matchField.appendChild(matchRow);

  const patternField = el('div', 'form-field');
  const patternLabel = el('label', '', 'URL or pattern');
  patternLabel.htmlFor = 'routing-pattern';
  const patternInput = el('input', 'form-input');
  patternInput.id = 'routing-pattern';
  patternInput.type = 'text';
  patternInput.placeholder = 'e.g. docs.example.com';
  patternInput.addEventListener('input', () => {
    if (!routingDraft)
      return;
    routingDraft.reference = patternInput.value;
    const err = validateRoutingPattern(routingDraft);
    errEl.textContent = err;
    errEl.hidden = !err;
  });
  const errEl = el('div', 'form-error');
  errEl.id = 'routing-error';
  errEl.hidden = true;
  patternField.append(patternLabel, patternInput, errEl);

  const spaceField = el('div', 'form-field');
  spaceField.appendChild(el('label', '', 'Open in Space'));
  const spaceChips = el('div', 'controls-row');
  spaceChips.id = 'routing-space-chips';
  spaceField.appendChild(spaceChips);

  const containerField = el('div', 'form-field');
  const containerLabel = el('label', '', 'Container (optional)');
  containerLabel.htmlFor = 'routing-container';
  const containerSelect = el('select', 'form-select');
  containerSelect.id = 'routing-container';
  containerSelect.addEventListener('change', () => {
    if (routingDraft)
      routingDraft.container = containerSelect.value;
  });
  containerField.append(containerLabel, containerSelect);

  const saveError = el('div', 'form-error');
  saveError.id = 'routing-save-error';
  saveError.setAttribute('role', 'alert');
  const formActions = el('div', 'form-actions');
  const refreshBtn = el('button', 'pill-btn', 'Refresh rules');
  refreshBtn.id = 'routing-refresh-btn';
  refreshBtn.type = 'button';
  refreshBtn.addEventListener('click', () => {
    // Keep the original rule for the next save, even after a refresh.
    routingQuery = '';
    searchInput.value = '';
    handler.selectSection('space-routing');
  });
  const cancelBtn = el('button', 'pill-btn', 'Cancel');
  cancelBtn.id = 'routing-cancel-btn';
  cancelBtn.type = 'button';
  cancelBtn.addEventListener('click', () => {
    routingDraft = null;
    syncRoutingForm();
  });
  const saveBtn = el('button', 'pill-btn primary-btn', 'Save Rule');
  saveBtn.id = 'routing-save-btn';
  saveBtn.type = 'submit';
  formActions.append(refreshBtn, cancelBtn, saveBtn);

  form.append(matchField, patternField, spaceField, containerField, saveError, formActions);
  form.addEventListener('submit', async (ev) => {
    ev.preventDefault();
    const draft = routingDraft;
    if (!draft || draft.saving)
      return;
    draft.reference = patternInput.value;
    const err = validateRoutingPattern(draft);
    if (err) {
      errEl.textContent = err;
      errEl.hidden = false;
      return;
    }
    errEl.hidden = true;
    const {original} = draft;
    draft.saving = true;
    form.inert = true;
    try {
      const reply = await runCommand(handler, 'routing.save_rule', {
        reference: draft.reference.trim(),
        open_in: draft.open_in,
        match_type: draft.match_type,
        container: draft.container,
        ...(original && {id: original.id, original}),
      });
      if (routingDraft !== draft)
        return;
      if (reply.ok) {
        routingDraft = null;
      } else if (reply.error === 'missing-rule') {
        draft.error = 'This rule was deleted. Your changes are still here.';
      } else if (reply.error === 'stale-rule') {
        draft.error = 'This rule changed. Refresh the list and reopen it to edit the latest version.';
      } else if (reply.error === 'missing-destination') {
        draft.error = 'The Space or Container was removed. Choose a new destination.';
      } else {
        draft.error = 'Could not save this rule. Check the details and try again.';
      }
    } catch {
      draft.error = 'Could not save this rule. Refresh the list and try again.';
    } finally {
      draft.saving = false;
      syncRoutingForm();
    }
  });

  const listWrap = el('div');
  listWrap.id = 'routing-rules-list';
  body.append(form, listWrap);

  const footer = el('div', 'section-footer');
  const defLabel = el('label', 'muted', 'External links');
  defLabel.htmlFor = 'routing-default-external';
  const defSelect = el('select', 'pill-select');
  defSelect.id = 'routing-default-external';
  defSelect.addEventListener('change', () => {
    void runCommand(handler, 'routing.set_default_external', {target: defSelect.value});
  });
  footer.append(defLabel, defSelect);

  view.append(header, body, footer);
  sectionHost.replaceChildren(view);
}

function syncRoutingForm(): void {
  const form = document.getElementById('routing-form');
  if (!form || !currentPayload)
    return;
  const draft = routingDraft;
  form.hidden = !draft;
  form.inert = Boolean(draft?.saving);
  if (!draft)
    return;

  const saveError = document.getElementById('routing-save-error')!;
  saveError.textContent = draft.error;
  saveError.hidden = !draft.error;
  document.getElementById('routing-refresh-btn')!.hidden = !draft.error;

  for (const chip of form.querySelectorAll<HTMLButtonElement>('.routing-match-chip')) {
    chip.setAttribute('aria-pressed', String(chip.dataset['matchType'] === draft.match_type));
  }
  const patternInput = document.getElementById('routing-pattern') as HTMLInputElement;
  if (document.activeElement !== patternInput)
    patternInput.value = draft.reference;

  const spaceChips = document.getElementById('routing-space-chips');
  if (spaceChips) {
    spaceChips.replaceChildren();
    const targets: Array<[string, string]> = [
      ...currentPayload.space_routing.spaces.map((s): [string, string] => [s.id, s.name]),
      ['little-window', 'Little Open'],
      ['most-recent-space', 'Do not route'],
    ];
    for (const [id, label] of targets) {
      const chip = el('button', 'pill-btn routing-space-chip', label);
      chip.type = 'button';
      chip.dataset['spaceId'] = id;
      chip.setAttribute('aria-pressed', String(draft.open_in === id));
      chip.addEventListener('click', () => {
        draft.open_in = id;
        syncRoutingForm();
      });
      spaceChips.appendChild(chip);
    }
  }

  const containerSelect = document.getElementById('routing-container') as HTMLSelectElement;
  containerSelect.replaceChildren();
  const defOpt = document.createElement('option');
  defOpt.value = '';
  defOpt.textContent = 'Space default';
  containerSelect.appendChild(defOpt);
  for (const c of currentPayload.space_routing.containers) {
    const opt = document.createElement('option');
    opt.value = c.id;
    opt.textContent = c.name;
    containerSelect.appendChild(opt);
  }
  if (draft.container && !currentPayload.space_routing.containers.some(c => c.id === draft.container)) {
    const removed = new Option('Removed Container', draft.container);
    removed.disabled = true;
    containerSelect.add(removed);
  }
  containerSelect.value = draft.container;
}

function updateRoutingView(focusPattern = false): void {
  if (!currentPayload)
    return;
  const routing = currentPayload.space_routing;
  syncRoutingForm();
  if (focusPattern && routingDraft) {
    document.getElementById('routing-error')!.hidden = true;
    const input = document.getElementById('routing-pattern') as HTMLInputElement | null;
    input?.focus();
  }

  const defSelect = document.getElementById('routing-default-external') as HTMLSelectElement | null;
  if (defSelect) {
    defSelect.replaceChildren();
    const extOptions: Array<[string, string]> = [
      ['most-recent-space', 'Current Space'],
      ['little-window', 'Little Open'],
      ...routing.spaces.map((s): [string, string] => [s.id, s.name]),
    ];
    for (const [val, label] of extOptions) {
      const opt = document.createElement('option');
      opt.value = val;
      opt.textContent = label;
      defSelect.appendChild(opt);
    }
    defSelect.value = routing.default_external;
  }

  const list = document.getElementById('routing-rules-list');
  if (!list)
    return;
  const q = routingQuery.trim().toLowerCase();
  const spaceName = (id: string): string => {
    if (id === 'little-window')
      return 'Little Open';
    if (id === 'most-recent-space')
      return 'Do not route';
    return routing.spaces.find(s => s.id === id)?.name ?? id;
  };
  const containerName = (id: string): string =>
      routing.containers.find(c => c.id === id)?.name ?? id;

  const visible = routing.rules.filter(
      r => !q || `${r.reference} ${spaceName(r.open_in)}`.toLowerCase().includes(q));

  list.replaceChildren();
  if (visible.length === 0) {
    const empty = el('div', 'empty-state');
    empty.appendChild(svgIcon('space-routing', 32));
    empty.appendChild(el('h3', '', 'No routing rules'));
    empty.appendChild(el('p', 'muted', 'Automatically open matching URLs in a specific Space or Little Open.'));
    list.appendChild(empty);
    return;
  }

  for (const rule of visible) {
    const row = el('div', 'list-row routing-rule');
    row.dataset['ruleId'] = rule.id;
    row.dataset['reference'] = rule.reference;
    row.dataset['openIn'] = rule.open_in;

    const main = el('div', 'row-main');
    main.appendChild(el('span', 'row-title', rule.reference));
    const details = [`${rule.match_type}`, `→ ${spaceName(rule.open_in)}`];
    if (rule.container)
      details.push(`Container: ${containerName(rule.container)}`);
    main.appendChild(el('span', 'row-sub', details.join(' · ')));

    const actions = el('div', 'row-actions');
    const editBtn = el('button', 'icon-btn routing-edit');
    editBtn.type = 'button';
    editBtn.title = 'Edit rule';
    editBtn.setAttribute('aria-label', `Edit rule ${rule.reference}`);
    editBtn.appendChild(svgIcon('edit', 14));
    editBtn.addEventListener('click', () => editRoutingRule(rule));

    const delBtn = el('button', 'icon-btn routing-delete');
    delBtn.type = 'button';
    delBtn.title = 'Delete rule';
    delBtn.setAttribute('aria-label', `Delete rule ${rule.reference}`);
    delBtn.appendChild(svgIcon('trash', 14));
    delBtn.addEventListener('click', () => {
      void runCommand(handler, 'routing.delete_rule', {id: rule.id});
    });

    actions.append(editBtn, delBtn);
    row.append(main, actions);
    list.appendChild(row);
  }
}

// --- Section dispatch --------------------------------------------------------

function renderSectionBody(): void {
  if (!currentModel)
    return;
  switch (currentModel.section) {
    case 'history':
      updateHistoryView();
      break;
    case 'archive':
      if (currentPayload?.archive)
        archive.update(currentPayload.archive);
      break;
    case 'downloads':
      updateDownloadsView();
      break;
    case 'media':
      updateMediaView();
      break;
    case 'boosts':
      updateBoostsView();
      break;
    case 'spaces':
      updateSpacesView();
      break;
    case 'space-routing':
      updateRoutingView(false);
      break;
  }
}

function renderSection(forceRebuild = false): void {
  if (!currentModel)
    return;
  if (forceRebuild || activeRenderedSection !== currentModel.section) {
    clearHistorySelection();
    clearDownloadsSelection();
    activeRenderedSection = currentModel.section;
    switch (currentModel.section) {
      case 'history':
        buildHistoryShell();
        break;
      case 'archive':
        sectionHost.replaceChildren(archive.element);
        break;
      case 'downloads':
        buildDownloadsShell();
        break;
      case 'media':
        buildMediaShell();
        break;
      case 'boosts':
        buildBoostsShell();
        break;
      case 'spaces':
        buildSpacesShell();
        break;
      case 'space-routing':
        buildRoutingShell();
        break;
    }
  }
  renderSectionBody();
}

page.update.addListener((model: PanelModel) => {
  currentModel = model;
  currentPayload = JSON.parse(model.payload || '{}') as LibraryPayload;
  renderRail();
  renderSection(false);
});

page.readRendered.addListener(() => {
  const section = currentModel?.section;
  const activeTab = tabsEl.querySelector<HTMLElement>(
      `.rail-tab[data-section="${section}"]`);
  const view = sectionHost.querySelector<HTMLElement>('.section-view');
  // An indicator can open Downloads for one visit while its tab stays hidden.
  const hiddenVisit = section === 'downloads' && !currentModel?.customizing &&
      currentModel?.navigation.some(n => n.id === section && !n.selected);
  const ok = Boolean(
      (hiddenVisit ? !activeTab :
                     activeTab?.checkVisibility({visibilityProperty: true})) &&
      view?.dataset['sectionView'] === section &&
      view?.checkVisibility({visibilityProperty: true}));
  return {rendered: ok, anchorPosition: ''};
});

handler.observe(page.$.bindNewPipeAndPassRemote());
