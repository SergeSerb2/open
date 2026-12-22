// Where the other balloons are. These places stay out of the words at every
// stop of the flight, on wide and on tall screens.

import type {FLEET} from '../../webui/lift/fleet.js';
import {DYE, FLAME} from '../../webui/lift/tokens.js';

export const fleet: typeof FLEET = [
  {at: [53, 57, -24], turn: .7, lean: 0.17, colors: [DYE.red, DYE.sun, DYE.cream]},
  {at: [-9, 70, 21], turn: 1.4, lean: 0.22, colors: [FLAME, DYE.cream, FLAME]},
  {at: [104, 97, 3], turn: .4, lean: 0.15, colors: [DYE.sky, DYE.cream, DYE.sky]},
  {at: [103, 136, 9], turn: 0, lean: 0.14, colors: [DYE.sun, DYE.cream, DYE.sun]},
  {at: [-145, 158, 37], turn: 2, lean: 0.13, colors: [DYE.green, DYE.cream, DYE.green]},
  {at: [190, 218, 31], turn: 2.2, lean: 0.18, colors: [DYE.navy, DYE.sun, DYE.navy]},
  {at: [-182, 207, -11], turn: 1.2, lean: 0.19, colors: [DYE.sky, DYE.cream, DYE.navy]},
  {at: [246, 276, 3], turn: .1, lean: 0.2, colors: [DYE.orange, DYE.cream, DYE.red]},
  {at: [-232, 266, 23], turn: .9, lean: 0.2, colors: [DYE.orange, DYE.navy, DYE.cream]},
  {at: [-373, 487, 103], turn: 2.8, lean: 0.12, colors: [DYE.red, DYE.sun, DYE.red]},
  {at: [-82, 746, 136], turn: 1.9, lean: 0.16, colors: [DYE.navy, DYE.sun, DYE.navy]},
];
