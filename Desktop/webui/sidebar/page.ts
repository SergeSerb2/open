import {PageSurfaceHandler, PageSurfacePageCallbackRouter} from './overlays.mojom-webui.js';
import {watchSurface} from './overlays/surface.js';

const handler = PageSurfaceHandler.getRemote();
const page = new PageSurfacePageCallbackRouter();
const progress = document.querySelector<HTMLElement>('#progress')!;
const preview = document.querySelector<HTMLElement>('section')!;
const header = document.querySelector<HTMLElement>('header')!;
const heading = document.querySelector<HTMLElement>('h1')!;
const body = document.querySelector<HTMLElement>('p')!;
const list = document.querySelector<HTMLElement>('ul')!;
const button = document.querySelector('button')!;
let mode: 'none' | 'share' | 'crash-hold' = 'none';

watchSurface(
    'section:not([data-kind="crash-hold"]), section[data-kind="crash-hold"] article',
    handler, page.update);
button.onclick = () => {
  button.disabled = true;
  if (mode === 'crash-hold') {
    handler.loadHeldTab();
  } else if (mode === 'share') {
    handler.acceptShare();
  }
};
page.update.addListener(model => {
  const {
    left, top, width, height, loading, longLoad,
    shareType, title, author, rows, failed, crashHold, canLoadHeld,
  } = model;
  Object.assign(document.body.style, {
    left: left + 'px', top: top + 'px', width: width + 'px', height: height + 'px',
  });
  document.body.style.setProperty('--page-top', top + 'px');
  progress.classList.toggle('loading', loading);
  progress.toggleAttribute('long-load', longLoad);
  const showShare = Boolean(shareType) && shareType !== 'split-view';
  const showCrashHold = !showShare && crashHold;
  mode = showShare ? 'share' : showCrashHold ? 'crash-hold' : 'none';
  preview.hidden = mode === 'none';
  if (preview.hidden) {
    delete preview.dataset['kind'];
    return;
  }
  if (mode === 'crash-hold') {
    preview.dataset['kind'] = 'crash-hold';
    header.hidden = true;
    header.textContent = '';
    heading.textContent = 'Your tabs are back';
    body.textContent =
        'Open closed twice right after it started, so no page has loaded yet. Click a tab to open it.';
    list.hidden = true;
    list.replaceChildren();
    button.textContent = 'Load this page';
    button.hidden = !canLoadHeld;
    button.disabled = !canLoadHeld;
    return;
  }
  delete preview.dataset['kind'];
  const type = shareType === 'space' ? 'Space' : 'Folder';
  header.hidden = false;
  header.textContent = 'Shared ' + type;
  heading.textContent = failed ? 'Unable to load this share' : title || 'Loading…';
  body.textContent = author ? 'Shared by ' + author : '';
  list.hidden = false;
  list.replaceChildren(...rows.map(row => {
    const item = document.createElement('li');
    item.style.paddingInlineStart = (row.depth * 18 + 8) + 'px';
    item.textContent = (row.folder ? '▾  ' : '') + row.label;
    item.classList.toggle('folder', row.folder);
    return item;
  }));
  button.hidden = false;
  button.textContent = 'Import ' + type;
  button.disabled = failed || !title;
});
handler.observe(page.$.bindNewPipeAndPassRemote());
