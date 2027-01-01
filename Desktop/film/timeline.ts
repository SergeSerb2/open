// The film as data. All times are in bars: 96 beats a minute, so one beat is 15
// frames and one bar is 60 frames (2.5 seconds) at 24 frames a second. The
// music, the pictures and the cuts all read this file.

import type {Vec} from '../webui/lift/math.js';

export const FPS = 24, BPM = 96;
export const BAR = 240 / BPM;            // seconds
export const OUT = 7;                    // the eye leaves the balloon through its top
export const DROP = 9;                   // the sail lands open, on the beat

// The story has 30 bars. The comparison is not in it: it is two bars that a cut
// can put in where the story stands still, so the film works with and without it.
export const COMPARE = {at: 23, bars: 2};

// ---------------------------------------------------------------- the shots

export interface Shot {name: string, from: number, to: number, plus?: true}
export const shots: Shot[] = [
  {name: 'Spark', from: 0, to: 1},
  {name: 'Breath', from: 1, to: 4},
  {name: 'Names', from: 4, to: 6},
  {name: 'Up', from: 6, to: 7},
  {name: 'Sunrise', from: 7, to: 8},
  {name: 'Dive', from: 8, to: 9},
  {name: 'Open', from: 9, to: 11},
  {name: 'Pins', from: 11, to: 13},
  {name: 'One bar', from: 13, to: 15},
  {name: 'Side by side', from: 15, to: 17},
  {name: 'Peek', from: 17, to: 19},
  {name: 'Ballast', from: 19, to: 20},
  {name: 'Translate', from: 20, to: 22},
  {name: 'Crew', from: 22, to: 23},
  {name: 'Compare', from: 0, to: 2, plus: true},
  {name: 'Night flight', from: 23, to: 27},
  {name: 'Morning', from: 27, to: 28},
  {name: 'Mark', from: 28, to: 30},
];

// ---------------------------------------------------------------- the eye

// "plus" is a time in the comparison, counted from its start.
export interface Key {bar: number, plus?: number, at: Vec, look: Vec, tall: number, up?: Vec, still?: boolean, cut?: boolean}

// Inside the balloon: y goes from its mouth to its crown.
export const inside: {wide: Key[], tall: Key[]} = {
  wide: [
    {bar: 0, at: [.80, -.98, 1.90], look: [.0, -.06, 2.02], tall: .20, still: true},
    {bar: 1, at: [1.02, -1.02, 1.80], look: [-.10, .45, 2.06], tall: .40},
    {bar: 1.6, at: [.9, -1.5, 1.75], look: [-.3, 2.6, 2.5], tall: .56},
    {bar: 2.2, at: [.55, -1.3, 1.7], look: [-.5, 6, 3.2], tall: .66},
    {bar: 3, at: [.4, 1.2, 1.5], look: [-1.0, 11, 4.9], tall: .68},
    {bar: 4, at: [.2, 3.4, 1.9], look: [-1.0, 16, 6.6], tall: .70},
    {bar: 5.2, at: [.1, 4.2, 2.2], look: [-.5, 18, 6.3], tall: .68},
    {bar: 6, at: [0, 7.4, 3.2], look: [0, 20, 3.4], tall: .62, up: [.55, 0, .83]},
    {bar: 6.6, at: [0, 14.5, 3.25], look: [0, 26, 3.25], tall: .70, up: [1, 0, -.35]},
    {bar: 7, at: [0, 22.3, 3.25], look: [0, 34, 3.25], tall: .78, up: [0, 0, -1]},
  ],
  // A tall picture sees half as far to the sides and much further up.
  tall: [
    {bar: 0, at: [.80, -.98, 1.90], look: [.0, -.06, 2.04], tall: .30, still: true},
    {bar: 1, at: [1.02, -1.10, 1.80], look: [-.06, .45, 2.12], tall: .58},
    {bar: 1.6, at: [.8, -1.6, 1.75], look: [-.2, 2.6, 2.7], tall: .80},
    {bar: 2.2, at: [.4, -1.4, 1.7], look: [-.3, 6, 3.6], tall: .92},
    {bar: 3, at: [.3, 1.0, 1.5], look: [-.5, 11, 5.4], tall: .95},
    {bar: 4, at: [.2, 3.2, 1.9], look: [-.5, 16, 7.0], tall: .95},
    {bar: 5.2, at: [.1, 4.2, 2.2], look: [-.2, 18, 6.6], tall: .92},
    {bar: 6, at: [0, 7.4, 3.2], look: [0, 20, 3.4], tall: .88, up: [.55, 0, .83]},
    {bar: 6.6, at: [0, 14.5, 3.25], look: [0, 26, 3.25], tall: .95, up: [1, 0, -.35]},
    {bar: 7, at: [0, 22.3, 3.25], look: [0, 34, 3.25], tall: 1.02, up: [0, 0, -1]},
  ],
};

// Outside: z is up, the sail hangs at 0 and looks along -y, the sun is behind
// the right shoulder of a person who looks at the sail.
export const outside: {wide: Key[], tall: Key[]} = {
  wide: [
    {bar: 7, at: [0, 1.2, 28.2], look: [0, 1.2, 40], tall: .78, up: [0, 1, 0], cut: true},
    {bar: 7.3, at: [-1, 7, 34.5], look: [2.2, 0, 40], tall: .70, up: [0, .72, .7]},
    {bar: 7.7, at: [-9, 20, 36], look: [4, -4, 31], tall: .60},
    {bar: 8.1, at: [-10, 27, 27], look: [4.5, 0, 19.5], tall: .56},
    {bar: 8.5, at: [20, 10, 11], look: [1, 1, 9], tall: .62},
    {bar: 8.8, at: [7.5, -10, -1.2], look: [.2, 0, 2.4], tall: .60},
    {bar: 9.1, at: [2.2, -11.4, -.9], look: [-.1, 0, .9], tall: .57},
    {bar: 9.8, at: [-4.9, -16.9, -.5], look: [-4.6, 0, .8], tall: .53},
    {bar: 10.9, at: [-6.7, -17.8, .9], look: [-5.0, 0, .9], tall: .51},
    // Pins: down along the rows of the sidebar, with the sun behind the cloth.
    {bar: 11.4, at: [-6.75, -2.1, 2.5], look: [-5.3, 0, 2.25], tall: .42},
    {bar: 11.95, at: [-6.6, -1.8, 1.0], look: [-5.35, 0, .95], tall: .42},
    {bar: 12.65, at: [-6.8, -2.0, -.75], look: [-5.4, 0, -.5], tall: .43},
    // One bar: far back in one breath.
    {bar: 13.45, at: [2.8, -14.8, 1.3], look: [3.1, 0, .75], tall: .46},
    {bar: 14.6, at: [3.7, -12.4, .8], look: [3.35, 0, .5], tall: .46},
    // Side by side: under the sail, in a turn.
    {bar: 15.25, at: [3.2, -10.6, -6.4], look: [1.6, 0, .4], tall: .56, up: [.14, 0, 1]},
    {bar: 15.95, at: [-1.6, -9.2, -8.4], look: [.8, 0, .7], tall: .60, up: [.34, 0, 1]},
    {bar: 16.7, at: [-4.2, -9.8, -7.0], look: [.2, 0, .3], tall: .56, up: [.18, 0, 1]},
    // Peek: to the link, and through the sun on the card.
    {bar: 17.35, at: [-1.2, -8.0, -2.4], look: [.2, 0, -2.1], tall: .43},
    {bar: 18.2, at: [.5, -7.4, -2.1], look: [.8, 0, -2.0], tall: .43},
    {bar: 18.72, at: [2.87, -2.3, -.06], look: [2.87, 4, -.06], tall: .43},
    // Ballast: the eye comes out of the light below the sail.
    {bar: 18.721, at: [-3.8, -20, -7.5], look: [-2.6, 0, -.6], tall: .62, cut: true},
    {bar: 19.05, at: [-4.3, -12.8, -5.4], look: [-2.8, 0, .2], tall: .68},
    {bar: 19.45, at: [-4.2, -11.8, -5.0], look: [-2.4, 0, 2.2], tall: .72},
    {bar: 19.95, at: [-2.0, -13.6, -4.0], look: [-.6, 0, .2], tall: .56},
    // Translate: in front of the sun.
    {bar: 20.45, at: [-.5, -13.0, -2.2], look: [0, 0, -1.1], tall: .45},
    {bar: 21.6, at: [.4, -12.6, -1.9], look: [0, 0, -1.1], tall: .45, still: true},
    {bar: 22.45, at: [-13, -58, 10], look: [2, 0, 6], tall: .50},
    // Compare: past the row of balloons.
    {bar: 23, plus: .35, at: [27, -75, 1.5], look: [31, 0, 1.2], tall: .375},
    {bar: 23, plus: 1.7, at: [33, -73, .5], look: [32, 0, .4], tall: .375},
    // Night.
    {bar: 23.35, at: [2, -44, 1], look: [9, 0, 1], tall: .48},
    {bar: 24.25, at: [10.4, -22, -4.6], look: [16.6, 0, -2.4], tall: .50},
    {bar: 24.8, at: [11.6, -17.5, -4.9], look: [18.2, 3, -2.9], tall: .51},
    {bar: 25.35, at: [7.2, -25, -3.4], look: [8.4, 0, -.9], tall: .44},
    {bar: 26.5, at: [7.0, -24, -2.6], look: [7.6, 0, -.3], tall: .44},
    // Morning: past the calm window, and on to the balloon of the icon in one sweep.
    {bar: 27.05, at: [1.8, -21, .6], look: [1.8, 0, 1.4], tall: .46},
    {bar: 27.55, at: [-.6, -12.4, .5], look: [-.8, 0, .4], tall: .45},
    {bar: 27.95, at: [-3.2, -11.4, 1.5], look: [-6.0, 2, 2.6], tall: .45},
    {bar: 28.35, at: [-10.6, -6.4, 5.4], look: [-20.5, 20, 10.4], tall: .38},
    {bar: 28.75, at: [-14.4, -3, 7.2], look: [-29.1, 40, 15.0], tall: .30},
    {bar: 30, at: [-14.4, -2.4, 7.4], look: [-29.1, 40, 15.4], tall: .30, still: true},
  ],
  // The balloon above, the sail in the middle, the words below.
  tall: [
    {bar: 7, at: [0, 1.2, 28.2], look: [0, 1.2, 40], tall: 1.02, up: [0, 1, 0], cut: true},
    {bar: 7.3, at: [-1, 7, 34.5], look: [1.4, 0, 40], tall: .95, up: [0, .72, .7]},
    {bar: 7.7, at: [-9, 21, 36], look: [2, -4, 29], tall: .90},
    {bar: 8.1, at: [-10, 27, 27], look: [2, 0, 18.5], tall: .86},
    {bar: 8.5, at: [18, 11, 11], look: [.6, 1, 8], tall: .88},
    {bar: 8.8, at: [7.2, -11, -1.6], look: [.1, 0, 1.6], tall: .84},
    {bar: 9.1, at: [2.0, -13.2, -1.4], look: [0, 0, -.2], tall: .82},
    {bar: 9.8, at: [-2.6, -17.6, -1.6], look: [-.3, 0, -.9], tall: .82},
    {bar: 10.9, at: [-4.2, -18.4, -.6], look: [-.5, 0, -.7], tall: .80},
    {bar: 11.4, at: [-6.75, -3.0, 2.4], look: [-5.70, 0, 2.15], tall: .75},
    {bar: 11.95, at: [-6.65, -2.75, .9], look: [-5.74, 0, .85], tall: .75},
    {bar: 12.65, at: [-6.85, -2.95, -.75], look: [-5.76, 0, -.55], tall: .76},
    {bar: 13.45, at: [1.4, -17.4, -1.2], look: [.5, 0, -1.7], tall: .80},
    {bar: 14.6, at: [1.9, -16.2, -1.4], look: [.4, 0, -1.8], tall: .80},
    {bar: 15.25, at: [2.7, -12.4, -7], look: [.6, 0, -.8], tall: .86, up: [.10, 0, 1]},
    {bar: 15.95, at: [-1.6, -11.4, -8.4], look: [.3, 0, -.5], tall: .90, up: [.24, 0, 1]},
    {bar: 16.7, at: [-3.6, -12, -7], look: [0, 0, -.7], tall: .86, up: [.13, 0, 1]},
    {bar: 17.35, at: [-.8, -9.2, -2.8], look: [.2, 0, -2.6], tall: .72},
    {bar: 18.2, at: [.9, -8.8, -2.5], look: [1.3, 0, -2.4], tall: .72},
    {bar: 18.72, at: [2.87, -2.3, -.06], look: [2.87, 4, -.06], tall: .72},
    {bar: 18.721, at: [-3.0, -21, -7.5], look: [-1.0, 0, -1.8], tall: .84, cut: true},
    {bar: 19.05, at: [-4.9, -14.2, -5.6], look: [-1.4, 0, -.6], tall: .90},
    {bar: 19.45, at: [-5.2, -12.4, -5.2], look: [-1.3, 0, 1.2], tall: .95},
    {bar: 19.95, at: [-1.8, -15.6, -4.2], look: [-.3, 0, -1.4], tall: .84},
    {bar: 20.45, at: [-.4, -15.6, -2.6], look: [0, 0, -2.0], tall: .76},
    {bar: 21.6, at: [.3, -15.1, -2.3], look: [0, 0, -2.0], tall: .76, still: true},
    {bar: 22.45, at: [-10, -62, 7], look: [.5, 0, 5], tall: .62},
    {bar: 23, plus: .35, at: [7, -80, -4], look: [9.5, 0, -7], tall: .58},
    {bar: 23, plus: 1.7, at: [12, -78, -5], look: [9.5, 0, -7.4], tall: .58},
    {bar: 23.35, at: [3, -50, 0], look: [7, 0, 0], tall: .70},
    {bar: 24.25, at: [12.3, -25, -6], look: [14.4, 0, -5.4], tall: .80},
    {bar: 24.75, at: [13.0, -22.5, -6.2], look: [14.8, 0, -5.6], tall: .80},
    {bar: 25.35, at: [6.6, -33, -3.6], look: [7.6, 0, -2.8], tall: .84},
    {bar: 26.5, at: [6.9, -32, -3.0], look: [7.4, 0, -2.4], tall: .84},
    {bar: 27.05, at: [1.6, -26, -.2], look: [1.4, 0, .4], tall: .80},
    {bar: 27.55, at: [-.4, -16.4, -.2], look: [-.4, 0, -.4], tall: .80},
    {bar: 27.95, at: [-3.0, -13.5, 1.2], look: [-4.6, 2, 2.0], tall: .78},
    {bar: 28.35, at: [-10.6, -6.4, 5.4], look: [-20.5, 20, 10.4], tall: .64},
    {bar: 28.75, at: [-14.4, -3, 7.2], look: [-29.1, 40, 15.0], tall: .50},
    {bar: 30, at: [-14.4, -2.4, 7.4], look: [-29.1, 40, 15.4], tall: .50, still: true},
  ],
};

// ---------------------------------------------------------------- the world

// A track is a list of [bar, value]. Between two keys the value moves softly;
// "line" as the third entry makes the way to this key straight, "in" makes it
// fall like a weight.
export type Step = [bar: number, value: number, way?: 'line'|'in'|'out'];

export const tracks = {
  // Inside.
  front: [[0, -4], [1.4, -3.4], [2.2, 3, 'line'], [4, 27, 'line'], [5, 60]],
  dawn: [[2.1, 0], [4.2, .92], [5.6, 1]],
  gloom: [[0, .12], [1.2, .34], [2.2, .62], [3.2, 1]],      // how much of the sky comes in
  fan: [[.9, .2], [1.8, 1], [4, .45], [5.6, 0]],
  upright: [[4.9, 0], [6.1, 1]],
  creased: [[4.9, 1], [6.1, .6]],
  mist: [[0, .2], [2, .6], [4.2, .16], [6.2, .22]],
  exposure: [[0, 1.5], [2.6, 1.45], [4, 1.09]],
  sewn: [[4.0, 0], [4.05, .2], [4.22, .2], [4.27, .4], [4.47, .4], [4.52, .6], [4.72, .6], [4.77, .8], [4.97, .8], [5.02, 1], [6.15, 1], [6.45, 0]],
  dye: [[1.25, -3], [3.4, 26, 'line']],         // the color runs up the cloth
  vent: [[6.45, 0], [6.95, 1.05]],
  twist: [[2, .05], [4.6, .3], [5.6, .55], [7, 1.45, 'in']],
  // Outside.
  early: [[7, 1], [9.2, .55], [10.8, .40], [11.4, .85], [12.6, .7], [13.4, 0], [26.6, 0], [26.9, 1], [27.6, .55], [28.8, .1]],
  // The sun: its height, the way round (0 is right, 90 is behind the sail), and
  // the color of the day: early, noon, gold, night.
  high: [[7, .10], [9, .22], [10.8, .26], [11.5, .22], [12.6, .17], [13.5, .62], [16, .95], [18, .80], [19.2, .55], [20.3, .20], [21.6, .15], [22.8, .08], [23.1, .08], [24.2, .30], [26.9, .10], [27.8, .30], [28.8, .42]],
  round: [[10.8, -37], [11.5, 44], [12.6, 50], [13.5, -58], [18.5, -75], [19.3, -120], [20.4, -243], [21.65, -298], [22.9, -320], [23.6, -322], [26.4, -397]],
  noon: [[12.8, 0], [13.6, 1], [17.6, 1], [19.7, .35], [20.3, 0]],
  gold: [[18.2, 0], [20.2, 1], [23, 1], [23.9, 0]],
  through: [[10.9, 0], [11.5, 1.5], [12.7, 1.5], [13.1, 0], [19.8, 0], [20.4, 1.2], [22.2, 1.2], [22.9, 0]],
  night: [[23, 0], [23.95, 1], [26.6, 1], [27.45, 0]],
  white: [[6.84, 0], [6.97, 1], [7.03, 1], [7.42, 0], [18.60, 0], [18.70, 1], [18.74, 1], [19.02, 0]],         // the way from the dark into the day, and through the card
  blind: [[7, 2.1], [7.7, 1]],
  lean: [[7, .02], [9, .06], [10.4, .17], [14.8, .14], [15.9, .26], [17, .12], [19.0, .10], [19.3, .02], [20.2, .14], [27, .16], [27.7, .06]],
  rolled: [[8.68, 1], [9, 0, 'in']],
  wind: [[7, .4], [8.68, .5], [9, 2.4], [10.3, .85], [11.2, .45], [13, .5], [15.2, .8], [15.9, .9], [16.02, 1.9], [16.8, .7], [17.3, .4], [18.9, .5], [19.05, 2.2], [19.6, 1.4], [20.3, .55], [26, .5], [27.5, .2]],
  punch: [[13.485, 0], [13.49, .34, 'line'], [13.535, .34], [13.54, 0, 'line']],     // the bar hits the cloth
  tug: [[19.03, 0], [19.05, .0004], [19.12, .0004], [19.16, 0]],               // the cloth hangs back when the balloon jumps
  calm: [[9, 0], [10.6, 0], [11.2, .08], [26.7, .1], [27.6, .97]],
  rise: [[7, 0], [19.04, 0], [19.6, 13, 'out'], [20.4, 13], [22.8, 0]],   // metres that the whole balloon jumps up
  loose: [[19.35, 1], [20.05, 0]],                                      // 1: the eye does not jump with it
  ballast: [[19, 0], [20.4, 1, 'line']],
  swarm: [[7, 0], [9.0, 0], [11.4, 1], [21.75, 1], [22.9, 2, 'line']],     // how much of the crew is up
  dim: [[13.49, 0], [13.56, .72], [14.42, .72], [14.6, 0], [17.45, 0], [17.7, 1], [18.7, 1], [18.71, 0]],
  command: [[13.14, 0], [13.5, 1, 'in'], [14.45, 1], [14.7, 0]],         // the command bar falls on the sail and goes
  dock: [[14.9, 0], [16, 1]],
  peek: [[17.45, 0], [18.05, 1], [18.72, 1], [18.721, 0]],
  helper: [[23.05, 0], [24.1, 1]],
  icon: [[28.28, 0], [29, 1]],
  word: [[28.82, 0], [29.25, 1]],
  invite: [[29.25, 0], [29.6, 1]],
} satisfies Record<string, Step[]>;

// Each fire of the burner: when, how long, how strong. The first ones are the
// first beats of the film.
export const burns: Array<[bar: number, bars: number, power: number]> = [
  [.5, .12, .16], [1, .75, 1], [2, .75, .8], [3, .7, .9], [5, .9, .9], [6, .9, 1],
  [9, .5, .9], [11, .2, .5], [13, .2, .4], [15, .2, .45], [17, .2, .4], [19.12, .5, 1], [21, .2, .4], [22, .6, .9],
  [24, .25, .5], [26.0, .45, 1], [27.0, .5, .8],
];

// The burner of the helper: it asks (two short, low fires), waits, and goes.
export const asks: Array<[bar: number, bars: number, power: number]> = [
  [23.9, .3, .7], [25.0, .16, .5], [25.25, .16, .5], [26.25, .8, 1.3]];

// ---------------------------------------------------------------- the sail

// Which window picture hangs on the sail, and when the next one runs through
// the cloth. The pictures come from windows/build.mjs, later from the real app.
export const FIRST_PAGE = 'morning';
export const prints: Array<{from: number, to: number, page: string}> = [
  {from: 11.7, to: 12.1, page: 'folder'},
  {from: 14.45, to: 15.0, page: 'work'},
  {from: 15.98, to: 16.0, page: 'split'},
  {from: 16.9, to: 17.3, page: 'article'},
  {from: 18.98, to: 19.16, page: 'french'},
  {from: 20.4, to: 21.65, page: 'english'},
  {from: 22.2, to: 22.75, page: 'calm'},
];

// What the person types into the one bar.
export const typed: Array<[bar: number, picture: string]> = [
  [13, 'bar-0'], [13.75, 'bar-1'], [14.0, 'bar-2'], [14.2, 'bar-3']];

// ---------------------------------------------------------------- the words

// A place is the left edge and the first baseline in parts of the picture. The
// size is a part of its height. The words stand behind the balloons and the
// sail: nothing that we show is ever covered by them.
export interface Place {x: number, y: number, size: number, center?: boolean, ink?: 'dark'|'light'}
export interface Title {from: number, to: number, lines: string[], small?: string[], ink: 'dark'|'light', wide: Place, tall: Place, stack?: string[], plus?: true, note?: true}
const LOW: Place = {x: .07, y: .785, size: .054};
export const titles: Title[] = [
  {from: 5.0, to: 5.95, lines: ['Every stripe', 'is a Space.'], ink: 'light', wide: {x: .05, y: .80, size: .092}, tall: LOW},
  {from: 9.40, to: 11.07, lines: ['Open.'], small: ['A new browser.'], ink: 'dark', wide: {x: .05, y: .50, size: .205}, tall: {x: .07, y: .80, size: .13}},
  {from: 11.15, to: 12.85, lines: ['Tie down', 'what matters.'], small: ['Pins and folders.'], ink: 'dark', wide: {x: .04, y: .44, size: .072}, tall: {x: .045, y: .44, size: .033}},
  {from: 13.25, to: 14.92, lines: ['One bar', 'for all of it.'], small: ['Tabs, Spaces, search, commands.'], ink: 'dark', wide: {x: .615, y: .44, size: .068}, tall: LOW},
  {from: 15.25, to: 16.92, lines: ['Fly side', 'by side.'], small: ['Split View.'], ink: 'light', wide: {x: .05, y: .20, size: .086}, tall: {x: .07, y: .80, size: .062, ink: 'dark'}},
  {from: 17.05, to: 18.72, lines: ['Look before', 'you land.'], small: ['Peek.'], ink: 'dark', wide: {x: .05, y: .82, size: .066}, tall: LOW},
  {from: 19.2, to: 20.35, lines: ['Drop the ballast.'], ink: 'dark', wide: {x: .05, y: .90, size: .080}, tall: {...LOW, size: .047}},
  {from: 20.38, to: 22.05, lines: ['Read it in your language.'], small: ['Translated on your computer.'], ink: 'dark', wide: {x: .05, y: .87, size: .068}, tall: {x: .07, y: .80, size: .05}, stack: ['Read it in', 'your language.']},
  {from: 22.05, to: 23.0, lines: ['Bring', 'your crew.'], ink: 'dark', wide: {x: .05, y: .78, size: .090}, tall: LOW},
  {from: 23.8, to: 24.95, lines: ['Agents get', 'their own Space.'], ink: 'light', wide: {x: .05, y: .82, size: .074}, tall: {...LOW, size: .049}},
  {from: 25.05, to: 26.75, lines: ['They ask before they', 'buy, send or delete.'], ink: 'light', wide: {x: .05, y: .82, size: .074}, tall: {x: .07, y: .775, size: .05}, stack: ['They ask before', 'they buy, send', 'or delete.']},
];

// ---------------------------------------------------------------- the cuts

// A part of a cut plays the story from a bar on. A "moment" is the comparison:
// the story waits.
export interface Part {at: number, from: number, moment?: true}
export interface Fast {from: number, to: number, pictures: number, plus?: true}
export interface Cut {shape: 'wide'|'tall', bars: number, parts: Part[], eyes: Key[], titles: Title[], shots: Shot[], fast: Fast[], compare: boolean, white?: Step[], wipes?: number[]}

// Where the eye is fast, the shutter stays open for so many pictures.
const fast: Fast[] = [
  {from: 6.35, to: 9.02, pictures: 6}, {from: 11, to: 11.5, pictures: 5}, {from: 12.7, to: 13.56, pictures: 5}, {from: 14.5, to: 16.1, pictures: 4}, {from: 16.7, to: 17.4, pictures: 4},
  {from: 18.3, to: 19.05, pictures: 6}, {from: 19.05, to: 19.55, pictures: 12}, {from: 19.55, to: 20.3, pictures: 6}, {from: 21.7, to: 23, pictures: 4}, {from: 0, to: .4, pictures: 4, plus: true}, {from: 23, to: 24.2, pictures: 4}, {from: 24.7, to: 25.4, pictures: 4}, {from: 26.4, to: 28.8, pictures: 5},
];

function whole(shape: 'wide'|'tall', compare: boolean): Cut {
  const {at, bars} = COMPARE, late = compare ? bars : 0;
  const start = (bar: number, plus?: boolean) => plus ? at + bar : bar >= at ? bar + late : bar, end = (bar: number, plus?: boolean) => plus ? at + bar : bar > at ? bar + late : bar;
  const move = <T extends {from: number, to: number, plus?: true}>(list: T[]) => list.filter(s => compare || !s.plus).map(s => ({...s, from: start(s.from, s.plus), to: end(s.to, s.plus)}));
  return {
    shape, compare, bars: 30 + late, parts: compare ? [{at: 0, from: 0}, {at, from: at, moment: true}, {at: at + bars, from: at}] : [{at: 0, from: 0}],
    eyes: [...inside[shape], ...outside[shape]].filter(k => compare || k.plus === undefined).map(k => ({...k, bar: k.plus === undefined ? start(k.bar) : at + k.plus})),
    titles: move(titles).map(t => shape === 'tall' && t.stack ? {...t, lines: t.stack} : t), shots: move(shots), fast: move(fast)};
}

// Fifteen seconds, six bars, with its own eye. A fire, the rush through the crown,
// the sail, through its page to the fall of the sidebar, the question at night, the
// mark. The first three joins lie in the light. In the last two a balloon flies past
// the lens, and it is another hour of the day behind it.
const short: Cut = {
  shape: 'wide', bars: 6, compare: false,
  parts: [{at: 0, from: .875}, {at: .75, from: 6.5}, {at: 1.25, from: 8.5}, {at: 2.75, from: 18.85}, {at: 3.5, from: 25.25}, {at: 4.5, from: 28.25}],
  white: [[.69, 0], [.745, .9], [.755, .9], [.88, 0], [1.12, 0], [1.23, 1], [1.27, 1], [1.58, 0], [2.63, 0], [2.74, 1], [2.77, 1], [3.0, 0]],
  wipes: [3.5, 4.5],
  eyes: [
    {bar: 0, at: [.85, -1.0, 1.87], look: [-.05, .1, 2.04], tall: .28},
    {bar: .4, at: [1.0, -1.15, 1.8], look: [-.15, 1.2, 2.2], tall: .48},
    {bar: .75, at: [.8, -1.5, 1.75], look: [-.3, 3.4, 2.8], tall: .62},
    {bar: .7501, at: [0, 9.5, 3.22], look: [0, 22, 3.3], tall: .66, up: [.9, 0, .2], cut: true},
    {bar: 1.0, at: [0, 15, 3.25], look: [0, 27, 3.25], tall: .71, up: [.8, 0, -.6]},
    {bar: 1.25, at: [0, 22.3, 3.25], look: [0, 34, 3.25], tall: .78, up: [0, 0, -1]},
    {bar: 1.2501, at: [17, 6, 13], look: [1, 1, 10], tall: .64, cut: true},
    {bar: 1.55, at: [8, -9.6, -.8], look: [.2, 0, 2.6], tall: .60},
    {bar: 1.8, at: [1.6, -12, -.9], look: [-1.2, 0, .9], tall: .57},
    {bar: 2.1, at: [-4.0, -15.4, -.5], look: [-4.3, 0, .8], tall: .54},
    {bar: 2.48, at: [-4.4, -14.6, -.1], look: [-4.0, 0, .8], tall: .53},
    {bar: 2.75, at: [-.6, -2.4, 1.4], look: [-.4, 5, 1.5], tall: .53},
    {bar: 2.7501, at: [-4.0, -17, -6.6], look: [-2.7, 0, -.3], tall: .66, cut: true},
    {bar: 2.95, at: [-4.3, -12.8, -5.4], look: [-2.8, 0, .2], tall: .68},
    {bar: 3.35, at: [-4.2, -11.8, -5.0], look: [-2.4, 0, 2.4], tall: .72},
    {bar: 3.5, at: [-3.7, -12.2, -4.7], look: [-2.0, 0, 2.2], tall: .70},
    {bar: 3.5001, at: [12.0, -13.5, -5.2], look: [14.9, 2, -4.4], tall: .50, cut: true},
    {bar: 4.0, at: [8.4, -22, -3.9], look: [10.0, 0, -1.9], tall: .47},
    {bar: 4.5, at: [6.6, -26.5, -2.8], look: [7.6, 0, -.6], tall: .45},
    {bar: 4.5001, at: [-8.6, -8, 5.0], look: [-17.5, 18, 9.4], tall: .42, cut: true},
    {bar: 5.0, at: [-14.4, -3, 7.2], look: [-29.1, 40, 15.0], tall: .30},
    {bar: 6, at: [-14.4, -2.4, 7.4], look: [-29.1, 40, 15.4], tall: .30, still: true},
  ],
  titles: [
    {from: 1.93, to: 2.60, lines: ['Open.'], ink: 'dark', wide: {x: .05, y: .54, size: .205}, tall: LOW},
    {from: 3.56, to: 4.55, lines: ['Agents', 'ask first.'], ink: 'light', wide: {x: .05, y: .76, size: .125}, tall: LOW},
  ],
  shots: [{name: 'Fire', from: 0, to: .75}, {name: 'Up', from: .75, to: 1.25}, {name: 'Open', from: 1.25, to: 2.75}, {name: 'Ballast', from: 2.75, to: 3.5}, {name: 'Night', from: 3.5, to: 4.5}, {name: 'Mark', from: 4.5, to: 6}],
  fast: [{from: .5, to: 2.1, pictures: 6}, {from: 2.5, to: 2.95, pictures: 6}, {from: 2.95, to: 3.28, pictures: 12}, {from: 3.28, to: 3.72, pictures: 16}, {from: 3.72, to: 4.28, pictures: 3}, {from: 4.28, to: 4.72, pictures: 16}, {from: 4.72, to: 5.05, pictures: 6}],
};

export const cuts: Record<string, Cut> = {
  film: whole('wide', true), 'film-plain': whole('wide', false), tall: whole('tall', true), 'tall-plain': whole('tall', false), short,
};
