// Open Desktop translate bar overlay entry point.

import {watchSurface} from '../../common.js';
import type {TranslateBarModel} from '../../translate.mojom-webui.js';
import {TranslateBarHandler, TranslateBarPageCallbackRouter} from '../../translate.mojom-webui.js';
import type {TranslateBarController} from './render.js';
import {mountTranslateBar} from './render.js';

const params = new URLSearchParams(location.search);
const side = params.get('side') === 'left' ? 'left' : 'right';
const focusOnOpen = params.get('focus') === '1';
const autoLeaveParam = Number(params.get('autoLeaveMs'));
const autoLeaveMs =
    Number.isFinite(autoLeaveParam) && autoLeaveParam > 0 ? autoLeaveParam :
                                                            undefined;

const handler = TranslateBarHandler.getRemote();
const page = new TranslateBarPageCallbackRouter();
let controller: TranslateBarController | null = null;

watchSurface('[data-open=translate-bar]', handler, page.update);

page.update.addListener((model: TranslateBarModel) => {
  controller ??= mountTranslateBar(document.body, {
    selectLanguages: (source, target) => handler.selectLanguages(source, target),
    translate: () => handler.translate(),
    confirmDownload: () => handler.confirmDownload(),
    cancelDownload: () => handler.cancelDownload(),
    showOriginal: () => handler.showOriginal(),
    retry: () => handler.retry(),
    setAlwaysTranslateLanguage: enabled =>
        handler.setAlwaysTranslateLanguage(enabled),
    setNeverTranslateLanguage: enabled =>
        handler.setNeverTranslateLanguage(enabled),
    setNeverTranslateSite: enabled => handler.setNeverTranslateSite(enabled),
    dismiss: () => handler.dismiss(),
  }, {side, focusOnOpen, autoLeaveMs});
  controller.render(model);
});

page.close.addListener(() => {
  controller?.close();
});

handler.observe(page.$.bindNewPipeAndPassRemote());
