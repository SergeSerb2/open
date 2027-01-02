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
import {clothPicker, cloths} from './cloths.js';
import type {DownloadProgress, Folder, Item, LiveFolderState, MediaCard, MoveTarget, SidebarActions, SpacePage, SpaceTheme, Tab} from './model.js';
import {mountSidebar} from './render.js';
import {watchHolds} from './reveal.js';
import type {DownloadProgress as WireDownloadProgress, Item as WireItem, MediaCard as WireMediaCard, MoveTarget as WireMoveTarget, Row, Space, SpaceTheme as WireSpaceTheme} from '../sidebar.mojom-webui.js';
import {DownloadBadge, DownloadEventKind, DownloadRing, DragEnd, Kind, Sidebar, SidebarHold, SidebarPageCallbackRouter} from '../sidebar.mojom-webui.js';
import type {ContextMenuHandlerRemote, ContextMenuItem} from '../overlays.mojom-webui.js';
import {ContextMenuHandler, MenuItemKind} from '../overlays.mojom-webui.js';

const sidebar = Sidebar.getRemote();
const page = new SidebarPageCallbackRouter();
const root = document.querySelector('aside')!;
let menus: ContextMenuHandlerRemote|null = null;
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
let spaceCount = 0;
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
    agent: data.agent,
    unread: data.unread,
    changedUrl: data.changedUrl && {
      favicon: data.changedUrl.faviconUrl,
      title: data.changedUrl.title,
    },
    peek: data.peek && { favicon: data.peek.faviconUrl, title: data.peek.title },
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
  const stops = (list: readonly number[]): readonly [string, string, string] => {
    const first = css(list[0] ?? 0);
    return [first, css(list[1] ?? list[0] ?? 0), css(list[2] ?? list[0] ?? 0)];
  };
  return {
    light: stops(data.light),
    dark: stops(data.dark),
    accentLight: css(data.accentLight),
    accentDark: css(data.accentDark),
    texture: data.texture,
  };
}

function downloadProgress(data: WireDownloadProgress): DownloadProgress {
  const ring = data.ring === DownloadRing.kRunning ? 'running' :
      data.ring === DownloadRing.kPaused ? 'paused' : 'none';
  const badge = data.badge === DownloadBadge.kDone ? 'done' :
      data.badge === DownloadBadge.kWarning ? 'warning' : 'none';
  const eventKind =
      data.eventKind === DownloadEventKind.kStarted ? 'started' :
      data.eventKind === DownloadEventKind.kFinished ? 'finished' :
      data.eventKind === DownloadEventKind.kFailed ? 'failed' :
      data.eventKind === DownloadEventKind.kNeedsAnswer ? 'needs-answer' :
                                                          'none';
  return {
    ring,
    badge,
    progress: data.progress,
    activeCount: data.activeCount,
    remainingSeconds: data.remainingSeconds,
    filename: data.filename,
    needsAnswer: data.needsAnswer,
    completeSeq: data.completeSeq,
    justCompleted: data.justCompleted,
    eventSeq: data.eventSeq,
    eventKind,
    eventFilename: data.eventFilename,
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

let relativeTimeFormat: Intl.RelativeTimeFormat|null = null;

function getRelativeTimeFormat(): Intl.RelativeTimeFormat {
  relativeTimeFormat ??= new Intl.RelativeTimeFormat(undefined, {numeric: 'auto'});
  return relativeTimeFormat;
}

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
  const format = getRelativeTimeFormat();
  for (const [unit, secs] of ranges) {
    if (absSeconds >= secs) {
      return format.format(Math.round(secondsDiff / secs), unit);
    }
  }
  return format.format(Math.round(secondsDiff), 'second');
}

function liveFolderErrorLabel(error: string): string {
  switch (error) {
    case 'github-no-auth': return 'Sign in to GitHub';
    case 'github-no-filter': return 'Filter is not set';
    case 'offline': return 'Offline';
    default: return 'Failed to update';
  }
}

function place({section, space, folder, neighbor, before}: MoveTarget): WireMoveTarget {
  const kinds = {essential: Kind.kEssential, pinned: Kind.kPinned, normal: Kind.kNormal};
  return {section: kinds[section], space, folder, neighbor, before};
}

const actions: SidebarActions = {
  activate: (id, split, toggle = false) =>
      split ? sidebar.toggleSplit(id) : sidebar.activate(id, toggle),
  selectRange: (ids, additive) => sidebar.selectRange(ids, additive),
  close: id => sidebar.close(id),
  moveItems: (ids, target) => sidebar.moveItems([...ids], place(target)),
  openDropped: target => sidebar.openDropped(place(target)),
  dragOut: async (ids, picture) => {
    const { x, y, grabX, grabY, width, height } = picture;
    const { end } = await sidebar.dragOut([...ids], {
      x: Math.round(x), y: Math.round(y), grabX: Math.round(grabX), grabY: Math.round(grabY),
      width: Math.round(width), height: Math.round(height),
    });
    return end === DragEnd.kDropped ? "dropped" : end === DragEnd.kMoved ? "moved" : "back";
  },
  dragOffer: async () => (await sidebar.getDrag()).offer,
  newTab: () => sidebar.newTab(),
  closeUnpinned: () => sidebar.closeUnpinned(),
  resetPinnedTab: (id, duplicate) => sidebar.resetPinnedTab(id, duplicate),
  unloadTab: id => sidebar.unloadTab(id),
  toggleFolder: id => sidebar.toggleFolder(id),
  unloadFolder: id => sidebar.unloadFolder(id),
  switchSpace: id => sidebar.switchSpace(id),
  settleSpace: id => sidebar.settleSpace(id),
  openSpaceMenu: id => {
    if (!foldersAvailable) {
      if (!lockSupported) {
        sidebar.openSpaceMenu(id);
      }
      return;
    }
    const button = root.querySelector<HTMLElement>('[data-open=space][active] [data-open=space-actions]')!;
    const {left, bottom} = button.getBoundingClientRect();
    showMenu(button, left, bottom);
  },
  requestSpaceUnlock: () => sidebar.requestSpaceUnlock(),
  stopAgent: id => sidebar.stopAgent(id),
  continueAgent: id => sidebar.continueAgent(id),
  openLibrary: () => sidebar.openLibrary(),
  restartToUpdate: () => sidebar.restartToUpdate(),
  createNew: () => sidebar.createNew(),
  toggleMute: id => sidebar.toggleMute(id),
  mediaAction: (tabId, action) => sidebar.mediaAction(tabId, action),
  mediaSeek: (tabId, pos) => sidebar.mediaSeek(tabId, pos),
  retryLiveFolder: id => sidebar.retryLiveFolder(id),
  respondIntegrationOffer: (service, accept) => sidebar.respondIntegrationOffer(service, accept),
};
const {render, moveSelected} = mountSidebar(root, {
  ...actions,
  blendSpaces: (from, to, progress) => sidebar.blendSpaces(from, to, progress),
});
watchHolds(sidebar);
page.moveSelected.addListener(moveSelected);

// An offer comes once, so it counts only when a person can see it. A concealed
// sidebar draws it out of sight.
let offer = '';
let shownOffer = '';
function reportOffer() {
  if (offer && offer !== shownOffer && document.visibilityState === 'visible' &&
      !document.documentElement.hasAttribute('concealed')) {
    shownOffer = offer;
    sidebar.integrationOfferShown(offer);
  }
}
document.addEventListener('visibilitychange', reportOffer);

let canRename = false;
let calendarTabs: string[] = [];
let pills: string[] = [];
let calendarAnchor = '';
let hover = 0;
let calendarPanel: HTMLElement|null = null;
let calendar: Calendar|null = null;
let calendarHoverListening = false;

function tabById(id: string) {
  return root.querySelector<HTMLElement>(`[role=tab][data-id="${CSS.escape(id)}"]`);
}

function editTab(id: string) {
  const tab = tabById(id);
  const label = tab?.querySelector<HTMLElement>('[data-open=tab-label-container]');
  if (document.getElementById('tab-label-input') || !canRename || !tab || tab.hasAttribute('essential') || !label) {
    return;
  }
  // A narrow split pane hides its title. The editor takes the whole row.
  tab.toggleAttribute('editing-label', true);
  if (!label.clientWidth) {
    tab.removeAttribute('editing-label');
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
      tab!.removeAttribute('editing-label');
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
  tab.scrollIntoView({block: 'nearest'});
  label.append(input);
  document.documentElement.toggleAttribute('renaming-tab', true);
  input.focus();
  input.select();
  return {input, result};
}
page.beginTabEdit.addListener((id, newFolder) => {
  if (!newFolder) {
    // The browser already holds the sidebar open for the editor.
    if (!editTab(id) && !document.documentElement.hasAttribute('renaming-tab')) {
      sidebar.setHold(SidebarHold.kRenaming, false);
    }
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
function onCalendarPointerOver(e: PointerEvent) {
  const tab = (e.target as Element).closest<HTMLElement>('[role=tab]');
  const id = tab?.dataset['id'];
  if (id && calendarTabs.includes(id) && !e.buttons && !tab.contains(e.relatedTarget as Node|null)) {
    clearTimeout(hover);
    hover = window.setTimeout(() => sidebar.calendar(id, 'show'), 400);
  }
}
function onCalendarPointerOut(e: PointerEvent) {
  const tab = (e.target as Element).closest('[role=tab]');
  if (tab && !tab.contains(e.relatedTarget as Node|null)) {
    hideLater();
  }
}
function syncCalendarHoverListeners() {
  const shouldListen = calendarTabs.length > 0 || calendarAnchor !== '';
  if (shouldListen === calendarHoverListening) {
    return;
  }
  calendarHoverListening = shouldListen;
  if (shouldListen) {
    root.addEventListener('pointerover', onCalendarPointerOver);
    root.addEventListener('pointerout', onCalendarPointerOut);
  } else {
    clearTimeout(hover);
    root.removeEventListener('pointerover', onCalendarPointerOver);
    root.removeEventListener('pointerout', onCalendarPointerOut);
  }
}
function ensureCalendar(): {panel: HTMLElement, calendar: Calendar} {
  if (!calendarPanel) {
    calendarPanel = document.createElement('aside');
    calendarPanel.id = 'calendar-preview';
    calendarPanel.hidden = true;
    calendarPanel.onmouseenter = () => clearTimeout(hover);
    calendarPanel.onmouseleave = hideLater;
    document.body.append(calendarPanel);
  }
  if (!calendar) {
    calendar = new Calendar(sidebar, calendarPanel, tabById);
  }
  return {panel: calendarPanel, calendar};
}
function updatePanel(panel: HTMLElement, prompt: boolean) {
  const anchor = calendarAnchor ? tabById(calendarAnchor) : null;
  panel.hidden = !anchor;
  if (!anchor || !prompt) {
    return;
  }
  const note = document.createElement('p');
  note.className = 'calendar-note';
  note.textContent = 'Show upcoming Google Calendar events here?';
  panel.replaceChildren(note);
  for (const key of ['Enable', 'Dismiss']) {
    const button = document.createElement('button');
    button.className = key === 'Enable' ? 'calendar-main' : 'calendar-retry calendar-dismiss';
    button.textContent = key;
    button.onclick = () => calendarAction(key.toLowerCase());
    panel.append(button);
  }
  const bounds = anchor.getBoundingClientRect();
  panel.style.top = Math.min(innerHeight - panel.offsetHeight - 8, bounds.bottom + 4) + 'px';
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
  spaceCount = model.spaces.length;
  const changed = model.spaces.some(space => {
    const old = spaces.find(entry => entry.id === space.id);
    return !!old?.locked !== space.locked || !!old?.lockEnabled !== space.lockEnabled;
  });
  if (changed) {
    menus?.closeMenu();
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
  render({
    serial: model.serial,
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
    loading: model.loading,
    notice: model.notice,
    integrationOffer: model.integrationOffer,
    update: model.updateOverdue ? "overdue" : model.updateReady ? "ready" : undefined,
    downloads: model.downloads ? downloadProgress(model.downloads) : null,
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
  offer = model.integrationOffer;
  reportOffer();
  syncCalendarHoverListeners();
  const hasCalendar =
      calendarTabs.length > 0 ||
      calendarAnchor !== '' ||
      model.calendarPrompt ||
      Object.keys(model.calendarContexts).length > 0 ||
      Object.keys(model.calendarReminders).length > 0;
  if (hasCalendar || calendar || calendarPanel) {
    const activeCalendar = ensureCalendar();
    updatePanel(activeCalendar.panel, model.calendarPrompt);
    activeCalendar.calendar.update(
        model.calendarContexts, pills, calendarAnchor, model.calendarReminderMinutes,
        model.calendarReminders);
  }
  if (model.revision) {
    void slideEnd().then(() => sidebar.rendered(model.revision));
  }
});
page.getRowBounds.addListener(async () => {
  await slideEnd();
  const shown = Array.from(root.querySelectorAll<HTMLElement>(
      '[data-open=tab], [data-open=folder-label], [data-open=space-switcher], [data-open=new-tab]'))
      .filter(element => !element.closest('[data-open=space-page][inert], [data-open=essentials][inert], [data-open=drag-layer]'));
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
  return {rows};
});
page.setImplicitHover.addListener(hover => root.toggleAttribute('implicit-hover', hover));
page.setPresentation.addListener((card, concealed) => {
  document.documentElement.toggleAttribute('card', card);
  document.documentElement.toggleAttribute('concealed', concealed);
  reportOffer();
});
page.setFrameGeometry.addListener((top, height) => {
  if (height > 0) {
    document.documentElement.style.setProperty('--open-frame-top', `${top}px`);
    document.documentElement.style.setProperty('--open-frame-height', `${height}px`);
  } else {
    document.documentElement.style.removeProperty('--open-frame-top');
    document.documentElement.style.removeProperty('--open-frame-height');
  }
});
page.editSpace.addListener(space => {
  editing = space;
  name.value = space?.name ?? '';
  icon.value = '';
  icon.parentElement!.hidden = !!space;
  editor.querySelector('.open-cloths')?.remove();
  if (!space) {
    // Start with the next cloth, so two new Spaces in a row look different.
    const colors = Object.values(cloths);
    icon.parentElement!.after(clothPicker(colors[spaceCount % colors.length]!));
  }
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
    const color = editor.querySelector<HTMLInputElement>('[name=color]:checked')!.value;
    sidebar.createSpace(name.value.trim(), icon.value.trim() || null, parseInt(color.slice(1), 16));
  }
});
// Tabs and New Tab own their action through click (urlbar B28).
document.addEventListener('mousedown', e => {
  if (!(e.target as Element).closest('[role=tab], [data-open=split], #live-folder-editor, [data-open=new-tab], [data-open=media-controls]')) {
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

// The browser shows these items as a native menu and returns the chosen id.
async function showMenu(target: Element, x: number, y: number) {
  const tab = target.closest<HTMLElement>('[role=tab]') ??
    target.closest<HTMLElement>('[data-open=split]')?.querySelector<HTMLElement>('[role=tab]');
  if (tab) {
    sidebar.openTabMenu(tab.dataset['id']!, Math.round(x), Math.round(y));
    return;
  }
  const folderId = target.closest('[data-open=folder-label]')
    ?.closest<HTMLElement>('[data-open=folder]')?.dataset['id'];
  const runs = new Map<string, () => void>();
  function item(kind: MenuItemKind, id: string, label: string,
                rest: Partial<ContextMenuItem> = {}): ContextMenuItem {
    return {kind, id, label, enabled: true, checked: false, children: [], ...rest};
  }
  function action(id: string, label: string, run: () => void,
                  rest: Partial<ContextMenuItem> = {}) {
    runs.set(id, run);
    return item(MenuItemKind.kAction, id, label, rest);
  }
  const submenu = (id: string, label: string, children: ContextMenuItem[]) =>
      item(MenuItemKind.kSubmenu, id, label, {children});
  const separator = () => item(MenuItemKind.kSeparator, '', '');
  function create(tabs: string[], parent: string|null) {
    const label = parent ? 'New Subfolder' : 'New Folder';
    editFolder(label, parent ? 'Subfolder' : label,
        value => sidebar.createFolder(tabs, value, parent));
  }
  const items: ContextMenuItem[] = [];
  if (folderId) {
    const {folder, level} = folders.find(entry => entry.folder.id === folderId)!;
    const live = folder.liveFolder ?? null;
    if (live) {
      // One radio submenu. `update` receives the picked value.
      const radio = (id: string, label: string, name: string, current: number,
                     options: ReadonlyArray<readonly [string, number]>,
                     update: (value: number) => void) =>
          submenu(id, label, options.map(([text, value]) => {
            runs.set(`${name}:${value}`, () => update(value));
            return item(MenuItemKind.kRadio, `${name}:${value}`, text,
                        {checked: value === current});
          }));
      const MINUTE_MS = 60 * 1000;
      const HOUR_MS = 60 * MINUTE_MS;
      const DAY_MS = 24 * HOUR_MS;
      items.push(
          item(MenuItemKind.kAction, 'lf-status', live.error ?
              liveFolderErrorLabel(live.error) :
              `Last fetch: ${timeAgo(live.lastFetchedMs)}`, {enabled: false}),
          action('lf-refresh', 'Refresh', () => sidebar.refreshLiveFolder(folder.id)),
          radio('lf-interval-menu', 'Fetch Interval', 'lf-interval', live.intervalMs, [
            ['15 minutes', 15 * MINUTE_MS],
            ['30 minutes', 30 * MINUTE_MS],
            ['1 hour', 1 * HOUR_MS],
            ['2 hours', 2 * HOUR_MS],
            ['4 hours', 4 * HOUR_MS],
            ['8 hours', 8 * HOUR_MS],
          ], ms => sidebar.updateLiveFolder(folder.id, null, ms, -1, -1)));
      if (live.type === 'rss') {
        items.push(
            separator(),
            action('lf-edit-url', 'Feed URL', () => editLiveFolderUrl('Feed URL', live.url,
                value => sidebar.updateLiveFolder(folder.id, value, -1, -1, -1))),
            radio('lf-limit-menu', 'Item Limit', 'lf-max-items', live.maxItems,
                [5, 10, 25, 50].map(limit => [`${limit} items`, limit] as const),
                limit => sidebar.updateLiveFolder(folder.id, null, -1, limit, -1)),
            radio('lf-range-menu', 'Time Range', 'lf-time-range', live.timeRangeMs, [
              ['All time', 0],
              ['Last hour', 1 * HOUR_MS],
              ['Last 6 hours', 6 * HOUR_MS],
              ['Last 12 hours', 12 * HOUR_MS],
              ['Last 24 hours', 24 * HOUR_MS],
              ['Last 3 days', 3 * DAY_MS],
            ], ms => sidebar.updateLiveFolder(folder.id, null, -1, -1, ms)));
      }
      items.push(separator());
    }
    items.push(
        action('folder-menu-rename', 'Rename Folder',
            () => editFolder('Rename Folder', folder.name,
                value => sidebar.renameFolder(folder.id, value))),
        action('folder-menu-unload', 'Unload All Tabs',
            () => sidebar.unloadFolder(folder.id)));
    if (!live && level < 4) {
      items.push(action('folder-menu-subfolder', 'New Subfolder',
          () => create([], folder.id)));
    }
    if (live) {
      items.push(separator(), action('folder-menu-delete', 'Delete Folder',
          () => sidebar.deleteFolder(folder.id)));
    }
  } else if (foldersAvailable) {
    const button = target.closest<HTMLElement>('[data-open=space-button]');
    const id = lockSupported ? button?.dataset['id'] ?? activeSpace : activeSpace;
    const space = spaces.find(entry => entry.id === id);
    if (!space) return;
    if (id === activeSpace) {
      items.push(
          action('space-rename', 'Rename Space', () => sidebar.openSpaceMenu(id)),
          action('space-color', 'Change Color…', () => {
            const header = root.querySelector<HTMLElement>('[data-open=space][active] [data-open=space-header]');
            const rect = header?.getBoundingClientRect();
            sidebar.openSpaceColorPicker(id, Math.round(rect?.right ?? 0), Math.round(rect?.top ?? 8));
          }, {enabled: !space.locked}));
    }
    if (lockSupported) {
      runs.set('space-lock-toggle', () => sidebar.toggleSpaceLock(id));
      const lock = [
        item(MenuItemKind.kAction, 'space-lock-note',
            'Hides this space until you confirm it’s you', {enabled: false}),
        item(MenuItemKind.kCheck, 'space-lock-toggle', 'Lock This Space',
            {enabled: !authPending, checked: space.lockEnabled}),
      ];
      if (canLock) {
        lock.push(action('space-lock-now', 'Lock Now', () => sidebar.lockSpacesNow()));
      }
      items.push(submenu('space-lock-menu', 'Lock Space', lock), separator());
    } else if (id === activeSpace) {
      items.push(separator());
    }
    if (id === activeSpace && !space.locked) {
      items.push(
          action('menu-new-folder', 'New Folder', () => create([], null)),
          submenu('menu-live-folder', 'New Live Folder', [
            action('menu-new-github-prs-live-folder', 'GitHub Pull Requests',
                () => void sidebar.createLiveFolder('github:pull-requests', '', 'GitHub Pull Requests')),
            action('menu-new-github-issues-live-folder', 'GitHub Issues',
                () => void sidebar.createLiveFolder('github:issues', '', 'GitHub Issues')),
            action('menu-new-rss-live-folder', 'RSS Feed…',
                () => editLiveFolderUrl('RSS Feed', '', value => {
                  void sidebar.createLiveFolder('rss', value, '');
                })),
          ]),
          separator(),
          action('unload-other-spaces', 'Unload All Other Spaces',
              () => sidebar.unloadOtherSpaces()));
    }
    if (id === activeSpace) {
      items.push(action('space-share', 'Share Space as File…', exportSpace,
          {enabled: !space.locked}));
    }
    items.push(
        action('import-space', 'Import Space…', () => importFile('space')),
        action('import-bookmarks', 'Import Bookmarks…', () => importFile('bookmarks')),
        action('import-arc', 'Import from Arc', () => importFile('arc')));
  } else {
    return;
  }
  // The window's overlay host exists by the time a menu opens.
  menus ??= ContextMenuHandler.getRemote();
  const {id} = await menus.showMenu(items, Math.round(x), Math.round(y));
  runs.get(id)?.();
}

const theme = matchMedia('(prefers-color-scheme: dark)');
function updateTheme() {
  document.documentElement.setAttribute('scheme', theme.matches ? 'dark' : 'light');
}
theme.addEventListener('change', updateTheme);
updateTheme();
sidebar.observe(page.$.bindNewPipeAndPassRemote());
