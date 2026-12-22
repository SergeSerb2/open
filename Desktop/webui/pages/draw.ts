// Shapes and small parts that both pages use.

import {element} from '../overlays/elements.js';
import {DYE} from '../lift/tokens.js';
import type {SpaceTheme} from '../sidebar/model.js';
import type {SpaceTheme as WireTheme} from '../sidebar.mojom-webui.js';

type Values = Record<string, string|number>;

export function shape<K extends keyof SVGElementTagNameMap>(tag: K, values: Values = {}, ...inside: Node[]): SVGElementTagNameMap[K] {
  const node = document.createElementNS('http://www.w3.org/2000/svg', tag);
  for (const [name, value] of Object.entries(values)) {
    node.setAttribute(name, String(value));
  }
  node.append(...inside);
  return node;
}

export const group = (name: string, ...inside: Node[]) => shape('g', {class: name}, ...inside);

// The keys of a shortcut, one cap for each.
export function keys(caps: readonly string[]): HTMLElement {
  const box = element('span', '', 'keys');
  box.append(...caps.map(cap => element('kbd', cap)));
  return box;
}

// A theme as the browser sends it.
export function cloth(theme: WireTheme|null): SpaceTheme|null {
  const css = (color: number) => `#${color.toString(16).padStart(6, '0')}`;
  const stops = (list: readonly number[]): readonly [string, string, string] => {
    const first = css(list[0] ?? 0);
    return [first, css(list[1] ?? list[0] ?? 0), css(list[2] ?? list[0] ?? 0)];
  };
  return theme && {
    light: stops(theme.light),
    dark: stops(theme.dark),
    accentLight: css(theme.accentLight),
    accentDark: css(theme.accentDark),
    texture: theme.texture,
  };
}

// The page wears the cloth of its Space.
export function wear(theme: SpaceTheme|null) {
  const {style} = document.documentElement;
  for (const [name, dye] of Object.entries(DYE)) {
    style.setProperty(`--dye-${name}`, dye);
  }
  // The other Space of the pictures: a warm one next to a cold one.
  const accent = theme?.accentLight ?? DYE.sky, warm = accent.slice(1, 3) > accent.slice(5, 7);
  style.setProperty('--other', warm ? DYE.sky : DYE.orange);
  if (theme) {
    style.setProperty('--cloth', `light-dark(${theme.light[0]}, ${theme.dark[0]})`);
    style.setProperty('--open-accent', `light-dark(${theme.accentLight}, ${theme.accentDark})`);
  } else {
    style.removeProperty('--cloth');
    style.removeProperty('--open-accent');
  }
}

// A small balloon in the color of the Space.
export function balloon(): SVGSVGElement {
  const hull = 'M20 2C31 2 38 10 38 19.500C38 28 29 34 25.5 41H14.500C11 34 2 28 2 19.500C2 10 9 2 20 2Z';
  return shape('svg', {class: 'balloon', viewBox: '0 0 40 58', 'aria-hidden': 'true'},
    shape('path', {class: 'main', d: hull}),
    shape('path', {class: 'pale', d: 'M20 2C27 2 31 10 31 19.500C31 28 25 34 23 41H17C15 34 9 28 9 19.500C9 10 13 2 20 2Z'}),
    shape('path', {class: 'main', d: 'M20 2C22.5 2 24.5 10 24.5 19.500C24.5 28 22 34 21.3 41H18.700C18 34 15.5 28 15.5 19.500C15.5 10 17.5 2 20 2Z'}),
    shape('path', {class: 'rim', d: hull}),
    shape('path', {class: 'rim', d: 'M15.5 41.5 16.5 49M24.5 41.5 23.5 49'}),
    shape('rect', {class: 'basket', x: 15, y: 49, width: 10, height: 7.5, rx: 1.8}));
}
