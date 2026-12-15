// Window-scoped Mojo adapter for the production sidebar.
import {Calendar} from './calendar.js';
import {mountDrawer} from '../overlays/compact/main.js';
import type {Folder, Item, SidebarActions, Tab} from './model.js';
import {mountSidebar} from './render.js';
import type {Item as WireItem, Row, Space} from '../sidebar.mojom-webui.js';
import {Kind, Sidebar, SidebarPageCallbackRouter} from '../sidebar.mojom-webui.js';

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
let folders: Array<{folder: Folder, level: number}> = [];

const folderEditor = document.querySelector<HTMLDialogElement>('#folder-editor')!;
const folderName = folderEditor.querySelector<HTMLInputElement>('[name=name]')!;
let saveFolder: (value: string) => void;

function editFolder(title: string, value: string, save: (value: string) => void) {
  folderEditor.setAttribute('aria-label', title);
  folderEditor.returnValue = '';
  folderName.value = value;
  saveFolder = save;
  folderEditor.showModal();
  folderName.select();
}

folderEditor.addEventListener('close', () => {
  if (folderEditor.returnValue === 'save') {
    saveFolder(folderName.value.trim());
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
  return {...folder, kind: 'folder', items: folder.items.map(item)};
}

const actions: SidebarActions = {
  activate: (id, split) => split ? sidebar.toggleSplit(id) : sidebar.activate(id),
  close: id => sidebar.close(id),
  dropLink: async (id, url) => (await sidebar.dropLink(id, url)).accepted,
  newTab: () => sidebar.newTab(),
  closeUnpinned: () => sidebar.closeUnpinned(),
  resetPinnedTab: id => sidebar.resetPinnedTab(id),
  unloadTab: id => sidebar.unloadTab(id),
  toggleFolder: id => sidebar.toggleFolder(id),
  unloadFolder: id => sidebar.unloadFolder(id),
  switchSpace: id => sidebar.switchSpace(id),
  openSpaceMenu: id => sidebar.openSpaceMenu(id),
  openLibrary: () => sidebar.openLibrary(),
  createNew: () => sidebar.createNew(),
};
const render = location.hash === '#compact' ?
    mountDrawer(root, actions) : mountSidebar(root, actions);

const library = document.createElement('nav');
library.setAttribute('aria-label', 'Library');
library.id = 'library';
library.hidden = true;
root.after(library);

function libraryButton(label: string, run: () => void) {
  const button = document.createElement('button');
  button.textContent = label;
  button.onclick = run;
  library.append(button);
}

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

page.showSidebar.addListener(model => {
  canRename = model.canRename;
  calendarTabs = model.calendarTabs;
  pills = model.calendarPills;
  calendarAnchor = model.calendarAnchor;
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
    activeSpaceId: model.activeSpaceId,
    essentials: model.essentials.map(row),
    pinned,
    tabs: model.tabs.map(row),
  });
  updatePanel(model.calendarPrompt);
  calendar.update(model.calendarContexts, pills, calendarAnchor);
  library.hidden = !model.libraryOpen;
  if (model.libraryOpen) {
    library.replaceChildren();
    libraryButton('Close Library', actions.openLibrary);
    libraryButton('Downloads', () => sidebar.openLibraryPage(false));
    libraryButton('History', () => sidebar.openLibraryPage(true));
    if (model.foldersAvailable) {
      for (const space of spaces) {
        libraryButton(space.name, () => {
          actions.openLibrary();
          actions.switchSpace(space.id);
        });
      }
    }
  }
  if (model.revision) {
    sidebar.rendered(model.revision);
  }
  if (focused) {
    root.querySelector<HTMLElement>('[aria-selected=true]')?.focus();
  }
});
page.getRowBounds.addListener(() => {
  const rows = Array.from(root.querySelectorAll<HTMLElement>(
      '[data-open=tab], [data-open=folder-label], [data-open=space-switcher]'), element => {
    const folder = element.closest<HTMLElement>('[data-open=folder]');
    const id = element.matches('[data-open=tab]')
      ? 'tab:' + element.dataset['id']
      : element.matches('[data-open=space-switcher]')
        ? 'space_switcher'
        : 'folder:' + folder!.dataset['id'];
    const {x, y, width, height} = element.getBoundingClientRect();
    return {id, x, y, width, height, visible: !!width && !!height && element.checkVisibility()};
  });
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
  if (!(e.target as Element).closest('[role=tab], #tab-menu, [data-open=new-tab]')) {
    sidebar.dismissUrlbar();
  }
});
root.addEventListener('dblclick', e => {
  const label = (e.target as Element).closest('[data-open=tab-label-container]');
  if (label) {
    editTab(label.closest<HTMLElement>('[role=tab]')!.dataset['id']!);
  }
  if ((e.target as Element).matches('[data-open=space-name]')) {
    sidebar.openSpaceMenu(root.querySelector<HTMLElement>('[data-open=space]')!.dataset['id']!);
  }
});

root.addEventListener('contextmenu', e => {
  const target = e.target as Element;
  const tab = target.closest<HTMLElement>('[role=tab]');
  const folderId = target.closest('[data-open=folder-label]')
    ?.closest<HTMLElement>('[data-open=folder]')?.dataset['id'];
  menu.replaceChildren();
  function action(label: string, run: () => void) {
    const button = document.createElement('button');
    button.textContent = label;
    button.onclick = () => {
      menu.hidePopover();
      run();
    };
    menu.append(button);
  }
  function create(tabs: string[], parent: string|null) {
    const label = parent ? 'New Subfolder' : 'New Folder';
    editFolder(label, parent ? 'Subfolder' : label,
        value => sidebar.createFolder(tabs, value, parent));
  }
  if (tab) {
    const id = tab.dataset['id']!;
    const pinned = tab.hasAttribute('pinned');
    if (canRename && !tab.hasAttribute('essential')) {
      action('Rename Tab', () => editTab(id));
    }
    if (calendarTabs.includes(id) && tab.hasAttribute('essential')) {
      const enabled = pills.includes(id);
      action(enabled ? 'Hide Countdown' : 'Show Countdown', () => sidebar.setPill(id, !enabled));
    }
    if (tab.hasAttribute('essential')) {
      action('Remove from Essentials', () => sidebar.setKind(id, Kind.kNormal));
      action('Move to Pinned Tabs', () => sidebar.setKind(id, Kind.kPinned));
    } else {
      action(pinned ? 'Unpin Tab' : 'Pin Tab',
             () => sidebar.setKind(id, pinned ? Kind.kNormal : Kind.kPinned));
      action('Add to Essentials', () => sidebar.setKind(id, Kind.kEssential));
      for (const space of spaces) {
        if (space.id !== root.querySelector<HTMLElement>('[data-open=space]')!.dataset['id']) {
          action('Move to ' + space.name, () => sidebar.move(id, space.id));
        }
      }
      if (foldersAvailable) {
        const selected = tab.hasAttribute('multiselected') ?
          Array.from(root.querySelectorAll<HTMLElement>('[role=tab][multiselected]')) : [tab];
        if (selected.every(row => !row.hasAttribute('essential') && !row.closest('[data-open=split]'))) {
          action('New Folder from Tabs', () => create(selected.map(row => row.dataset['id']!), null));
        }
        const currentFolder = folders.find(({folder}) =>
          folder.items.some(child => child.kind === 'tab' && child.id === id))?.folder;
        for (const {folder} of folders) {
          if (folder !== currentFolder) {
            action('Move to Folder: ' + folder.name,
                () => sidebar.moveToFolder(id, folder.id));
          }
        }
        if (currentFolder) {
          action('Remove from Folder', () => sidebar.moveToFolder(id, null));
        }
      }
    }
    if (pinned) {
      action('Reset Pinned Tab', () => sidebar.resetPinnedTab(id));
    }
  } else if (folderId) {
    const {folder, level} = folders.find(entry => entry.folder.id === folderId)!;
    action('Rename Folder', () => editFolder('Rename Folder', folder.name,
        value => sidebar.renameFolder(folder.id, value)));
    action('Unload All Tabs', () => sidebar.unloadFolder(folder.id));
    if (level < 4) {
      action('New Subfolder', () => create([], folder.id));
    }
  } else if (foldersAvailable) {
    action('New Folder', () => create([], null));
    action('Unload All Other Spaces', () => sidebar.unloadOtherSpaces());
    action('Share Space as File…', exportSpace);
    action('Import Space…', () => importFile('space'));
    action('Import Bookmarks…', () => importFile('bookmarks'));
    action('Import from Arc', () => importFile('arc'));
  } else {
    return;
  }
  e.preventDefault();
  menu.showPopover();
  menu.style.left = Math.min(e.clientX, innerWidth - menu.offsetWidth) + 'px';
  menu.style.top = Math.min(e.clientY, innerHeight - menu.offsetHeight) + 'px';
});

const theme = matchMedia('(prefers-color-scheme: dark)');
function updateTheme() {
  document.documentElement.setAttribute('scheme', theme.matches ? 'dark' : 'light');
}
theme.addEventListener('change', updateTheme);
updateTheme();
sidebar.observe(page.$.bindNewPipeAndPassRemote());

const limit = document.createElement('div');
limit.setAttribute('role', 'status');
limit.dataset['open'] = 'split-limit';
limit.hidden = true;
root.append(limit);
limit.textContent = 'Split View can show up to four tabs.';
page.showSidebar.addListener(model => limit.hidden = !model.splitLimit);
