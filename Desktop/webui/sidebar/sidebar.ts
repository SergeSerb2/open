// Window-scoped Mojo adapter for the production sidebar.
import type {Item, Tab} from './model.js';
import {mountSidebar} from './render.js';
import type {Item as WireItem, Row, Space} from './sidebar.mojom-webui.js';
import {Kind, Sidebar, SidebarPageCallbackRouter} from './sidebar.mojom-webui.js';

const sidebar = Sidebar.getRemote();
const page = new SidebarPageCallbackRouter();
const root = document.querySelector('aside')!;
const menu = document.querySelector<HTMLElement>('#tab-menu')!;
const editor = document.querySelector<HTMLDialogElement>('#space-editor')!;
const name = editor.querySelector<HTMLInputElement>('[name=name]')!;
const icon = editor.querySelector<HTMLInputElement>('[name=icon]')!;
let editing: Space|null = null;
let spaces: Space[] = [];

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

const render = mountSidebar(root, {
  activate: (id, split) => split ? sidebar.toggleSplit(id) : sidebar.activate(id),
  close: id => sidebar.close(id),
  dropLink: async (id, url) => (await sidebar.dropLink(id, url)).accepted,
  newTab: () => sidebar.newTab(),
  closeUnpinned: () => sidebar.closeUnpinned(),
  resetPinnedTab: id => sidebar.resetPinnedTab(id),
  unloadTab: id => sidebar.unloadTab(id),
  toggleFolder: id => sidebar.toggleFolder(id),
  switchSpace: id => sidebar.switchSpace(id),
  openSpaceMenu: id => sidebar.openSpaceMenu(id),
  openLibrary: () => sidebar.openLibrary(),
  createNew: () => sidebar.createNew(),
});

// The Library drawer is a separate browser feature.
root.querySelector<HTMLButtonElement>('[data-open=library]')!.disabled = true;

page.showSidebar.addListener(model => {
  spaces = model.spaces;
  const focused = document.activeElement?.matches('[role=tab]');
  render({
    spaces,
    activeSpaceId: model.activeSpaceId,
    essentials: model.essentials.map(row),
    pinned: model.pinned.map(item),
    tabs: model.tabs.map(row),
  });
  if (focused) {
    root.querySelector<HTMLElement>('[aria-selected=true]')?.focus();
  }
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
root.addEventListener('dblclick', e => {
  if ((e.target as Element).matches('[data-open=space-name]')) {
    sidebar.openSpaceMenu(root.querySelector<HTMLElement>('[data-open=space]')!.dataset['id']!);
  }
});

root.addEventListener('contextmenu', e => {
  const tab = (e.target as Element).closest<HTMLElement>('[role=tab]');
  if (!tab) {
    return;
  }
  e.preventDefault();
  const id = tab.dataset['id']!;
  const pinned = tab.hasAttribute('pinned');
  const essential = tab.hasAttribute('essential');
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
  if (!essential) {
    action(pinned ? 'Unpin Tab' : 'Pin Tab',
           () => sidebar.setKind(id, pinned ? Kind.kNormal : Kind.kPinned));
    action('Add to Essentials', () => sidebar.setKind(id, Kind.kEssential));
    for (const space of spaces) {
      if (space.id !== root.querySelector<HTMLElement>('[data-open=space]')!.dataset['id']) {
        action('Move to ' + space.name, () => sidebar.move(id, space.id));
      }
    }
  } else {
    action('Remove from Essentials', () => sidebar.setKind(id, Kind.kNormal));
    action('Move to Pinned Tabs', () => sidebar.setKind(id, Kind.kPinned));
  }
  if (pinned) {
    action('Reset Pinned Tab', () => sidebar.resetPinnedTab(id));
  }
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
let hideLimit: number;
page.showSidebar.addListener(model => {
  if (model.splitLimit && limit.hidden) {
    limit.hidden = false;
    limit.textContent = 'Split View can show up to four tabs.';
    clearTimeout(hideLimit);
    hideLimit = window.setTimeout(() => limit.hidden = true, 3000);
  }
});
