import {ToastHandler, ToastPageCallbackRouter, ToastPhase} from '../../overlays.mojom-webui.js';
import {watchSurface} from '../surface.js';
import {mountToasts} from './render.js';
import type {ToastItem} from './model.js';

const handler = ToastHandler.getRemote();
const page = new ToastPageCallbackRouter();
let items: ToastItem[] = [];
const render = mountToasts(document.body, {
  setHovered: (id, value) => handler.setHovered(id, value),
  dismissComplete: id => handler.dismissComplete(id, items.find(i => i.id === id)!.revision),
});
watchSurface('[data-open=toast]', handler);
page.update.addListener(toasts => {
  items = toasts.map(item => ({
    ...item, description: null, button: null,
    phase: item.phase === ToastPhase.kExiting ? 'exiting' :
        item.phase === ToastPhase.kReusing ? 'reusing' : 'entering',
    segments: item.segments.map(s => s.text !== undefined ?
        {kind: 'text', text: s.text} : {kind: 'shortcut', keys: s.shortcut!}),
  }));
  render({side: 'right', toasts: items});
});
handler.observe(page.$.bindNewPipeAndPassRemote());
