import {ResultKind, SearchMode, UrlbarHandler, UrlbarPageCallbackRouter} from '../../overlays.mojom-webui.js';
import {watchSurface} from '../surface.js';
import {mountUrlbar} from './render.js';
import type {UrlbarResultKind} from './model.js';

const kinds: Record<ResultKind, UrlbarResultKind> = {
  [ResultKind.kHistory]: 'history',
  [ResultKind.kBookmark]: 'bookmark',
  [ResultKind.kSearch]: 'search',
  [ResultKind.kSwitchTab]: 'switch-tab',
  [ResultKind.kAction]: 'action',
  [ResultKind.kSpace]: 'space',
  [ResultKind.kTopSite]: 'top-site',
  [ResultKind.kExtension]: 'extension',
};
const handler = UrlbarHandler.getRemote();
const page = new UrlbarPageCallbackRouter();
const render = mountUrlbar(document.body, {
  pickResult: id => handler.pickResult(id),
  selectResult: index => handler.selectResult(index),
  focusField: (start, end) => handler.focusField(start, end),
  clearSearchMode: () => handler.clearSearchMode(),
  dismiss: () => handler.dismiss(),
});
watchSurface('[data-open=urlbar]', handler);
page.update.addListener(model => {
  render({
    open: true, floating: true, newtab: model.newtab, value: model.value,
    placeholder: 'Search or enter address', selection: model,
    searchMode: model.mode === SearchMode.kCommands ? {kind: 'actions', label: 'Actions'} :
        model.mode === SearchMode.kSpaces ? {kind: 'spaces', label: 'Spaces'} : null,
    results: model.results.map(row => ({
      ...row, kind: kinds[row.kind],
      actionLabel: row.kind === ResultKind.kSwitchTab ? 'Switch to Tab' : null,
      glyph: row.kind === ResultKind.kSpace ? 'forward' :
          row.kind === ResultKind.kAction ? (row.id === 'close-tab' ? 'close' : 'sparkle') : null,
      badge: row.badge ? {text: row.badge, icon: row.icon, accentColor: null} : null,
    })),
    notification: null, acrylic: false,
  });
});
handler.observe(page.$.bindNewPipeAndPassRemote());
