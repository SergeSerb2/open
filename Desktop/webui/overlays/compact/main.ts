import type {SidebarActions, SidebarModel} from '../../sidebar/model.js';
import {CompactOverlayHandler, CompactOverlayPageCallbackRouter, Hold} from '../../overlays.mojom-webui.js';
import {watchSurface} from '../surface.js';
import {mountCompactOverlay} from './render.js';
import type {CompactHoldReason, CompactSide} from './model.js';

const holds: Record<Hold, CompactHoldReason> = {
  [Hold.kHover]: 'hover', [Hold.kUserShow]: 'user-show', [Hold.kPopup]: 'popup',
  [Hold.kFlash]: 'flash', [Hold.kRenaming]: 'renaming', [Hold.kDragging]: 'dragging',
  [Hold.kEmptyTab]: 'empty-tab',
};

export function mountDrawer(root: HTMLElement, sidebar: SidebarActions) {
  const handler = CompactOverlayHandler.getRemote();
  const page = new CompactOverlayPageCallbackRouter();
  const host = document.createElement('div');
  document.body.append(host);
  const drawer = mountCompactOverlay(host, {
    sidebar, setHovered: value => handler.setHovered(value),
    toggleHeld: () => handler.toggleHeld(), dismiss: () => handler.dismiss(),
  }, root);
  const panel = host.querySelector<HTMLElement>('[data-open=compact-drawer]')!;
  const solids =
      '[data-open=compact-drawer]:not([single-toolbar]) [data-open=compact-card], ' +
      '[data-open=compact-drawer][single-toolbar] [data-open=compact-sidebar-slot], ' +
      'dialog[open], :popover-open';
  watchSurface(solids, handler);
  const editor = new MutationObserver(() =>
    handler.setHold(Hold.kRenaming, !!document.querySelector('dialog[open], [renaming-tab]')));
  editor.observe(document.documentElement, {attributes: true, attributeFilter: ['renaming-tab']});
  for (const dialog of document.querySelectorAll('dialog')) {
    editor.observe(dialog, {attributes: true, attributeFilter: ['open']});
  }
  document.addEventListener('toggle', () => handler.setHold(
      Hold.kPopup, !!document.querySelector(':popover-open')), true);
  document.addEventListener('dragstart', () => handler.setHold(Hold.kDragging, true));
  document.addEventListener('dragend', () => handler.setHold(Hold.kDragging, false));
  document.addEventListener('keydown', event => {
    if (event.key === 'Escape' && !document.querySelector('dialog[open], :popover-open')) {
      handler.dismiss();
    }
  });

  let update: ((model: SidebarModel) => void)|undefined;
  let snapshot: SidebarModel|undefined;
  let first = true;
  page.update.addListener(state => {
    const holdReasons = state.holds.map(reason => holds[reason]);
    const side: CompactSide = state.right ? 'right' : 'left';
    update = model => {
      const values = {
        enabled: true, side, width: state.width, collapsed: state.collapsed,
        holdReasons, acrylic: false, noPadding: false,
        singleToolbar: state.singleToolbar, keepHoverMs: 150, sidebar: model,
      };
      if (first) {
        first = false;
        drawer.render({...values, held: false, revealed: false});
        void panel.offsetWidth;
      }
      drawer.render({...values, held: state.holds.includes(Hold.kUserShow),
                     revealed: state.holds.length > 0});
    };
    if (snapshot) {
      update(snapshot);
    }
    if (!state.holds.length) {
      Promise.allSettled(panel.getAnimations().map(a => a.finished)).then(() => handler.hidden());
    }
  });
  handler.observe(page.$.bindNewPipeAndPassRemote());
  return (model: SidebarModel) => {
    snapshot = model;
    update?.(model);
  };
}
