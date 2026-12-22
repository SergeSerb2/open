// Where the other balloons are. These places stay out of the words at every
// stop of the flight, on wide and on tall screens.

import type {FLEET} from '../../webui/lift/fleet.js';

const CLOTH = '#fff3dc';

export const fleet: typeof FLEET = [
  {at: [53, 57, -24], turn: .7, lean: 0.17, colors: ['#e23b2e', '#ffb52b', CLOTH]},
  {at: [-9, 70, 21], turn: 1.4, lean: 0.22, colors: ['#f4552b', CLOTH, '#f4552b']},
  {at: [104, 97, 3], turn: .4, lean: 0.15, colors: ['#1488c9', CLOTH, '#1488c9']},
  {at: [103, 136, 9], turn: 0, lean: 0.14, colors: ['#ffb52b', CLOTH, '#ffb52b']},
  {at: [-145, 158, 37], turn: 2, lean: 0.13, colors: ['#1fa67a', CLOTH, '#1fa67a']},
  {at: [190, 218, 31], turn: 2.2, lean: 0.18, colors: ['#24408f', '#ffb52b', '#24408f']},
  {at: [-182, 207, -11], turn: 1.2, lean: 0.19, colors: ['#1488c9', CLOTH, '#24408f']},
  {at: [246, 276, 3], turn: .1, lean: 0.2, colors: ['#ff7a1a', CLOTH, '#e23b2e']},
  {at: [-232, 266, 23], turn: .9, lean: 0.2, colors: ['#ff7a1a', '#24408f', CLOTH]},
  {at: [-373, 487, 103], turn: 2.8, lean: 0.12, colors: ['#e23b2e', '#ffb52b', '#e23b2e']},
  {at: [-82, 746, 136], turn: 1.9, lean: 0.16, colors: ['#24408f', '#ffb52b', '#24408f']},
];
