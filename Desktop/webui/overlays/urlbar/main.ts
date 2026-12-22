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
  [ResultKind.kFolder]: 'folder',
};
const theme = matchMedia('(prefers-color-scheme: dark)');
function updateTheme() {
  document.documentElement.setAttribute('scheme', theme.matches ? 'dark' : 'light');
}
theme.addEventListener('change', updateTheme);
updateTheme();

const handler = UrlbarHandler.getRemote();
const page = new UrlbarPageCallbackRouter();
const render = mountUrlbar(document.body, {
  pickResult: id => handler.pickResult(id),
  selectResult: (id: string) => handler.selectResult(id),
  focusField: (start, end) => handler.focusField(start, end),
  clearSearchMode: () => handler.clearSearchMode(),
  dismiss: () => handler.dismiss(),
  clickNotificationButton: id => {
    const [revision, index] = id.split('/').map(Number);
    handler.clickNotification(revision!, index!);
  },
});
// The read-only input receives pointer selections. The native editor keeps
// keyboard focus, so Blink cannot paint its caret or active selection for us.
const input = document.querySelector<HTMLInputElement>('[data-open=urlbar-input]')!;
input.addEventListener('contextmenu', event => {
  event.preventDefault();
  handler.focusField(input.selectionStart!, input.selectionEnd!);
  handler.showEditMenu(Math.round(event.clientX), Math.round(event.clientY));
});
const bar = document.querySelector<HTMLElement>('[data-open=urlbar]')!;
const spaces = document.createElement('button');
spaces.dataset['open'] = 'urlbar-spaces';
spaces.textContent = 'Spaces';
spaces.hidden = true;
spaces.addEventListener('click', () => handler.searchSpaces());
bar.querySelector('[data-open=urlbar-notification]')!.before(spaces);
const field = document.createElement('div');
field.dataset['open'] = 'urlbar-field';
const overlay = document.createElement('span');
overlay.setAttribute('aria-hidden', 'true');
const prefix = document.createTextNode('');
const selection = document.createElement('span');
overlay.append(prefix, selection);
input.replaceWith(field);
field.append(input, overlay);
watchSurface('[data-open=urlbar]', handler, page.update);
page.update.addListener(model => {
  spaces.hidden = !model.showSpaces || model.mode !== SearchMode.kNone;
  bar.toggleAttribute('single-toolbar', model.singleToolbar);
  if (model.anchor) {
    const {x, y, width} = model.anchor;
    bar.style.setProperty('--anchor-left', x + 'px');
    bar.style.setProperty('--anchor-top', y + 'px');
    bar.style.setProperty('--anchor-width', width + 'px');
  }
  render({
    open: true, floating: !model.anchor, newtab: model.newtab, value: model.value,
    placeholder: 'Search or enter address', selection: model,
    searchMode: model.mode === SearchMode.kCommands ? {kind: 'actions', label: 'Actions'} :
        model.mode === SearchMode.kSpaces ? {kind: 'spaces', label: 'Spaces'} : null,
    results: model.results.map(row => ({
      ...row, kind: kinds[row.kind],
      url: row.kind === ResultKind.kSearch || row.title === row.url ? null : row.url,
      actionLabel: row.kind === ResultKind.kSwitchTab ? 'Switch to Tab' : null,
      glyph: row.kind === ResultKind.kFolder ? 'folder' :
          row.kind === ResultKind.kSpace ? 'forward' :
          row.kind === ResultKind.kAction ? (row.id === 'close-tab' ? 'close' : 'sparkle') : null,
      badge: row.badge ? {text: row.badge, icon: row.icon, accentColor: null} : null,
    })),
    notification: model.notification && {
      title: model.notification.title,
      description: model.notification.description,
      buttons: model.notification.buttons.map((label, index) => ({
        id: `${model.notification!.revision}/${index}`, label,
      })),
    },
    acrylic: model.acrylic,
  });
  prefix.data = model.value.slice(0, model.start);
  selection.textContent = model.value.slice(model.start, model.end);
  // Keep the end of a long URL in view as the native selection moves.
  const end = selection.offsetLeft + selection.offsetWidth;
  input.scrollLeft = Math.max(0, end - input.clientWidth + 1);
  overlay.scrollLeft = input.scrollLeft;
});
handler.observe(page.$.bindNewPipeAndPassRemote());
