// Draws the pictures for the window slots: the real sidebar of the app with
// sample tabs. The row above the tabs and the pages are stand-ins, so every
// picture made here is temporary until the real window is captured.

import {DYE} from '../../webui/lift/tokens.js';
import {cloths} from '../../webui/sidebar/cloths.js';
import type {Item, SidebarActions, SidebarModel, SpaceTheme, Tab} from '../../webui/sidebar/model.js';
import {mountSidebar} from '../../webui/sidebar/render.js';

const {red: RED, sky: BLUE, green: GREEN, navy: NAVY, orange: ORANGE, sun: YELLOW, cream: CREAM} = DYE;
const DISC = 'circle cx="8" cy="8" r="7"', SQUARE = 'rect x="1" y="1" width="14" height="14" rx="4"', TENT = 'path d="M8 1 15 15H1Z"';
const HALF = 'path d="M1 8a7 7 0 0 1 14 0Z"', LEAF = 'path d="M2 14C2 6 6 2 14 2c0 8-4 12-12 12Z"', BARS = 'path d="M2 6h4v8H2zM7 2h3v12H7zM11 8h3v6h-3z"';
const icon = (color: string, shape: string) =>
    `data:image/svg+xml,${encodeURIComponent(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16"><${shape} fill="${color}"/></svg>`)}`;

let count = 0;
const tab = (title: string, favicon: string, more: Partial<Tab> = {}): Tab => ({
  kind: 'tab', id: `t${++count}`, title, favicon, active: false, unloaded: false, changedUrl: null, multiselected: false, audible: false, ...more});
const folder = (name: string, items: Item[], collapsed = false): Item => ({kind: 'folder', id: `f${++count}`, name, collapsed, revealed: [], items});

// Cloth colors as the browser makes them (Desktop/webui/sidebar/demo.ts).
const SUN: SpaceTheme = {light: '#fde8bd', dark: '#3c301a', accentLight: cloths.Sun, accentDark: cloths.Sun};
const SKY: SpaceTheme = {light: '#d4e7f7', dark: '#233341', accentLight: cloths.Sky, accentDark: cloths.Sky};
const MEADOW: SpaceTheme = {light: '#cee1d4', dark: '#192f20', accentLight: cloths.Meadow, accentDark: cloths.Meadow};
const FLAME: SpaceTheme = {light: '#ffd5be', dark: '#502611', accentLight: cloths.Flame, accentDark: cloths.Flame};

interface Shot {host: string, tabs: (active: string) => Tab[], pinned?: Item[], page: string, active: string}

const pinned = (active: string): Item[] => [
  tab('Launch field', icon(GREEN, HALF)),
  folder('Spring trip', [
    tab('Cloud base', icon(BLUE, DISC), {active: active === 'Cloud base'}), tab('Crew list', icon(RED, SQUARE)), tab('Places to sleep', icon(NAVY, TENT)),
  ]),
  folder('Recipes', [tab('Bread', icon(ORANGE, DISC))], true),
];

const wind = `<nav><b>Six A.M.</b><span>Today</span><span>Fields</span><span>Pilots</span></nav><h1>Wind at six:<br>almost none</h1>
<div class="wind">${[[62, '5:00', RED], [38, '5:30', ORANGE], [26, '6:00', YELLOW], [31, '6:30', GREEN], [55, '7:00', BLUE], [100, '8:00', NAVY]]
  .map(([tall, time, color]) => `<i style="height:${tall}%;background:${color}">${time}</i>`).join('')}</div>
<div class="columns"><p>Launch before the sun has warmed the south slope. After eight the valley starts to breathe, and you go where it goes.</p><p>Fourteen balloons are on the list. The farmer at the east field asks for quiet, and for one bottle of something good.</p></div>`;
const chart = `<nav><b>Cloud base</b><span>Map</span><span>Table</span></nav><h2>Clear to<br>2,400 m</h2>
<svg class="map" viewBox="0 0 440 470" preserveAspectRatio="xMidYMid slice"><path fill="#cfe5c9" d="M0 0h440v470H0z"/>${[0, 1, 2, 3, 4].map(i =>
  `<path fill="none" stroke="#8fbf95" stroke-width="2.5" d="M${-20 + i * 26} ${470 - i * 18}C${70 + i * 18} ${300 - i * 24} ${190 + i * 16} ${360 - i * 34} ${270 + i * 14} ${220 - i * 22}S${420 - i * 4} ${150 - i * 20} 470 ${60 - i * 12}"/>`).join('')}
<path fill="none" stroke="#5fa9d6" stroke-width="17" stroke-linecap="round" d="M-10 120c90 20 110 90 190 100s120 70 280 150"/><path fill="none" stroke="${RED}" stroke-width="5" stroke-dasharray="2 13" stroke-linecap="round" d="M92 372C150 300 210 330 262 236S330 120 366 84"/>
<circle cx="92" cy="372" r="13" fill="${RED}"/><circle cx="366" cy="84" r="13" fill="${NAVY}"/><circle cx="366" cy="84" r="5" fill="#fff"/></svg>`;
const crew = `<nav><b>Crew list</b><span>Share</span></nav><h2>Who holds<br>the rope?</h2><ul>${[['Mila', 'Burner', true], ['Jonas', 'Crown line', true], ['Ada', 'Fan', true], ['Tomás', 'Chase car', false], ['Wen', 'Coffee', false]]
  .map(([who, job, done]) => `<li class="${done ? 'done' : ''}"><i></i><b>${who}</b><span>${job}</span></li>`).join('')}</ul>`;
const article = `<nav><b>The Long Way</b><span>Trips</span><span>Letters</span></nav><h1>Three days<br>over the valley</h1>
<div class="hills">${hills()}</div><div class="columns"><p>We came down beside <u>an inn with nine rooms</u> and one very calm dog. Nobody had planned it. That is the point of a balloon.</p><p>The second morning was colder. We ate bread on the grass and waited for the light to reach the river.</p></div>`;
const inn = `<nav><b>Nine Rooms</b><span>Stay</span><span>Eat</span></nav><div class="house"><svg viewBox="0 0 520 250" preserveAspectRatio="xMidYMax slice"><path fill="#ffcf73" d="M0 0h520v250H0z"/><circle cx="402" cy="84" r="40" fill="${CREAM}"/><path fill="${GREEN}" d="M0 190c120-50 260-40 520-14v74H0z"/><path fill="${RED}" d="m120 108 92-58 92 58z"/><path fill="${CREAM}" d="M138 108h148v92H138z"/>${[0, 1, 2].map(i =>
  `<rect x="${156 + i * 42}" y="124" width="24" height="28" rx="3" fill="${NAVY}"/>`).join('')}<rect x="198" y="164" width="26" height="36" rx="3" fill="${ORANGE}"/></svg></div><h2>Sleep above<br>the river</h2><p>Nine rooms, one long table, breakfast from six. Balloons may land on the lower field. Please wave first.</p>`;
const poster = `<nav><b>Fold &amp; Fly</b><span>Guides</span><span>Kits</span><span>About</span></nav><h1>How to fold<br>an envelope</h1><p class="lead">Two people, one long sheet, ten minutes.</p>
${crown()}`;

// The top of a balloon that lies on the table: stripes that turn into one point.
function crown() {
  const colors = [NAVY, CREAM, YELLOW, NAVY, CREAM, GREEN, YELLOW, CREAM, BLUE, YELLOW, CREAM, NAVY];
  const at = (angle: number, radius: number) => `${600 + Math.cos(angle) * radius * 1.12} ${560 - Math.sin(angle) * radius}`;
  const gore = (i: number) => {
    const a = i / 12 * Math.PI * 1.1 - .16, b = a + Math.PI * 1.1 / 12;
    return `M600 560Q${at(a + .34, 300)} ${at(a, 520)}Q${at((a + b) / 2, 556)} ${at(b, 520)}Q${at(b + .34, 300)} 600 560Z`;
  };
  return `<svg class="fold" viewBox="0 0 1200 560">${colors.map((color, i) => `<path fill="${color}" d="${gore(i)}"/>`).join('')}</svg>`;
}

function hills() {
  return `<svg viewBox="0 0 960 330" preserveAspectRatio="xMidYMid slice"><path fill="#8ec9e8" d="M0 0h960v330H0z"/><circle cx="770" cy="86" r="42" fill="${CREAM}"/><path fill="#5aa6c9" d="M0 190 170 90l130 80 150-110 190 130 130-70 190 110v100H0z"/><path fill="${GREEN}" d="M0 246c170-70 330 10 480-26s300-40 480 14v96H0z"/><path fill="#17805e" d="M0 292c240-40 420 26 620-10s250-10 340 4v44H0z"/>
<g transform="translate(330 40)"><path fill="${RED}" d="M50 0C16 0 0 26 0 50c0 34 34 54 40 76h20c6-22 40-42 40-76C100 26 84 0 50 0z"/><path fill="${CREAM}" d="M50 0C34 8 28 30 28 50c0 34 14 54 16 76h12c2-22 16-42 16-76C72 30 66 8 50 0z"/><path fill="#9a5a2a" d="M41 136h18v15H41z"/></g></svg>`;
}

const loose = (active: string) => [
  tab('Wind at six', icon(ORANGE, BARS), {active: active === 'Wind at six'}), tab('Fabric samples', icon(NAVY, LEAF)), tab('Knots', icon(RED, TENT)), tab('The Long Way', icon(GREEN, LEAF), {active: active === 'The Long Way'})];

const shots: Record<string, Shot> = {
  tabs: {host: 'sixam.example', active: 'Wind at six', tabs: loose, page: `<article>${wind}</article>`},
  split: {
    host: 'cloudbase.example', active: '', page: `<article class="half">${chart}</article><article class="half crew">${crew}</article>`,
    tabs: () => [tab('Cloud base', icon(BLUE, DISC), {splitId: 's', active: true}), tab('Crew list', icon(RED, SQUARE), {splitId: 's'}), ...loose('')]},
  peek: {
    host: 'longway.example', active: 'The Long Way', page: `<article>${article}</article><div class="shade"></div><article class="peek">${inn}</article>`,
    tabs: () => loose('The Long Way').map(t => (t.active ? {...t, peek: {favicon: icon(ORANGE, HALF), title: 'Nine Rooms'}} : t))},
  compact: {host: '', active: '', tabs: () => [], page: `<article class="poster">${poster}</article>`},
  land: {host: 'open.example', active: '', page: `<article class="end">${crown()}</article>`, tabs: () => [tab('Download Open', 'mark.png', {active: true}), ...loose('')]},
};

const name = new URLSearchParams(location.search).get('shot')!, shot = shots[name]!;
document.documentElement.setAttribute('shot', name);
document.querySelector('[data-demo="urlbar-input"]')!.textContent = shot.host;
document.querySelector('main')!.innerHTML = shot.page;
const names: Array<[string, string, SpaceTheme]> = [['Morning', '🎈', SUN], ['Work', '💼', SKY], ['Garden', '🌱', MEADOW], ['Kitchen', '🍳', FLAME]];
const essentials = [[RED, DISC], [BLUE, HALF], [GREEN, LEAF], [NAVY, SQUARE], [ORANGE, TENT], [YELLOW, BARS]].map(([c, s], i) => tab(`Essential ${i + 1}`, icon(c!, s!)));
const model: SidebarModel = {
  serial: 1, essentials, activeSpaceId: 'Morning', spaces: names.map(([id, face]) => ({id, name: id, icon: face})),
  pages: names.map(([id, , theme]) => ({id, theme, essentials: '', resumeTab: null, pinned: [], tabs: []})),
  otherEssentials: new Map(), pinned: pinned(shot.active), tabs: shot.tabs(shot.active)};
const nothing = new Proxy({}, {get: () => () => {}}) as SidebarActions;
mountSidebar(document.querySelector<HTMLElement>('[data-demo="sidebar-view"]')!, nothing).render(model);
document.documentElement.style.setProperty('--column', SUN.light);
