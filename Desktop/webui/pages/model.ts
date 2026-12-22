// What the browser tells the two pages (docs/desktop/spec/pages.md).

import type {SpaceTheme} from '../sidebar/model.js';

// The five things of "Open basics", in the order of the page.
export type Move = 'bar'|'space'|'peek'|'split'|'compact';

export interface Basics {
  theme: SpaceTheme|null;               // of the Space that holds the page
  keys: Record<Move, readonly string[]>;  // as the person has set them
  spaces: number;
  done: readonly Move[];
}

export type Kind = 'new'|'better'|'fixed';

export interface Change {
  kind: Kind;
  title: string;
  text?: string;
}

export interface Release {
  version: string;
  date: string;
  kind: 'feature'|'fix'|'security';
  title: string;
  summary: string;
  changes: readonly Change[];
}

export interface News {
  theme: SpaceTheme|null;
  releases: readonly Release[];         // the newest first
  quiet: boolean;                       // the computer saves energy: still pictures
}
