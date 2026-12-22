// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at http://mozilla.org/MPL/2.0/.
//
// Adapted from Zen Browser:
//   src/zen/live-folders/ZenLiveFoldersUI.sys.mjs (commit a9b6d24f)
//   src/zen/spaces/ZenSpaceLock.sys.mjs (commit a9b6d24f)
//
// Window-scoped Mojo adapter for the production sidebar.
import {Calendar} from './calendar.js';
import {mountDrawer} from '../overlays/compact/main.js';
import type {Folder, Item, LiveFolderState, MediaCard, SidebarActions, SpacePage, SpaceTheme, Tab} from './model.js';
import {mountSidebar} from './render.js';
import type {Item as WireItem, MediaCard as WireMediaCard, Row, Space, SpaceTheme as WireSpaceTheme} from '../sidebar.mojom-webui.js';
import {Sidebar, SidebarPageCallbackRouter} from '../sidebar.mojom-webui.js';

const sidebar = Sidebar.getRemote();
const page = new SidebarPageCallbackRouter();
const root = document.querySelector('aside')!;
const menu = document.querySelector<HTMLElement>('#tab-menu')!;
const editor = document.querySelector<HTMLDialogElement>('#space-editor')!;
const name = editor.querySelector<HTMLInputElement>('[name=name]')!;
const icon = editor.querySelector<HTMLInputElement>('[name=icon]')!;
let editing: Space|null = null;
let spaces: Space[] = [];
let foldersAvailable = false;
let lockSupported = false;
let canLock = false;
let authPending = false;
let activeSpace = '';
let folders: Array<{folder: Folder, level: number}> = [];

const folderEditor = document.querySelector<HTMLDialogElement>('#folder-editor')!;
const folderName = folderEditor.querySelector<HTMLInputElement>('[name=name]')!;
let saveFolder: (value: string) => void;

const liveFolderEditor = document.querySelector<HTMLDialogElement>('#live-folder-editor')!;
const liveFolderUrl = liveFolderEditor.querySelector<HTMLInputElement>('[name=url]')!;
let saveLiveFolderUrl: (value: string) => void;

function editFolder(title: string, value: string, save: (value: string) => void) {
  folderEditor.setAttribute('aria-label', title);
  folderEditor.returnValue = '';
  folderName.value = value;
  saveFolder = save;
  folderEditor.showModal();
  folderName.select();
}

function editLiveFolderUrl(title: string, value: string, save: (value: string) => void) {
  liveFolderEditor.setAttribute('aria-label', title);
  liveFolderEditor.returnValue = '';
  liveFolderUrl.value = value;
  saveLiveFolderUrl = save;
  liveFolderEditor.showModal();
  liveFolderUrl.select();
}

folderEditor.addEventListener('close', () => {
  if (folderEditor.returnValue === 'save') {
    saveFolder(folderName.value.trim());
  }
});

liveFolderEditor.addEventListener('close', () => {
  if (liveFolderEditor.returnValue === 'save') {
    saveLiveFolderUrl(liveFolderUrl.value.trim());
  }
});

function row(data: Row): Tab {
  return {
    kind: 'tab',
    id: data.id,
    title: data.name,
    active: data.active,
    splitId: data.splitId,
    favicon: data.faviconUrl,
    unloaded: data.unloaded,
    multiselected: data.multiselected,
    audible: data.audible,
    muted: data.muted,
    sublabel: data.sublabel,
    changedUrl: data.changedUrl && {
      favicon: data.changedUrl.faviconUrl,
      title: data.changedUrl.title,
    },
  };
}

function item(data: WireItem): Item {
  if (data.row) {
    return row(data.row);
  }
  const folder = data.folder!;
  const liveFolder: LiveFolderState | null =
    folder.isLiveFolder && folder.liveType !== null && folder.liveUrl !== null ? {
      type: folder.liveType,
      url: folder.liveUrl,
      icon: folder.liveIcon,
      error: folder.liveError,
      loading: folder.liveLoading,
      lastFetchedMs: folder.liveLastFetchedMs,
      intervalMs: folder.liveIntervalMs,
      maxItems: folder.liveMaxItems,
      timeRangeMs: folder.liveTimeRangeMs,
    } : null;
  return {
    id: folder.id,
    name: folder.name,
    collapsed: folder.collapsed,
    revealed: folder.revealed,
    kind: 'folder',
    items: folder.items.map(item),
    liveFolder,
  };
}

function spaceTheme(data: WireSpaceTheme): SpaceTheme {
  const css = (color: number) => '#' + color.toString(16).padStart(6, '0');
  return {
    light: css(data.light),
    dark: css(data.dark),
    accentLight: css(data.accentLight),
    accentDark: css(data.accentDark),
  };
}

function mediaCard(data: WireMediaCard): MediaCard {
  return {
    tabId: data.tabId,
    title: data.title,
    artist: data.artist,
    favicon: data.faviconUrl,
    playing: data.playing,
    muted: data.muted,
    visible: data.visible,
    sharing: data.sharing,
    canPip: data.canPip,
    inPip: data.inPip,
    canPlayPause: data.canPlayPause,
    canPrev: data.canPrev,
    canNext: data.canNext,
    canSeek: data.canSeek,
    hasPosition: data.hasPosition,
    position: data.position,
    duration: data.duration,
    playbackRate: data.playbackRate,
    hasMic: data.hasMic,
    hasCamera: data.hasCamera,
    canMuteMic: data.canMuteMic,
    canMuteCamera: data.canMuteCamera,
    micMuted: data.micMuted,
    cameraMuted: data.cameraMuted,
  };
}

const relativeTimeFormat = new Intl.RelativeTimeFormat(undefined, {numeric: 'auto'});

function timeAgo(timestampMs: number): string {
  if (!timestampMs) {
    return '-';
  }
  const secondsDiff = (timestampMs - Date.now()) / 1000;
  if (!Number.isFinite(secondsDiff)) {
    return '-';
  }
  const absSeconds = Math.abs(secondsDiff);
  const ranges: ReadonlyArray<readonly [Intl.RelativeTimeFormatUnit, number]> = [
    ['day', 86400],
    ['hour', 3600],
    ['minute', 60],
    ['second', 1],
  ];
  for (const [unit, secs] of ranges) {
    if (absSeconds >= secs) {
      return relativeTimeFormat.format(Math.round(secondsDiff / secs), unit);
    }
  }
  return relativeTimeFormat.format(Math.round(secondsDiff), 'second');
}

function liveFolderErrorLabel(error: string): string {
  switch (error) {
    case 'github-no-auth': return 'Not signed in to GitHub';
    case 'github-no-filter': return 'Filter is not set';
    default: return 'Failed to update';
  }
}

const actions: SidebarActions = {
  activate: (id, split) => split ? sidebar.toggleSplit(id) : sidebar.activate(id),
  close: id => sidebar.close(id),
  dropLink: async (id, url) => (await sidebar.dropLink(id, url)).accepted,
  newTab: () => sidebar.newTab(),
  closeUnpinned: () => sidebar.closeUnpinned(),
  resetPinnedTab: (id, duplicate) => sidebar.resetPinnedTab(id, duplicate),
  unloadTab: id => sidebar.unloadTab(id),
  toggleFolder: id => sidebar.toggleFolder(id),
  unloadFolder: id => sidebar.unloadFolder(id),
  switchSpace: id => sidebar.switchSpace(id),
  settleSpace: id => sidebar.settleSpace(id),
  openSpaceMenu: id => {
    if (!lockSupported) {
      sidebar.openSpaceMenu(id);
      return;
    }
    const button = root.querySelector<HTMLElement>('[data-open=space][active] [data-open=space-actions]')!;
    const {left, bottom} = button.getBoundingClientRect();
    showMenu(button, left, bottom);
  },
  requestSpaceUnlock: () => sidebar.requestSpaceUnlock(),
  openLibrary: () => sidebar.openLibrary(),
  createNew: () => sidebar.createNew(),
  toggleMute: id => sidebar.toggleMute(id),
  mediaAction: (tabId, action) => sidebar.mediaAction(tabId, action),
  mediaSeek: (tabId, pos) => sidebar.mediaSeek(tabId, pos),
  retryLiveFolder: id => sidebar.retryLiveFolder(id),
};
// The window frame shows with the docked sidebar, not with the drawer.
const compact = location.hash === '#compact';
document.documentElement.toggleAttribute('docked', !compact);
const render = compact ? mountDrawer(root, actions) : mountSidebar(root, {
  ...actions,
  blendSpaces: (from, to, progress) => sidebar.blendSpaces(from, to, progress),
});

let canRename = false;
let calendarTabs: string[] = [];
let pills: string[] = [];
let calendarAnchor = '';
let hover = 0;
const panel = document.createElement('aside');
panel.id = 'calendar-preview';
const calendar = new Calendar(sidebar, panel, tabById);
panel.hidden = true;
document.body.append(panel);

function tabById(id: string) {
  return root.querySelector<HTMLElement>(`[role=tab][data-id="${CSS.escape(id)}"]`);
}

function editTab(id: string) {
  const tab = tabById(id);
  const label = tab?.querySelector<HTMLElement>('[data-open=tab-label-container]');
  if (document.getElementById('tab-label-input') || !canRename || !tab || tab.hasAttribute('essential') || !label || !label.clientWidth) {
    return;
  }
  const input = document.createElement('input');
  input.id = 'tab-label-input';
  input.maxLength = 256;
  input.setAttribute('aria-label', 'Rename tab');
  input.value = tab.getAttribute('aria-label')!;
  input.onclick = e => e.stopPropagation();
  input.ondblclick = e => e.stopPropagation();
  const result = new Promise<{accepted: boolean}>(resolve => {
    function finish(commit: boolean) {
      input.onblur = null;
      input.remove();
      document.documentElement.removeAttribute('renaming-tab');
      if (commit) {
        resolve(sidebar.renameTab(id, input.value));
        if (!matchMedia('(prefers-reduced-motion: reduce)').matches) {
          tab!.animate({scale: ['1', '.98', '1']}, 250);
        }
      } else {
        resolve({accepted: true});
      }
    }
    input.onblur = () => finish(false);
    input.onkeydown = e => {
      e.stopPropagation();
      if (!e.isComposing && (e.key === 'Escape' || e.key === 'Enter')) {
        e.preventDefault();
        finish(e.key === 'Enter');
      }
    };
  });
  label.append(input);
  document.documentElement.toggleAttribute('renaming-tab', true);
  input.focus();
  input.select();
  return {input, result};
}
page.beginTabEdit.addListener((id, newFolder) => {
  if (!newFolder) {
    editTab(id);
    return;
  }
  const selected = tabById(id)?.hasAttribute('multiselected') ?
      Array.from(root.querySelectorAll<HTMLElement>('[role=tab][multiselected]'),
                 row => row.dataset['id']!) : [id];
  editFolder('New Folder', 'New Folder',
             value => sidebar.createFolder(selected, value, null));
});
page.editTab.addListener(async (id, text, commit) => {
  const editor = editTab(id);
  if (!editor) {
    return {accepted: false};
  }
  editor.input.value = text;
  editor.input.dispatchEvent(new KeyboardEvent('keydown', {
    key: commit ? 'Enter' : 'Escape', bubbles: true,
  }));
  return editor.result;
});

function calendarAction(action: string) {
  clearTimeout(hover);
  sidebar.calendar(calendarAnchor, action);
}
function hideLater() {
  clearTimeout(hover);
  if (calendarAnchor) {
    hover = window.setTimeout(() => calendarAction('close'), 200);
  }
}
panel.onmouseenter = () => clearTimeout(hover);
panel.onmouseleave = hideLater;
root.addEventListener('pointerover', e => {
  const tab = (e.target as Element).closest<HTMLElement>('[role=tab]');
  const id = tab?.dataset['id'];
  if (id && calendarTabs.includes(id) && !e.buttons && !tab.contains(e.relatedTarget as Node|null)) {
    clearTimeout(hover);
    hover = window.setTimeout(() => sidebar.calendar(id, 'show'), 400);
  }
});
root.addEventListener('pointerout', e => {
  const tab = (e.target as Element).closest('[role=tab]');
  if (tab && !tab.contains(e.relatedTarget as Node|null)) {
    hideLater();
  }
});
function updatePanel(prompt: boolean) {
  const anchor = tabById(calendarAnchor);
  panel.hidden = !anchor;
  if (!anchor || !prompt) {
    return;
  }
  panel.textContent = 'Show upcoming Google Calendar events here?';
  for (const key of ['Enable', 'Dismiss']) {
    const button = document.createElement('button');
    button.textContent = key;
    button.onclick = () => calendarAction(key.toLowerCase());
    panel.append(button);
  }
  const bounds = anchor.getBoundingClientRect();
  panel.style.top = Math.min(innerHeight - panel.offsetHeight, bounds.bottom) + 'px';
}

function importFile(source: string) {
  const file = document.createElement('input');
  file.type = 'file';
  file.accept = '.json';
  file.onchange = async () => {
    const selected = file.files?.item(0);
    if (selected) {
      if (selected.size > 25 * 1024 * 1024) {
        window.alert('Import files must be 25 MiB or smaller.');
        return;
      }
      await sidebar.importFile(source, await selected.text());
    }
  };
  file.click();
}
async function exportSpace() {
  const {json} = await sidebar.exportSpace();
  if (json) {
    const link = document.createElement('a');
    link.download = 'Space.json';
    link.href = URL.createObjectURL(new Blob([json], {type: 'application/json'}));
    link.click();
    window.setTimeout(() => URL.revokeObjectURL(link.href), 1000);
  }
}

const pages = new Map<string, SpacePage>();
let otherEssentials = new Map<string, Tab[]>();
page.showSpaces.addListener((changed, essentials) => {
  for (const data of changed) {
    pages.set(data.id, {
      id: data.id,
      theme: data.theme && spaceTheme(data.theme),
      essentials: data.essentials,
      resumeTab: data.resumeTab,
      pinned: data.pinned?.map(item) ?? [],
      tabs: data.tabs?.map(row) ?? [],
    });
  }
  if (essentials) {
    otherEssentials = new Map(essentials.map(group => [group.id, group.rows.map(row)]));
  }
});

// Resolves when no slide is under way: rows move until then.
async function slideEnd() {
  const pager = root.querySelector('[data-open=space-pager]')!;
  while (pager.hasAttribute('moving')) {
    await new Promise(resolve => pager.addEventListener('space-pager-settled', resolve, {once: true}));
  }
}

page.showSidebar.addListener(model => {
  canRename = model.canRename;
  calendarTabs = model.calendarTabs;
  pills = model.calendarPills;
  calendarAnchor = model.calendarAnchor;
  lockSupported = model.lockSupported;
  canLock = model.canLock;
  authPending = model.authPending;
  activeSpace = model.activeSpaceId;
  const changed = model.spaces.some(space => {
    const old = spaces.find(entry => entry.id === space.id);
    return !!old?.locked !== space.locked || !!old?.lockEnabled !== space.lockEnabled;
  });
  if (changed) {
    if (menu.matches(':popover-open')) menu.hidePopover();
    document.getElementById('tab-label-input')?.blur();
    for (const dialog of document.querySelectorAll<HTMLDialogElement>('dialog[open]')) {
      dialog.close();
    }
  }
  spaces = model.spaces;
  foldersAvailable = model.foldersAvailable;
  const pinned = model.pinned.map(item);
  folders = [];
  function collect(items: readonly Item[], level: number) {
    for (const child of items) {
      if (child.kind === 'folder') {
        folders.push({folder: child, level});
        collect(child.items, level + 1);
      }
    }
  }
  collect(pinned, 0);
  const focused = document.activeElement?.matches('[role=tab]');
  render({
    spaces,
    activeSpaceId: activeSpace,
    authPending,
    authError: model.authError,
    essentials: model.essentials.map(row),
    pinned,
    tabs: model.tabs.map(row),
    media: {
      barVisible: model.mediaBarVisible,
      cards: model.mediaCards.map(mediaCard),
    },
    pages: spaces.flatMap(space => pages.get(space.id) ?? []),
    otherEssentials,
    urlbarNewtab: model.urlbarNewtab,
    showNewTab: model.showNewTab,
    newTabTop: model.newTabTop,
  });
  if (model.revealFolder) {
    const label = root.querySelector(
        `[data-open=folder][data-id="${CSS.escape(model.revealFolder)}"] > [data-open=folder-label]`);
    const reduced = matchMedia('(prefers-reduced-motion: reduce)').matches;
    label?.scrollIntoView({block: 'nearest', behavior: reduced ? 'instant' : 'smooth'});
    if (!reduced)
      label?.animate({translate: ['0', '-12px', '8px', '-4px', '2px', '0']},
                     {duration: 600, easing: 'ease-out'});
  }
  if (changed) window.dispatchEvent(new Event('OpenSpaceLockChanged'));
  updatePanel(model.calendarPrompt);
  calendar.update(model.calendarContexts, pills, calendarAnchor);
  if (model.revision) {
    void slideEnd().then(() => sidebar.rendered(model.revision));
  }
  if (focused) {
    // The page may still be out of view; the pager brings it in.
    root.querySelector<HTMLElement>('[aria-selected=true]')?.focus({preventScroll: true});
  }
});
page.getRowBounds.addListener(async () => {
  await slideEnd();
  const shown = Array.from(root.querySelectorAll<HTMLElement>(
      '[data-open=tab], [data-open=folder-label], [data-open=space-switcher], [data-open=new-tab]'))
      .filter(element => !element.closest('[data-open=space-page][inert], [data-open=essentials][inert]'));
  const rows = shown.map(element => {
    const folder = element.closest<HTMLElement>('[data-open=folder]');
    const id = element.matches('[data-open=tab]')
      ? 'tab:' + element.dataset['id']
      : element.matches('[data-open=space-switcher]')
        ? 'space_switcher'
        : element.matches('[data-open=new-tab]')
          ? 'new_tab'
          : 'folder:' + folder!.dataset['id'];
    const {x, y, width, height} = element.getBoundingClientRect();
    return {id, x, y, width, height, visible: !!width && !!height && element.checkVisibility()};
  });
  const mediaBar = root.querySelector<HTMLElement>('[data-open=media-controls]');
  if (mediaBar && !mediaBar.hidden) {
    const {x, y, width, height} = mediaBar.getBoundingClientRect();
    rows.push({
      id: 'media_controls', x, y, width, height,
      visible: !!width && !!height && mediaBar.checkVisibility(),
    });
  }
  const card = root.closest<HTMLElement>('[data-open=compact-card]');
  if (card) {
    const {x, y, width, height} = card.getBoundingClientRect();
    rows.push({id: 'sidebar', x, y, width, height, visible: card.checkVisibility()});
  }
  return {rows};
});
page.setImplicitHover.addListener(hover => root.toggleAttribute('implicit-hover', hover));
page.editSpace.addListener(space => {
  editing = space;
  name.value = space?.name ?? '';
  icon.value = '';
  icon.parentElement!.hidden = !!space;
  editor.setAttribute('aria-label', space ? 'Rename Space' : 'Create Space');
  editor.returnValue = '';
  editor.showModal();
  name.select();
});
editor.addEventListener('close', () => {
  if (editor.returnValue !== 'save' || !name.value.trim()) {
    return;
  }
  if (editing) {
    sidebar.renameSpace(editing.id, name.value.trim());
  } else {
    sidebar.createSpace(name.value.trim(), icon.value.trim() || null);
  }
});
// Tabs, the menu and New Tab own their action through click (urlbar B28).
document.addEventListener('mousedown', e => {
  if (!(e.target as Element).closest('[role=tab], #tab-menu, #live-folder-editor, [data-open=new-tab], [data-open=media-controls]')) {
    sidebar.dismissUrlbar();
  }
});
root.addEventListener('dblclick', e => {
  const label = (e.target as Element).closest('[data-open=tab-label-container]');
  if (label) {
    editTab(label.closest<HTMLElement>('[role=tab]')!.dataset['id']!);
  }
  if ((e.target as Element).matches('[data-open=space-name]')) {
    sidebar.openSpaceMenu(activeSpace);
  }
});

root.addEventListener('contextmenu', e => {
  e.preventDefault();
  showMenu(e.target as Element, e.clientX, e.clientY);
});

function showMenu(target: Element, x: number, y: number) {
  const tab = target.closest<HTMLElement>('[role=tab]');
  const folderId = target.closest('[data-open=folder-label]')
    ?.closest<HTMLElement>('[data-open=folder]')?.dataset['id'];
  menu.replaceChildren();
  function action(label: string, run: () => void, attrs: Record<string, string> = {}) {
    const button = document.createElement('button');
    button.textContent = label;
    for (const [key, value] of Object.entries(attrs)) {
      button.setAttribute(key, value);
    }
    button.onclick = () => {
      menu.hidePopover();
      run();
    };
    menu.append(button);
    return button;
  }
  function separator() {
    menu.append(document.createElement('hr'));
  }
  function submenu(title: string, name: string, open = false): HTMLElement {
    const details = document.createElement('details');
    details.dataset['open'] = name;
    details.open = open;
    const summary = document.createElement('summary');
    summary.textContent = title;
    details.append(summary);
    menu.append(details);
    return details;
  }
  function subAction(parent: HTMLElement, label: string, run: () => void,
                     attrs: Record<string, string> = {}) {
    const button = document.createElement('button');
    button.textContent = label;
    for (const [key, value] of Object.entries(attrs)) {
      button.setAttribute(key, value);
    }
    button.onclick = () => {
      menu.hidePopover();
      run();
    };
    parent.append(button);
    return button;
  }
  function create(tabs: string[], parent: string|null) {
    const label = parent ? 'New Subfolder' : 'New Folder';
    editFolder(label, parent ? 'Subfolder' : label,
        value => sidebar.createFolder(tabs, value, parent));
  }
  if (tab) {
    sidebar.openTabMenu(tab.dataset['id']!, Math.round(x), Math.round(y));
    return;
  } else if (folderId) {
    const {folder, level} = folders.find(entry => entry.folder.id === folderId)!;
    const live = folder.liveFolder ?? null;
    if (live) {
      const status = document.createElement('button');
      status.disabled = true;
      status.dataset['open'] = 'lf-status';
      status.textContent = live.error
        ? liveFolderErrorLabel(live.error)
        : `Last fetch: ${timeAgo(live.lastFetchedMs)}`;
      menu.append(status);

      action('Refresh', () => sidebar.refreshLiveFolder(folder.id),
             {'data-open': 'lf-refresh'});

      const intervalMenu = submenu('Fetch Interval', 'lf-interval-menu');
      const MINUTE_MS = 60 * 1000;
      const HOUR_MS = 60 * MINUTE_MS;
      const intervals: ReadonlyArray<readonly [string, number]> = [
        ['15 minutes', 15 * MINUTE_MS],
        ['30 minutes', 30 * MINUTE_MS],
        ['1 hour', 1 * HOUR_MS],
        ['2 hours', 2 * HOUR_MS],
        ['4 hours', 4 * HOUR_MS],
        ['8 hours', 8 * HOUR_MS],
      ];
      for (const [label, ms] of intervals) {
        subAction(intervalMenu, label,
            () => sidebar.updateLiveFolder(folder.id, null, ms, -1, -1), {
              'data-open': 'lf-interval',
              'data-value': String(ms),
              'role': 'menuitemradio',
              'aria-checked': String(live.intervalMs === ms),
            });
      }

      if (live.type === 'rss') {
        separator();
        action('Feed URL', () => editLiveFolderUrl('Feed URL', live.url,
            value => sidebar.updateLiveFolder(folder.id, value, -1, -1, -1)),
            {'data-open': 'lf-edit-url'});

        const limitMenu = submenu('Item Limit', 'lf-limit-menu');
        for (const limit of [5, 10, 25, 50]) {
          subAction(limitMenu, `${limit} items`,
              () => sidebar.updateLiveFolder(folder.id, null, -1, limit, -1), {
                'data-open': 'lf-max-items',
                'data-value': String(limit),
                'role': 'menuitemradio',
                'aria-checked': String(live.maxItems === limit),
              });
        }

        const rangeMenu = submenu('Time Range', 'lf-range-menu');
        const DAY_MS = 24 * HOUR_MS;
        const ranges: ReadonlyArray<readonly [string, number]> = [
          ['All time', 0],
          ['Last hour', 1 * HOUR_MS],
          ['Last 6 hours', 6 * HOUR_MS],
          ['Last 12 hours', 12 * HOUR_MS],
          ['Last 24 hours', 24 * HOUR_MS],
          ['Last 3 days', 3 * DAY_MS],
        ];
        for (const [label, ms] of ranges) {
          subAction(rangeMenu, label,
              () => sidebar.updateLiveFolder(folder.id, null, -1, -1, ms), {
                'data-open': 'lf-time-range',
                'data-value': String(ms),
                'role': 'menuitemradio',
                'aria-checked': String(live.timeRangeMs === ms),
              });
        }
      }
      separator();
    }
    action('Rename Folder', () => editFolder('Rename Folder', folder.name,
        value => sidebar.renameFolder(folder.id, value)),
        {'data-open': 'folder-menu-rename'});
    action('Unload All Tabs', () => sidebar.unloadFolder(folder.id),
        {'data-open': 'folder-menu-unload'});
    if (!live && level < 4) {
      action('New Subfolder', () => create([], folder.id),
          {'data-open': 'folder-menu-subfolder'});
    }
    if (live) {
      separator();
      action('Delete Folder', () => sidebar.deleteFolder(folder.id),
          {'data-open': 'folder-menu-delete'});
    }
  } else if (foldersAvailable) {
    const button = target.closest<HTMLElement>('[data-open=space-button]');
    const id = lockSupported ? button?.dataset['id'] ?? activeSpace : activeSpace;
    const space = spaces.find(entry => entry.id === id);
    if (!space) return;
    if (lockSupported) {
      if (id === activeSpace) action('Rename Space', () => sidebar.openSpaceMenu(id));
      const lock = submenu('Lock Space', 'space-lock-menu');
      subAction(lock, 'Hides this space until you confirm it’s you', () => {}).disabled = true;
      subAction(lock, 'Lock This Space', () => sidebar.toggleSpaceLock(id), {
        'data-open': 'space-lock-toggle',
        'role': 'menuitemcheckbox',
        'aria-checked': String(space.lockEnabled),
      }).disabled = authPending;
      if (canLock) {
        subAction(lock, 'Lock Now', () => sidebar.lockSpacesNow(),
                  {'data-open': 'space-lock-now'});
      }
      separator();
    }
    if (id === activeSpace && !space.locked) {
      action('New Folder', () => create([], null), {'data-open': 'menu-new-folder'});
      const liveMenu = submenu('Live Folder', 'menu-live-folder', true);
      subAction(liveMenu, 'RSS Feed', () => editLiveFolderUrl('RSS Feed', '',
          value => {
            void sidebar.createLiveFolder('rss', value, '');
          }), {'data-open': 'menu-new-rss-live-folder'});
      separator();
      action('Unload All Other Spaces', () => sidebar.unloadOtherSpaces());
    }
    if (id === activeSpace) {
      action('Share Space as File…', exportSpace).disabled = space.locked;
    }
    action('Import Space…', () => importFile('space'));
    action('Import Bookmarks…', () => importFile('bookmarks'));
    action('Import from Arc', () => importFile('arc'));
  } else {
    return;
  }
  menu.showPopover();
  menu.style.left = Math.max(4, Math.min(x, innerWidth - menu.offsetWidth - 4)) + 'px';
  menu.style.top = Math.max(4, Math.min(y, innerHeight - menu.offsetHeight - 4)) + 'px';
}

const theme = matchMedia('(prefers-color-scheme: dark)');
function updateTheme() {
  document.documentElement.setAttribute('scheme', theme.matches ? 'dark' : 'light');
}
theme.addEventListener('change', updateTheme);
updateTheme();
sidebar.observe(page.$.bindNewPipeAndPassRemote());
