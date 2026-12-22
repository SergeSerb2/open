// The import step: the browsers on this computer, what was found, and the result.

import type {PanelHandlerRemote, PanelModel} from '../overlays.mojom-webui.js';
import {button, element} from '../overlays/elements.js';

export function importChoices(model: PanelModel, handler: PanelHandlerRemote, content: HTMLElement) {
  const groups = new Map<string, PanelModel['items']>();
  for (const item of model.items) {
    const profiles = groups.get(item.label) ?? [];
    profiles.push(item);
    groups.set(item.label, profiles);
  }
  for (const [label, profiles] of groups) {
    const group = element('div', '', 'source');
    const selected = profiles.find(item => item.selected);
    const option = button(label, () => handler.activate((selected ?? profiles[0]!).id), 'choice');
    option.dataset['source'] = label;
    option.dataset['id'] = 'source-' + label;
    option.ariaPressed = String(!!selected);
    option.disabled = model.busy;
    group.append(option);
    if (profiles.length > 1 && selected) {
      for (const item of profiles) {
        const profile = button(item.detail, () => handler.activate(item.id), 'profile');
        profile.ariaPressed = String(item.selected);
        profile.dataset['profile'] = item.detail;
        profile.dataset['id'] = 'profile-' + item.id;
        profile.disabled = model.busy;
        group.append(profile);
      }
    }
    content.append(group);
  }
  if (model.message || model.busy) {
    const status = element('p', model.busy ? 'Reading profiles…' : model.message, 'note');
    status.role = 'status';
    content.append(status);
  }
}

interface ImportCounts {
  spaces: number;
  folders: number;
  essentials: number;
  pins: number;
  tabs: number;
}

export interface ImportState {
  // The panel has only the import step.
  only: boolean;
  // The chosen profile has a review stage before the import.
  review: boolean;
  stage?: 'found'|'progress'|'result';
  sidebar?: ImportCounts&{on: boolean, older: boolean, splits: number, containers: number};
  bookmarks?: {on: boolean, count: number};
  history?: {on: boolean, count: number};
  percent?: number;
  added?: ImportCounts&{bookmarks: number, history: number};
  present?: number;
  failed?: string[];
  skipped?: Array<{what: string, count: number}>;
}

function counted(count: number, one: string, many = one + 's') {
  return count.toLocaleString() + ' ' + (count === 1 ? one : many);
}

function sidebarCounts(counts: ImportCounts) {
  return [
    counts.spaces && counted(counts.spaces, 'Space'),
    counts.essentials && counted(counts.essentials, 'Essential'),
    counts.pins && counted(counts.pins, 'pinned tab'),
    counts.folders && counted(counts.folders, 'folder'),
    counts.tabs && counted(counts.tabs, 'tab'),
  ].filter(text => typeof text === 'string');
}

export function importFound(state: ImportState, handler: PanelHandlerRemote, content: HTMLElement) {
  const part = (id: string, label: string, detail: string, on?: boolean) => {
    const row = button('', () => handler.activate(id), 'choice part');
    row.role = 'checkbox';
    row.ariaChecked = String(!!on);
    row.disabled = on === undefined;
    row.dataset['id'] = id;
    row.append(element('strong', label), element('span', detail));
    content.append(row);
  };
  const {sidebar, bookmarks, history} = state;
  const missing = 'Could not be read in this profile';
  part('sidebar', 'Sidebar', sidebar ? [
    ...sidebarCounts(sidebar),
    ...(sidebar.splits ? [counted(sidebar.splits, 'split view')] : []),
    ...(sidebar.containers ? [counted(sidebar.containers, 'container')] : []),
  ].join(', ') || 'Nothing to import' : missing, sidebar?.on);
  part('bookmarks', 'Bookmarks', bookmarks ? counted(bookmarks.count, 'bookmark') : missing,
       bookmarks?.on);
  part('history', 'History',
       history ? counted(history.count, 'page') + ' from the last 90 days' : missing, history?.on);
  if (sidebar?.older) {
    content.append(element('p', 'The newest sidebar file is damaged. This is an older copy.', 'note'));
  }
  content.append(element(
      'p', 'Passwords, cookies and extensions stay in the other browser. ' +
          'What is already in Open does not change.', 'note'));
}

export function importProgress(state: ImportState, content: HTMLElement) {
  const bar = element('progress');
  bar.max = 100;
  bar.value = state.percent ?? 0;
  bar.ariaLabel = 'Import progress';
  content.append(bar, element('p', 'Importing… ' + bar.value + '%', 'note'));
}

export function importResult(state: ImportState, content: HTMLElement) {
  const list = (title: string, rows: string[]) => {
    if (rows.length) {
      const items = element('ul');
      items.append(...rows.map(row => element('li', row)));
      content.append(element('h2', title), items);
    }
  };
  const added = state.added!;
  const rows = [
    ...sidebarCounts(added),
    ...(added.bookmarks ? [counted(added.bookmarks, 'bookmark')] : []),
    ...(added.history ? [counted(added.history, 'page') + ' in History'] : []),
  ];
  list('Imported', rows.length ? rows : ['Nothing new']);
  const names: Record<string, string> = {
    sidebar: 'The sidebar was not imported. Nothing in it changed.',
    bookmarks: 'The bookmarks were not imported.',
    history: 'The history was not imported.',
  };
  list('Did not work', (state.failed ?? []).map(part => names[part]!));
  list('Skipped', [
    ...(state.present ? [counted(state.present, 'item') + ' already in Open'] : []),
    ...(state.skipped ?? []).map(({what, count}) => what + ': ' + count.toLocaleString()),
  ]);
  list('Not imported', [
    'Passwords: export them to a file in the other browser, import the file in Open’s ' +
        'password manager, then delete the file.',
    'Cookies: sign in to your sites again.',
    'Extensions: install them again from the Chrome Web Store.',
  ]);
}
