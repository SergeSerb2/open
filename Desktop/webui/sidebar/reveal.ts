// Tells the browser when the page has a popup, an editor or a drag open, so
// Compact Mode keeps the sidebar in place. The browser owns the motion.
import type {SidebarRemote} from '../sidebar.mojom-webui.js';
import {SidebarHold} from '../sidebar.mojom-webui.js';

export function watchHolds(sidebar: SidebarRemote) {
  const holds = new Set<SidebarHold>();
  function hold(reason: SidebarHold, enabled: boolean) {
    if (holds.has(reason) === enabled) {
      return;
    }
    if (enabled) {
      holds.add(reason);
    } else {
      holds.delete(reason);
    }
    sidebar.setHold(reason, enabled);
  }
  const editing = () => hold(
      SidebarHold.kRenaming, !!document.querySelector('dialog[open], [renaming-tab]'));
  const editor = new MutationObserver(editing);
  editor.observe(document.documentElement, {attributes: true, attributeFilter: ['renaming-tab']});
  for (const dialog of document.querySelectorAll('dialog')) {
    editor.observe(dialog, {attributes: true, attributeFilter: ['open']});
  }
  document.addEventListener('toggle', () => hold(
      SidebarHold.kPopup, !!document.querySelector(':popover-open')), true);
  new MutationObserver(() => hold(
      SidebarHold.kDragging, document.documentElement.hasAttribute('dragging-tab')))
      .observe(document.documentElement, {attributes: true, attributeFilter: ['dragging-tab']});
  document.addEventListener('keydown', event => {
    if (event.key === 'Escape' && !document.querySelector('dialog[open], :popover-open')) {
      sidebar.dismiss();
    }
  });
}
