// "Open basics", in the app.

import {BasicsHandler, BasicsPageCallbackRouter, Move as Wire} from '../pages.mojom-webui.js';
import type {MoveState} from '../pages.mojom-webui.js';

import {cloth} from './draw.js';
import type {Move} from './model.js';
import {Moves} from './moves.js';

const WIRE: Record<Move, Wire> = {bar: Wire.kBar, space: Wire.kSpace, peek: Wire.kPeek, split: Wire.kSplit, compact: Wire.kCompact};
// A Mac prints the modifiers in this order on its menus.
const MAC: ReadonlyArray<[string, string]> = [['Ctrl', '⌃'], ['Alt', '⌥'], ['Option', '⌥'], ['Shift', '⇧'], ['Cmd', '⌘'], ['Meta', '⌘']];
const ARROWS: Record<string, string> = {ArrowLeft: '←', ArrowRight: '→', ArrowUp: '↑', ArrowDown: '↓'};

function caps(keys: readonly string[]): string[] {
  const rest = keys.map(key => ARROWS[key] ?? key);
  if (!navigator.platform.includes('Mac')) {
    return rest;
  }
  const signs = MAC.filter(([name]) => rest.includes(name));
  return [...signs.map(([, sign]) => sign), ...rest.filter(key => !signs.some(([name]) => name === key))];
}

const handler = BasicsHandler.getRemote(), page = new BasicsPageCallbackRouter();
const moves = new Moves(document.querySelector('main')!, move => handler.attempt(WIRE[move]));
const names = Object.keys(WIRE) as Move[];
page.update.addListener(({theme, moves: states, spaces, lowPower}) => {
  const state = (move: Move): MoveState => states[WIRE[move]]!;
  moves.update({
    theme: cloth(theme),
    keys: Object.fromEntries(names.map(move => [move, caps(state(move).keys)])) as Record<Move, string[]>,
    spaces,
    done: names.filter(move => state(move).done),
    quiet: lowPower,
  });
});
handler.setPage(page.$.bindNewPipeAndPassRemote());
