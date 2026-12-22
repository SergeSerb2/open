// Entry point for the Space color picker overlay.

import {SpaceColorHandler, SpaceColorPageCallbackRouter} from '../../overlays.mojom-webui.js';
import {watchSurface} from '../surface.js';
import {mountSpaceColorPicker} from './render.js';

const handler = SpaceColorHandler.getRemote();
const page = new SpaceColorPageCallbackRouter();

const picker = mountSpaceColorPicker(document.body, {
  preview: (colors, opacity, texture) => handler.preview(colors, opacity, texture),
  save: (colors, opacity, texture) => handler.save(colors, opacity, texture),
  done: () => handler.done(),
  cancel: () => handler.cancel(),
});

watchSurface('.solid', handler, page.update);
page.update.addListener(model => picker.render(model));
handler.observe(page.$.bindNewPipeAndPassRemote());
