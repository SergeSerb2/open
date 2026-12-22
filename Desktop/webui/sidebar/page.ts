import {PageSurfaceHandler, PageSurfacePageCallbackRouter} from './overlays.mojom-webui.js';
import {watchSurface} from './overlays/surface.js';

const handler = PageSurfaceHandler.getRemote();
const page = new PageSurfacePageCallbackRouter();
const progress = document.querySelector<HTMLElement>('#progress')!;
const preview = document.querySelector('section')!;
const button = document.querySelector('button')!;
watchSurface('section', handler, page.update);
button.onclick = () => {
  button.disabled = true;
  handler.acceptShare();
};
page.update.addListener(model => {
  const {left, top, width, height, loading, longLoad, shareType, title, author, rows, failed} = model;
  Object.assign(document.body.style, {
    left: left + 'px', top: top + 'px', width: width + 'px', height: height + 'px',
  });
  progress.classList.toggle('loading', loading);
  progress.toggleAttribute('long-load', longLoad);
  preview.hidden = !shareType || shareType === 'split-view';
  if (preview.hidden) {
    return;
  }
  const type = shareType === 'space' ? 'Space' : 'Folder';
  document.querySelector('header')!.textContent = 'Shared ' + type;
  document.querySelector('h1')!.textContent =
      failed ? 'Unable to load this share' : title || 'Loading…';
  document.querySelector('p')!.textContent = author ? 'Shared by ' + author : '';
  document.querySelector('ul')!.replaceChildren(...rows.map(row => {
    const item = document.createElement('li');
    item.style.paddingInlineStart = (row.depth * 18 + 8) + 'px';
    item.textContent = (row.folder ? '▾  ' : '') + row.label;
    item.classList.toggle('folder', row.folder);
    return item;
  }));
  button.textContent = 'Import ' + type;
  button.disabled = failed || !title;
});
handler.observe(page.$.bindNewPipeAndPassRemote());
