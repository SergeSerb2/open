// Space color picker model, strings, and cloth helpers.

import type {SpaceColorStop} from '../../overlays.mojom-webui.js';
import {cloths} from '../../sidebar/cloths.js';
import type {Rgb} from './field.js';

export const kStrings = {
  dialogLabel: 'Space color',
  fieldLabel: 'Color field',
  primaryDot: 'Primary color',
  secondDot: 'Second color',
  thirdDot: 'Third color',
  addColor: 'Add color',
  removeColor: 'Remove color',
  clothsLabel: 'Preset colors',
  strength: 'Strength',
  weave: 'Weave',
  noColor: 'No color',
  done: 'Done',
} as const;

export interface ClothEntry {
  readonly name: string;
  readonly hex: string;
  readonly rgb: Rgb;
}

export function hexToRgb(hex: string): Rgb {
  return [
    parseInt(hex.slice(1, 3), 16),
    parseInt(hex.slice(3, 5), 16),
    parseInt(hex.slice(5, 7), 16),
  ];
}

export const kClothList: readonly ClothEntry[] = Object.entries(cloths).map(
    ([name, hex]) => ({name, hex, rgb: hexToRgb(hex)}));

export function sameRgb(a: Rgb, b: Rgb): boolean {
  return a[0] === b[0] && a[1] === b[1] && a[2] === b[2];
}

export function findClothName(rgb: Rgb): string | null {
  return kClothList.find(entry => sameRgb(entry.rgb, rgb))?.name ?? null;
}

export function dotLabel(index: number): string {
  if (index === 0) {
    return kStrings.primaryDot;
  }
  if (index === 1) {
    return kStrings.secondDot;
  }
  return kStrings.thirdDot;
}

export function toStops(dots: ReadonlyArray<{readonly rgb: Rgb}>): SpaceColorStop[] {
  return dots.map(({rgb}) => ({
    r: Math.round(rgb[0]),
    g: Math.round(rgb[1]),
    b: Math.round(rgb[2]),
  }));
}

export interface PickerActions {
  preview(colors: SpaceColorStop[], opacity: number, texture: number): void;
  save(colors: SpaceColorStop[], opacity: number, texture: number): void;
  done(): void;
  cancel(): void;
}
