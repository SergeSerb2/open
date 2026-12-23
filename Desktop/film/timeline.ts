// The film as data. All times are in bars: 96 beats a minute, so one beat is 15
// frames and one bar is 60 frames (2.5 seconds) at 24 frames a second. The
// music, the pictures and the cuts all read this file.

import type {Vec} from '../webui/lift/math.js';

export const FPS = 24, BPM = 96;
export const BAR = 240 / BPM;            // seconds
export const BARS = 32;                  // 80 seconds
export const OUT = 7;                    // the eye leaves the balloon through its top
export const DROP = 9;                   // the sail lands open, on the beat

// ---------------------------------------------------------------- the shots

export interface Shot {name: string, from: number, to: number}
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
  {name: 'Night flight', from: 23, to: 27},
  {name: 'Morning', from: 27, to: 29},
  {name: 'Mark', from: 29, to: 32},
];

// ---------------------------------------------------------------- the eye

export interface Key {bar: number, at: Vec, look: Vec, tall: number, up?: Vec, still?: boolean}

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
  tall: [],
};

// Outside: z is up, the sail hangs at 0 and looks along -y, the sun is behind
// the right shoulder of a person who looks at the sail.
export const outside: {wide: Key[], tall: Key[]} = {
  wide: [
    {bar: 7, at: [0, 1.2, 28.2], look: [0, 1.2, 40], tall: .78, up: [0, 1, 0]},
    {bar: 7.3, at: [-1, 7, 34.5], look: [2.2, 0, 40], tall: .70, up: [0, .72, .7]},
    {bar: 7.7, at: [-9, 20, 36], look: [4, -4, 31], tall: .60},
    {bar: 8.1, at: [-10, 27, 27], look: [4.5, 0, 19.5], tall: .56},
    {bar: 8.5, at: [20, 10, 11], look: [1, 1, 9], tall: .62},
    {bar: 8.8, at: [7.5, -10, -1.2], look: [.2, 0, 2.4], tall: .60},
    {bar: 9.1, at: [2.2, -11.4, -.9], look: [-.1, 0, .9], tall: .57},
    {bar: 9.8, at: [-4.9, -16.9, -.5], look: [-4.6, 0, .8], tall: .53},
    {bar: 10.9, at: [-6.7, -17.8, .9], look: [-5.0, 0, .9], tall: .51},
    {bar: 11.4, at: [-9.8, -7.4, 2.3], look: [-5.7, 0, 1.75], tall: .42},
    {bar: 12.6, at: [-10.0, -7.6, -.9], look: [-5.9, 0, -.55], tall: .43},
    {bar: 13.4, at: [-5.6, -14.4, -.2], look: [-3.7, 0, 0], tall: .45},
    {bar: 14.7, at: [-4.6, -14.0, .3], look: [-3.5, 0, .1], tall: .45},
    {bar: 15.5, at: [3.8, -17.5, .4], look: [3.6, 0, .9], tall: .47},
    {bar: 16.7, at: [6.6, -15.4, -.5], look: [4.7, 0, .4], tall: .45},
    {bar: 17.5, at: [-3.4, -14.8, 1.2], look: [-3.0, 0, .3], tall: .46},
    {bar: 18.5, at: [-8.0, -12.8, .8], look: [-3.6, 0, .2], tall: .45},
    {bar: 19.2, at: [-1.2, -16.6, -4.2], look: [-.6, 0, -.9], tall: .47},
    {bar: 20, at: [1.8, -16.6, -2.2], look: [.2, 0, -1.2], tall: .45},
    {bar: 21.5, at: [.6, -15.6, -.8], look: [0, 0, -1.2], tall: .45, still: true},
    {bar: 22.4, at: [-14, -58, 11], look: [1, 0, 7], tall: .50},
    {bar: 23.2, at: [-8, -52, 5], look: [5, 0, 4], tall: .48},
    {bar: 24.4, at: [9.6, -18, -4.8], look: [14.6, 0, -4.2], tall: .48},
    {bar: 25.9, at: [11.4, -9.4, -5.0], look: [15.4, 4, -5.2], tall: .48},
    {bar: 26.6, at: [7.6, -19, -3.4], look: [12.5, 0, -1.0], tall: .52},
    {bar: 27.3, at: [-11, -31, 3], look: [-1, 0, 3.6], tall: .50},
    {bar: 28.2, at: [-1.0, -12.6, .2], look: [-.1, 0, 0], tall: .45},
    {bar: 28.9, at: [0, -10.6, 0], look: [0, 0, 0], tall: .45, still: true},
    {bar: 29.5, at: [-7.5, -10, 3.2], look: [-12.5, 6, 7.4], tall: .47},
    {bar: 30.2, at: [-14.4, -3, 7.2], look: [-29.1, 40, 14.9], tall: .30},
    {bar: 32, at: [-14.4, -2.2, 7.4], look: [-29.1, 40, 15.4], tall: .30, still: true},
  ],
  tall: [],
};

// Where the eye is fast, the shutter stays open for so many pictures.
export const fast: Array<{from: number, to: number, pictures: number}> = [
  {from: 6.35, to: 9.02, pictures: 6}, {from: 11, to: 11.5, pictures: 4}, {from: 15.08, to: 17.1, pictures: 4},
  {from: 21.58, to: 23.35, pictures: 4}, {from: 26, to: 27.85, pictures: 5}, {from: 28.75, to: 30, pictures: 5},
];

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
  early: [[7, 1], [9.2, .55], [13, 0], [26.6, 0], [26.9, 1], [28.2, .55], [30, 0]],
  high: [[7, .10], [9, .22], [13, .42], [22, .42], [24, .30], [26.9, .10], [28.4, .30], [30, .42]],  // the sun over the edge of the clouds
  night: [[21.9, 0], [23.4, 1], [26.6, 1], [27.7, 0]],
  white: [[6.84, 0], [6.97, 1], [7.03, 1], [7.42, 0]],         // the way from the dark into the day
  blind: [[7, 2.1], [7.7, 1]],
  lean: [[7, .02], [9, .06], [10.4, .17], [19.0, .16], [19.3, .05], [19.9, .17], [28, .16], [28.9, .05]],
  rolled: [[8.68, 1], [9, 0, 'in']],
  wind: [[7, .4], [8.68, .5], [9, 2.4], [10.3, .85], [13, .6], [15.9, .6], [16.02, 1.3], [16.6, .55], [19, .6], [19.25, 1.6], [20, .55], [26, .5], [28.2, .2]],
  calm: [[9, 0], [10.6, 0], [11.2, .08], [27.6, .1], [28.8, .999]],
  rise: [[7, 0], [19.05, 0], [19.35, 1.5, 'out'], [20.2, 0]],   // metres that the whole balloon jumps up
  ballast: [[19, 0], [20.4, 1, 'line']],
  swarm: [[7, 0], [9.0, 0], [11.4, 1], [21.75, 1], [23.1, 2, 'line']],     // how much of the crew is up
  dim: [[17.1, 0], [17.45, 1], [18.6, 1], [18.9, 0]],
  command: [[13.2, 0], [13.55, 1], [14.45, 1], [14.7, 0]],          // the command bar comes down and goes
  dock: [[14.9, 0], [16, 1]],
  peek: [[17.12, 0], [17.6, 1], [18.55, 1], [18.95, 0]],
  helper: [[22.6, 0], [23.8, 1]],
  icon: [[30.25, 0], [31.0, 1]],
  word: [[30.8, 0], [31.25, 1]],
  invite: [[31.25, 0], [31.6, 1]],
} satisfies Record<string, Step[]>;

// Each fire of the burner: when, how long, how strong. The first ones are the
// first beats of the film.
export const burns: Array<[bar: number, bars: number, power: number]> = [
  [.5, .12, .16], [1, .75, 1], [2, .75, .8], [3, .7, .9], [5, .9, .9], [6, .9, 1],
  [9, .5, .9], [11, .2, .5], [13, .2, .4], [15, .2, .45], [17, .2, .4], [19.12, .5, 1], [21, .2, .4], [22, .6, .9],
  [24, .25, .5], [26.0, .45, 1], [27.5, .5, .8],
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
  {from: 16.95, to: 17.35, page: 'article'},
  {from: 19.0, to: 19.12, page: 'french'},
  {from: 20.5, to: 21.2, page: 'english'},
  {from: 22.9, to: 23.4, page: 'calm'},
];

// What the person types into the one bar.
export const typed: Array<[bar: number, picture: string]> = [
  [13, 'bar-0'], [13.75, 'bar-1'], [14.0, 'bar-2'], [14.2, 'bar-3']];

// ---------------------------------------------------------------- the words

// A place is the left edge and the first baseline in parts of the picture. The
// size is a part of its height. The words stand behind the balloons and the
// sail: nothing that we show is ever covered by them.
export interface Place {x: number, y: number, size: number, center?: boolean}
export interface Title {from: number, to: number, lines: string[], small?: string[], ink: 'dark'|'light', wide: Place, tall: Place}
export const titles: Title[] = [
  {from: 5.0, to: 5.95, lines: ['Every stripe', 'is a Space.'], ink: 'light', wide: {x: .05, y: .80, size: .092}, tall: {x: .07, y: .82, size: .05}},
  {from: 9.42, to: 11.0, lines: ['Open.'], small: ['A new browser.'], ink: 'dark', wide: {x: .05, y: .50, size: .205}, tall: {x: .07, y: .74, size: .10}},
  {from: 11.5, to: 12.9, lines: ['Tie down', 'what matters.'], small: ['Pins and folders.'], ink: 'dark', wide: {x: .045, y: .44, size: .084}, tall: {x: .07, y: .76, size: .05}},
  {from: 13.3, to: 14.85, lines: ['One bar', 'for all of it.'], small: ['Tabs, Spaces, search, commands.'], ink: 'dark', wide: {x: .04, y: .44, size: .074}, tall: {x: .07, y: .76, size: .05}},
  {from: 16.05, to: 17.0, lines: ['Fly side', 'by side.'], small: ['Split View.'], ink: 'dark', wide: {x: .60, y: .46, size: .076}, tall: {x: .07, y: .76, size: .05}},
  {from: 17.5, to: 18.8, lines: ['Look before', 'you land.'], small: ['Peek.'], ink: 'dark', wide: {x: .04, y: .44, size: .074}, tall: {x: .07, y: .76, size: .05}},
  {from: 19.3, to: 20.42, lines: ['Drop the ballast.'], small: ['Compact Mode: only the page.'], ink: 'dark', wide: {x: .05, y: .87, size: .080}, tall: {x: .07, y: .80, size: .05}},
  {from: 20.5, to: 21.8, lines: ['Read it in your language.'], small: ['Translated on your computer.'], ink: 'dark', wide: {x: .05, y: .87, size: .068}, tall: {x: .07, y: .80, size: .05}},
  {from: 22.0, to: 23.0, lines: ['Bring', 'your crew.'], small: ['Extensions fly with you.'], ink: 'dark', wide: {x: .05, y: .75, size: .090}, tall: {x: .07, y: .20, size: .05}},
  {from: 23.8, to: 24.95, lines: ['Agents get', 'their own Space.'], ink: 'light', wide: {x: .05, y: .82, size: .074}, tall: {x: .07, y: .20, size: .05}},
  {from: 25.05, to: 26.75, lines: ['They ask before they', 'buy, send or delete.'], ink: 'light', wide: {x: .05, y: .82, size: .074}, tall: {x: .07, y: .20, size: .05}},
];
