/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 *
 * Original geometric inline SVG icons for Open Desktop Library and Settings.
 */

const SVG_NS = 'http://www.w3.org/2000/svg';

export function svgIcon(
    name: string,
    size = 16,
    className = ''): SVGSVGElement {
  const svg = document.createElementNS(SVG_NS, 'svg');
  svg.setAttribute('viewBox', '0 0 20 20');
  svg.setAttribute('width', String(size));
  svg.setAttribute('height', String(size));
  svg.setAttribute('fill', 'none');
  svg.setAttribute('stroke', 'currentColor');
  svg.setAttribute('stroke-width', '1.6');
  svg.setAttribute('stroke-linecap', 'round');
  svg.setAttribute('stroke-linejoin', 'round');
  svg.setAttribute('aria-hidden', 'true');
  if (className)
    svg.setAttribute('class', className);

  const add = (tag: string, attrs: Record<string, string>) => {
    const child = document.createElementNS(SVG_NS, tag);
    for (const [k, v] of Object.entries(attrs))
      child.setAttribute(k, v);
    svg.appendChild(child);
  };

  switch (name) {
    case 'history':
      add('circle', {cx: '10', cy: '10', r: '7.2'});
      add('path', {d: 'M10 6v4.2l2.8 1.8'});
      break;
    case 'archive':
      add('rect', {x: '3', y: '4', width: '14', height: '4', rx: '1.4'});
      add('path', {d: 'M4.3 8v6.2a1.8 1.8 0 0 0 1.8 1.8h7.8a1.8 1.8 0 0 0 1.8-1.8V8'});
      add('path', {d: 'M8 11.2h4'});
      break;
    case 'downloads':
      add('path', {d: 'M10 3.5v9'});
      add('path', {d: 'M6.5 9.5L10 13l3.5-3.5'});
      add('path', {d: 'M4 15.5h12'});
      break;
    case 'media':
      add('rect', {x: '3', y: '4', width: '14', height: '12', rx: '2.2'});
      add('circle', {cx: '7.5', cy: '8', r: '1.3'});
      add('path', {d: 'M3.5 14l3.8-3.6 2.8 2.6 2.2-2 4.2 3'});
      break;
    case 'boosts':
      add('path', {d: 'M11.2 2.5L4.8 11h4.8l-.8 6.5 6.4-8.5h-4.8z'});
      break;
    case 'spaces':
      add('rect', {x: '3', y: '3.5', width: '6', height: '6', rx: '1.5'});
      add('rect', {x: '11', y: '3.5', width: '6', height: '6', rx: '1.5'});
      add('rect', {x: '3', y: '11', width: '6', height: '5.5', rx: '1.5'});
      add('rect', {x: '11', y: '11', width: '6', height: '5.5', rx: '1.5'});
      break;
    case 'space-routing':
      add('circle', {cx: '5', cy: '5.5', r: '2'});
      add('circle', {cx: '15', cy: '5.5', r: '2'});
      add('circle', {cx: '15', cy: '14.5', r: '2'});
      add('path', {d: 'M7 5.5h6M5 7.5v3a4 4 0 0 0 4 4h4'});
      break;
    case 'search':
      add('circle', {cx: '9', cy: '9', r: '5.5'});
      add('path', {d: 'M13.2 13.2L17 17'});
      break;
    case 'close':
      add('path', {d: 'M5.5 5.5l9 9M14.5 5.5l-9 9'});
      break;
    case 'plus':
      add('path', {d: 'M10 4.5v11M4.5 10h11'});
      break;
    case 'minus':
      add('path', {d: 'M4.5 10h11'});
      break;
    case 'chevron-left':
      add('path', {d: 'M12.5 5l-5 5 5 5'});
      break;
    case 'chevron-right':
      add('path', {d: 'M7.5 5l5 5-5 5'});
      break;
    case 'chevron-down':
      add('path', {d: 'M5.5 7.5l4.5 5 4.5-5'});
      break;
    case 'chevron-up':
      add('path', {d: 'M5.5 12.5l4.5-5 4.5 5'});
      break;
    case 'lock':
      add('rect', {x: '4.5', y: '9', width: '11', height: '7.5', rx: '1.8'});
      add('path', {d: 'M7 9V6.5a3 3 0 0 1 6 0V9'});
      break;
    case 'customize':
      add('path', {d: 'M4 6h12M4 10h12M4 14h12'});
      add('circle', {cx: '7.5', cy: '6', r: '1.4', fill: 'currentColor'});
      add('circle', {cx: '12.5', cy: '10', r: '1.4', fill: 'currentColor'});
      add('circle', {cx: '8.5', cy: '14', r: '1.4', fill: 'currentColor'});
      break;
    case 'trash':
      add('path', {d: 'M4.5 6h11M8 6V4.2h4V6M6 6l.7 10h6.6L14 6'});
      break;
    case 'pause':
      add('path', {d: 'M7.5 5.5v9M12.5 5.5v9'});
      break;
    case 'play':
      add('path', {d: 'M7 5l8 5-8 5z', fill: 'currentColor'});
      break;
    case 'retry':
      add('path', {d: 'M15.5 10a5.5 5.5 0 1 1-1.6-3.9'});
      add('path', {d: 'M15.5 4.2v3.3h-3.3'});
      break;
    case 'folder':
      add('path', {d: 'M3 6.2a1.7 1.7 0 0 1 1.7-1.7h3.4l1.7 1.8h5.5A1.7 1.7 0 0 1 17 8v6.8a1.7 1.7 0 0 1-1.7 1.7H4.7A1.7 1.7 0 0 1 3 14.8z'});
      break;
    case 'edit':
      add('path', {d: 'M13.6 3.8l2.6 2.6-8.6 8.6-3.4.8.8-3.4z'});
      break;
    case 'external':
      add('path', {d: 'M7.5 5.5h7v7M14.5 5.5l-8.5 8.5'});
      break;
    case 'more':
      add('circle', {cx: '5', cy: '10', r: '1.2', fill: 'currentColor', stroke: 'none'});
      add('circle', {cx: '10', cy: '10', r: '1.2', fill: 'currentColor', stroke: 'none'});
      add('circle', {cx: '15', cy: '10', r: '1.2', fill: 'currentColor', stroke: 'none'});
      break;
    case 'about':
      add('circle', {cx: '10', cy: '10', r: '7.5'});
      add('circle', {cx: '10', cy: '6.5', r: '1', fill: 'currentColor', stroke: 'none'});
      add('path', {d: 'M9 9.5h1V14'});
      break;
    case 'general':
      add('circle', {cx: '10', cy: '10', r: '2.6'});
      add('path', {d: 'M10 3.2v1.8M10 15v1.8M3.2 10H5M15 10h1.8M5.2 5.2l1.3 1.3M13.5 13.5l1.3 1.3M14.8 5.2l-1.3 1.3M6.5 13.5l-1.3 1.3'});
      break;
    case 'appearance':
      add('rect', {x: '3', y: '4', width: '14', height: '12', rx: '2'});
      add('path', {d: 'M7.5 4v12'});
      break;
    case 'tabs':
      add('rect', {x: '3', y: '4.5', width: '14', height: '11', rx: '2'});
      add('path', {d: 'M3 8.5h14M8.5 4.5v4'});
      break;
    case 'containers':
      add('rect', {x: '3.5', y: '3.5', width: '5.5', height: '5.5', rx: '1.2'});
      add('rect', {x: '11', y: '3.5', width: '5.5', height: '5.5', rx: '1.2'});
      add('rect', {x: '3.5', y: '11', width: '5.5', height: '5.5', rx: '1.2'});
      add('circle', {cx: '13.8', cy: '13.8', r: '2.7'});
      break;
    case 'links':
      add('path', {d: 'M8.2 11.8l3.6-3.6'});
      add('path', {d: 'M10.5 6.5l1.8-1.8a2.8 2.8 0 0 1 4 4l-1.8 1.8'});
      add('path', {d: 'M9.5 13.5l-1.8 1.8a2.8 2.8 0 0 1-4-4l1.8-1.8'});
      break;
    case 'integrations':
      add('rect', {x: '3', y: '3.5', width: '5.5', height: '5.5', rx: '1.4'});
      add('rect', {x: '11.5', y: '11', width: '5.5', height: '5.5', rx: '1.4'});
      add('path', {d: 'M8.5 6.2h2.5a2 2 0 0 1 2 2V11'});
      add('path', {d: 'M11.5 13.8H9a2 2 0 0 1-2-2V9'});
      break;
    case 'language':
      add('circle', {cx: '10', cy: '10', r: '7'});
      add('path', {d: 'M3.2 10h13.6M10 3a10 10 0 0 1 0 14M10 3a10 10 0 0 0 0 14'});
      break;
    case 'shortcuts':
      add('rect', {x: '2.5', y: '5', width: '15', height: '10', rx: '2'});
      add('path', {d: 'M5.5 8.5h1.5M9.2 8.5h1.6M13 8.5h1.5M6.5 12h7'});
      break;
    case 'agents':
      add('rect', {x: '4', y: '6.5', width: '12', height: '9', rx: '2.5'});
      add('path', {d: 'M10 6.5V3.5M7.8 10v1.6M12.2 10v1.6'});
      break;
    case 'advanced':
      add('path', {d: 'M6 4v12M14 4v12M3.5 8h5M11.5 12h5'});
      break;
    case 'privacy':
      add('path', {d: 'M10 3l6 2.5v4.5c0 3.7-2.6 6.2-6 7.5-3.4-1.3-6-3.8-6-7.5V5.5z'});
      break;
    case 'passwords':
      add('circle', {cx: '7.5', cy: '10', r: '3'});
      add('path', {d: 'M10.5 10h6.5M14.5 10v2.5M16.5 10v2'});
      break;
    case 'permissions':
      add('path', {d: 'M4 6h12M4 10h12M4 14h12'});
      add('circle', {cx: '13', cy: '6', r: '1.3', fill: 'currentColor'});
      add('circle', {cx: '7', cy: '10', r: '1.3', fill: 'currentColor'});
      add('circle', {cx: '12', cy: '14', r: '1.3', fill: 'currentColor'});
      break;
    case 'accessibility':
      add('circle', {cx: '10', cy: '4.8', r: '1.5'});
      add('path', {d: 'M4.5 8h11M10 8v4l-2.5 4.5M10 12l2.5 4.5'});
      break;
    case 'check':
      add('path', {d: 'M4.5 10.5l3.5 3.5 7.5-8'});
      break;
    case 'fingerprint':
      add('circle', {cx: '10', cy: '10', r: '6.5'});
      add('circle', {cx: '10', cy: '10', r: '3.5'});
      add('circle', {cx: '10', cy: '10', r: '1', fill: 'currentColor'});
      break;
    case 'briefcase':
      add('rect', {x: '3', y: '6.5', width: '14', height: '9.5', rx: '1.8'});
      add('path', {d: 'M7.5 6.5V5a1.5 1.5 0 0 1 1.5-1.5h2A1.5 1.5 0 0 1 12.5 5v1.5'});
      break;
    case 'dollar':
      add('path', {d: 'M10 3.5v13M13 6.5a2.5 2.5 0 0 0-2.5-1.5H9a2 2 0 0 0 0 4h2a2 2 0 0 1 0 4H8.5A2.5 2.5 0 0 1 6 11.5'});
      break;
    case 'cart':
      add('path', {d: 'M3 4.5h2l1.8 8h8.5l1.5-5.5H6'});
      add('circle', {cx: '8', cy: '15.5', r: '1.2'});
      add('circle', {cx: '14.5', cy: '15.5', r: '1.2'});
      break;
    case 'circle':
      add('circle', {cx: '10', cy: '10', r: '5.5', fill: 'currentColor', stroke: 'none'});
      break;
    case 'gift':
      add('rect', {x: '3.5', y: '8', width: '13', height: '8.5', rx: '1.4'});
      add('path', {d: 'M10 8v8.5M3.5 11.5h13M10 8C8 8 6.5 6.5 7.2 5.2s2.8.8 2.8 2.8zm0 0c2 0 3.5-1.5 2.8-2.8S10 6 10 8z'});
      break;
    case 'vacation':
      add('circle', {cx: '10', cy: '10', r: '4'});
      add('path', {d: 'M10 2.8v2M10 15.2v2M2.8 10h2M15.2 10h2M5 5l1.4 1.4M13.6 13.6L15 15M15 5l-1.4 1.4M6.4 13.6L5 15'});
      break;
    case 'food':
      add('path', {d: 'M7 3.5v13M5 3.5v4a2 2 0 0 0 4 0v-4M14 3.5v13M14 3.5c2 1 2 5 0 6'});
      break;
    case 'pet':
      add('circle', {cx: '6.5', cy: '7', r: '1.3', fill: 'currentColor', stroke: 'none'});
      add('circle', {cx: '10', cy: '5.5', r: '1.3', fill: 'currentColor', stroke: 'none'});
      add('circle', {cx: '13.5', cy: '7', r: '1.3', fill: 'currentColor', stroke: 'none'});
      add('path', {d: 'M6.5 13.5c0-2 1.6-3.5 3.5-3.5s3.5 1.5 3.5 3.5c0 1.4-1 2.2-3.5 2.2s-3.5-.8-3.5-2.2z'});
      break;
    case 'tree':
      add('path', {d: 'M10 3l5.5 9.5h-11zM10 12.5V17'});
      break;
    case 'chill':
      add('path', {d: 'M4 8.5h10v3.5a4 4 0 0 1-4 4H8a4 4 0 0 1-4-4zM14 9.5h1.8a1.7 1.7 0 0 1 0 3.4H14'});
      break;
    case 'fence':
      add('path', {d: 'M5 5v11M10 5v11M15 5v11M3.5 8.5h13M3.5 13h13'});
      break;
    default:
      add('circle', {cx: '10', cy: '10', r: '6'});
      break;
  }
  return svg;
}

export const CONTAINER_COLORS: Array<{id: string; hex: string; label: string}> = [
  {id: 'blue', hex: '#37adff', label: 'Blue'},
  {id: 'turquoise', hex: '#00c79a', label: 'Turquoise'},
  {id: 'green', hex: '#51cd00', label: 'Green'},
  {id: 'yellow', hex: '#ffcb00', label: 'Yellow'},
  {id: 'orange', hex: '#ff9f00', label: 'Orange'},
  {id: 'red', hex: '#ff613d', label: 'Red'},
  {id: 'pink', hex: '#ff4bda', label: 'Pink'},
  {id: 'purple', hex: '#af51f5', label: 'Purple'},
  {id: 'toolbar', hex: '#8e8e93', label: 'Gray'},
];

export const CONTAINER_ICONS: string[] = [
  'fingerprint',
  'briefcase',
  'dollar',
  'cart',
  'circle',
  'gift',
  'vacation',
  'food',
  'pet',
  'tree',
  'chill',
  'fence',
];

export function containerColorHex(color: string): string {
  return CONTAINER_COLORS.find(c => c.id === color)?.hex ?? '#37adff';
}

export function layoutThumbnail(kind: 'single' | 'multiple' | 'collapsed'): SVGSVGElement {
  const svg = document.createElementNS(SVG_NS, 'svg');
  svg.setAttribute('viewBox', '0 0 84 56');
  svg.setAttribute('width', '84');
  svg.setAttribute('height', '56');
  svg.setAttribute('aria-hidden', 'true');
  svg.setAttribute('class', 'layout-thumb');

  const rect = (x: number, y: number, w: number, h: number, rx: number, cls: string) => {
    const r = document.createElementNS(SVG_NS, 'rect');
    r.setAttribute('x', String(x));
    r.setAttribute('y', String(y));
    r.setAttribute('width', String(w));
    r.setAttribute('height', String(h));
    r.setAttribute('rx', String(rx));
    r.setAttribute('class', cls);
    svg.appendChild(r);
  };

  rect(1, 1, 82, 54, 7, 'thumb-frame');
  if (kind === 'single') {
    rect(5, 5, 20, 46, 4, 'thumb-sidebar');
    rect(8, 9, 14, 5, 2, 'thumb-urlbar');
    rect(8, 18, 14, 4, 1.5, 'thumb-tab');
    rect(8, 25, 14, 4, 1.5, 'thumb-tab');
    rect(29, 5, 50, 46, 4, 'thumb-content');
  } else if (kind === 'multiple') {
    rect(5, 5, 74, 8, 3, 'thumb-topbar');
    rect(24, 7, 36, 4, 2, 'thumb-urlbar');
    rect(5, 16, 20, 35, 4, 'thumb-sidebar');
    rect(8, 20, 14, 4, 1.5, 'thumb-tab');
    rect(8, 27, 14, 4, 1.5, 'thumb-tab');
    rect(29, 16, 50, 35, 4, 'thumb-content');
  } else {
    rect(5, 5, 74, 8, 3, 'thumb-topbar');
    rect(24, 7, 36, 4, 2, 'thumb-urlbar');
    rect(5, 16, 10, 35, 4, 'thumb-sidebar');
    rect(7.5, 20, 5, 5, 1.5, 'thumb-tab');
    rect(7.5, 28, 5, 5, 1.5, 'thumb-tab');
    rect(19, 16, 60, 35, 4, 'thumb-content');
  }
  return svg;
}
