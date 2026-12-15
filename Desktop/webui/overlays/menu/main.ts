import {
  ContextMenuHandler,
  ContextMenuPageCallbackRouter,
  MenuItemKind,
} from '../../overlays.mojom-webui.js';
import type {ContextMenuItem} from '../../overlays.mojom-webui.js';

const theme = matchMedia('(prefers-color-scheme: dark)');
function updateTheme() {
  document.documentElement.setAttribute('scheme', theme.matches ? 'dark' : 'light');
}
theme.addEventListener('change', updateTheme);
updateTheme();

const kSvgNs = 'http://www.w3.org/2000/svg';
const handler = ContextMenuHandler.getRemote();
const page = new ContextMenuPageCallbackRouter();

const backdrop = document.createElement('div');
backdrop.dataset['open'] = 'menu-backdrop';
backdrop.addEventListener('mousedown', () => handler.dismiss());
backdrop.addEventListener('contextmenu', e => {
  e.preventDefault();
  handler.dismiss();
});

const rootMenu = document.createElement('div');
rootMenu.dataset['open'] = 'context-menu';
rootMenu.setAttribute('role', 'menu');

const subMenu = document.createElement('div');
subMenu.dataset['open'] = 'context-submenu';
subMenu.setAttribute('role', 'menu');

document.body.append(backdrop, rootMenu, subMenu);

function chevron(): SVGSVGElement {
  const svg = document.createElementNS(kSvgNs, 'svg');
  svg.dataset['open'] = 'menu-chevron';
  svg.setAttribute('viewBox', '0 0 12 12');
  svg.setAttribute('aria-hidden', 'true');
  const path = document.createElementNS(kSvgNs, 'path');
  path.setAttribute('d', 'M4.5 2.5L8 6L4.5 9.5');
  svg.append(path);
  return svg;
}

function reportSolidRects() {
  const rects = [rootMenu, subMenu]
      .filter(el => el.offsetWidth > 0 && el.offsetHeight > 0 &&
          (el === rootMenu || el.hasAttribute('open')))
      .map(el => {
        const r = el.getBoundingClientRect();
        return {x: r.x, y: r.y, width: r.width, height: r.height};
      });
  // Cover full viewport so outside clicks dismiss via the overlay.
  rects.push({x: 0, y: 0, width: innerWidth, height: innerHeight});
  handler.setSolidRects(rects);
}

let activeSubTrigger: HTMLElement|null = null;

function hideSubmenu() {
  subMenu.removeAttribute('open');
  subMenu.replaceChildren();
  if (activeSubTrigger) {
    activeSubTrigger.removeAttribute('submenu-open');
    activeSubTrigger = null;
  }
  reportSolidRects();
}

function populate(container: HTMLElement, items: readonly ContextMenuItem[], isRoot: boolean) {
  container.replaceChildren();
  for (const item of items) {
    if (item.kind === MenuItemKind.kSeparator) {
      const sep = document.createElement('div');
      sep.dataset['open'] = 'menu-separator';
      sep.setAttribute('role', 'separator');
      container.append(sep);
      continue;
    }
    const btn = document.createElement('button');
    btn.dataset['open'] = 'menu-item';
    btn.dataset['id'] = item.id;
    btn.setAttribute('role', 'menuitem');
    if (!item.enabled) {
      btn.setAttribute('disabled', '');
    }
    const label = document.createElement('span');
    label.dataset['open'] = 'menu-label';
    label.textContent = item.label;
    btn.append(label);

    if (item.badge) {
      const badge = document.createElement('span');
      badge.dataset['open'] = 'menu-badge';
      badge.textContent = item.badge;
      btn.append(badge);
    }

    if (item.kind === MenuItemKind.kSubmenu) {
      btn.setAttribute('aria-haspopup', 'menu');
      btn.append(chevron());
      if (isRoot) {
        btn.addEventListener('pointerenter', () => {
          if (!item.enabled) {
            hideSubmenu();
            return;
          }
          if (activeSubTrigger && activeSubTrigger !== btn) {
            activeSubTrigger.removeAttribute('submenu-open');
          }
          activeSubTrigger = btn;
          btn.setAttribute('submenu-open', '');
          populate(subMenu, item.children, false);
          subMenu.setAttribute('open', '');
          const rect = btn.getBoundingClientRect();
          const sw = subMenu.offsetWidth;
          const sh = subMenu.offsetHeight;
          const x = rect.right + sw <= innerWidth - 4 ? rect.right - 2 : Math.max(4, rect.left - sw + 2);
          const y = Math.max(4, Math.min(rect.top - 5, innerHeight - sh - 4));
          subMenu.style.left = x + 'px';
          subMenu.style.top = y + 'px';
          reportSolidRects();
        });
      }
    } else {
      if (isRoot) {
        btn.addEventListener('pointerenter', () => hideSubmenu());
      }
      btn.addEventListener('click', () => handler.runItem(item.id));
    }
    container.append(btn);
  }
}

document.addEventListener('keydown', e => {
  if (e.key === 'Escape') {
    e.preventDefault();
    handler.dismiss();
  }
});

page.update.addListener(model => {
  hideSubmenu();
  populate(rootMenu, model.items, true);
  const w = rootMenu.offsetWidth;
  const h = rootMenu.offsetHeight;
  const left = Math.max(4, Math.min(model.x, innerWidth - w - 4));
  const top = Math.max(4, Math.min(model.y, innerHeight - h - 4));
  rootMenu.style.left = left + 'px';
  rootMenu.style.top = top + 'px';
  reportSolidRects();
  requestAnimationFrame(() => handler.rendered());
});

handler.observe(page.$.bindNewPipeAndPassRemote());
