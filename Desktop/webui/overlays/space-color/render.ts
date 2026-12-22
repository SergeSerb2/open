// Space color picker overlay: DOM renderer, live drag, keyboard and throttle.

import type {SpaceColorModel} from '../../overlays.mojom-webui.js';
import type {Rgb} from './field.js';
import {atRgb, drawField, hueName, nearestFieldPos, nextDotPos, resolvePreview, rgbCss} from './field.js';
import type {PickerActions} from './model.js';
import {dotLabel, findClothName, kClothList, kStrings, sameRgb, toStops} from './model.js';

const kFieldW = 296;
const kFieldH = 172;
const kPopoverW = 316;
const kMargin = 8;
const kEmergeMs = 220;
const kSaveThrottleMs = 1000;
const kDefaultPos: readonly [number, number] = [0.5, 0.65];
const kSvgNs = 'http://www.w3.org/2000/svg';

interface DotState {
  x: number;
  y: number;
  // Visual coordinates (differ from x, y only during the 220 ms emerge motion).
  vx: number;
  vy: number;
  rgb: Rgb;
  // True for colors from a cloth or outside import until the person moves the dot.
  exact: boolean;
}

interface EmergeAnimation {
  dotIndex: number;
  fromX: number;
  fromY: number;
  start: number;
  raf: number;
}

export interface SpaceColorController {
  render(model: SpaceColorModel): void;
}

function clamp(v: number, lo: number, hi: number): number {
  return Math.max(lo, Math.min(hi, v));
}

export function mountSpaceColorPicker(
    host: HTMLElement, actions: PickerActions): SpaceColorController {
  const reducedMotion = matchMedia('(prefers-reduced-motion: reduce)');
  const darkScheme = matchMedia('(prefers-color-scheme: dark)');

  let spaceId = '';
  let dots: DotState[] = [];
  let activeIndex = 0;
  let opacity = 0.5;
  let minOpacity = 0.3;
  let texture = 1;
  let anchorX = 16;
  let anchorY = 72;
  let sidebarRight = false;

  let dirty = false;
  let lastSaveAt = -Infinity;
  let saveTimer: number | null = null;
  let draggingIndex: number | null = null;
  let emerge: EmergeAnimation | null = null;

  const panel = document.createElement('section');
  panel.className = 'pick solid';
  panel.setAttribute('role', 'dialog');
  panel.setAttribute('aria-label', kStrings.dialogLabel);
  panel.tabIndex = -1;

  // Color field: canvas + dashed thread SVG + dots + (- / +) controls.
  const field = document.createElement('div');
  field.className = 'field';
  field.setAttribute('aria-label', kStrings.fieldLabel);

  const canvas = document.createElement('canvas');
  canvas.width = kFieldW * 2;
  canvas.height = kFieldH * 2;
  drawField(canvas);

  const threadSvg = document.createElementNS(kSvgNs, 'svg');
  threadSvg.setAttribute('class', 'thread');
  threadSvg.setAttribute('viewBox', `0 0 ${kFieldW} ${kFieldH}`);
  threadSvg.setAttribute('aria-hidden', 'true');
  const threadPath = document.createElementNS(kSvgNs, 'path');
  threadPath.setAttribute('fill', 'none');
  threadPath.setAttribute('stroke', '#fff');
  threadPath.setAttribute('stroke-opacity', '0.75');
  threadPath.setAttribute('stroke-width', '1.5');
  threadPath.setAttribute('stroke-dasharray', '4 4');
  threadSvg.append(threadPath);

  const dotsLayer = document.createElement('div');
  dotsLayer.className = 'dots';

  const count = document.createElement('div');
  count.className = 'count';
  const removeBtn = document.createElement('button');
  removeBtn.type = 'button';
  removeBtn.dataset['action'] = 'remove';
  removeBtn.setAttribute('aria-label', kStrings.removeColor);
  removeBtn.textContent = '\u2212';
  const addBtn = document.createElement('button');
  addBtn.type = 'button';
  addBtn.dataset['action'] = 'add';
  addBtn.setAttribute('aria-label', kStrings.addColor);
  addBtn.textContent = '+';
  count.append(removeBtn, addBtn);

  field.append(canvas, threadSvg, dotsLayer, count);

  // Cloths row.
  const clothsRow = document.createElement('div');
  clothsRow.className = 'cl';
  clothsRow.setAttribute('role', 'group');
  clothsRow.setAttribute('aria-label', kStrings.clothsLabel);
  const clothButtons = kClothList.map(entry => {
    const button = document.createElement('button');
    button.type = 'button';
    button.className = 'cloth';
    button.dataset['cloth'] = entry.name;
    button.style.backgroundColor = entry.hex;
    button.setAttribute('aria-label', entry.name);
    button.setAttribute('aria-pressed', 'false');
    button.addEventListener('click', () => applyCloth(entry.rgb));
    clothsRow.append(button);
    return {entry, button};
  });

  // Strength slider.
  const strengthRow = document.createElement('label');
  strengthRow.className = 'row';
  const strengthText = document.createElement('span');
  strengthText.textContent = kStrings.strength;
  const strengthInput = document.createElement('input');
  strengthInput.type = 'range';
  strengthInput.className = 'track strength-t';
  strengthInput.dataset['control'] = 'strength';
  strengthInput.min = String(minOpacity);
  strengthInput.max = '0.8';
  strengthInput.step = '0.01';
  strengthInput.setAttribute('aria-label', kStrings.strength);
  strengthRow.append(strengthText, strengthInput);

  // Weave slider.
  const weaveRow = document.createElement('label');
  weaveRow.className = 'row';
  const weaveText = document.createElement('span');
  weaveText.textContent = kStrings.weave;
  const weaveInput = document.createElement('input');
  weaveInput.type = 'range';
  weaveInput.className = 'track weave-t';
  weaveInput.dataset['control'] = 'weave';
  weaveInput.min = '0';
  weaveInput.max = '1';
  weaveInput.step = '0.01';
  weaveInput.setAttribute('aria-label', kStrings.weave);
  weaveRow.append(weaveText, weaveInput);

  // Footer.
  const foot = document.createElement('div');
  foot.className = 'foot';
  const clearBtn = document.createElement('button');
  clearBtn.type = 'button';
  clearBtn.className = 'btn ghost';
  clearBtn.dataset['action'] = 'clear';
  clearBtn.textContent = kStrings.noColor;
  const doneBtn = document.createElement('button');
  doneBtn.type = 'button';
  doneBtn.className = 'btn';
  doneBtn.dataset['action'] = 'done';
  doneBtn.textContent = kStrings.done;
  foot.append(clearBtn, doneBtn);

  panel.append(field, clothsRow, strengthRow, weaveRow, foot);
  host.replaceChildren(panel);

  const dotNodes: HTMLDivElement[] = [];

  function isDark(): boolean {
    return document.documentElement.getAttribute('scheme') === 'dark' ||
        (!document.documentElement.hasAttribute('scheme') && darkScheme.matches);
  }

  function stopEmerge(): void {
    if (!emerge) {
      return;
    }
    cancelAnimationFrame(emerge.raf);
    const dot = dots[emerge.dotIndex];
    if (dot) {
      dot.vx = dot.x;
      dot.vy = dot.y;
    }
    emerge = null;
  }

  function cancelSaveTimer(): void {
    if (saveTimer !== null) {
      window.clearTimeout(saveTimer);
      saveTimer = null;
    }
  }

  function flushSave(): void {
    cancelSaveTimer();
    if (!dirty) {
      return;
    }
    dirty = false;
    lastSaveAt = performance.now();
    actions.save(toStops(dots), opacity, texture);
  }

  function emitChange(): void {
    actions.preview(toStops(dots), opacity, texture);
    dirty = true;
    if (saveTimer !== null) {
      return;
    }
    const elapsed = performance.now() - lastSaveAt;
    const wait = lastSaveAt < 0 ? kSaveThrottleMs : Math.max(0, kSaveThrottleMs - elapsed);
    saveTimer = window.setTimeout(() => {
      saveTimer = null;
      flushSave();
    }, wait);
  }

  function commitDone(): void {
    stopEmerge();
    flushSave();
    actions.done();
  }

  function cancelPicker(): void {
    stopEmerge();
    cancelSaveTimer();
    dirty = false;
    actions.cancel();
  }

  function positionPanel(): void {
    const height = panel.offsetHeight || 344;
    const left = sidebarRight ? anchorX - kPopoverW - 6 : anchorX + 6;
    const clampedLeft = clamp(left, kMargin, Math.max(kMargin, window.innerWidth - kPopoverW - kMargin));
    const clampedTop = clamp(anchorY, kMargin, Math.max(kMargin, window.innerHeight - height - kMargin));
    panel.style.left = `${Math.round(clampedLeft)}px`;
    panel.style.top = `${Math.round(clampedTop)}px`;
  }

  function spokenValue(dot: DotState): string {
    const name = findClothName(dot.rgb) ?? hueName(dot.x);
    return `${name}, hue ${Math.round(dot.x * 100)}%, depth ${Math.round(dot.y * 100)}%`;
  }

  function syncThreadAndDotCoords(): void {
    dots.forEach((dot, index) => {
      const node = dotNodes[index];
      if (!node) {
        return;
      }
      node.style.left = `${dot.vx * 100}%`;
      node.style.top = `${dot.vy * 100}%`;
      node.style.background = rgbCss(dot.rgb);
    });
    if (dots.length > 1) {
      const d = 'M' + dots.map(dot => `${(dot.vx * kFieldW).toFixed(2)} ${(dot.vy * kFieldH).toFixed(2)}`).join('L');
      threadPath.setAttribute('d', d);
    } else {
      threadPath.removeAttribute('d');
    }
  }

  function syncStrengthTrack(): void {
    const dark = isDark();
    const base: Rgb = dots[0]?.rgb ?? (dark ? [47, 56, 76] : [180, 168, 152]);
    const stops = [0, 0.25, 0.5, 0.75, 1].map(s => resolvePreview(base, s, dark));
    strengthInput.style.background = `linear-gradient(90deg, ${stops.join(',')})`;
    const span = Math.max(0.01, 0.8 - minOpacity);
    const pct = Math.round(clamp((opacity - minOpacity) / span, 0, 1) * 100);
    strengthInput.min = String(minOpacity);
    strengthInput.value = String(opacity);
    strengthInput.setAttribute('aria-valuetext', `${pct}%`);
    weaveInput.value = String(texture);
    weaveInput.setAttribute('aria-valuetext', `${Math.round(texture * 100)}%`);
  }

  function makeDotNode(index: number): HTMLDivElement {
    const node = document.createElement('div');
    node.setAttribute('role', 'slider');
    node.tabIndex = 0;
    node.setAttribute('aria-valuemin', '0');
    node.setAttribute('aria-valuemax', '100');
    node.addEventListener('focus', () => {
      const i = dotNodes.indexOf(node);
      if (i >= 0) {
        activeIndex = i;
        syncCloths();
        syncDotsAttributes();
      }
    });
    node.addEventListener('pointerdown', event => {
      if (event.button !== 0) {
        return;
      }
      event.stopPropagation();
      event.preventDefault();
      const i = dotNodes.indexOf(node);
      if (i < 0) {
        return;
      }
      stopEmerge();
      activeIndex = i;
      draggingIndex = i;
      node.focus();
      if (event.isTrusted) {
        field.setPointerCapture(event.pointerId);
      }
      syncCloths();
      syncDotsAttributes();
    });
    node.addEventListener('keydown', event => {
      const i = dotNodes.indexOf(node);
      if (i < 0) {
        return;
      }
      const dot = dots[i];
      if (!dot) {
        return;
      }
      if ((event.key === 'Delete' || event.key === 'Backspace') && i > 0) {
        event.preventDefault();
        event.stopPropagation();
        stopEmerge();
        dots.splice(i, 1);
        activeIndex = Math.min(i - 1, dots.length - 1);
        syncAll();
        dotNodes[activeIndex]?.focus();
        emitChange();
        return;
      }
      const step = event.shiftKey ? 0.1 : 0.01;
      let dx = 0;
      let dy = 0;
      if (event.key === 'ArrowLeft') {
        dx = -step;
      } else if (event.key === 'ArrowRight') {
        dx = step;
      } else if (event.key === 'ArrowUp') {
        dy = -step;
      } else if (event.key === 'ArrowDown') {
        dy = step;
      } else {
        return;
      }
      event.preventDefault();
      event.stopPropagation();
      stopEmerge();
      moveDot(i, clamp(dot.x + dx, 0, 1), clamp(dot.y + dy, 0, 1));
    });
    node.dataset['index'] = String(index);
    return node;
  }

  function syncDotsAttributes(): void {
    while (dotNodes.length < dots.length) {
      const node = makeDotNode(dotNodes.length);
      dotNodes.push(node);
      dotsLayer.append(node);
    }
    while (dotNodes.length > dots.length) {
      dotNodes.pop()!.remove();
    }
    dots.forEach((dot, index) => {
      const node = dotNodes[index]!;
      node.className = index === 0 ? 'dot a' : 'dot b';
      node.dataset['index'] = String(index);
      node.toggleAttribute('data-active', index === activeIndex);
      node.setAttribute('aria-label', dotLabel(index));
      node.setAttribute('aria-valuenow', String(Math.round(dot.x * 100)));
      node.setAttribute('aria-valuetext', spokenValue(dot));
    });
  }

  function syncCloths(): void {
    const active = dots[activeIndex];
    for (const {entry, button} of clothButtons) {
      const match = !!active && sameRgb(active.rgb, entry.rgb);
      button.classList.toggle('on', match);
      button.setAttribute('aria-pressed', String(match));
    }
  }

  function syncButtons(): void {
    removeBtn.disabled = dots.length <= 1;
    removeBtn.classList.toggle('off', removeBtn.disabled);
    addBtn.disabled = dots.length >= 3;
    addBtn.classList.toggle('off', addBtn.disabled);
    clearBtn.disabled = dots.length === 0;
  }

  function syncAll(): void {
    syncDotsAttributes();
    syncThreadAndDotCoords();
    syncCloths();
    syncStrengthTrack();
    syncButtons();
  }

  function moveDot(index: number, x: number, y: number): void {
    const dot = dots[index];
    if (!dot) {
      return;
    }
    dot.x = x;
    dot.y = y;
    dot.vx = x;
    dot.vy = y;
    dot.rgb = atRgb(x, y);
    dot.exact = false;
    syncDotsAttributes();
    syncThreadAndDotCoords();
    syncCloths();
    if (index === 0) {
      syncStrengthTrack();
    }
    emitChange();
  }

  function fieldCoords(event: PointerEvent): [number, number] {
    const rect = field.getBoundingClientRect();
    return [
      clamp((event.clientX - rect.left) / Math.max(1, rect.width), 0, 1),
      clamp((event.clientY - rect.top) / Math.max(1, rect.height), 0, 1),
    ];
  }

  field.addEventListener('pointerdown', event => {
    if (event.button !== 0 || (event.target as Element).closest('.count')) {
      return;
    }
    event.preventDefault();
    stopEmerge();
    const [x, y] = fieldCoords(event);
    if (dots.length === 0) {
      dots.push({x, y, vx: x, vy: y, rgb: atRgb(x, y), exact: false});
      activeIndex = 0;
      draggingIndex = 0;
      if (event.isTrusted) {
        field.setPointerCapture(event.pointerId);
      }
      syncAll();
      dotNodes[0]?.focus();
      emitChange();
      return;
    }
    activeIndex = clamp(activeIndex, 0, dots.length - 1);
    draggingIndex = activeIndex;
    if (event.isTrusted) {
      field.setPointerCapture(event.pointerId);
    }
    moveDot(draggingIndex, x, y);
    dotNodes[draggingIndex]?.focus();
  });

  field.addEventListener('pointermove', event => {
    if (draggingIndex === null) {
      return;
    }
    const [x, y] = fieldCoords(event);
    moveDot(draggingIndex, x, y);
  });

  const endDrag = (event: PointerEvent): void => {
    if (draggingIndex === null) {
      return;
    }
    draggingIndex = null;
    if (field.hasPointerCapture(event.pointerId)) {
      field.releasePointerCapture(event.pointerId);
    }
  };
  field.addEventListener('pointerup', endDrag);
  field.addEventListener('pointercancel', endDrag);

  function addDot(): void {
    if (dots.length >= 3) {
      return;
    }
    stopEmerge();
    if (dots.length === 0) {
      const [x, y] = kDefaultPos;
      dots.push({x, y, vx: x, vy: y, rgb: atRgb(x, y), exact: false});
      activeIndex = 0;
      syncAll();
      emitChange();
      return;
    }
    const last = dots[dots.length - 1]!;
    const main = dots[0]!;
    const [nx, ny] = nextDotPos(last.x, last.y);
    const animate = !reducedMotion.matches;
    const dot: DotState = {
      x: nx,
      y: ny,
      vx: animate ? main.x : nx,
      vy: animate ? main.y : ny,
      rgb: atRgb(nx, ny),
      exact: false,
    };
    dots.push(dot);
    activeIndex = dots.length - 1;
    syncAll();
    emitChange();

    if (animate) {
      const dotIndex = activeIndex;
      const fromX = main.x;
      const fromY = main.y;
      const start = performance.now();
      const step = (now: number): void => {
        if (!emerge || emerge.dotIndex !== dotIndex) {
          return;
        }
        const t = clamp((now - start) / kEmergeMs, 0, 1);
        const eased = 1 - (1 - t) ** 3;
        const target = dots[dotIndex];
        if (!target) {
          emerge = null;
          return;
        }
        target.vx = fromX + (target.x - fromX) * eased;
        target.vy = fromY + (target.y - fromY) * eased;
        syncThreadAndDotCoords();
        if (t < 1) {
          emerge.raf = requestAnimationFrame(step);
        } else {
          target.vx = target.x;
          target.vy = target.y;
          emerge = null;
          syncThreadAndDotCoords();
        }
      };
      emerge = {dotIndex, fromX, fromY, start, raf: requestAnimationFrame(step)};
    }
  }

  function removeLastDot(): void {
    if (dots.length <= 1) {
      return;
    }
    stopEmerge();
    dots.pop();
    activeIndex = Math.min(activeIndex, dots.length - 1);
    syncAll();
    emitChange();
  }

  function applyCloth(rgb: Rgb): void {
    stopEmerge();
    const [x, y] = nearestFieldPos(rgb);
    if (dots.length === 0) {
      dots.push({x, y, vx: x, vy: y, rgb, exact: true});
      activeIndex = 0;
    } else {
      activeIndex = clamp(activeIndex, 0, dots.length - 1);
      const dot = dots[activeIndex]!;
      dot.x = x;
      dot.y = y;
      dot.vx = x;
      dot.vy = y;
      dot.rgb = rgb;
      dot.exact = true;
    }
    syncAll();
    emitChange();
  }

  addBtn.addEventListener('click', addDot);
  removeBtn.addEventListener('click', removeLastDot);
  clearBtn.addEventListener('click', () => {
    stopEmerge();
    dots = [];
    activeIndex = 0;
    syncAll();
    emitChange();
  });
  doneBtn.addEventListener('click', commitDone);

  strengthInput.addEventListener('input', () => {
    opacity = clamp(Number(strengthInput.value), minOpacity, 0.8);
    syncStrengthTrack();
    if (dots.length > 0) {
      emitChange();
    }
  });

  weaveInput.addEventListener('input', () => {
    texture = clamp(Number(weaveInput.value), 0, 1);
    syncStrengthTrack();
    if (dots.length > 0) {
      emitChange();
    }
  });

  document.addEventListener('keydown', event => {
    if (event.key === 'Escape') {
      event.preventDefault();
      cancelPicker();
      return;
    }
    if (event.key === 'Enter') {
      const target = event.target as HTMLElement | null;
      if (target && target.tagName === 'BUTTON' && !target.classList.contains('cloth')) {
        return;
      }
      event.preventDefault();
      commitDone();
    }
  });

  darkScheme.addEventListener('change', syncStrengthTrack);
  new MutationObserver(syncStrengthTrack).observe(document.documentElement, {
    attributes: true,
    attributeFilter: ['scheme'],
  });
  window.addEventListener('resize', positionPanel);

  return {
    render(model: SpaceColorModel): void {
      anchorX = model.anchorX;
      anchorY = model.anchorY;
      sidebarRight = model.right;
      minOpacity = model.minOpacity;
      if (model.spaceId !== spaceId) {
        stopEmerge();
        cancelSaveTimer();
        spaceId = model.spaceId;
        dirty = false;
        lastSaveAt = -Infinity;
        opacity = clamp(model.opacity, minOpacity, 0.8);
        texture = clamp(model.texture, 0, 1);
        activeIndex = 0;
        if (model.hasTheme && model.colors.length > 0) {
          dots = model.colors.slice(0, 3).map(stop => {
            const rgb: Rgb = [stop.r, stop.g, stop.b];
            const [x, y] = nearestFieldPos(rgb);
            return {x, y, vx: x, vy: y, rgb, exact: true};
          });
        } else {
          dots = [];
        }
        syncAll();
      } else {
        syncStrengthTrack();
      }
      positionPanel();
    },
  };
}
