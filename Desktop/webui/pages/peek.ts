// The page that "Open basics" shows in a Peek. It has no line to the browser.

import '../welcome/face.js';

import {balloon, wear} from './draw.js';

wear(null);
document.querySelector('main')!.prepend(balloon());
