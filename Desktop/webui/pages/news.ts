// "What's new", in the app.

import {NewsHandler, NewsPageCallbackRouter} from '../pages.mojom-webui.js';

import {cloth} from './draw.js';
import type {Release} from './model.js';
import {Notes} from './notes.js';

const notes = new Notes(document.querySelector('main')!), page = new NewsPageCallbackRouter();
page.update.addListener((theme, lowPower) => notes.update(cloth(theme), lowPower));
void NewsHandler.getRemote().setPage(page.$.bindNewPipeAndPassRemote())
    .then(({releases}) => notes.show(JSON.parse(releases) as Release[]));
