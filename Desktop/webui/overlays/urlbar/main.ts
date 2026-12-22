import {UrlbarHandler, UrlbarPageCallbackRouter} from '../../overlays.mojom-webui.js';
import type {UrlbarModel} from '../../overlays.mojom-webui.js';
import {watchSurface} from '../surface.js';
import {mountUrlbar} from './render.js';

const handler = UrlbarHandler.getRemote();
const page = new UrlbarPageCallbackRouter();
let render: ((model: UrlbarModel) => void)|null = null;

watchSurface('[data-open=urlbar]', handler, page.update);
page.update.addListener(model => {
  // The bar exists only once there is something to show, so its first frame is
  // already complete and in place.
  render ??= mountUrlbar(document.body, handler);
  render(model);
});
page.close.addListener(() =>
  document.querySelector('[data-open=urlbar]')?.setAttribute('closing', ''));
handler.observe(page.$.bindNewPipeAndPassRemote());
