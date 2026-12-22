// Stands in for the browser side of chrome://open-pages (pages_ui.cc). `calls`
// keeps what a page asked for. Nothing here counts as done by itself: a flow
// says what the browser has seen with `change({...})`.
//   ?space=flame|none   the color of the Space      ?spaces=1   how many Spaces
//   ?done=0,3           moves of an earlier day     ?keys=none|other
//   ?low                the computer saves energy   ?mac        prints Mac keys
//   ?empty              the app has no release
import {RELEASES} from './pages_releases.js';

const query = new URLSearchParams(location.search);
const color = (light, dark, accent) => ({light: [light, light, light], dark: [dark, dark, dark], accentLight: accent, accentDark: accent, texture: 1});
const SPACES = {sky: color(0xd4e7f7, 0x233341, 0x5ca4e0), flame: color(0xffd5be, 0x502611, 0xff5e0a), meadow: color(0xcee1d4, 0x192f20, 0x2b7d44), none: null};
const KEYS = {
  own: [['Ctrl', 'T'], ['Ctrl', '2'], ['Shift', 'Click'], ['Ctrl', 'Alt', 'V'], ['Ctrl', 'Alt', 'C']],
  mac: [['Cmd', 'T'], ['Ctrl', '2'], ['Shift', 'Click'], ['Option', 'Cmd', 'V'], ['Cmd', 'S']],
  other: [['F6'], ['Ctrl', 'Shift', 'ArrowRight'], ['Alt', 'Click'], ['Ctrl', 'Shift', 'D'], ['Ctrl', 'B']],
  none: [[], [], [], [], []],
};
if (query.has('mac')) Object.defineProperty(navigator, 'platform', {value: 'MacIntel'});
const calls = globalThis.calls = [], listeners = [];
const done = (query.get('done') ?? '').split(',').filter(Boolean).map(Number);
const keys = KEYS[query.get('keys') ?? (query.has('mac') ? 'mac' : 'own')];
const state = {theme: SPACES[query.get('space') ?? 'sky'], spaces: Number(query.get('spaces') ?? 2), lowPower: query.has('low'), moves: keys.map((keys, i) => ({keys, done: done.includes(i)}))};
const news = location.pathname.includes('news');
const tell = () => listeners.forEach(listener => news ? listener(state.theme, state.lowPower) : listener(structuredClone(state)));
globalThis.change = values => {
  if (values.space) values.theme = SPACES[values.space];
  if ('done' in values) state.moves[values.done].done = true;
  Object.assign(state, values);
  tell();
};

export const Move = {kBar: 0, kSpace: 1, kPeek: 2, kSplit: 3, kCompact: 4};
class Router {
  update = {addListener: listener => listeners.push(listener)};
  $ = {bindNewPipeAndPassRemote: () => null};
}
export {Router as BasicsPageCallbackRouter, Router as NewsPageCallbackRouter};
export const BasicsHandler = {getRemote: () => ({setPage: () => setTimeout(tell), attempt: move => calls.push(move)})};
export const NewsHandler = {getRemote: () => ({setPage: async () => (setTimeout(tell), {releases: JSON.stringify(query.has('empty') ? [] : RELEASES)})})};
