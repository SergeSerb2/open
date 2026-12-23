// The window pictures of the film: the real sidebar and the real command bar of
// the app, with sample data. The row above the tabs and the pages are stand-ins.
// The same names take the captures of the real app later (README.md).

import {DYE} from '../../webui/lift/tokens.js';
import {mountUrlbar} from '../../webui/overlays/urlbar/render.js';
import {cloths} from '../../webui/sidebar/cloths.js';
import type {Item, SidebarActions, SidebarModel, Space, SpaceTheme, Tab} from '../../webui/sidebar/model.js';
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

const SUN: SpaceTheme = {texture: .5, light: ['#fdeabf', '#fdeabf', '#fbdc9f'], dark: ['#3c301a', '#3c301a', '#3c301a'], accentLight: cloths.Sun, accentDark: cloths.Sun};
const SKY: SpaceTheme = {texture: .5, light: ['#d6e8f8', '#d6e8f8', '#b9d8f2'], dark: ['#1d3145', '#1d3145', '#1d3145'], accentLight: cloths.Sky, accentDark: cloths.Sky};
const MEADOW: SpaceTheme = {texture: .5, light: ['#cee1d4', '#cee1d4', '#cee1d4'], dark: ['#192f20', '#192f20', '#192f20'], accentLight: cloths.Meadow, accentDark: cloths.Meadow};
const FLAME: SpaceTheme = {texture: .5, light: ['#ffe0cd', '#ffe0cd', '#ffc9ab'], dark: ['#502611', '#502611', '#502611'], accentLight: cloths.Flame, accentDark: cloths.Flame};

const nav = (name: string, ...items: string[]) => `<nav><b>${name}</b>${items.map(i => `<span>${i}</span>`).join('')}</nav>`;
const columns = (...texts: string[]) => `<div class="columns">${texts.map(t => `<p>${t}</p>`).join('')}</div>`;
const wind = `${nav('Six A.M.', 'Today', 'Fields', 'Pilots')}<h1>Wind at six:<br>almost none</h1>
<div class="wind">${[[62, '5:00', RED], [38, '5:30', ORANGE], [26, '6:00', YELLOW], [31, '6:30', GREEN], [55, '7:00', BLUE], [100, '8:00', NAVY]]
  .map(([tall, time, color]) => `<i style="height:${tall}%;background:${color}">${time}</i>`).join('')}</div>
${columns('Launch before the sun has warmed the south slope. After eight the valley starts to breathe, and you go where it goes.', 'Fourteen balloons are on the list. The farmer at the east field asks for quiet, and for one bottle of something good.')}`;
const chart = `${nav('Cloud base', 'Map', 'Table')}<h2>Clear to<br>2,400 m</h2>
<svg class="map" viewBox="0 0 440 470" overflow="visible" preserveAspectRatio="xMidYMid meet"><path fill="#cfe5c9" d="M-900 0h2240v640H-900z"/>${[0, 1, 2, 3, 4].map(i =>
  `<path fill="none" stroke="#8fbf95" stroke-width="2.5" d="M${-20 + i * 26} ${470 - i * 18}C${70 + i * 18} ${300 - i * 24} ${190 + i * 16} ${360 - i * 34} ${270 + i * 14} ${220 - i * 22}S${420 - i * 4} ${150 - i * 20} 470 ${60 - i * 12}"/>`).join('')}
<path fill="none" stroke="#5fa9d6" stroke-width="17" stroke-linecap="round" d="M-400 60C-200 40-100 100-10 120c90 20 110 90 190 100s120 70 280 150 200 60 380 90"/><path fill="none" stroke="${RED}" stroke-width="5" stroke-dasharray="2 13" stroke-linecap="round" d="M92 372C150 300 210 330 262 236S330 120 366 84"/>
<circle cx="92" cy="372" r="13" fill="${RED}"/><circle cx="366" cy="84" r="13" fill="${NAVY}"/><circle cx="366" cy="84" r="5" fill="#fff"/></svg>`;
const crew = `${nav('Crew list', 'Share')}<h2>Who holds<br>the rope?</h2><ul>${[['Mila', 'Burner', 1], ['Jonas', 'Crown line', 1], ['Ada', 'Fan', 1], ['Tomás', 'Chase car', 0], ['Wen', 'Coffee', 0]]
  .map(([who, job, done]) => `<li class="${done ? 'done' : ''}"><i></i><b>${who}</b><span>${job}</span></li>`).join('')}</ul>`;
const hills = `<svg viewBox="0 0 960 330" preserveAspectRatio="xMidYMid slice"><path fill="#8ec9e8" d="M0 0h960v330H0z"/><circle cx="770" cy="86" r="42" fill="${CREAM}"/><path fill="#5aa6c9" d="M0 190 170 90l130 80 150-110 190 130 130-70 190 110v100H0z"/><path fill="${GREEN}" d="M0 246c170-70 330 10 480-26s300-40 480 14v96H0z"/><path fill="#17805e" d="M0 292c240-40 420 26 620-10s250-10 340 4v44H0z"/></svg>`;
const article = `${nav('The Long Way', 'Trips', 'Letters')}<h1>Three days<br>over the valley</h1><div class="hills">${hills}</div>
${columns('We came down beside <u>an inn with nine rooms</u> and one very calm dog. Nobody had planned it. That is the point of a balloon.', 'The second morning was colder. We ate bread on the grass and waited for the light to reach the river.')}`;
const inn = `${nav('Nine Rooms', 'Stay', 'Eat')}<div class="house"><svg viewBox="0 0 520 250" preserveAspectRatio="xMidYMax slice"><path fill="#ffcf73" d="M0 0h520v250H0z"/><circle cx="402" cy="84" r="40" fill="${CREAM}"/><path fill="${GREEN}" d="M0 190c120-50 260-40 520-14v74H0z"/><path fill="${RED}" d="m120 108 92-58 92 58z"/><path fill="${CREAM}" d="M138 108h148v92H138z"/>${[0, 1, 2].map(i =>
  `<rect x="${156 + i * 42}" y="124" width="24" height="28" rx="3" fill="${NAVY}"/>`).join('')}<rect x="198" y="164" width="26" height="36" rx="3" fill="${ORANGE}"/></svg></div><h2>Sleep above<br>the river</h2><p>Nine rooms, one long table, breakfast from six. Balloons may land on the lower field. Please wave first.</p>`;
const crown = (() => {
  const colors = [NAVY, CREAM, YELLOW, NAVY, CREAM, GREEN, YELLOW, CREAM, BLUE, YELLOW, CREAM, NAVY];
  const at = (angle: number, radius: number) => `${600 + Math.cos(angle) * radius * 1.12} ${560 - Math.sin(angle) * radius}`;
  return `<svg class="fold" viewBox="0 0 1200 560">${colors.map((color, i) => {
    const a = i / 12 * Math.PI * 1.1 - .16, b = a + Math.PI * 1.1 / 12;
    return `<path fill="${color}" d="M600 560Q${at(a + .34, 300)} ${at(a, 520)}Q${at((a + b) / 2, 556)} ${at(b, 520)}Q${at(b + .34, 300)} 600 560Z"/>`;
  }).join('')}</svg>`;
})();
const poster = (name: string, items: string[], title: string, lead: string) => `<article class="poster">${nav(name, ...items)}<h1>${title}</h1><p class="lead">${lead}</p>${crown}</article>`;
const seats = `${nav('Night train', 'Seats', 'Food')}<h2>Two seats<br>by the window</h2><div class="seats">${Array.from({length: 24}, (_, i) => `<i class="${i === 9 || i === 10 ? 'mine' : [2, 3, 7, 14, 15, 20].includes(i) ? 'gone' : ''}"></i>`).join('')}</div><div class="pay"><span>Tomorrow, 21:40</span><b>Buy 2 tickets</b></div>`;

const loose = (active = '') => [
  tab('Wind at six', icon(ORANGE, BARS), {active: active === 'wind'}), tab('Fabric samples', icon(NAVY, LEAF)), tab('Knots', icon(RED, TENT)), tab('The Long Way', icon(GREEN, LEAF), {active: active === 'long'})];
const pins = (open: boolean): Item[] => [
  tab('Launch field', icon(GREEN, HALF)),
  folder('Spring trip', [tab('Cloud base', icon(BLUE, DISC)), tab('Crew list', icon(RED, SQUARE)), tab('Places to sleep', icon(NAVY, TENT))], !open),
  folder('Recipes', [tab('Bread', icon(ORANGE, DISC))], true)];
const work = [folder('Flight plan', [tab('Permits', icon(ORANGE, SQUARE)), tab('Weather map', icon(YELLOW, DISC))]), tab('Radio list', icon(RED, HALF))];
const workTabs = (active: string) => [
  ...(active === 'split' ? [tab('Cloud base', icon(BLUE, DISC), {splitId: 's', active: true}), tab('Crew list', icon(RED, SQUARE), {splitId: 's'})] :
    [tab('Cloud base', icon(BLUE, DISC), {active: active === 'chart'}), tab('Crew list', icon(RED, SQUARE))]),
  tab('The Long Way', icon(GREEN, LEAF), {active: active === 'long'}), tab('Fabric samples', icon(NAVY, LEAF))];

interface Shot {host: string, space: string, pinned: Item[], tabs: Tab[], page: string, dark?: boolean}
const full = (page: string, kind = '') => `<article class="${kind}">${page}</article>`;
const shots: Record<string, () => Shot> = {
  morning: () => ({host: 'sixam.example', space: 'Morning', pinned: pins(false), tabs: loose('wind'), page: full(wind)}),
  folder: () => ({host: 'sixam.example', space: 'Morning', pinned: pins(true), tabs: loose('wind'), page: full(wind)}),
  calm: () => ({host: 'sixam.example', space: 'Morning', pinned: pins(true), tabs: loose('wind'), page: full(wind)}),
  work: () => ({host: 'cloudbase.example', space: 'Work', pinned: work, tabs: workTabs('chart'), page: full(chart, 'wide')}),
  split: () => ({host: 'cloudbase.example', space: 'Work', pinned: work, tabs: workTabs('split'), page: full(chart, 'half') + full(crew, 'half crew')}),
  article: () => ({host: 'longway.example', space: 'Work', pinned: work, tabs: workTabs('long'), page: full(article)}),
  helper: () => ({host: 'nighttrain.example', space: 'Helper', pinned: [], tabs: [tab('Night train', icon(YELLOW, HALF), {active: true, agent: true}), tab('Timetable', icon(BLUE, BARS)), tab('Weather', icon(GREEN, DISC))], page: full(seats, 'train')}),
  french: () => ({host: '', space: 'Work', pinned: [], tabs: [], page: poster('Plier &amp; Voler', ['Guides', 'Kits', 'Contact'], 'Comment plier<br>une enveloppe', 'Deux personnes, une longue toile, dix minutes.')}),
  english: () => ({host: '', space: 'Work', pinned: [], tabs: [], page: poster('Fold &amp; Fly', ['Guides', 'Kits', 'Contact'], 'How to fold<br>an envelope', 'Two people, one long sheet, ten minutes.')}),
};
const COMPACT = ['french', 'english'];
// Parts that fly alone. The box is what the picture shows of the window.
const parts: Record<string, () => string> = {crew: () => full(crew, 'half crew'), inn: () => full(inn, 'peek')};

const site = (color: string, shape: string) => [icon(color, shape)];
const row = (kind: number, title: string, detail: string, hint: string, favicons: string[], accent = '') =>
    ({id: title, kind, title, detail, hint, url: null, tabId: null, shortcut: null, favicons, accent, selected: false});
const rows = {
  wind: row(4, 'Wind at six', 'sixam.example', 'Switch to Tab', site(ORANGE, BARS)), long: row(4, 'The Long Way', 'longway.example', 'Switch to Tab', site(GREEN, LEAF)),
  knots: row(4, 'Knots', 'knots.example', 'Switch to Tab', site(RED, TENT)), work: row(7, 'Work', 'Space', 'Switch to Space', [], cloths.Sky), fold: row(1, 'Wool and fabric', 'fabric.example/wool', '', site(NAVY, LEAF)),
  split: row(6, 'New Split View', '', '', []), search: row(2, 'workshop near me', '', '', []), fabric: row(4, 'Fabric samples', 'fabric.example', 'Switch to Tab', site(NAVY, LEAF))};
const bars: Record<string, [string, Array<keyof typeof rows>]> = {
  'bar-0': ['', ['wind', 'fabric', 'knots', 'long']], 'bar-1': ['w', ['wind', 'work', 'fold', 'long']], 'bar-2': ['wo', ['work', 'fold', 'search', 'split']], 'bar-3': ['work', ['work', 'search', 'fold', 'split']]};

const name = new URLSearchParams(location.search).get('shot')!, root = document.documentElement, main = document.querySelector('main')!;
root.setAttribute('shot', name);
if (bars[name]) {
  root.setAttribute('part', 'bar');
  const [value, list] = bars[name]!, nothing = new Proxy({}, {get: () => () => {}});
  mountUrlbar(document.body, nothing as never)({notification: null, newtab: true, accent: '', value, start: value.length, end: value.length, mode: 0, site: '', siteFavicon: '', tabSite: '',
    results: list.map((id, i) => ({...rows[id], selected: i === 0}))} as never);
} else if (parts[name]) {
  root.setAttribute('part', name);
  main.innerHTML = parts[name]!();
} else {
  const shot = shots[name]!();
  if (COMPACT.includes(name)) {
    root.setAttribute('compact', '');
  }
  document.querySelector('[data-demo="urlbar-input"]')!.textContent = shot.host;
  main.innerHTML = shot.page;
  const spaces: Array<[string, string, SpaceTheme]> = [['Morning', 'M', SUN], ['Work', 'W', SKY], ['Garden', 'G', MEADOW], ['Helper', 'H', FLAME]];
  const essentials = [[RED, DISC], [BLUE, HALF], [GREEN, LEAF], [NAVY, SQUARE], [ORANGE, TENT], [YELLOW, BARS]].map(([c, s], i) => tab(`Essential ${i + 1}`, icon(c!, s!)));
  const model: SidebarModel = {
    serial: 1, essentials: shot.space === 'Helper' ? [] : essentials, activeSpaceId: shot.space,
    spaces: spaces.map(([id, face]): Space => ({id, name: id, icon: face, agent: id === 'Helper' && shot.space === 'Helper' ? {name: 'Helper', paused: false} : null})),
    pages: spaces.map(([id, , theme]) => ({id, theme, essentials: '', resumeTab: null, pinned: [], tabs: []})),
    otherEssentials: new Map(), pinned: shot.pinned, tabs: shot.tabs};
  mountSidebar(document.querySelector<HTMLElement>('[data-demo="sidebar-view"]')!, new Proxy({}, {get: () => () => {}}) as SidebarActions).render(model);
  root.style.setProperty('--frame', `linear-gradient(${spaces.find(([id]) => id === shot.space)![2].light.join()})`);
}
