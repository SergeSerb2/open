import {SiteHandler} from '../../overlays.mojom-webui.js';

export const handler = SiteHandler.getRemote();

export function node<K extends keyof HTMLElementTagNameMap>(
    tag: K, className = '', text = '') {
  const el = document.createElement(tag);
  el.className = className;
  el.textContent = text;
  return el;
}

// Original 20-unit line icons. All chrome colors come from the control.
const paths = {
  share: 'M10 12V2M6 6l4-4 4 4M6 9H3v8h14V9h-3',
  screenshot: 'M2 6h4l2-3h4l2 3h4v11H2zM13 11a3 3 0 1 1-6 0 3 3 0 1 1 6 0',
  bookmark: 'M4.5 2.5h11v15L10 14l-5.5 3.5z',
  boost: 'M8 12 16 2q3 0 2 3L9 14M8 11c-5-1-3 5-6 6q8 2 8-4z',
  add: 'M10 4v12M4 10h12',
  shield: 'M10 2 3 4v6c0 4 4 7 7 8 3-1 7-4 7-8V4zM10 2v16',
  secure: 'M4 8h12v10H4zM6 8V6a4 4 0 0 1 8 0v2M10 12v2',
  warning: 'M10 2 1 17h18zM10 7v4m0 3v.2',
  reader: 'M10 5Q6 2 2 4v12q4-2 8 1 4-3 8-1V4q-4-2-8 1v12',
  actions: 'M3 10h.4m6.4 0h.4m6.4 0h.4',
  location: 'M10 18Q3 11 4 7a6 6 0 0 1 12 0q1 4-6 11M12 8a2 2 0 1 1-4 0 2 2 0 1 1 4 0',
  camera: 'M2 5h10v10H2zM12 9l6-3v8l-6-3',
  mic: 'M7 5a3 3 0 1 1 6 0v4a3 3 0 1 1-6 0zM4 9a6 6 0 0 0 12 0M10 15v3',
  close: 'M4 4l12 12M4 16 16 4',
  shuffle: 'M3 6h9v11H2V6h1M6 3l11 1-1 10M5 14h.3M9 9h.3',
  down: 'M4 8l6 6 6-6',
  magic: 'M11 4q0 7 6 7-6 0-6 6 0-6-6-6 6 0 6-7M5 2v5M2.5 4.5h5',
  invert: 'M7 13c0-2-3-2-3-6a6 6 0 0 1 12 0c0 4-3 4-3 6zM8 16h4m-3 2h2',
  controls: 'M2 5h3m4 0h9M2 10h9m4 0h3M2 15h4m4 0h8M9 5a2 2 0 1 1-4 0 2 2 0 1 1 4 0M15 10a2 2 0 1 1-4 0 2 2 0 1 1 4 0M10 15a2 2 0 1 1-4 0 2 2 0 1 1 4 0',
  disable: 'M18 10a8 8 0 1 1-16 0 8 8 0 1 1 16 0M4.5 15.5l11-11',
  zap: 'M11 1 3 11h6l-1 8 9-11h-7z',
  focus: 'M14 8a6 6 0 1 1-12 0 6 6 0 1 1 12 0M12 12l6 6',
  code: 'M7 3H5v5l-3 2 3 2v5h2M13 3h2v5l3 2-3 2v5h-2',
  picker: 'M3 2l14 8-6 1 4 6-3 1-4-6-4 4z',
  edit: 'M3 17l1-5L14 2l4 4L8 16zM11 5l4 4',
};
export type Icon = keyof typeof paths;
export function icon(name: Icon) {
  const ns = 'http://www.w3.org/2000/svg';
  const svg = document.createElementNS(ns, 'svg');
  svg.setAttribute('viewBox', '0 0 20 20');
  svg.setAttribute('aria-hidden', 'true');
  const path = document.createElementNS(ns, 'path');
  path.setAttribute('d', paths[name]);
  svg.append(path);
  return svg;
}

export function button(id: string, title: string, onClick: () => void,
                       glyph?: Icon, text = '') {
  const el = node('button', '', text);
  el.id = id;
  el.title = title;
  el.setAttribute('aria-label', title);
  el.onclick = onClick;
  if (glyph) {
    el.append(icon(glyph));
  }
  return el;
}

export function popup(anchor: HTMLElement, id: string) {
  const box = node('div', 'popup solid');
  box.id = id;
  box.popover = 'auto';
  document.body.append(box);
  box.addEventListener('toggle', () => {
    if (!box.matches(':popover-open')) {
      box.remove();
    }
  });
  box.showPopover();
  const rect = anchor.getBoundingClientRect();
  box.style.left = Math.max(8, Math.min(innerWidth - 205, rect.x)) + 'px';
  if (rect.bottom > innerHeight / 2) {
    box.style.bottom = innerHeight - rect.top + 4 + 'px';
  } else {
    box.style.top = rect.bottom + 4 + 'px';
  }
  return box;
}
