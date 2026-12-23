// Command bar: the words and glyph names that a browser model stands for.

import {ResultKind, SearchMode} from '../../overlays.mojom-webui.js';
import type {UrlbarModel, UrlbarResult} from '../../overlays.mojom-webui.js';
import type {Glyph} from './render.js';

export const kKindNames: Record<ResultKind, string> = {
  [ResultKind.kHistory]: 'history',
  [ResultKind.kBookmark]: 'bookmark',
  [ResultKind.kSearch]: 'search',
  [ResultKind.kPage]: 'page',
  [ResultKind.kSwitchTab]: 'switch-tab',
  [ResultKind.kSwitchSplit]: 'switch-split',
  [ResultKind.kAction]: 'action',
  [ResultKind.kSpace]: 'space',
  [ResultKind.kExtension]: 'extension',
  [ResultKind.kFolder]: 'folder',
  [ResultKind.kSearchWord]: 'search-word',
};

const kKindGlyphs: Record<ResultKind, Glyph|'page'> = {
  [ResultKind.kHistory]: 'page',
  [ResultKind.kBookmark]: 'star',
  [ResultKind.kSearch]: 'search',
  [ResultKind.kPage]: 'page',
  [ResultKind.kSwitchTab]: 'page',
  [ResultKind.kSwitchSplit]: 'split',
  [ResultKind.kAction]: 'command',
  [ResultKind.kSpace]: 'command',
  [ResultKind.kExtension]: 'puzzle',
  [ResultKind.kFolder]: 'folder',
  [ResultKind.kSearchWord]: 'search',
};

// Glyphs of actions and search words, by the id that the browser sends.
const kIdGlyphs: Record<string, Glyph> = {
  'compact-mode-toggle': 'sidebar',
  'tabs-right': 'sidebar',
  'theme-picker': 'drop',
  'change-space-color': 'drop',
  'library': 'library',
  'new-split-view': 'split',
  'split-view-swap-next': 'split',
  'split-view-swap-previous': 'split',
  'expand-view': 'expand',
  'expand-folders': 'expand',
  'collapse-folders': 'collapse',
  'new-space': 'plus',
  'new-folder': 'folder',
  'copy-url': 'link',
  'key_preferences': 'sliders',
  'key_privatebrowsing': 'glasses',
  'key_newNavigator': 'window',
  'blank-window': 'window',
  'little-window': 'window',
  'pin-tab': 'pin',
  'unpin-tab': 'pin',
  'pinned-tab-reset-shortcut': 'undo',
  'space-routing': 'route',
  'new-boost': 'brush',
  'space-forward': 'right',
  'space-backward': 'left',
  'next-tab': 'right',
  'previous-tab': 'left',
  'close-tab': 'close',
  'key_restoreLastClosedTabOrWindowOrSession': 'undo',
  'duplicate-tab': 'copy',
  'key_reload': 'reload',
  'reload-no-cache': 'reload',
  'reset-zoom': 'search',
  'screenshot': 'camera',
  'add-essential': 'star',
  'remove-essential': 'star',
  'bookmark-page': 'star',
  'key_find': 'search',
  'key_openAddons': 'puzzle',
  'appearance-system': 'contrast',
  'appearance-light': 'sun',
  'appearance-dark': 'moon',
  'printKb': 'printer',
  'mute-site': 'speaker',
  'passwords': 'key',
  'clear-data': 'trash',
  'dev-tools': 'code',
  'view-source': 'code',
  '@tabs': 'tab',
  '@history': 'clock',
  '@bookmarks': 'star',
};

export function glyphFor(row: UrlbarResult): Glyph|'page' {
  return kIdGlyphs[row.id] ?? kKindGlyphs[row.kind];
}

interface ModeText {
  label: string;
  glyph: Glyph;
  placeholder: string;
  // Shown in place of the results when nothing matches.
  none: string;
}

export function modeText(model: UrlbarModel): ModeText|null {
  switch (model.mode) {
    case SearchMode.kNone:
      return null;
    case SearchMode.kCommands:
      return {label: 'Commands', glyph: 'command', placeholder: 'Search commands',
              none: 'No command matches'};
    case SearchMode.kTabs:
      return {label: 'Tabs', glyph: 'tab', placeholder: 'Search open tabs',
              none: 'No open tab matches'};
    case SearchMode.kHistory:
      return {label: 'History', glyph: 'clock', placeholder: 'Search history',
              none: 'Nothing in your history matches'};
    case SearchMode.kBookmarks:
      return {label: 'Bookmarks', glyph: 'star', placeholder: 'Search bookmarks',
              none: 'No bookmark matches'};
    case SearchMode.kSite:
      return {label: model.site, glyph: 'puzzle', placeholder: `Search ${model.site}`,
              none: ''};
  }
}

// One quiet line under the input, or null when the results speak for themselves.
export function statusText(model: UrlbarModel, online: boolean): {glyph: Glyph, text: string}|null {
  if (!online) {
    return {glyph: 'offline',
            text: 'You’re offline. Open tabs, history and bookmarks still work.'};
  }
  if (model.results.length > 0) {
    return null;
  }
  const mode = modeText(model);
  if (mode) {
    // Without text, only the tab list can be empty. Elsewhere the placeholder
    // already says what to type.
    const text = model.value ? mode.none :
        model.mode === SearchMode.kTabs ? 'No other tabs are open' : '';
    return text ? {glyph: mode.glyph, text} : null;
  }
  return model.value ? null : {
    glyph: 'command',
    text: 'Type an address or a search. Press Tab for commands.',
  };
}
