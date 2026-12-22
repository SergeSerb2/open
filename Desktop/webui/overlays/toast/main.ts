import {ToastHandler, ToastPageCallbackRouter, ToastPhase} from '../../overlays.mojom-webui.js';
import {watchSurface} from '../surface.js';
import {mountToasts} from './render.js';
import type {ToastItem} from './model.js';

const theme = matchMedia('(prefers-color-scheme: dark)');
function updateTheme() {
  document.documentElement.setAttribute('scheme', theme.matches ? 'dark' : 'light');
}
theme.addEventListener('change', updateTheme);
updateTheme();

const handler = ToastHandler.getRemote();
const page = new ToastPageCallbackRouter();
const render = mountToasts(document.body, {
  setHovered: (id, value) => handler.setHovered(id, value),
  dismissComplete: (id, revision) => handler.dismissComplete(id, revision),
  clickButton: id => handler.runAction(id),
});
watchSurface('[data-open=toast]', handler, page.update);
page.update.addListener(toasts => {
  const items: ToastItem[] = toasts.map(item => ({
    ...item, description: null,
    button: item.action ? {id: 'action', label: item.action, icon: 'undo'} : null,
    phase: item.phase === ToastPhase.kExiting ? 'exiting' :
        item.phase === ToastPhase.kReusing ? 'reusing' : 'entering',
    segments: item.segments.map(s => s.text !== undefined ?
        {kind: 'text', text: s.text} : {kind: 'shortcut', keys: s.shortcut!}),
  }));
  render({side: 'right', toasts: items});
});
handler.observe(page.$.bindNewPipeAndPassRemote());
