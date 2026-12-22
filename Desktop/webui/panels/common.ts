/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 *
 * Shared Mojo surface, DOM, and formatting helpers for Open Desktop's
 * Library and Settings WebUI pages.
 */

import type {PanelHandlerRemote, SolidRect} from './overlays.mojom-webui.js';

export interface CommandReply {
  ok: boolean;
  error?: string;
  [key: string]: unknown;
}

// The browser draws a surface from its first report on. A page has no
// content of its own before its first `update`, so it reports nothing until then.
export function watchSurface(
    selector: string,
    handler: {setSolidRects(rects: SolidRect[]): void},
    update: {addListener(listener: () => void): unknown}): void {
  const scheme = matchMedia('(prefers-color-scheme: dark)');
  function applyScheme(): void {
    document.documentElement.setAttribute(
        'scheme', scheme.matches ? 'dark' : 'light');
  }
  applyScheme();
  scheme.addEventListener('change', applyScheme);

  let ready = false;
  let pending = true;
  function measure(): void {
    pending = false;
    const rects = Array.from(document.querySelectorAll<HTMLElement>(selector))
        .filter(node => node.checkVisibility({visibilityProperty: true}))
        .map(node => {
          const {x, y, width, height} = node.getBoundingClientRect();
          return {x, y, width, height};
        });
    handler.setSolidRects(rects);
    // Track finite enter/resize animations, then go idle.
    if (document.getAnimations().some(
            a => a.playState === 'running' &&
                a.effect?.getComputedTiming().iterations !== Infinity)) {
      schedule();
    }
  }
  function schedule(): void {
    if (!pending) {
      pending = true;
      requestAnimationFrame(measure);
    }
  }
  window.addEventListener('resize', schedule);
  document.addEventListener('toggle', schedule, true);
  document.addEventListener('transitionrun', schedule);
  document.addEventListener('animationstart', schedule);
  new MutationObserver(schedule).observe(document.body, {
    subtree: true,
    childList: true,
    attributes: true,
  });
  update.addListener(() => {
    if (!ready) {
      ready = true;
      pending = false;
      schedule();
    }
  });
}

export async function runCommand(
    handler: PanelHandlerRemote,
    action: string,
    payload: Record<string, unknown> = {}): Promise<CommandReply> {
  const {result} = await handler.command(action, JSON.stringify(payload));
  return JSON.parse(result) as CommandReply;
}

export function el<K extends keyof HTMLElementTagNameMap>(
    tag: K,
    className = '',
    text = ''): HTMLElementTagNameMap[K] {
  const node = document.createElement(tag);
  if (className)
    node.className = className;
  if (text)
    node.textContent = text;
  return node;
}

export function formatBytes(bytes: number): string {
  if (bytes <= 0)
    return '0 B';
  const units = ['B', 'KB', 'MB', 'GB', 'TB'];
  let val = bytes;
  let idx = 0;
  while (val >= 1024 && idx < units.length - 1) {
    val /= 1024;
    idx++;
  }
  return `${val >= 10 || idx === 0 ? Math.round(val) : val.toFixed(1)} ${units[idx]}`;
}

export function formatSpeed(bytesPerSec: number): string {
  if (bytesPerSec <= 0)
    return '';
  return `${formatBytes(bytesPerSec)}/s`;
}

export function formatRelativeDate(timestampMs: number): string {
  if (!timestampMs)
    return '';
  const now = new Date();
  const date = new Date(timestampMs);
  const startToday = new Date(now.getFullYear(), now.getMonth(), now.getDate()).getTime();
  const diffDays = Math.floor((startToday - timestampMs) / 86400000);
  if (timestampMs >= startToday)
    return 'Today';
  if (diffDays === 0)
    return 'Yesterday';
  if (diffDays < 7)
    return 'Last 7 days';
  if (diffDays < 30)
    return 'Last 30 days';
  return date.toLocaleDateString(undefined, {month: 'long', year: 'numeric'});
}

export function hoursLabel(hours: number): string {
  return hours > 24 ? `${hours / 24} days` : `${hours} hours`;
}

export function formatTime(timestampMs: number): string {
  if (!timestampMs)
    return '';
  return new Date(timestampMs).toLocaleTimeString(
      undefined, {hour: '2-digit', minute: '2-digit'});
}

export function hostOf(url: string): string {
  try {
    return new URL(url).hostname || url;
  } catch {
    return url;
  }
}

export function isMacPlatform(): boolean {
  return navigator.platform.includes('Mac');
}
