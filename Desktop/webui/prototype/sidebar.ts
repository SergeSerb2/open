import type {Row} from './sidebar.mojom-webui.js';
import {Sidebar, SidebarPageCallbackRouter} from './sidebar.mojom-webui.js';

const tabs = document.querySelector<HTMLElement>('[role=tablist]')!;
const sidebar = Sidebar.getRemote();
const page = new SidebarPageCallbackRouter();

function createRow(id: string): HTMLButtonElement {
  const button = document.createElement('button');
  button.role = 'tab';
  button.dataset['id'] = id;
  button.addEventListener('click', () => sidebar.activate(id));
  button.addEventListener('auxclick', e => {
    if (e.button === 1) {
      e.preventDefault();
      sidebar.close(id);
    }
  });
  button.addEventListener('dragover', e => {
    if (e.dataTransfer!.types.includes('text/uri-list') ||
        e.dataTransfer!.types.includes('text/plain')) {
      e.preventDefault();
      e.dataTransfer!.dropEffect = 'copy';
    }
  });
  button.addEventListener('drop', async e => {
    e.preventDefault();
    const data = e.dataTransfer!;
    const link = data.types.includes('text/uri-list') ?
        data.getData('URL') : data.getData('text/plain').trim();
    const {accepted} = await sidebar.dropLink(id, link);
    if (!accepted) {
      console.error('Dropped URL or tab is invalid');
    }
  });
  return button;
}

function focusSelected() {
  tabs.querySelector<HTMLButtonElement>('[aria-selected=true]')!.focus();
}

// Preserve the nodes under the pointer and keyboard as titles and selection
// change. The DOM is a projection of the service's ordered snapshot.
page.showTabs.addListener((rows: Row[]) => {
  const focused = tabs.contains(document.activeElement);
  const existing = new Map(Array.from(
      tabs.querySelectorAll('button'), button => [button.dataset['id']!, button]));
  let next = tabs.firstElementChild;
  for (const {id, name, active} of rows) {
    const button = existing.get(id) ?? createRow(id);
    existing.delete(id);
    button.textContent = name;
    button.ariaSelected = String(active);
    button.tabIndex = active ? 0 : -1;
    if (button !== next) {
      tabs.insertBefore(button, next);
    }
    next = button.nextElementSibling;
  }
  existing.forEach(button => button.remove());
  if (focused && rows.some(row => row.active)) {
    focusSelected();
  }
});

window.addEventListener('focus', () => {
  if (document.activeElement === document.body &&
      tabs.querySelector('[aria-selected=true]')) {
    focusSelected();
  }
});
sidebar.observe(page.$.bindNewPipeAndPassRemote());
